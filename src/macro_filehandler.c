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
 * File handlers written in macros.  A macro registers a handler for a name
 * prefix (file_handler_register); the file layer then sends edit_file, save,
 * save as and the look at the file through it, by queueing the commands of
 * the handler as events.  The commands give their results back with the
 * file_op_ primitives.  See docs/MACRO-REDESIGN.txt section 6.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "buffer.h"
#include "conv.h"
#include "macro_vm.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>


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


static void
tell(struct macro_core *core, int is_error, const char *text)
{
    macro_engine_message(core->engine, is_error, text);
}


/* The handlers. */

static void
handler_clear(struct core_handler *handler)
{
    size_t i;

    free(handler->module);
    for (i = 0; i < FH_COMMANDS; i++) {
        free(handler->command[i]);
    }
    memset(handler, 0, sizeof *handler);
}


/* The handler with the longest prefix of the name, or NULL. */
static struct core_handler *
handler_for(struct macro_core *core, const char *path)
{
    struct core_handler *best = NULL;
    size_t i;

    for (i = 0; i < FH_MAX; i++) {
        struct core_handler *handler = &core->handler[i];
        size_t length = strlen(handler->prefix);

        if (handler->used != 0 && strncmp(path, handler->prefix, length) ==
            0 && (best == NULL || length > strlen(best->prefix))) {
            best = handler;
        }
    }

    return best;
}


/* Queue the command "which" of a handler with a token and a path (and a
 * number when "with_number" is not zero). */
static int
send_command(struct macro_core *core, const struct core_handler *handler,
             enum fh_command which, int token, const char *path,
             int with_number, int number)
{
    if (handler->command[which] == NULL) {
        return 1;
    }
    if (with_number != 0) {
        return macro_core_queue_values(core, handler->module,
                                       handler->command[which], "isi",
                                       conv_long(token), path,
                                       conv_long(number));
    }

    return macro_core_queue_values(core, handler->module,
                                   handler->command[which], "is",
                                   conv_long(token), path);
}


/* The operations. */

static void
fop_clear(struct core_fop *op)
{
    free(op->path);
    free(op->name);
    free(op->text);
    free(op->lines);
    free(op->callback);
    free(op->callback_module);
    macro_value_clear(&op->entries);
    memset(op, 0, sizeof *op);
}


static struct core_fop *
fop_new(struct macro_core *core, enum fop_kind kind)
{
    size_t i;

    for (i = 0; i < FOP_MAX; i++) {
        if (core->fop[i].token == 0) {
            memset(&core->fop[i], 0, sizeof core->fop[i]);
            core->fop[i].token = core->next_token;
            core->next_token++;
            core->fop[i].kind = kind;

            return &core->fop[i];
        }
    }

    return NULL;
}


static struct core_fop *
fop_find(struct macro_core *core, int64_t token)
{
    size_t i;

    for (i = 0; i < FOP_MAX && token > 0; i++) {
        if (core->fop[i].token != 0 && core->fop[i].token == token) {
            return &core->fop[i];
        }
    }

    return NULL;
}


/* Whether a read or a write of the buffer is running. */
static int
buffer_busy(struct macro_core *core, int buffer)
{
    size_t i;

    for (i = 0; i < FOP_MAX; i++) {
        const struct core_fop *op = &core->fop[i];

        if (op->token != 0 && op->buffer == buffer &&
            (op->kind == FOP_OPEN || op->kind == FOP_SAVE)) {
            return 1;
        }
    }

    return 0;
}


static struct core_watch *
watch_slot(struct macro_core *core, int buffer, int make)
{
    struct core_watch *free_slot = NULL;
    size_t i;

    for (i = 0; i < FOP_WATCH; i++) {
        if (core->watch[i].buffer == buffer && buffer != 0) {
            return &core->watch[i];
        }
        if (core->watch[i].buffer == 0 && free_slot == NULL) {
            free_slot = &core->watch[i];
        }
    }
    if (make != 0 && free_slot != NULL) {
        memset(free_slot, 0, sizeof *free_slot);
        free_slot->buffer = buffer;
    }

    return make != 0 ? free_slot : NULL;
}


/* The back end. */

static const struct file_backend *
backend_table(void);


static int
buffer_of(struct macro_core *core, const struct file *file)
{
    if (core->buffers == NULL) {
        return 0;
    }

    return core->buffers->owner(core->buffers->context, file);
}


