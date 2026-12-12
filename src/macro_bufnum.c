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
 * Buffers and windows by their numbers.  The primitives of the macro language
 * act on the current buffer and the current window; a program which drives
 * the editor from outside (the control server, a language server client)
 * must reach every buffer and every window.  These primitives give that, in
 * the way the buffer layer counts: lines and byte offsets from ZERO, text
 * with its line ends, positions which must lie in the text.  The number 0
 * means the current buffer (or the current window).  Text is carried as
 * hexadecimal text, because a string of the language holds no zero byte.
 *
 * A macro can also watch a buffer: buffer_watch gives every change of the
 * buffer, in order and one by one, with its text, to a command, and counts
 * the changes (buffer_version).  This is what the event buffer_changed
 * cannot do, since that event joins changes and has no text.
 */

#define _POSIX_C_SOURCE 200809L

#include "editor.h"
#include "conv.h"
#include "filebuf.h"
#include "macro_bufnum.h"
#include "macro_core.h"
#include "macro_lang.h"
#include "macro_marks.h"
#include "marks.h"
#include "undo.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The most text which one read gives, in bytes. */
#define BUFNUM_TEXT_MAX 8388608

/* The buffers which can be watched at the same time. */
#define WATCH_MAX 256


struct watch {
    int id;                     /* The number of the buffer; 0 for free. */
    struct buffer *buffer;
    struct macro_editor *editor;
    unsigned long version;
    char *command;
    char *module;
};

struct bufnum {
    struct watch watch[WATCH_MAX];
};


static struct editor *
host_of(const struct macro_call *call)
{
    struct macro_editor *ed = macro_call_user(call);

    return ed != NULL ? ed->host : NULL;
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


/* The buffer with a number; 0 is the current buffer. */
static struct bufent *
entry_by_number(struct editor *editor, int64_t id)
{
    const struct bufferlist *list = &editor->buffers;
    size_t i;

    if (id == 0) {
        return list->active;
    }
    for (i = 0; i < bufferlist_count(list); i++) {
        struct bufent *entry = bufferlist_at(list, i);

        if (entry->id == id) {
            return entry;
        }
    }

    return NULL;
}


static int
position_valid(const struct buffer *buffer, size_t line, size_t offset)
{
    size_t count = buffer_line_count(buffer);
    size_t length = 0;

    if (line < count) {
        buffer_line_text(buffer, line, &length);

        return offset <= length;
    }
    if (line == count) {
        if (offset != 0) {
            return 0;
        }

        return count == 0 || buffer_line_end(buffer, count - 1) !=
            LINE_END_NONE;
    }

    return 0;
}


static int
range_valid(const struct buffer *buffer, int64_t line, int64_t offset,
            int64_t end_line, int64_t end_offset)
{
    if (line < 0 || offset < 0 || end_line < 0 || end_offset < 0) {
        return 0;
    }

    return position_valid(buffer, conv_size(line), conv_size(offset)) != 0 &&
        position_valid(buffer, conv_size(end_line), conv_size(end_offset)) !=
        0 && (end_line > line || (end_line == line && end_offset >= offset));
}


/* The view which holds the cursor of a buffer: the live view for the current
 * buffer, else the view of a window which shows it, else the place where the
 * cursor was last. */
static struct view *
target_view(struct editor *editor, struct bufent *entry)
{
    struct windows *windows = &editor->windows;
    size_t i;

    if (entry == editor->buffers.active) {
        return &editor->view;
    }
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);

        if (window->entry == entry) {
            return windows_view(windows, window);
        }
    }

    return &entry->last;
}


/* Bring the cursors of a buffer back into its text after an edit. */
static void
validate_views(struct editor *editor, struct bufent *entry)
{
    struct windows *windows = &editor->windows;
    size_t i;

    view_validate(&entry->last);
    if (entry == editor->buffers.active) {
        view_validate(&editor->view);
    }
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);

        if (window->entry == entry && window != windows->current) {
            view_validate(windows_view(windows, window));
        }
    }
}


