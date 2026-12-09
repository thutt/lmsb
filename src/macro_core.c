/* Copyright (c) 2026 Logic Magicians Software */
/*
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * The queue of events of the core, their delivery to macro commands, and the
 * registration of the primitives.  See macro_core.h and
 * docs/MACRO-REDESIGN.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"
#include "bufferlist.h"
#include "macro_edit.h"
#include "macro_vm.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>


static long long
clock_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}


static char *
copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }

    return copy;
}


/* A string from bytes which may hold a zero byte: a zero becomes a question
 * mark.  Returns nonzero if memory is short. */
int
core_text_value(struct macro_value *value, const char *data, size_t length)
{
    char *copy = malloc(length + 1);
    size_t i;
    int rc;

    if (copy == NULL) {
        return 1;
    }
    for (i = 0; i < length; i++) {
        copy[i] = data[i] == '\0' ? '?' : data[i];
    }
    copy[length] = '\0';
    rc = macro_value_set_string_n(value, copy, length);
    free(copy);

    return rc;
}


static const char hex_digits[] = "0123456789abcdef";


/* Hexadecimal text of bytes, from malloc, or NULL if memory is short. */
char *
core_hex_encode(const char *data, size_t length)
{
    char *text = malloc(length * 2 + 1);
    size_t i;

    if (text == NULL) {
        return NULL;
    }
    for (i = 0; i < length; i++) {
        unsigned char byte = conv_uchar(data[i]);

        text[i * 2] = hex_digits[byte >> 4];
        text[i * 2 + 1] = hex_digits[byte & 15u];
    }
    text[length * 2] = '\0';

    return text;
}


static int
hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}


int
core_hex_decode(const char *hex, char **bytes, size_t *length)
{
    size_t n = strlen(hex);
    size_t i;
    char *out;

    *bytes = NULL;
    *length = 0;
    if (n % 2 != 0) {
        return 1;
    }
    out = malloc(n / 2 + 1);
    if (out == NULL) {
        return 2;
    }
    for (i = 0; i < n / 2; i++) {
        int high = hex_value(hex[i * 2]);
        int low = hex_value(hex[i * 2 + 1]);

        if (high < 0 || low < 0) {
            free(out);

            return 1;
        }
        out[i] = conv_char(high * 16 + low);
    }
    out[n / 2] = '\0';
    *bytes = out;
    *length = n / 2;

    return 0;
}




void
macro_core_set_error(struct macro_core *core, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    vsnprintf(core->error, sizeof core->error, format, args);
    va_end(args);
}


int
macro_core_init(struct macro_core *core, struct macro_engine *engine)
{
    size_t i;

    memset(core, 0, sizeof *core);
    core->engine = engine;
    core->next_job = 1;
    core->next_token = 1;
    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        core->job[i].file_fd = -1;
    }
    core->queue_capacity = 64;
    core->queue = calloc(core->queue_capacity, sizeof *core->queue);
    if (core->queue == NULL) {
        return 1;
    }

    return 0;
}


static void
event_clear(struct core_event *event)
{
    size_t i;

    free(event->command);
    free(event->module);
    for (i = 0; i < event->count; i++) {
        macro_value_clear(&event->args[i]);
    }
    memset(event, 0, sizeof *event);
}


void
macro_general_free(struct macro_core *core)
{
    macro_maps_free(core);
    macro_json_free(core);
    macro_strings_free(core);
}


void
macro_core_free(struct macro_core *core)
{
    size_t i;

    macro_layers_free(core);
    macro_timers_free(core);
    macro_events_free(core);
    macro_askpass_free(core);
    macro_filehandler_free(core);
    macro_sockets_free(core);
    macro_jobs_free(core);
    macro_general_free(core);
    for (i = 0; i < core->queue_count; i++) {
        event_clear(&core->queue[(core->queue_head + i) %
                                 core->queue_capacity]);
    }
    free(core->queue);
    memset(core, 0, sizeof *core);
}


/* The slot at the tail of the queue, growing the ring when it is full. */
static struct core_event *
queue_slot(struct macro_core *core)
{
    if (core->queue_count == core->queue_capacity) {
        size_t capacity = core->queue_capacity * 2;
        struct core_event *bigger;
        size_t i;

        if (core->queue_count >= CORE_QUEUE_MAX * 16) {
            return NULL;
        }
        bigger = calloc(capacity, sizeof *bigger);
        if (bigger == NULL) {
            return NULL;
        }
        for (i = 0; i < core->queue_count; i++) {
            bigger[i] = core->queue[(core->queue_head + i) %
                                    core->queue_capacity];
        }
        free(core->queue);
        core->queue = bigger;
        core->queue_capacity = capacity;
        core->queue_head = 0;
    }

    return &core->queue[(core->queue_head + core->queue_count) %
                        core->queue_capacity];
}


int
macro_core_has_room(const struct macro_core *core)
{
    return core->queue_count + 64 < CORE_QUEUE_MAX;
}


int
macro_core_queue_timer(struct macro_core *core, int id, const char *module,
                       const char *command, const struct macro_value *args,
                       size_t count)
{
    int rc = macro_core_queue(core, module, command, args, count);

    if (rc == 0) {
        core->queue[(core->queue_head + core->queue_count - 1) %
                    core->queue_capacity].timer = id;
    }

    return rc;
}