/* Keep the name of the file and its identity in the file. */
static int
adopt(struct macro_core *core, struct file *file, const char *path,
      const struct file_identity *identity)
{
    char *copy = copy_text(path);

    if (copy == NULL) {
        return 1;
    }
    free(file->path);
    file->path = copy;
    free(file->requested);
    file->requested = NULL;
    file->identity = *identity;
    file->saved_once = 0;
    file->backend = backend_table();
    file->backend_context = core;

    return 0;
}


static enum files_status
backend_open(void *context, struct file *file, const char *path,
             char *message, size_t size)
{
    struct macro_core *core = context;
    struct core_handler *handler = handler_for(core, path);
    struct core_fop *op;
    int id = buffer_of(core, file);

    if (handler == NULL || handler->command[FH_OPEN] == NULL) {
        snprintf(message, size, "%s: no handler for open.", path);

        return FILES_ERROR;
    }
    if (id == 0) {
        snprintf(message, size, "%s: this file cannot be handled.", path);

        return FILES_ERROR;
    }
    if (buffer_busy(core, id) != 0) {
        snprintf(message, size, "%s: the buffer is busy.", path);

        return FILES_ERROR;
    }
    op = fop_new(core, FOP_OPEN);
    if (op == NULL) {
        snprintf(message, size, "%s: too many operations.", path);

        return FILES_ERROR;
    }
    op->buffer = id;
    op->path = copy_text(path);
    if (core->buffers->view != NULL &&
        core->buffers->view(core->buffers->context, id, path,
                            file->path != NULL &&
                            strcmp(file->path, path) == 0,
                            &op->restore_line, &op->restore_column) != 0) {
        op->restore = 1;
    }
    if (op->path == NULL ||
        send_command(core, handler, FH_OPEN, op->token, path, 0, 0) != 0) {
        fop_clear(op);
        snprintf(message, size, "%s: out of memory.", path);

        return FILES_ERROR;
    }

    /* A buffer which has no name yet is found by the name which was asked
     * for until the read ends (bufferlist_find_path), so that a second open
     * of the file shows it.  Without the memory it is only not found. */
    if (file->path == NULL) {
        free(file->requested);
        file->requested = copy_text(path);
    }
    snprintf(message, size, "Reading %s in the background.", path);

    return FILES_PENDING;
}


static enum files_status
backend_set_path(void *context, struct file *file, const char *path,
                 char *message, size_t size)
{
    struct macro_core *core = context;
    struct core_handler *handler = handler_for(core, path);
    struct file_identity none;
    struct core_fop *op;

    memset(&none, 0, sizeof none);
    if (adopt(core, file, path, &none) != 0) {
        snprintf(message, size, "%s: out of memory.", path);

        return FILES_ERROR;
    }
    if (handler != NULL && handler->command[FH_SET_PATH] != NULL) {
        op = fop_new(core, FOP_IDENTITY);
        if (op != NULL) {
            send_command(core, handler, FH_SET_PATH, op->token, path, 0, 0);
            fop_clear(op);
        }
    }

    return FILES_OK;
}


static enum files_status
backend_save(void *context, struct file *file, int force, char *message,
             size_t size)
{
    struct macro_core *core = context;
    struct core_handler *handler = handler_for(core, file->path);
    struct core_fop *op;
    int id = buffer_of(core, file);

    if (handler == NULL || handler->command[FH_SAVE] == NULL) {
        snprintf(message, size, "%s: no handler for save.", file->path);

        return FILES_ERROR;
    }
    if (id == 0 || buffer_busy(core, id) != 0) {
        snprintf(message, size, "%s: the buffer is busy.", file->path);

        return FILES_ERROR;
    }
    if (file->write_anyway == 0 && file->identity.exists != 0 &&
        file->identity.settings != 0 && file->identity.writable == 0) {
        snprintf(message, size, "%s: the file is read only on the disk",
                 file->path);

        return FILES_READ_ONLY;
    }
    op = fop_new(core, FOP_SAVE);
    if (op == NULL) {
        snprintf(message, size, "%s: too many operations.", file->path);

        return FILES_ERROR;
    }
    op->buffer = id;
    op->force = force;
    op->path = copy_text(file->path);
    op->text = buffer_to_bytes(file->buffer, &op->length);
    op->capacity = op->length;
    op->changes = buffer_change_count(file->buffer);
    if (op->path == NULL || op->text == NULL ||
        macro_core_queue_values(core, handler->module,
                                handler->command[FH_SAVE], "isiii",
                                conv_long(op->token), file->path,
                                conv_long(force != 0),
                                conv_long(file->backup != 0 &&
                                          file->saved_once == 0),
                                conv_long(file->write_anyway != 0)) != 0) {
        fop_clear(op);
        snprintf(message, size, "%s: out of memory.", file->path);

        return FILES_ERROR;
    }
    snprintf(message, size, "Writing %s in the background.", file->path);

    return FILES_PENDING;
}


