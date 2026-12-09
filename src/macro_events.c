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
 * The events which the core fires for macros: the primitives event_register
 * and event_unregister, and macro_core_fire, which the editor calls where the
 * event happens.  An event is queued for every command registered for it and
 * is delivered from the main loop (macro_core_deliver), so a command never
 * runs inside the code which fired the event.  See docs/MACRO-REDESIGN.txt
 * section 7.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static const char *const names[EV_COUNT] = {
    "startup", "shutdown", "file_opened", "file_saved", "file_closed",
    "buffer_created", "buffer_deleted", "buffer_changed", "language_set",
    "idle", "key", "mouse", "resize"
};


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


int
macro_core_listens(const struct macro_core *core, enum core_event_id event)
{
    return core->ev_count[event] > 0;
}


size_t
macro_core_fire(struct macro_core *core, enum core_event_id event,
                const char *types, ...)
{
    struct macro_value args[CORE_EVENT_ARGS];
    size_t count = 0;
    size_t queued = 0;
    size_t i;
    va_list list;

    if (core->ev_count[event] == 0) {
        return 0;
    }
    if (event != EV_BUFFER_CHANGED) {
        macro_core_flush_changes(core);
    }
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
    for (i = 0; i < core->ev_count[event]; i++) {
        if (macro_core_queue(core, core->ev[event][i].module,
                             core->ev[event][i].command, args, count) == 0) {
            queued++;
        }
    }
    for (i = 0; i < count; i++) {
        macro_value_clear(&args[i]);
    }

    return queued;
}


void
macro_core_note_change(struct macro_core *core, int buffer, int kind,
                       size_t line, size_t column, size_t length)
{
    struct core_change *c = &core->change;

    if (core->ev_count[EV_BUFFER_CHANGED] == 0) {
        return;
    }
    if (c->pending != 0 && (c->buffer != buffer || c->kind != kind)) {
        macro_core_flush_changes(core);
    }
    if (c->pending == 0) {
        c->pending = 1;
        c->buffer = buffer;
        c->kind = kind;
        c->line = line;
        c->column = column;
        c->length = 0;
    }
    c->length += length;
}


void
macro_core_flush_changes(struct macro_core *core)
{
    struct core_change change = core->change;

    if (change.pending == 0) {
        return;
    }
    core->change.pending = 0;
    macro_core_fire(core, EV_BUFFER_CHANGED, "isiii", conv_long(change.buffer),
                    change.kind == 0 ? "insert" : "delete",
                    conv_long(conv_i64(change.line)),
                    conv_long(conv_i64(change.column)),
                    conv_long(conv_i64(change.length)));
}


static void
handler_clear(struct core_ev_handler *handler)
{
    free(handler->command);
    free(handler->module);
    memset(handler, 0, sizeof *handler);
}


void
macro_events_free(struct macro_core *core)
{
    size_t e;
    size_t i;

    for (e = 0; e < EV_COUNT; e++) {
        for (i = 0; i < core->ev_count[e]; i++) {
            handler_clear(&core->ev[e][i]);
        }
        core->ev_count[e] = 0;
    }
}


/* The number of the event with the name, or -1. */
static int
event_number(const char *name)
{
    int i;

    for (i = 0; i < EV_COUNT; i++) {
        if (strcmp(names[i], name) == 0) {
            return i;
        }
    }

    return -1;
}


static int
prim_event_register(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *name = macro_arg_string(call, 0);
    const char *command = macro_arg_string(call, 1);
    const char *module = macro_core_module(call);
    int event = event_number(name);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (event < 0) {
        return macro_fail(call, "event_register: there is no event named %s",
                          name);
    }
    if (command[0] == '\0') {
        return macro_fail(call, "event_register: the command is empty");
    }
    for (i = 0; i < core->ev_count[event]; i++) {
        if (strcmp(core->ev[event][i].command, command) == 0) {
            return macro_return_int(call, 1);
        }
    }
    if (core->ev_count[event] >= EV_HANDLERS) {
        macro_core_set_error(core, "Too many commands for the event %s.",
                             name);

        return macro_return_int(call, 0);
    }
    core->ev[event][i].command = copy_text(command);
    core->ev[event][i].module = module != NULL ? copy_text(module) : NULL;
    if (core->ev[event][i].command == NULL ||
        (module != NULL && core->ev[event][i].module == NULL)) {
        handler_clear(&core->ev[event][i]);

        return macro_fail(call, "out of memory");
    }
    core->ev_count[event]++;

    return macro_return_int(call, 1);
}


static int
prim_event_unregister(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *name = macro_arg_string(call, 0);
    const char *command = macro_arg_string(call, 1);
    int event = event_number(name);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (event < 0) {
        return macro_fail(call, "event_unregister: there is no event named "
                          "%s", name);
    }
    for (i = 0; i < core->ev_count[event]; i++) {
        if (strcmp(core->ev[event][i].command, command) == 0) {
            handler_clear(&core->ev[event][i]);
            for (; i + 1 < core->ev_count[event]; i++) {
                core->ev[event][i] = core->ev[event][i + 1];
            }
            memset(&core->ev[event][i], 0, sizeof core->ev[event][i]);
            core->ev_count[event]--;

            return macro_return_int(call, 1);
        }
    }

    return macro_return_int(call, 0);
}


static const struct macro_primitive primitives[] = {
    { "event_register", "ss", prim_event_register },
    { "event_unregister", "ss", prim_event_unregister }
};


int
macro_events_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
