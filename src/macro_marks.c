/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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
 * The primitives for marks, the scrap, undo and the repeat prefix.  See
 * macro_marks.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_marks.h"

#include "macro_edit.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


/* The buffer has one observer, which tells the mark and the history. */
static void
observe(void *context, const struct change *change)
{
    struct macro_marks *state = context;

    marks_observe(&state->marks, change);
    undo_observe(state->undo, change);
    if (state->chain != NULL) {
        state->chain(state->chain_context, change);
    }
}


void
macro_marks_attach(struct macro_marks *state, struct buffer *buffer)
{
    buffer_set_observer(buffer, observe, state);
}


int
macro_marks_init(struct macro_marks *state, struct buffer *buffer,
                 struct view *view)
{
    memset(state, 0, sizeof *state);
    state->buffer = buffer;
    state->view = view;
    marks_init(&state->marks, buffer);
    scrap_init(&state->scrap);
    state->undo = undo_new(buffer);
    if (state->undo == NULL) {
        return 1;
    }
    buffer_set_observer(buffer, observe, state);

    return 0;
}


void
macro_marks_free(struct macro_marks *state)
{
    if (state->buffer != NULL) {
        buffer_set_observer(state->buffer, NULL, NULL);
    }
    undo_free(state->undo);
    state->undo = NULL;
    scrap_free(&state->scrap);
}


void
macro_marks_command(struct macro_marks *state)
{
    undo_sync(state->undo);
}


void
macro_marks_saved(struct macro_marks *state)
{
    undo_sync(state->undo);
}


/* ---- The repeat prefix ---- */

static void
prompt_count(const struct macro_marks *state, char *note, size_t size)
{
    snprintf(note, size, "Repeat count = %lu: type count or command.",
             state->repeat_count);
}


unsigned long
macro_marks_key(struct macro_marks *state, const char *name, const char *text,
                const char *command, char *note, size_t size)
{
    note[0] = '\0';
    if (state->repeat_pending == 0) {
        return 1;
    }
    if (strcmp(name, "Esc") == 0) {
        state->repeat_pending = 0;
        snprintf(note, size, "Command cancelled.");

        return 0;
    }
    if (text[0] >= '0' && text[0] <= '9' && text[1] == '\0') {
        if (state->repeat_fresh != 0) {
            state->repeat_count = 0;
            state->repeat_fresh = 0;
        }
        state->repeat_count = state->repeat_count * 10 +
            conv_size(text[0] - '0');
        if (state->repeat_count > MACRO_MARKS_REPEAT_MAX) {
            state->repeat_count = MACRO_MARKS_REPEAT_MAX;
        }
        prompt_count(state, note, size);

        return 0;
    }
    if (command == NULL) {
        return 1;
    }
    if (strcmp(command, state->repeat_command) == 0) {
        state->repeat_count *= 4;
        if (state->repeat_count > MACRO_MARKS_REPEAT_MAX) {
            state->repeat_count = MACRO_MARKS_REPEAT_MAX;
        }
        state->repeat_fresh = 1;
        prompt_count(state, note, size);

        return 0;
    }
    state->repeat_pending = 0;

    return state->repeat_count;
}


/* ---- Helpers of the primitives ---- */

static struct macro_marks *
state_of(const struct macro_call *call)
{
    const struct macro_editor *editor = macro_call_user(call);

    return editor->marks;
}


/* A size as an int of the macro language, plus an offset (one for numbers
 * which count from one). */
static int64_t
to_int(size_t value, int64_t add)
{
    if (value >= INT64_MAX - 1) {
        return INT64_MAX;
    }

    return conv_i64(value) + add;
}


/* The kind of a mark which a number of the macro language names, or
 * MARK_NONE if it names none. */
static enum mark_kind
kind_from(int64_t number)
{
    switch (number) {
    case 1:
        return MARK_INCLUSIVE;
    case 2:
        return MARK_COLUMN;
    case 3:
        return MARK_LINE;
    case 4:
        return MARK_NONINCLUSIVE;
    default:
        break;
    }

    return MARK_NONE;
}


/* The cursor, as the macro language shows it, leaves the Home and End count
 * alone only for moves; every primitive here is another command. */