/* Ask the other end for the identity of the file of a buffer (the command
 * "identity", or else "check"), unless a question is running.  Returns 1 if
 * a question is running now. */
static int
ask_identity(struct macro_core *core, struct core_handler *handler,
             struct core_watch *slot, const struct file *file, int id)
{
    enum fh_command which = handler->command[FH_IDENTITY] != NULL ?
        FH_IDENTITY : FH_CHECK;
    struct core_fop *op;

    if (slot->running != 0) {
        return 1;
    }
    if (handler->command[which] == NULL || buffer_busy(core, id) != 0) {
        return 0;
    }
    op = fop_new(core, FOP_IDENTITY);
    if (op == NULL) {
        return 0;
    }
    op->buffer = id;
    op->path = copy_text(file->path);
    if (op->path == NULL ||
        send_command(core, handler, which, op->token, file->path, 0, 0) !=
        0) {
        fop_clear(op);

        return 0;
    }
    slot->running = 1;

    return 1;
}


static enum files_status
backend_check(void *context, const struct file *file, char *message,
              size_t size)
{
    struct macro_core *core = context;
    struct core_handler *handler = handler_for(core, file->path);
    int id = buffer_of(core, file);
    struct core_watch *slot = id != 0 ? watch_slot(core, id, 1) : NULL;

    if (slot == NULL || handler == NULL) {
        return FILES_OK;
    }
    if (slot->have != 0 && slot->missing == 0 && file->identity.exists != 0 &&
        (slot->answer.size != file->identity.size ||
         slot->answer.modified.tv_sec != file->identity.modified.tv_sec ||
         slot->answer.modified.tv_nsec != file->identity.modified.tv_nsec)) {
        snprintf(message, size, "%s: the file was changed on the other end "
                 "after it was read.", file->path);

        return FILES_CHANGED;
    }
    ask_identity(core, handler, slot, file, id);

    return FILES_OK;
}


static int
backend_identity(void *context, struct file *file, int id, int start,
                 struct file_identity *now)
{
    struct macro_core *core = context;
    struct core_handler *handler = handler_for(core, file->path);
    struct core_watch *slot = watch_slot(core, id, 1);

    if (slot == NULL || handler == NULL) {
        return FILE_WATCH_SKIP;
    }
    if (slot->fresh != 0) {
        slot->fresh = 0;
        if (slot->missing != 0) {
            return FILE_WATCH_SKIP;
        }
        *now = slot->answer;

        return FILE_WATCH_READY;
    }
    if (slot->running != 0) {
        return FILE_WATCH_PENDING;
    }
    if (start == 0 || file->path == NULL || buffer_busy(core, id) != 0) {
        return FILE_WATCH_SKIP;
    }

    return ask_identity(core, handler, slot, file, id) != 0 ?
        FILE_WATCH_PENDING : FILE_WATCH_SKIP;
}


int
macro_filehandler_take_ready(struct macro_core *core)
{
    int ready = core->watch_ready;

    core->watch_ready = 0;

    return ready;
}


size_t
macro_filehandler_active(const struct macro_core *core)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < FOP_MAX; i++) {
        if (core->fop[i].token != 0 &&
            (core->fop[i].kind == FOP_OPEN || core->fop[i].kind == FOP_SAVE)) {
            count++;
        }
    }

    return count;
}


int
macro_filehandler_claims(struct macro_core *core, const char *path)
{
    return handler_for(core, path) != NULL;
}


static const struct file_backend backend = {
    backend_open,
    backend_set_path,
    backend_save,
    backend_check,
    backend_identity
};


static const struct file_backend *
backend_table(void)
{
    return &backend;
}