/* The growing text of a read. */
struct text {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};


static void
text_add(struct text *text, const char *bytes, size_t length)
{
    if (text->failed != 0) {
        return;
    }
    if (text->length + length > BUFNUM_TEXT_MAX) {
        text->failed = 1;

        return;
    }
    if (text->length + length + 1 > text->capacity) {
        size_t capacity = (text->length + length + 1) * 2;
        char *bigger = realloc(text->data, capacity);

        if (bigger == NULL) {
            text->failed = 1;

            return;
        }
        text->data = bigger;
        text->capacity = capacity;
    }
    memcpy(text->data + text->length, bytes, length);
    text->length += length;
}


/* Put the text of a range into "text", with the ends of the lines. */
static void
collect_range(const struct buffer *buffer, size_t line, size_t offset,
              size_t end_line, size_t end_offset, struct text *text)
{
    size_t count = buffer_line_count(buffer);
    size_t l;

    for (l = line; l <= end_line && l < count && text->failed == 0; l++) {
        size_t length = 0;
        const char *bytes = buffer_line_text(buffer, l, &length);
        size_t from = l == line ? offset : 0;
        size_t to = l == end_line ? end_offset : length;

        if (to > from) {
            text_add(text, bytes + from, to - from);
        }
        if (l < end_line) {
            switch (buffer_line_end(buffer, l)) {
            case LINE_END_LF:
                text_add(text, "\n", 1);
                break;
            case LINE_END_CRLF:
                text_add(text, "\r\n", 2);
                break;
            case LINE_END_CR:
                text_add(text, "\r", 1);
                break;
            case LINE_END_NONE:
            default:
                break;
            }
        }
    }
}


static int
prim_buffer_list(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct macro_value list;
    size_t i;
    int rc = 0;

    if (editor == NULL) {
        return macro_return_int(call, 0);
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < bufferlist_count(&editor->buffers); i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        macro_value_set_int(&item, bufferlist_at(&editor->buffers, i)->id);
        if (macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    }
    macro_value_clear(&list);

    return rc;
}


/* buffer_size (id, out lines, out bytes) */
static int
prim_buffer_size(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 1, conv_i64(buffer_line_count(entry->buffer))) !=
        0 || macro_out_int(call, 2, conv_i64(buffer_size(entry->buffer))) !=
        0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* buffer_range_ok (id, line, offset, end_line, end_offset) */
static int
prim_buffer_range_ok(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, range_valid(entry->buffer,
                                              macro_arg_int(call, 1),
                                              macro_arg_int(call, 2),
                                              macro_arg_int(call, 3),
                                              macro_arg_int(call, 4)));
}


/* buffer_position_ok (id, line, offset) */
static int
prim_buffer_position_ok(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    int64_t line = macro_arg_int(call, 1);
    int64_t offset = macro_arg_int(call, 2);

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL || line < 0 || offset < 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, position_valid(entry->buffer,
                                                 conv_size(line),
                                                 conv_size(offset)));
}