static void
other_command(struct macro_marks *state)
{
    view_other_command(state->view);
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/* Put the cursor at a line and an offset of that line. */
static void
cursor_to_offset(struct macro_marks *state, size_t line, size_t offset)
{
    view_goto(state->view, line,
              buffer_column_of_offset(state->buffer, line, offset));
}


/* ---- Marks ---- */

static int
prim_drop_anchor(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    enum mark_kind kind = kind_from(macro_arg_int(call, 0));

    if (kind == MARK_NONE ||
        marks_drop(&state->marks, kind, state->view->line,
                   state->view->column) != 0) {
        return macro_fail(call, "drop_anchor: the kind is 1 (inclusive), 2 "
                          "(column), 3 (line) or 4 (non-inclusive)");
    }
    other_command(state);

    return macro_return_int(call, 1);
}


static int
prim_raise_anchor(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    int marked = marks_kind(&state->marks) != MARK_NONE;

    marks_raise(&state->marks);
    other_command(state);

    return macro_return_int(call, marked);
}


/* The primitive mark (kind): the key Alt-M of the original.  With no mark it
 * drops one; with a mark of the same kind it takes the mark away; with a mark
 * of another kind it changes the kind.  Returns 1 if there is a mark after. */
static int
prim_mark(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    enum mark_kind kind = kind_from(macro_arg_int(call, 0));
    int marked = 1;

    if (kind == MARK_NONE) {
        return macro_fail(call, "mark: the kind is 1 (inclusive), 2 "
                          "(column), 3 (line) or 4 (non-inclusive)");
    }
    if (marks_kind(&state->marks) == MARK_NONE) {
        marks_drop(&state->marks, kind, state->view->line,
                   state->view->column);
    } else if (marks_kind(&state->marks) == kind) {
        marks_raise(&state->marks);
        marked = 0;
    } else {
        marks_set_kind(&state->marks, kind);
    }
    other_command(state);

    return macro_return_int(call, marked);
}


static int
prim_swap_anchor(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    size_t line = state->view->line;
    size_t column = state->view->column;

    other_command(state);
    if (marks_swap(&state->marks, &line, &column) != 0) {
        return macro_return_int(call, 0);
    }
    view_goto(state->view, line, column);

    return macro_return_int(call, 1);
}


/* The primitive inq_marked (start line, start column, end line, end column):
 * the ends of the marked area, from one.  Returns the kind of the mark (1
 * inclusive, 2 column, 3 line, 4 non-inclusive), or 0 with all four set to 0
 * if there is no mark. */
static int
prim_inq_marked(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    struct mark_range range;
    int64_t kind = 0;
    int64_t values[4] = {0, 0, 0, 0};
    size_t i;

    if (marks_range(&state->marks, state->view->line, state->view->column,
                    &range) == 0) {
        kind = range.kind;
        values[0] = to_int(range.first_line, 1);
        values[1] = to_int(range.first_column, 1);
        values[2] = to_int(range.last_line, 1);
        values[3] = to_int(range.last_column, 1);
    }
    for (i = 0; i < 4; i++) {
        if (macro_out_int(call, i, values[i]) != 0) {
            return 1;
        }
    }

    return macro_return_int(call, kind);
}


/* The primitive inq_mark_size: the number of bytes of the marked block (a
 * column block counts its rows with their line feeds); 0 if there is no mark
 * or nothing is marked. */
static int
prim_inq_mark_size(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    struct mark_block block;
    char *bytes;
    size_t length;
    size_t width;

    if (marks_block(&state->marks, state->view->line, state->view->column,
                    &block) != 0) {
        return macro_return_int(call, 0);
    }
    if (scrap_extract(state->buffer, &block, &bytes, &length, &width) != 0) {
        return macro_fail(call, "out of memory");
    }
    free(bytes);

    return macro_return_int(call, to_int(length, 0));
}


/* ---- The scrap ---- */

/* The block to work on: the marked one, or the line of the cursor. */
static int
current_block(struct macro_marks *state, struct mark_block *block)
{
    if (marks_block(&state->marks, state->view->line, state->view->column,
                    block) == 0) {
        return 1;
    }
    memset(block, 0, sizeof *block);
    block->kind = MARK_LINE;
    block->line = state->view->line;
    block->end_line = state->view->line;
    block->empty = state->view->line >= buffer_line_count(state->buffer);

    return 0;
}


static const char *
copy_message(enum mark_kind kind, int marked, int cut, int append)
{
    if (kind == MARK_COLUMN) {
        return cut != 0 ? (append != 0 ? "Columns cut and appended to scrap." :
                           "Columns cut to scrap.") :
            (append != 0 ? "Columns appended to scrap." :
             "Columns copied to scrap.");
    }
    if (kind == MARK_LINE) {
        if (marked == 0) {
            return cut != 0 ? (append != 0 ? "Line cut and appended to scrap." :
                               "Line cut to scrap.") :
                (append != 0 ? "Line appended to scrap." :
                 "Line copied to scrap.");
        }

        return cut != 0 ? (append != 0 ? "Lines cut and appended to scrap." :
                           "Lines cut to scrap.") :
            (append != 0 ? "Lines appended to scrap." :
             "Lines copied to scrap.");
    }

    return cut != 0 ? (append != 0 ? "Block cut and appended to scrap." :
                       "Block cut to scrap.") :
        (append != 0 ? "Block appended to scrap." :
         "Block copied to scrap.");
}


/* Copy or cut: the marked block, or the line of the cursor when there is no
 * mark.  The block is unmarked.  Returns 1 if the scrap was set. */
static int
copy_or_cut(struct macro_call *call, int cut)
{
    struct macro_marks *state = state_of(call);
    int append = macro_arg_int(call, 0) != 0;
    struct mark_block block;
    int marked = current_block(state, &block);
    int result;

    /* A cut which cannot delete does not touch the scrap or the mark. */
    if (cut != 0 && buffer_refuse(state->buffer) != 0) {
        return macro_return_int(call, 0);
    }
    other_command(state);
    result = scrap_copy(&state->scrap, state->buffer, &block, append);
    if (result == SCRAP_MEMORY) {
        return macro_fail(call, "out of memory");
    }
    if (result == SCRAP_REFUSED) {
        complain(call, "The scrap holds another kind of block.");

        return macro_return_int(call, 0);
    }
    marks_raise(&state->marks);
    if (result == SCRAP_EMPTY) {
        complain(call, "There is nothing in the block.");

        return macro_return_int(call, 0);
    }
    if (cut != 0) {
        size_t line = state->view->line;
        size_t column = state->view->column;

        if (scrap_delete(state->buffer, &block, &line, &column) != 0) {
            return macro_fail(call, "cut failed (position or memory)");
        }
        view_goto(state->view, line, column);
    }
    macro_call_message(call, 0, copy_message(block.kind, marked, cut,
                                             append));

    return macro_return_int(call, 1);
}


static int
prim_copy(struct macro_call *call)
{
    return copy_or_cut(call, 0);
}


static int
prim_cut(struct macro_call *call)
{
    return copy_or_cut(call, 1);
}


/* The primitive delete_block: delete the marked block without putting it in
 * the scrap, and unmark it.  Returns 1 if a block was deleted, 0 if no block
 * is marked. */
static int
prim_delete_block(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    struct mark_block block;
    size_t line = state->view->line;
    size_t column = state->view->column;

    /* A refusal keeps the mark. */
    if (buffer_refuse(state->buffer) != 0) {
        return macro_return_int(call, 0);
    }
    other_command(state);
    if (marks_block(&state->marks, line, column, &block) != 0) {
        return macro_return_int(call, 0);
    }
    marks_raise(&state->marks);
    if (block.empty != 0) {
        return macro_return_int(call, 0);
    }
    if (scrap_delete(state->buffer, &block, &line, &column) != 0) {
        return macro_fail(call, "delete_block failed (position or memory)");
    }
    view_goto(state->view, line, column);
    macro_call_message(call, 0, block.kind == MARK_COLUMN ?
                       "Columns deleted." : "Block deleted.");

    return macro_return_int(call, 1);
}


static int
prim_paste(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    size_t line = state->view->line;
    size_t column = state->view->column;
    enum scrap_kind kind = state->scrap.kind;
    int result;

    other_command(state);
    result = scrap_paste(&state->scrap, state->buffer, &line, &column);
    if (result == 1) {
        complain(call, "No scrap to insert.");

        return macro_return_int(call, 0);
    }
    if (result != 0) {
        return macro_fail(call, "paste failed (position or memory)");
    }
    view_goto(state->view, line, column);
    macro_call_message(call, 0, kind == SCRAP_COLUMN ? "Columns inserted." :
                       "Scrap inserted.");

    return macro_return_int(call, 1);
}


/* The primitive inq_scrap (lines, kind): the number of lines of the scrap and
 * its kind (0 empty, 1 characters, 2 columns, 3 lines).  Returns 1 if the
 * scrap holds something. */
static int
prim_inq_scrap(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);

    if (macro_out_int(call, 0, to_int(scrap_lines(&state->scrap), 0)) != 0 ||
        macro_out_int(call, 1, state->scrap.kind) != 0) {
        return 1;
    }

    return macro_return_int(call, state->scrap.kind != SCRAP_NONE);
}