static const struct file_backend *
select_backend(void *context, const char *path)
{
    struct macro_core *core = context;

    return handler_for(core, path) != NULL ? &backend : NULL;
}


void
macro_filehandler_attach(struct macro_core *core,
                         const struct file_buffers *buffers)
{
    core->buffers = buffers;
    file_set_macro_backend_hook(select_backend, core);
}


void
macro_filehandler_free(struct macro_core *core)
{
    size_t i;

    file_set_macro_backend_hook(NULL, NULL);
    for (i = 0; i < FH_MAX; i++) {
        handler_clear(&core->handler[i]);
    }
    for (i = 0; i < FOP_MAX; i++) {
        fop_clear(&core->fop[i]);
    }
}


/* The primitives. */

static int
prim_file_handler_register(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *prefix = macro_arg_string(call, 0);
    const struct macro_list *commands = macro_arg_list(call, 1);
    const char *module = macro_core_module(call);
    struct core_handler *slot = NULL;
    struct core_handler fresh;
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (prefix[0] == '\0' || strlen(prefix) >= FH_PREFIX) {
        return macro_fail(call, "file_handler_register: the prefix is empty "
                          "or longer than %d bytes", FH_PREFIX - 1);
    }
    if (commands->count > FH_COMMANDS) {
        return macro_fail(call, "file_handler_register: at most %d commands",
                          FH_COMMANDS);
    }
    memset(&fresh, 0, sizeof fresh);
    for (i = 0; i < commands->count; i++) {
        if (commands->items[i].type != MACRO_STRING) {
            return macro_fail(call, "the commands must be strings");
        }
        if (commands->items[i].s[0] != '\0') {
            fresh.command[i] = copy_text(commands->items[i].s);
        }
    }
    fresh.module = module != NULL ? copy_text(module) : NULL;
    fresh.used = 1;
    snprintf(fresh.prefix, sizeof fresh.prefix, "%s", prefix);
    for (i = 0; i < FH_MAX; i++) {
        if (core->handler[i].used != 0 &&
            strcmp(core->handler[i].prefix, prefix) == 0) {
            slot = &core->handler[i];
            break;
        }
        if (core->handler[i].used == 0 && slot == NULL) {
            slot = &core->handler[i];
        }
    }
    if (slot == NULL) {
        handler_clear(&fresh);
        macro_core_set_error(core, "Too many file handlers.");

        return macro_return_bool(call, false);
    }
    handler_clear(slot);
    *slot = fresh;

    return macro_return_bool(call, true);
}


static int
prim_file_handler_unregister(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *prefix = macro_arg_string(call, 0);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    for (i = 0; i < FH_MAX; i++) {
        if (core->handler[i].used != 0 &&
            strcmp(core->handler[i].prefix, prefix) == 0) {
            handler_clear(&core->handler[i]);

            return macro_return_bool(call, true);
        }
    }

    return macro_return_bool(call, false);
}


/* The operation of the token in argument 0 which has one of the kinds, or
 * NULL (the primitive then gives 0). */
static struct core_fop *
op_arg(struct macro_call *call, struct macro_core *core, enum fop_kind kind)
{
    struct core_fop *op = fop_find(core, macro_arg_int(call, 0));

    if (op == NULL || op->kind != kind) {
        return NULL;
    }

    return op;
}


/* Add bytes to the staged text of an open. */
static int
stage(struct macro_call *call, struct core_fop *op, const char *data,
      size_t length)
{
    if (op->length + length > FOP_TEXT_MAX) {
        return macro_fail(call, "the text of the file is longer than 1 GiB");
    }
    if (op->length + length + 1 > op->capacity) {
        size_t capacity = (op->length + length + 1) * 2;
        char *bigger = realloc(op->text, capacity);

        if (bigger == NULL) {
            return macro_fail(call, "out of memory");
        }
        op->text = bigger;
        op->capacity = capacity;
    }
    memcpy(op->text + op->length, data, length);
    op->length += length;
    op->text[op->length] = '\0';

    return 0;
}