/* buffer_end (id, out line, out offset) */
static int
prim_buffer_end(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    size_t line = 0;
    size_t offset = 0;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        return macro_return_bool(call, false);
    }
    buffer_end_position(entry->buffer, &line, &offset);
    if (macro_out_int(call, 1, conv_i64(line)) != 0 ||
        macro_out_int(call, 2, conv_i64(offset)) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* buffer_read_hex (id, line, offset, end_line, end_offset, out hex): the
 * text of a range as hexadecimal text.  Returns 1, or 0 for a range which is
 * not valid or too large (inq_core_error says which). */
static int
prim_buffer_read_hex(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct macro_core *core = macro_core_of(call);
    struct bufent *entry;
    struct text text;
    char *hex;
    int rc;

    if (editor == NULL || core == NULL) {
        return macro_return_bool(call, false);
    }
    entry = entry_by_number(editor, macro_arg_int(call, 0));
    if (entry == NULL) {
        macro_core_set_error(core, "There is no such buffer.");

        return macro_return_bool(call, false);
    }
    if (range_valid(entry->buffer, macro_arg_int(call, 1),
                    macro_arg_int(call, 2), macro_arg_int(call, 3),
                    macro_arg_int(call, 4)) == 0) {
        macro_core_set_error(core, "The range is not valid.");

        return macro_return_bool(call, false);
    }
    memset(&text, 0, sizeof text);
    collect_range(entry->buffer, conv_size(macro_arg_int(call, 1)),
                  conv_size(macro_arg_int(call, 2)),
                  conv_size(macro_arg_int(call, 3)),
                  conv_size(macro_arg_int(call, 4)), &text);
    if (text.failed != 0) {
        free(text.data);
        macro_core_set_error(core, "The range is too large (more than %d "
                             "bytes); read it in pieces.", BUFNUM_TEXT_MAX);

        return macro_return_bool(call, false);
    }
    hex = core_hex_encode(text.data != NULL ? text.data : "", text.length);
    free(text.data);
    if (hex == NULL) {
        macro_core_set_error(core, "Out of memory.");

        return macro_return_bool(call, false);
    }
    rc = macro_out_string(call, 5, hex);
    free(hex);
    if (rc != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* The end of the text which a replace put in: the observer sees it. */
struct last_end {
    size_t line;
    size_t offset;
};


static void
note_end(void *context, const struct change *change)
{
    struct last_end *end = context;

    if (change->kind == CHANGE_INSERT) {
        end->line = change->end_line;
        end->offset = change->end_offset;
    }
}


/* buffer_replace_hex (id, line, offset, end_line, end_offset, hex,
 * out end_line, out end_offset): replace a range by bytes.  An insert is a
 * range with no length, a delete has no bytes.  Returns 0 if it was done, 1
 * for a buffer which is read only, 2 for a range which is not valid, 3 when
 * memory is short or the text is not hexadecimal. */
static int
prim_buffer_replace_hex(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct last_end end;
    char *bytes = NULL;
    size_t length = 0;
    int64_t line = macro_arg_int(call, 1);
    int64_t offset = macro_arg_int(call, 2);
    int observing;
    int result;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL || range_valid(entry->buffer, line, offset,
                                     macro_arg_int(call, 3),
                                     macro_arg_int(call, 4)) == 0) {
        return macro_return_int(call, 2);
    }
    if (core_hex_decode(macro_arg_string(call, 5), &bytes, &length) != 0) {
        return macro_return_int(call, 3);
    }

    /* A buffer which is read only is not asked: the engine takes a refusal
     * of the buffer layer during a primitive for the failure of a command,
     * and gives 0 to the macro. */
    if (buffer_read_only(entry->buffer) != 0 &&
        (length != 0 || line != macro_arg_int(call, 3) ||
         offset != macro_arg_int(call, 4))) {
        free(bytes);

        return macro_return_int(call, 1);
    }
    end.line = conv_size(line);
    end.offset = conv_size(offset);
    observing = buffer_add_observer(entry->buffer, note_end, &end) == 0;
    result = buffer_replace(entry->buffer, conv_size(line), conv_size(offset),
                            conv_size(macro_arg_int(call, 3)),
                            conv_size(macro_arg_int(call, 4)), bytes, length);
    if (observing != 0) {
        buffer_remove_observer(entry->buffer, note_end, &end);
    }
    free(bytes);
    if (result == BUFFER_READ_ONLY) {
        return macro_return_int(call, 1);
    }
    if (result > 0) {
        return macro_return_int(call, 2);
    }
    if (result < 0) {
        return macro_return_int(call, 3);
    }
    validate_views(editor, entry);
    if (macro_out_int(call, 6, conv_i64(end.line)) != 0 ||
        macro_out_int(call, 7, conv_i64(end.offset)) != 0) {
        return 1;
    }

    return macro_return_int(call, 0);
}


/* buffer_cursor (id, out line, out offset, out column) */
static int
prim_buffer_cursor(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct view *view;
    struct column_info info;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        return macro_return_bool(call, false);
    }
    view = target_view(editor, entry);
    view_validate(view);
    memset(&info, 0, sizeof info);
    buffer_find_column(entry->buffer, view->line, view->column, &info);
    if (macro_out_int(call, 1, conv_i64(view->line)) != 0 ||
        macro_out_int(call, 2, conv_i64(info.offset)) != 0 ||
        macro_out_int(call, 3, conv_i64(view->column)) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* buffer_goto (id, line, offset, out line, out column): put the cursor of a
 * buffer at a valid position.  A buffer which is not shown keeps the place
 * for when it is shown again. */
static int
prim_buffer_goto(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct view *view;
    int64_t line = macro_arg_int(call, 1);
    int64_t offset = macro_arg_int(call, 2);
    size_t column = 0;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL || line < 0 || offset < 0 ||
        position_valid(entry->buffer, conv_size(line), conv_size(offset)) ==
        0) {
        return macro_return_bool(call, false);
    }
    if (conv_size(line) < buffer_line_count(entry->buffer)) {
        column = buffer_column_of_offset(entry->buffer, conv_size(line),
                                         conv_size(offset));
    }
    view = target_view(editor, entry);
    view_goto(view, conv_size(line), column);
    if (macro_out_int(call, 3, conv_i64(view->line)) != 0 ||
        macro_out_int(call, 4, conv_i64(view->column)) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* buffer_mark (id, out line, out column): the kind of the mark of a buffer
 * (0 none, 1 inclusive, 2 column, 3 line, 4 non-inclusive) and its anchor. */
static int
prim_buffer_mark(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct marks *marks;
    size_t line = 0;
    size_t column = 0;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        return macro_return_int(call, -1);
    }
    marks = bufferlist_marks(&editor->buffers, entry);
    if (marks_anchor(marks, &line, &column) == 0) {
        if (macro_out_int(call, 1, conv_i64(line)) != 0 ||
            macro_out_int(call, 2, conv_i64(column)) != 0) {
            return 1;
        }
    }

    return macro_return_int(call, marks_kind(marks));
}


/* buffer_mark_set (id, kind, line, offset): drop the anchor.  Returns 1, or
 * 0 for a kind which is not 1 to 4 or a position which is not valid. */
static int
prim_buffer_mark_set(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    int64_t kind = macro_arg_int(call, 1);
    int64_t line = macro_arg_int(call, 2);
    int64_t offset = macro_arg_int(call, 3);
    size_t column = 0;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL || kind < 1 || kind > 4 || line < 0 || offset < 0 ||
        marks_kind_valid(conv_int(kind)) == 0 ||
        position_valid(entry->buffer, conv_size(line), conv_size(offset)) ==
        0) {
        return macro_return_bool(call, false);
    }
    if (conv_size(line) < buffer_line_count(entry->buffer)) {
        column = buffer_column_of_offset(entry->buffer, conv_size(line),
                                         conv_size(offset));
    }
    if (marks_drop(bufferlist_marks(&editor->buffers, entry),
                   marks_kind_of(conv_int(kind)), conv_size(line),
                   column) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static int
prim_buffer_mark_clear(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        return macro_return_bool(call, false);
    }
    marks_raise(bufferlist_marks(&editor->buffers, entry));

    return macro_return_bool(call, true);
}


/* The watches of buffers. */

static struct bufnum *
bufnum_of(struct macro_editor *ed)
{
    if (ed->bufnum == NULL) {
        ed->bufnum = calloc(1, sizeof *ed->bufnum);
    }

    return ed->bufnum;
}


static struct watch *
watch_find(struct macro_editor *ed, int id)
{
    size_t i;

    for (i = 0; ed->bufnum != NULL && i < WATCH_MAX; i++) {
        if (ed->bufnum->watch[i].id == id) {
            return &ed->bufnum->watch[i];
        }
    }

    return NULL;
}


static void
watch_release(struct watch *watch)
{
    free(watch->command);
    free(watch->module);
    memset(watch, 0, sizeof *watch);
}


/* The change of a watched buffer: queue the command with the number of the
 * buffer, its version, the kind (insert, delete or reset), the position (a
 * reset has the number of lines in "line"), the end and the text as
 * hexadecimal text. */
static void
watch_observe(void *context, const struct change *change)
{
    struct watch *watch = context;
    struct macro_core *core = watch->editor->core;
    struct macro_value args[8];
    const char *kind = "reset";
    char *hex = NULL;
    size_t i;

    watch->version++;
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], watch->id);
    macro_value_set_int(&args[1], conv_i64(watch->version));
    if (change->kind == CHANGE_INSERT) {
        kind = "insert";
    } else if (change->kind == CHANGE_DELETE) {
        kind = "delete";
    }
    macro_value_set_string(&args[2], kind);
    if (change->kind == CHANGE_RESET) {
        macro_value_set_int(&args[3], conv_i64(
                                buffer_line_count(watch->buffer)));
        macro_value_set_int(&args[4], 0);
        macro_value_set_int(&args[5], 0);
        macro_value_set_int(&args[6], 0);
        macro_value_set_string(&args[7], "");
    } else {
        macro_value_set_int(&args[3], conv_i64(change->line));
        macro_value_set_int(&args[4], conv_i64(change->offset));
        macro_value_set_int(&args[5], conv_i64(change->end_line));
        macro_value_set_int(&args[6], conv_i64(change->end_offset));
        hex = core_hex_encode(change->bytes != NULL ? change->bytes : "",
                              change->bytes != NULL ? change->length : 0);
        if (hex == NULL || macro_value_set_string(&args[7], hex) != 0) {
            /* A text which does not fit in a string is told as a reset. */
            macro_value_set_string(&args[2], "reset");
            macro_value_set_int(&args[3], conv_i64(
                                    buffer_line_count(watch->buffer)));
            macro_value_set_string(&args[7], "");
        }
        free(hex);
    }
    macro_core_queue(core, watch->module, watch->command, args, 8);
    for (i = 0; i < 8; i++) {
        macro_value_clear(&args[i]);
    }
}


/* buffer_watch (id, command): give every change of the buffer to the
 * command.  Returns 1, or 0 (with the reason in inq_core_error) when the
 * buffer cannot be watched.  A buffer which is watched already is not
 * watched twice. */
static int
prim_buffer_watch(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct macro_core *core = macro_core_of(call);
    struct bufent *entry;
    struct bufnum *table;
    struct watch *watch = NULL;
    const char *module = macro_core_module(call);
    size_t i;

    if (editor == NULL || core == NULL) {
        return macro_return_bool(call, false);
    }
    entry = entry_by_number(editor, macro_arg_int(call, 0));
    if (entry == NULL) {
        macro_core_set_error(core, "There is no such buffer.");

        return macro_return_bool(call, false);
    }
    if (watch_find(&editor->macros, entry->id) != NULL) {
        return macro_return_bool(call, true);
    }
    table = bufnum_of(&editor->macros);
    for (i = 0; table != NULL && i < WATCH_MAX; i++) {
        if (table->watch[i].id == 0) {
            watch = &table->watch[i];
            break;
        }
    }
    if (watch == NULL) {
        macro_core_set_error(core, "Too many buffers are watched.");

        return macro_return_bool(call, false);
    }
    watch->command = copy_text(macro_arg_string(call, 1));
    watch->module = module != NULL ? copy_text(module) : NULL;
    watch->buffer = entry->buffer;
    watch->editor = &editor->macros;
    watch->id = entry->id;
    if (watch->command == NULL ||
        buffer_add_observer(entry->buffer, watch_observe, watch) != 0) {
        watch->buffer = NULL;
        watch_release(watch);
        macro_core_set_error(core, "The buffer cannot be watched.");

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* Stop the watch of a buffer (the buffer may be gone). */
static void
watch_stop(struct watch *watch)
{
    if (watch->buffer != NULL) {
        buffer_remove_observer(watch->buffer, watch_observe, watch);
        watch->buffer = NULL;
    }
    watch_release(watch);
}


static int
prim_buffer_unwatch(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct watch *watch;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    watch = entry != NULL ? watch_find(&editor->macros, entry->id) : NULL;
    if (watch == NULL) {
        return macro_return_bool(call, false);
    }
    watch_stop(watch);

    return macro_return_bool(call, true);
}


/* buffer_version (id): how many changes a watched buffer has had since the
 * watch began; -1 for a buffer which is not watched. */
static int
prim_buffer_version(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct watch *watch;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    watch = entry != NULL ? watch_find(&editor->macros, entry->id) : NULL;

    return macro_return_int(call, watch == NULL ? -1 :
                            conv_i64(watch->version));
}


/* A buffer goes away: its watch ends. */
void
macro_bufnum_forget(struct macro_editor *ed, int id)
{
    struct watch *watch = watch_find(ed, id);

    if (watch != NULL) {
        watch_stop(watch);
    }
}


void
macro_bufnum_free(struct macro_editor *ed)
{
    size_t i;

    for (i = 0; ed->bufnum != NULL && i < WATCH_MAX; i++) {
        if (ed->bufnum->watch[i].id != 0) {
            watch_stop(&ed->bufnum->watch[i]);
        }
    }
    free(ed->bufnum);
    ed->bufnum = NULL;
}


/* Files and buffers. */

/* The status of a file operation as a number: 0 done, 1 a new file, 2 the
 * work is pending, 3 not done (an error), 4 the file on the disk changed. */
static int
status_number(enum files_status status)
{
    switch (status) {
    case FILES_OK:
        return 0;
    case FILES_NEW:
        return 1;
    case FILES_PENDING:
        return 2;
    case FILES_CHANGED:
        return 4;
    case FILES_ERROR:
    case FILES_NO_PATH:
    case FILES_READ_ONLY:
    default:
        return 3;
    }
}


/* buffer_open (path, show, out id, out message, out existing): read a file
 * into a buffer of its own; with show the current window shows it.  A file
 * which a buffer holds already is not read again (existing is 1).  Returns
 * the status number (0 done, 1 new, 2 pending, 3 error). */
static int
prim_buffer_open(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry = NULL;
    char text[PATH_MAX + 256];
    enum files_status status;
    int existing = 0;

    if (editor == NULL) {
        return macro_return_int(call, 3);
    }
    status = filebuf_open(&editor->buffers, &editor->windows,
                          &editor->macros, macro_arg_string(call, 0),
                          macro_arg_int(call, 1) != 0, &entry, &existing,
                          text, sizeof text);
    if (macro_out_string(call, 3, text) != 0) {
        return 1;
    }
    if (status == FILES_ERROR || entry == NULL) {
        return macro_return_int(call, 3);
    }
    if (macro_out_int(call, 2, entry->id) != 0 ||
        macro_out_int(call, 4, existing != 0) != 0) {
        return 1;
    }

    return macro_return_int(call, status_number(status));
}


/* inq_message_error (): whether the last message of the editor is an error.
 * Returns: true, or false for a message which is not an error. */
static int
prim_inq_message_error(struct macro_call *call)
{
    struct editor *editor = host_of(call);

    if (editor == NULL) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, editor->message_is_error != 0);
}


/* file_read_status (path, out message): read a file into the current
 * buffer as edit_file does, and tell how it went (0 done, 1 new, 2 pending,
 * 3 error). */
static int
prim_file_read_status(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    char text[PATH_MAX + 256];
    enum files_status status;

    if (editor == NULL) {
        return macro_return_int(call, 3);
    }
    status = editor_open(editor, macro_arg_string(call, 0), text,
                         sizeof text);
    if (macro_out_string(call, 1, text) != 0) {
        return 1;
    }

    return macro_return_int(call, status_number(status));
}


/* buffer_save (id, force, out message): write a buffer to its file.  Returns
 * 0 if it was written, 2 if the work is pending, 4 if another program
 * changed the file (nothing was written; call again with force), 3 for an
 * error. */
static int
prim_buffer_save(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct bufent *entry;
    struct file *file;
    char text[PATH_MAX + 256];
    enum files_status status;

    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 0)) :
        NULL;
    if (entry == NULL) {
        macro_out_string(call, 2, "There is no such buffer.");

        return macro_return_int(call, 3);
    }
    file = bufferlist_file(&editor->buffers, entry);
    macro_lang_before_save(&editor->macros, file);
    status = file_save(file, macro_arg_int(call, 1) != 0, text, sizeof text);
    if (status == FILES_OK) {
        if (entry == editor->buffers.active) {
            macro_marks_saved(&editor->marks);
        } else {
            undo_sync(bufferlist_undo(&editor->buffers, entry));
        }
        snprintf(text, sizeof text, "Wrote %zu bytes to %s.",
                 buffer_size(entry->buffer), file->path);
    }
    if (macro_out_string(call, 2, text) != 0) {
        return 1;
    }

    return macro_return_int(call, status_number(status));
}