/* The primitive inq_scrap_text (text, kind): the bytes of the scrap as a
 * string, and its kind.  Returns 1 if the scrap holds something which a string
 * can hold (a string has no zero byte); otherwise the text is empty and the
 * result is 0. */
static int
prim_inq_scrap_text(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    const char *bytes;
    size_t length;
    enum scrap_kind kind = scrap_get(&state->scrap, &bytes, &length);
    char *text;
    int failed;

    if (kind == SCRAP_NONE || memchr(bytes, '\0', length) != NULL) {
        if (macro_out_string(call, 0, "") != 0 ||
            macro_out_int(call, 1, kind) != 0) {
            return 1;
        }

        return macro_return_int(call, 0);
    }
    text = malloc(length + 1);
    if (text == NULL) {
        return macro_fail(call, "out of memory");
    }
    memcpy(text, bytes, length);
    text[length] = '\0';
    failed = macro_out_string(call, 0, text) != 0 ||
        macro_out_int(call, 1, kind) != 0;
    free(text);
    if (failed != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The kind of scrap which a kind of mark makes. */
static enum scrap_kind
scrap_kind_from(enum mark_kind kind)
{
    switch (kind) {
    case MARK_COLUMN:
        return SCRAP_COLUMN;
    case MARK_LINE:
        return SCRAP_LINE;
    case MARK_INCLUSIVE:
    case MARK_NONINCLUSIVE:
        return SCRAP_CHAR;
    case MARK_NONE:
        break;
    default:
        break;
    }

    return SCRAP_NONE;
}


/* The widest row of a column block which is given as text, in screen columns
 * (tabs go to the tab stops of the buffer). */
static size_t
rows_width(const struct buffer *buffer, const char *text, size_t length)
{
    size_t widest = 0;
    size_t column = 0;
    size_t i = 0;

    while (i < length) {
        if (text[i] == '\n') {
            if (column > widest) {
                widest = column;
            }
            column = 0;
            i++;
        } else if (text[i] == '\t') {
            column = buffer_next_tab_stop(buffer, column);
            i++;
        } else {
            column += buffer_char_columns(text, length, i);
            i += buffer_char_length(text, length, i);
        }
    }

    return widest > column ? widest : column;
}


/* The primitive set_scrap_info (text, kind): replace the scrap with the text,
 * of the kind 1 (characters), 2 (columns: the rows end with a line feed) or 3
 * (lines).  The original sets only the line ends of a scrap buffer, which lmsb
 * does not have.  An empty text empties the scrap.  Returns 1. */
static int
prim_set_scrap_info(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    const char *text = macro_arg_string(call, 0);
    enum mark_kind kind = kind_from(macro_arg_int(call, 1));
    size_t length = strlen(text);
    int result;

    if (kind == MARK_NONE || kind == MARK_NONINCLUSIVE) {
        return macro_fail(call, "set_scrap_info: the kind is 1 (characters), "
                          "2 (columns) or 3 (lines)");
    }
    if (length == 0) {
        scrap_clear(&state->scrap);

        return macro_return_int(call, 1);
    }
    result = scrap_set(&state->scrap, scrap_kind_from(kind), text, length,
                       rows_width(state->buffer, text, length), 0);
    if (result != 0) {
        return macro_fail(call, "out of memory");
    }

    return macro_return_int(call, 1);
}


/* The primitive write_block (name): write the marked block to a file and
 * unmark it.  A file which exists is not overwritten (a message says so).
 * Returns 1 if written, 0 if not. */
static int
prim_write_block(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    const char *name = macro_arg_string(call, 0);
    struct mark_block block;
    char *bytes;
    size_t length;
    size_t width;
    FILE *stream;
    int ok;

    other_command(state);
    if (marks_block(&state->marks, state->view->line, state->view->column,
                    &block) != 0) {
        complain(call, "No block is marked.");

        return macro_return_int(call, 0);
    }
    if (name[0] == '\0' || access(name, F_OK) == 0) {
        complain(call, name[0] == '\0' ? "There is no file name." :
                 "The file exists; it is not overwritten.");

        return macro_return_int(call, 0);
    }
    if (scrap_extract(state->buffer, &block, &bytes, &length, &width) != 0) {
        return macro_fail(call, "out of memory");
    }
    stream = fopen(name, "wb");
    ok = stream != NULL;
    if (ok && length > 0) {
        ok = fwrite(bytes, 1, length, stream) == length;
    }
    if (stream != NULL && fclose(stream) != 0) {
        ok = 0;
    }
    free(bytes);
    marks_raise(&state->marks);
    if (ok == 0) {
        complain(call, "The block could not be written.");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* ---- Undo ---- */

/* Undo or redo up to "count" steps.  Returns the number done. */
static int
undo_steps(struct macro_call *call, int redo)
{
    struct macro_marks *state = state_of(call);
    int64_t count = macro_arg_int(call, 0);
    int64_t done = 0;
    size_t line = 0;
    size_t offset = 0;
    int result_ok = 1;

    other_command(state);
    while (done < count) {
        int result = redo != 0 ? undo_redo(state->undo, &line, &offset) :
            undo_undo(state->undo, &line, &offset);

        if (result == UNDO_READ_ONLY) {
            result_ok = 0;
            break;
        }
        if (result < 0) {
            complain(call, "The undo history was lost.");
            result_ok = 0;
            break;
        }
        if (result > 0) {
            break;
        }
        done++;
    }
    if (done > 0) {
        cursor_to_offset(state, line, offset);
        macro_call_message(call, 0, redo != 0 ? "Redo complete." :
                           "Undo complete.");
    } else if (count > 0 && result_ok != 0) {
        complain(call, redo != 0 ? "Nothing to redo." : "Nothing to undo.");
    }

    return macro_return_int(call, done);
}


static int
prim_undo(struct macro_call *call)
{
    return undo_steps(call, 0);
}


static int
prim_redo(struct macro_call *call)
{
    return undo_steps(call, 1);
}


/* The primitive undo_boundary: end the step which is being made, so that
 * a macro can make its own steps.  Returns 1. */
static int
prim_undo_boundary(struct macro_call *call)
{
    undo_break(state_of(call)->undo);

    return macro_return_int(call, 1);
}


/* The primitive set_undo_limit (steps, bytes): the most steps and the most
 * bytes of text which the history of the buffer holds.  Returns 1. */
static int
prim_set_undo_limit(struct macro_call *call)
{
    int64_t steps = macro_arg_int(call, 0);
    int64_t bytes = macro_arg_int(call, 1);

    undo_set_limits(state_of(call)->undo, steps < 1 ? 1 : conv_size(steps),
                    bytes < 1 ? 1 : conv_size(bytes));

    return macro_return_int(call, 1);
}


/* The primitive inq_undo (undoable, redoable): the steps which undo and redo
 * can go through.  Returns the number of undoable steps. */
static int
prim_inq_undo(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    size_t undoable = undo_undo_count(state->undo);

    if (macro_out_int(call, 0, to_int(undoable, 0)) != 0 ||
        macro_out_int(call, 1,
                      to_int(undo_redo_count(state->undo), 0)) != 0) {
        return 1;
    }

    return macro_return_int(call, to_int(undoable, 0));
}


/* ---- The repeat prefix ---- */

/* The primitive repeat_start (command): wait for a count and a command.  The
 * argument is the full name of the macro which the prefix key runs, so that
 * pressing the key again multiplies the count by four. */
static int
prim_repeat_start(struct macro_call *call)
{
    struct macro_marks *state = state_of(call);
    const char *command = macro_arg_string(call, 0);
    char note[96];

    snprintf(state->repeat_command, sizeof state->repeat_command, "%s",
             command);
    state->repeat_pending = 1;
    state->repeat_fresh = 1;
    state->repeat_count = 1;
    other_command(state);
    prompt_count(state, note, sizeof note);
    macro_call_message(call, 0, note);

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "drop_anchor", "i", prim_drop_anchor },
    { "raise_anchor", "", prim_raise_anchor },
    { "mark", "i", prim_mark },
    { "swap_anchor", "", prim_swap_anchor },
    { "inq_marked", "IIII", prim_inq_marked },
    { "inq_mark_size", "", prim_inq_mark_size },
    { "copy", "i", prim_copy },
    { "cut", "i", prim_cut },
    { "delete_block", "", prim_delete_block },
    { "paste", "", prim_paste },
    { "inq_scrap", "II", prim_inq_scrap },
    { "inq_scrap_text", "SI", prim_inq_scrap_text },
    { "set_scrap_info", "si", prim_set_scrap_info },
    { "write_block", "s", prim_write_block },
    { "undo", "i", prim_undo },
    { "redo", "i", prim_redo },
    { "undo_boundary", "", prim_undo_boundary },
    { "set_undo_limit", "ii", prim_set_undo_limit },
    { "inq_undo", "II", prim_inq_undo },
    { "repeat_start", "s", prim_repeat_start }
};


int
macro_marks_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