static int
prim_file_op_text(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;
    const char *text = macro_arg_string(call, 1);

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_OPEN);
    if (op == NULL) {
        return macro_return_bool(call, false);
    }
    if (stage(call, op, text, strlen(text)) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static int
prim_file_op_text_hex(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;
    char *bytes;
    size_t length;
    int rc;

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_OPEN);
    if (op == NULL) {
        return macro_return_bool(call, false);
    }
    rc = core_hex_decode(macro_arg_string(call, 1), &bytes, &length);
    if (rc != 0) {
        return macro_fail(call, "file_op_text_hex: not hexadecimal text");
    }
    rc = stage(call, op, bytes, length);
    free(bytes);
    if (rc != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static int
prim_file_op_name(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;
    const char *name = macro_arg_string(call, 1);
    char *copy;

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_OPEN);
    if (op == NULL) {
        op = op_arg(call, core, FOP_SAVE);
    }
    if (op == NULL) {
        return macro_return_bool(call, false);
    }
    if (name[0] == '\0') {
        return macro_fail(call, "file_op_name: the name is empty");
    }
    copy = copy_text(name);
    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    free(op->name);
    op->name = copy;

    return macro_return_bool(call, true);
}


static int
prim_file_op_identity(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op = core != NULL ? fop_find(core,
                                                  macro_arg_int(call, 0)) :
        NULL;
    struct file_identity *id;
    int64_t mode = macro_arg_int(call, 5);

    if (core == NULL) {
        return 1;
    }
    if (op == NULL) {
        return macro_return_bool(call, false);
    }
    id = &op->identity;
    memset(id, 0, sizeof *id);
    id->exists = macro_arg_int(call, 1) != 0;
    id->size = macro_arg_int(call, 2);
    id->modified.tv_sec = macro_arg_int(call, 3);
    id->modified.tv_nsec = macro_arg_int(call, 4);
    if (mode >= 0) {
        id->settings = 1;
        id->mode = conv_uint(mode);
        id->owner = conv_ulong(macro_arg_int(call, 6));
        id->group = conv_ulong(macro_arg_int(call, 7));
        id->writable = macro_arg_int(call, 8) != 0;
    }
    op->have_identity = 1;

    return macro_return_bool(call, true);
}


/* The text of an open is the buffer. */
static void
finish_open(struct macro_core *core, struct core_fop *op, int status,
            const char *message)
{
    struct buffer *buffer = NULL;
    struct file *file = NULL;
    struct file_identity identity;
    const char *name = op->name != NULL ? op->name : op->path;
    char text[PATH_MAX + 128];

    if (status == 2 || status < 0 || status > 4 || status > 1) {
        snprintf(text, sizeof text, "%s: %s", op->path,
                 message[0] != '\0' ? message : "the read failed");
        tell(core, 1, text);

        /* A read which failed leaves a buffer which was made for it, and has
         * no name yet, with the name and no text: the session and the list
         * of buffers still know the file, and a save asks (the file is taken
         * as new, so that a file which is there has changed) before it
         * replaces what is on the other end. */
        if (core->buffers != NULL &&
            core->buffers->lookup(core->buffers->context, op->buffer,
                                  &buffer, &file) == 0 &&
            file->path == NULL) {
            memset(&identity, 0, sizeof identity);
            if (buffer_load_bytes(buffer, "", 0) == 0) {
                adopt(core, file, name, &identity);
            }
        }

        return;
    }
    if (core->buffers == NULL ||
        core->buffers->lookup(core->buffers->context, op->buffer, &buffer,
                              &file) != 0) {
        snprintf(text, sizeof text, "The buffer of %s was closed while it "
                 "was read; the text was not loaded.", op->path);
        tell(core, 1, text);

        return;
    }
    if (buffer_load_bytes(buffer, op->text != NULL ? op->text : "",
                          op->length) != 0) {
        snprintf(text, sizeof text, "%s: out of memory.", op->path);
        tell(core, 1, text);

        return;
    }
    memset(&identity, 0, sizeof identity);
    if (status == 0) {
        if (op->have_identity != 0) {
            identity = op->identity;
        } else {
            identity.exists = 1;
            identity.size = conv_i64(op->length);
        }
    }
    if (adopt(core, file, name, &identity) != 0) {
        snprintf(text, sizeof text, "%s: out of memory.", name);
        tell(core, 1, text);

        return;
    }
    buffer_set_read_only(buffer, identity.settings != 0 &&
                         identity.writable == 0);
    core->buffers->loaded(core->buffers->context, op->buffer);
    if (op->restore != 0 && core->buffers->restore != NULL) {
        core->buffers->restore(core->buffers->context, op->buffer,
                               op->restore_line, op->restore_column);
    }
    macro_core_fire(core, EV_FILE_OPENED, "is", conv_long(op->buffer),
                    op->path);
    if (status == 1) {
        snprintf(text, sizeof text, "%s: new file.", name);
    } else {
        snprintf(text, sizeof text, "Read %zu bytes from %s.", op->length,
                 name);
    }
    tell(core, 0, text);
}


static void
finish_save(struct macro_core *core, struct core_fop *op, int status,
            const char *message)
{
    struct buffer *buffer = NULL;
    struct file *file = NULL;
    char text[PATH_MAX + 160];

    if (status == 2 || status < 0 || status > 4) {
        snprintf(text, sizeof text, "%s: %s", op->path,
                 message[0] != '\0' ? message : "the write failed");
        tell(core, 1, text);

        return;
    }
    if (core->buffers == NULL ||
        core->buffers->lookup(core->buffers->context, op->buffer, &buffer,
                              &file) != 0 || file->path == NULL ||
        strcmp(file->path, op->path) != 0 || file->backend != backend_table()) {
        snprintf(text, sizeof text, "The buffer of %s changed its file "
                 "before the write ended.", op->path);
        tell(core, 1, text);

        return;
    }
    if (status == 3 || status == 4) {
        if (status == 3 && op->have_identity != 0) {
            file->identity = op->identity;
        }
        snprintf(text, sizeof text, status == 3 ?
                 "%s: the file was changed on the other end after it was "
                 "read; save again to write it anyway." :
                 "%s: the file is read only on the disk.", op->path);
        tell(core, 1, text);

        return;
    }
    if (op->have_identity != 0) {
        file->identity = op->identity;
    } else {
        memset(&file->identity, 0, sizeof file->identity);
        file->identity.exists = 1;
        file->identity.size = conv_i64(op->length);
    }
    file->saved_once = 1;
    if (buffer_change_count(buffer) == op->changes) {
        buffer_mark_saved(buffer);
    }

    /* The handler resolved the name (a tilde): the buffer has the new one. */
    if (op->name != NULL && strcmp(op->name, op->path) != 0) {
        struct file_identity identity = file->identity;
        int saved_once = file->saved_once;

        if (adopt(core, file, op->name, &identity) == 0) {
            file->saved_once = saved_once;
        }
    }
    snprintf(text, sizeof text, "Wrote %zu bytes to %s.", op->length,
             op->name != NULL ? op->name : op->path);
    tell(core, 0, text);
    macro_core_fire(core, EV_FILE_SAVED, "is", conv_long(op->buffer),
                    op->name != NULL ? op->name : op->path);
}


static void
finish_identity(struct macro_core *core, struct core_fop *op, int status)
{
    struct core_watch *slot = watch_slot(core, op->buffer, 0);

    if (slot == NULL) {
        return;
    }
    slot->running = 0;
    if (status == 0 && op->have_identity != 0) {
        slot->answer = op->identity;
        slot->fresh = 1;
        slot->have = 1;
        core->watch_ready = 1;
        slot->missing = op->identity.exists == 0;
    }
}


static void
finish_dir(struct macro_core *core, struct core_fop *op, int status,
           const char *message)
{
    struct macro_value args[3];
    struct macro_value list;

    memset(args, 0, sizeof args);
    memset(&list, 0, sizeof list);
    macro_value_set_int(&args[0], op->token);
    macro_value_set_int(&args[1], status);
    if (status != 0) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (macro_value_set_list(&list) == 0 &&
            macro_value_set_string(&item, message) == 0) {
            macro_list_append(list.list, &item);
        }
        macro_value_clear(&item);
        args[2] = list;
    } else if (op->entries.type == MACRO_LIST) {
        macro_value_copy(&args[2], &op->entries);
    } else if (macro_value_set_list(&args[2]) != 0) {
        return;
    }
    if (op->callback != NULL) {
        macro_core_queue(core, op->callback_module, op->callback, args, 3);
    }
    macro_value_clear(&args[2]);
}