/* command_run (text, out message, out is_error): run a command as
 * assign_to_key takes it, and give the status (0 if it ran) and the last
 * message of the editor. */
static int
prim_command_run(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    int status;

    if (editor == NULL) {
        return macro_return_int(call, 1);
    }
    editor->message[0] = '\0';
    editor->message_is_error = 0;
    status = editor_command(editor, macro_arg_string(call, 0));
    if (macro_out_string(call, 1, editor->message) != 0 ||
        macro_out_int(call, 2, editor->message_is_error != 0) != 0) {
        return 1;
    }

    return macro_return_int(call, status);
}


/* Windows. */

static struct window *
window_by_number(struct editor *editor, int64_t id)
{
    if (id == 0) {
        return editor->windows.current;
    }

    return windows_find(&editor->windows, conv_int(id));
}


static int
prim_window_list(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct macro_value list;
    size_t i;
    int rc = 0;

    if (editor == NULL) {
        return macro_return_int(call, 0);
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < windows_count(&editor->windows); i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        macro_value_set_int(&item, windows_at(&editor->windows, i)->id);
        if (macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    }
    macro_value_clear(&list);

    return rc;
}


/* window_info (id, out list fields): the fields are the buffer, the line,
 * the column, the top, the left, the width and the height of the text, the x
 * and y of the window, its columns and rows, and 1 if it is the current
 * window.  Returns 1, or 0 for no such window. */
static int
prim_window_info(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct window *window;
    struct macro_value list;
    struct view *view;
    int64_t field[12];
    size_t i;
    int rc = 0;

    window = editor != NULL ? window_by_number(editor, macro_arg_int(call, 0))
        : NULL;
    if (window == NULL) {
        return macro_return_bool(call, false);
    }
    view = windows_view(&editor->windows, window);
    field[0] = window->entry->id;
    field[1] = conv_i64(view->line);
    field[2] = conv_i64(view->column);
    field[3] = conv_i64(view->top);
    field[4] = conv_i64(view->left);
    field[5] = conv_i64(view->width);
    field[6] = conv_i64(view->height);
    field[7] = window->x;
    field[8] = window->y;
    field[9] = window->width;
    field[10] = window->height;
    field[11] = window == editor->windows.current;
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < 12; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        macro_value_set_int(&item, field[i]);
        if (macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
    }
    if (rc == 0) {
        rc = macro_out_value(call, 1, &list);
    }
    macro_value_clear(&list);
    if (rc != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* window_attach (window, buffer): show a buffer in a window. */
static int
prim_window_attach(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct window *window;
    struct bufent *entry;

    window = editor != NULL ? window_by_number(editor, macro_arg_int(call, 0))
        : NULL;
    entry = editor != NULL ? entry_by_number(editor, macro_arg_int(call, 1)) :
        NULL;
    if (window == NULL || entry == NULL) {
        return macro_return_int(call, 0);
    }
    windows_attach(&editor->windows, window, entry);

    return macro_return_int(call, window->id);
}


/* window_split (window, how): how is 0 for side by side and 1 for stacked;
 * returns the number of the new window, or 0. */
static int
prim_window_split(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct window *window;
    struct window *fresh;

    window = editor != NULL ? window_by_number(editor, macro_arg_int(call, 0))
        : NULL;
    if (window == NULL) {
        return macro_return_int(call, 0);
    }
    fresh = windows_split(&editor->windows, window,
                          macro_arg_int(call, 1) != 0 ? WINDOW_STACKED :
                          WINDOW_SIDE_BY_SIDE);

    return macro_return_int(call, fresh != NULL ? fresh->id : 0);
}


/* window_close (window): close a window; returns the number of the window
 * which took its space, or 0 (the only window is not closed). */
static int
prim_window_close(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct window *window;
    struct window *taken;

    window = editor != NULL ? window_by_number(editor, macro_arg_int(call, 0))
        : NULL;
    if (window == NULL) {
        return macro_return_int(call, 0);
    }
    taken = windows_close(&editor->windows, window);

    return macro_return_int(call, taken != NULL ? taken->id : 0);
}


/* window_focus (window): make a window the current one; returns its
 * number, or 0. */
static int
prim_window_focus(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct window *window;

    window = editor != NULL ? window_by_number(editor, macro_arg_int(call, 0))
        : NULL;
    if (window == NULL) {
        return macro_return_int(call, 0);
    }
    windows_focus(&editor->windows, window);

    return macro_return_int(call, window->id);
}


/* The primitive window_terminal (window) gives 1 if the window shows a
 * terminal, else 0, also for no such window. */
static int
prim_window_terminal(struct macro_call *call)
{
    struct editor *editor = host_of(call);
    struct window *window;

    window = editor != NULL ? window_by_number(editor, macro_arg_int(call, 0))
        : NULL;

    return macro_return_bool(call, window != NULL && window->term != 0);
}


static const struct macro_primitive primitives[] = {
    { "buffer_list", "", prim_buffer_list },
    { "buffer_size", "iII", prim_buffer_size },
    { "buffer_range_ok", "iiiii", prim_buffer_range_ok },
    { "buffer_position_ok", "iii", prim_buffer_position_ok },
    { "buffer_end", "iII", prim_buffer_end },
    { "buffer_read_hex", "iiiiiS", prim_buffer_read_hex },
    { "buffer_replace_hex", "iiiiisII", prim_buffer_replace_hex },
    { "buffer_cursor", "iIII", prim_buffer_cursor },
    { "buffer_goto", "iiiII", prim_buffer_goto },
    { "buffer_mark", "iII", prim_buffer_mark },
    { "buffer_mark_set", "iiii", prim_buffer_mark_set },
    { "buffer_mark_clear", "i", prim_buffer_mark_clear },
    { "buffer_watch", "is", prim_buffer_watch },
    { "buffer_unwatch", "i", prim_buffer_unwatch },
    { "buffer_version", "i", prim_buffer_version },
    { "buffer_open", "siISI", prim_buffer_open },
    { "file_read_status", "sS", prim_file_read_status },
    { "buffer_save", "iiS", prim_buffer_save },
    { "command_run", "sSI", prim_command_run },
    { "inq_message_error", "", prim_inq_message_error },
    { "window_list", "", prim_window_list },
    { "window_info", "iL", prim_window_info },
    { "window_attach", "ii", prim_window_attach },
    { "window_split", "ii", prim_window_split },
    { "window_close", "i", prim_window_close },
    { "window_focus", "i", prim_window_focus },
    { "window_terminal", "i", prim_window_terminal }
};


int
macro_bufnum_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