int
macro_core_queue(struct macro_core *core, const char *module,
                 const char *command, const struct macro_value *args,
                 size_t count)
{
    struct core_event *slot;
    size_t i;

    if (count > CORE_EVENT_ARGS) {
        return 1;
    }
    slot = queue_slot(core);
    if (slot == NULL) {
        core->dropped++;

        return 1;
    }
    memset(slot, 0, sizeof *slot);
    slot->command = copy_text(command);
    slot->module = module != NULL ? copy_text(module) : NULL;
    if (slot->command == NULL || (module != NULL && slot->module == NULL)) {
        event_clear(slot);

        return 1;
    }
    for (i = 0; i < count; i++) {
        if (macro_value_copy(&slot->args[i], &args[i]) != 0) {
            slot->count = i;
            event_clear(slot);

            return 1;
        }
    }
    slot->count = count;
    core->queue_count++;

    return 0;
}


int
macro_core_queue_values(struct macro_core *core, const char *module,
                        const char *command, const char *types, ...)
{
    struct macro_value args[CORE_EVENT_ARGS];
    size_t count = 0;
    size_t i;
    va_list list;
    int rc;

    memset(args, 0, sizeof args);
    va_start(list, types);
    for (i = 0; types[i] != '\0' && count < CORE_EVENT_ARGS; i++) {
        if (types[i] == 'i') {
            macro_value_set_int(&args[count], va_arg(list, long));
        } else if (macro_value_set_string(&args[count],
                                          va_arg(list, const char *)) != 0) {
            break;
        }
        count++;
    }
    va_end(list);
    rc = macro_core_queue(core, module, command, args, count);
    for (i = 0; i < count; i++) {
        macro_value_clear(&args[i]);
    }

    return rc;
}


size_t
macro_core_poll(struct macro_core *core)
{
    macro_askpass_poll(core);
    macro_timers_poll(core);
    macro_layers_poll(core);

    macro_sockets_poll(core);

    return macro_jobs_poll(core);
}


size_t
macro_core_deliver(struct macro_core *core, int budget_ms)
{
    long long end = clock_ms() + budget_ms;
    size_t done = 0;

    macro_core_flush_changes(core);
    if (core->delivering != 0 ||
        (macro_running(core->engine) != 0 && core->modal == 0)) {
        return 0;
    }
    core->delivering = 1;
    while (core->queue_count > 0) {
        struct core_event event = core->queue[core->queue_head];
        struct macro_value result;
        struct macro_error error;
        int rc;

        memset(&core->queue[core->queue_head], 0, sizeof core->queue[0]);
        core->queue_head = (core->queue_head + 1) % core->queue_capacity;
        core->queue_count--;
        memset(&result, 0, sizeof result);
        macro_set_run_budget(core->engine, CORE_SLICE_MS);
        rc = macro_execute_args(core->engine, event.module, event.command,
                                event.args, event.count, &result, &error);
        macro_set_run_budget(core->engine, 0);
        if (rc != 0) {
            char text[sizeof error + 64];

            macro_error_format(&error, text, sizeof text);
            macro_engine_message(core->engine, 1, text);
        }
        macro_value_clear(&result);
        if (event.timer != 0) {
            macro_timers_delivered(core, event.timer);
        }
        event_clear(&event);
        done++;
        if (clock_ms() >= end) {
            break;
        }
    }
    core->delivering = 0;

    return done;
}


int
macro_core_wait_ms(const struct macro_core *core)
{
    int wait = macro_jobs_wait_ms(core);
    int timers = macro_timers_wait_ms(core);
    int sockets = macro_sockets_wait_ms(core);

    if (core->queue_count > 0) {
        return 0;
    }
    if (timers >= 0 && (wait < 0 || timers < wait)) {
        wait = timers;
    }
    if (sockets >= 0 && (wait < 0 || sockets < wait)) {
        wait = sockets;
    }

    return wait;
}


int
macro_core_buffer_id(const struct macro_editor *editor)
{
    if (editor->buffers == NULL || editor->buffers->active == NULL) {
        return 1;
    }

    return editor->buffers->active->id;
}


struct macro_core *
macro_core_of(struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);

    if (editor == NULL || editor->core == NULL) {
        macro_fail(call, "the core of the macros is not available");

        return NULL;
    }

    return editor->core;
}


const char *
macro_core_module(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);

    if (frame == NULL || frame->module == NULL) {
        return NULL;
    }

    return frame->module->name;
}


/* The primitive inq_core_error: the reason of the last failure. */
static int
prim_inq_core_error(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);

    if (core == NULL) {
        return 1;
    }

    return macro_return_string(call, core->error);
}


static const struct macro_primitive primitives[] = {
    { "inq_core_error", "", prim_inq_core_error }
};


int
macro_core_register(struct macro_engine *engine)
{
    if (macro_register_primitives(engine, primitives,
                                  sizeof primitives / sizeof primitives[0]) !=
        0) {
        return 1;
    }

    return macro_jobs_register(engine) != 0 ||
        macro_sockets_register(engine) != 0 ||
        macro_filehandler_register(engine) != 0 ||
        macro_askpass_register(engine) != 0 ||
        macro_events_register(engine) != 0 ||
        macro_timers_register(engine) != 0 ||
        macro_layers_register(engine) != 0;
}


int
macro_general_register(struct macro_engine *engine)
{
    return macro_maps_register(engine) != 0 ||
        macro_json_register(engine) != 0 ||
        macro_strings_register(engine) != 0 ||
        macro_bulk_register(engine) != 0;
}