static int
prim_file_op_done(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;
    int64_t status = macro_arg_int(call, 1);
    const char *message = macro_arg_string(call, 2);

    if (core == NULL) {
        return 1;
    }
    op = fop_find(core, macro_arg_int(call, 0));
    if (op == NULL) {
        return macro_return_bool(call, false);
    }
    if (status < 0 || status > 4) {
        return macro_fail(call, "file_op_done: the status is from 0 to 4");
    }
    switch (op->kind) {
    case FOP_OPEN:
        finish_open(core, op, conv_int(status), message);
        break;

    case FOP_SAVE:
        finish_save(core, op, conv_int(status), message);
        break;

    case FOP_IDENTITY:
        finish_identity(core, op, conv_int(status));
        break;

    case FOP_DIR:
        finish_dir(core, op, conv_int(status), message);
        break;

    case FOP_FREE:
    default:
        break;
    }
    fop_clear(op);

    return macro_return_bool(call, true);
}


/* The offsets of the lines of the snapshot of a save. */
static int
snapshot_lines(struct core_fop *op)
{
    size_t i;
    size_t count = 0;

    if (op->lines_known != 0) {
        return 0;
    }
    for (i = 0; i < op->length; i++) {
        if (op->text[i] == '\n') {
            count++;
        }
    }
    if (op->length > 0 && op->text[op->length - 1] != '\n') {
        count++;
    }
    free(op->lines);
    op->lines = malloc((count + 1) * sizeof *op->lines);
    if (op->lines == NULL) {
        return 1;
    }
    op->line_count = 0;
    if (op->length > 0) {
        op->lines[op->line_count] = 0;
        op->line_count++;
    }
    for (i = 0; i + 1 < op->length; i++) {
        if (op->text[i] == '\n') {
            op->lines[op->line_count] = i + 1;
            op->line_count++;
        }
    }
    op->lines_known = 1;

    return 0;
}


/* The bytes of the lines first to first + count - 1 of the snapshot. */
static int
snapshot_slice(struct macro_call *call, int hex)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;
    int64_t first = macro_arg_int(call, 1);
    int64_t count = macro_arg_int(call, 2);
    size_t begin;
    size_t end;
    struct macro_value value;
    int rc;

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_SAVE);
    if (op == NULL) {
        return macro_return_string(call, "");
    }
    if (first < 1 || count < 0) {
        return macro_fail(call, "first is from 1, count from 0");
    }
    if (snapshot_lines(op) != 0) {
        return macro_fail(call, "out of memory");
    }
    if (conv_size(first) > op->line_count) {
        return macro_return_string(call, "");
    }
    begin = op->lines[conv_size(first) - 1];
    end = conv_size(first) - 1 + conv_size(count) < op->line_count ?
        op->lines[conv_size(first) - 1 + conv_size(count)] : op->length;
    memset(&value, 0, sizeof value);
    if (hex != 0) {
        char *text = core_hex_encode(op->text + begin, end - begin);

        if (text == NULL) {
            return macro_fail(call, "out of memory");
        }
        rc = macro_value_set_string(&value, text);
        free(text);
    } else {
        rc = core_text_value(&value, op->text + begin, end - begin);
    }
    if (rc != 0) {
        return macro_fail(call, "out of memory");
    }
    rc = macro_return_value(call, &value);
    macro_value_clear(&value);

    return rc;
}


static int
prim_file_op_text_get(struct macro_call *call)
{
    return snapshot_slice(call, 0);
}


static int
prim_file_op_text_get_hex(struct macro_call *call)
{
    return snapshot_slice(call, 1);
}


static int
prim_file_op_line_count(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_SAVE);
    if (op == NULL || snapshot_lines(op) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(op->line_count));
}


static int
prim_file_op_bytes(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_SAVE);

    return macro_return_int(call, op == NULL ? 0 : conv_i64(op->length));
}


static int
prim_file_op_dir(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_fop *op;

    if (core == NULL) {
        return 1;
    }
    op = op_arg(call, core, FOP_DIR);
    if (op == NULL) {
        return macro_return_bool(call, false);
    }
    macro_value_clear(&op->entries);
    if (macro_value_copy(&op->entries, macro_arg_value(call, 1)) != 0) {
        return macro_fail(call, "out of memory");
    }

    return macro_return_bool(call, true);
}


/* The names in a local directory, a slash after each directory, sorted. */
static int
local_entries(const char *path, struct macro_value *list, char *message,
              size_t size)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    char **names = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t i;
    size_t gap;
    int rc = 0;

    memset(list, 0, sizeof *list);
    if (dir == NULL) {
        snprintf(message, size, "Cannot read %s: %s.", path, strerror(errno));

        return 1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char full[PATH_MAX + 300];
        struct stat info;
        size_t length;
        char *name;

        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        snprintf(full, sizeof full, "%s/%s", path, entry->d_name);
        length = strlen(entry->d_name);
        name = malloc(length + 2);
        if (name == NULL) {
            rc = 1;
            break;
        }
        memcpy(name, entry->d_name, length + 1);
        if (stat(full, &info) == 0 && S_ISDIR(info.st_mode) != 0) {
            name[length] = '/';
            name[length + 1] = '\0';
        }
        if (count == capacity) {
            size_t more = capacity == 0 ? 64 : capacity * 2;
            char **bigger = realloc(names, more * sizeof *names);

            if (bigger == NULL) {
                free(name);
                rc = 1;
                break;
            }
            names = bigger;
            capacity = more;
        }
        names[count] = name;
        count++;
    }
    closedir(dir);
    for (gap = count / 2; gap > 0; gap /= 2) {
        for (i = gap; i < count; i++) {
            char *held = names[i];
            size_t j = i;

            while (j >= gap && strcmp(names[j - gap], held) > 0) {
                names[j] = names[j - gap];
                j -= gap;
            }
            names[j] = held;
        }
    }
    if (rc == 0 && macro_value_set_list(list) != 0) {
        rc = 1;
    }
    for (i = 0; i < count; i++) {
        if (rc == 0) {
            struct macro_value item;

            memset(&item, 0, sizeof item);
            if (macro_value_set_string(&item, names[i]) != 0 ||
                macro_list_append(list->list, &item) != 0) {
                rc = 1;
            }
            macro_value_clear(&item);
        }
        free(names[i]);
    }
    free(names);
    if (rc != 0) {
        macro_value_clear(list);
        snprintf(message, size, "Out of memory.");
    }

    return rc;
}


/* file_dir_list (path, command): the entries of a directory, from a handler
 * or from the local file system, are given to the command as the events
 * TOKEN STATUS LIST. */
static int
prim_file_dir_list(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *path = macro_arg_string(call, 0);
    const char *module = macro_core_module(call);
    struct core_handler *handler;
    struct core_fop *op;
    struct macro_value list;
    char message[PATH_MAX + 128];

    if (core == NULL) {
        return 1;
    }
    op = fop_new(core, FOP_DIR);
    if (op == NULL) {
        macro_core_set_error(core, "Too many file operations.");

        return macro_return_int(call, 0);
    }
    op->callback = copy_text(macro_arg_string(call, 1));
    op->callback_module = module != NULL ? copy_text(module) : NULL;
    op->path = copy_text(path);
    if (op->callback == NULL || op->path == NULL) {
        fop_clear(op);

        return macro_fail(call, "out of memory");
    }
    handler = handler_for(core, path);
    if (handler != NULL) {
        int token = op->token;

        if (send_command(core, handler, FH_LIST, op->token, path, 0, 0) != 0) {
            fop_clear(op);
            macro_core_set_error(core, "%s: no handler for a directory "
                                 "list.", path);

            return macro_return_int(call, 0);
        }

        return macro_return_int(call, token);
    }
    {
        int token = op->token;
        int failed = local_entries(path, &list, message, sizeof message);

        if (failed != 0) {
            macro_value_clear(&op->entries);
            op->entries = list;
        } else {
            op->entries = list;
        }
        finish_dir(core, op, failed != 0 ? 2 : 0, message);
        fop_clear(op);

        return macro_return_int(call, token);
    }
}


static const struct macro_primitive primitives[] = {
    { "file_handler_register", "sl", prim_file_handler_register },
    { "file_handler_unregister", "s", prim_file_handler_unregister },
    { "file_op_text", "is", prim_file_op_text },
    { "file_op_text_hex", "is", prim_file_op_text_hex },
    { "file_op_name", "is", prim_file_op_name },
    { "file_op_identity", "iiiiiiiii", prim_file_op_identity },
    { "file_op_done", "iis", prim_file_op_done },
    { "file_op_text_get", "iii", prim_file_op_text_get },
    { "file_op_text_get_hex", "iii", prim_file_op_text_get_hex },
    { "file_op_line_count", "i", prim_file_op_line_count },
    { "file_op_bytes", "i", prim_file_op_bytes },
    { "file_op_dir", "il", prim_file_op_dir },
    { "file_dir_list", "ss", prim_file_dir_list }
};


int
macro_filehandler_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
