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
 * The primitives for word processing; see macro_wrap.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_wrap.h"

#include "cursor.h"
#include "macro_config.h"
#include "macro_marks.h"
#include "marks.h"
#include "undo.h"
#include "wrap.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>

/* The settings of one buffer. */
struct wrap_setting {
    const struct buffer *buffer;
    size_t margin;
    size_t left;        /* The columns left empty by wrap_center_line. */
    int wrap;
    int justify;
};

struct macro_wrap {
    struct wrap_setting *items;
    size_t count;
    size_t capacity;
};


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* The margins of a new buffer come from the configuration keys margins::right
 * (a column from 2 to 1000) and margins::left (0 to the column before the
 * right margin minus one); a missing or bad value leaves the default. */
static void
configured_margins(struct wrap_setting *setting)
{
    long right = macro_config_int("margins::right", 0);
    long left = macro_config_int("margins::left", 0);
    size_t wanted;

    if (right >= WRAP_MARGIN_MIN && right <= WRAP_MARGIN_MAX) {
        setting->margin = conv_size(right);
    }
    wanted = conv_size(left);
    if (wanted > 0 && wanted + 1 < setting->margin) {
        setting->left = wanted;
    }
}


/* The settings of the current buffer; made, with the defaults, when there
 * are none.  NULL if memory is short. */
static struct wrap_setting *
setting_of(struct macro_editor *editor)
{
    struct macro_wrap *state = editor->wrap;
    const struct buffer *buffer = editor->view->buffer;
    struct wrap_setting *made;
    size_t i;

    if (state == NULL) {
        state = calloc(1, sizeof *state);
        if (state == NULL) {
            return NULL;
        }
        editor->wrap = state;
    }
    for (i = 0; i < state->count; i++) {
        if (state->items[i].buffer == buffer) {
            return &state->items[i];
        }
    }
    if (state->count == state->capacity) {
        size_t capacity = state->capacity == 0 ? 8 : state->capacity * 2;
        struct wrap_setting *grown = realloc(state->items,
                                             capacity * sizeof *grown);

        if (grown == NULL) {
            return NULL;
        }
        state->items = grown;
        state->capacity = capacity;
    }
    made = &state->items[state->count];
    state->count++;
    made->buffer = buffer;
    made->margin = WRAP_MARGIN_DEFAULT;
    made->left = 0;
    configured_margins(made);
    made->wrap = 0;
    made->justify = 0;

    return made;
}


void
macro_wrap_release(struct macro_editor *editor)
{
    if (editor->wrap == NULL) {
        return;
    }
    free(editor->wrap->items);
    free(editor->wrap);
    editor->wrap = NULL;
}


static int
no_memory(struct macro_call *call)
{
    return macro_fail(call, "%s: memory is short", "word processing");
}


/* A size as an int of the macro language. */
static int64_t
to_int(size_t value)
{
    if (value >= INT64_MAX) {
        return INT64_MAX;
    }

    return conv_i64(value);
}


/* End the step of undo which is being made, so that the change of the
 * primitive is a step of its own (it does not join the typing before it). */
static void
undo_edge(struct macro_editor *editor)
{
    if (editor->marks != NULL && editor->marks->undo != NULL) {
        undo_break(editor->marks->undo);
    }
}


/* Put the cursor at the start of a line, or at the end of the last line
 * when there is no such line. */
static void
cursor_after(struct macro_editor *editor, size_t line)
{
    struct buffer *buffer = editor->view->buffer;

    if (line < buffer_cursor_lines(buffer)) {
        view_goto(editor->view, line, 0);
    } else if (buffer_line_count(buffer) > 0) {
        size_t last = buffer_line_count(buffer) - 1;

        view_goto(editor->view, last, buffer_end_column(buffer, last));
    }
}


static int
prim_set_margin(struct macro_call *call)
{
    struct wrap_setting *setting = setting_of(editor_of(call));
    int64_t column = macro_arg_int(call, 0);
    int64_t old;

    if (setting == NULL) {
        return no_memory(call);
    }
    if (column < WRAP_MARGIN_MIN || column > WRAP_MARGIN_MAX) {
        return macro_fail(call, "wrap_set_margin: the margin is a column "
                          "from %u to %u", WRAP_MARGIN_MIN,
                          WRAP_MARGIN_MAX);
    }
    old = to_int(setting->margin);
    setting->margin = conv_size(column);

    return macro_return_int(call, old);
}


static int
prim_inq_margin(struct macro_call *call)
{
    struct wrap_setting *setting = setting_of(editor_of(call));

    if (setting == NULL) {
        return no_memory(call);
    }

    return macro_return_int(call, to_int(setting->margin));
}


static int
prim_set_wrap(struct macro_call *call)
{
    struct wrap_setting *setting = setting_of(editor_of(call));
    int old;

    if (setting == NULL) {
        return no_memory(call);
    }
    old = setting->wrap;
    setting->wrap = macro_arg_int(call, 0) != 0;

    return macro_return_int(call, old);
}


static int
prim_inq_wrap(struct macro_call *call)
{
    struct wrap_setting *setting = setting_of(editor_of(call));

    if (setting == NULL) {
        return no_memory(call);
    }

    return macro_return_int(call, setting->wrap);
}


static int
prim_set_justify(struct macro_call *call)
{
    struct wrap_setting *setting = setting_of(editor_of(call));
    int old;

    if (setting == NULL) {
        return no_memory(call);
    }
    old = setting->justify;
    setting->justify = macro_arg_int(call, 0) != 0;

    return macro_return_int(call, old);
}


static int
prim_inq_justify(struct macro_call *call)
{
    struct wrap_setting *setting = setting_of(editor_of(call));

    if (setting == NULL) {
        return no_memory(call);
    }

    return macro_return_int(call, setting->justify);
}


/* The first and the last line which the mark covers; returns 1 if there is a
 * mark which covers a line, 0 if there is no mark, and -1 if the mark is
 * empty. */
static int
marked_lines(struct macro_editor *editor, size_t *first, size_t *last)
{
    struct mark_block block;

    if (editor->marks == NULL ||
        marks_block(&editor->marks->marks, editor->view->line,
                    editor->view->column, &block) != 0) {
        return 0;
    }
    if (block.empty != 0) {
        return -1;
    }
    *first = block.line;
    *last = block.end_line;
    if ((block.kind == MARK_INCLUSIVE || block.kind == MARK_NONINCLUSIVE) &&
        block.end_offset == 0 && block.end_line > block.line) {
        *last = block.end_line - 1;
    }

    return 1;
}


/* The primitive wrap_paragraph: reformat the marked block (every paragraph in
 * its lines; the mark goes away), or the paragraph at the cursor.  The cursor
 * goes to the start of the line after.  Returns 1 if there was text to
 * reformat, 0 if not (the cursor is on an empty line, or the mark is empty). */
static int
prim_paragraph(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct wrap_setting *setting = setting_of(editor);
    struct buffer *buffer = editor->view->buffer;
    size_t first = 0;
    size_t last = 0;
    size_t new_last = 0;
    int marked;
    int result;

    if (setting == NULL) {
        return no_memory(call);
    }
    view_other_command(editor->view);
    marked = marked_lines(editor, &first, &last);
    if (marked < 0) {
        marks_raise(&editor->marks->marks);

        return macro_return_int(call, 0);
    }
    undo_edge(editor);
    if (marked > 0) {
        marks_raise(&editor->marks->marks);
        result = wrap_reformat(buffer, first, last, setting->margin,
                               setting->justify, &new_last);
    } else {
        result = wrap_paragraph_bounds(buffer, editor->view->line, &first,
                                       &last);
        if (result != 0) {
            return macro_return_int(call, 0);
        }
        result = wrap_reformat(buffer, first, last, setting->margin,
                               setting->justify, &new_last);
    }
    undo_edge(editor);
    if (result != 0) {
        return macro_fail(call, "wrap_paragraph failed (the margin, the "
                          "position or memory)");
    }
    cursor_after(editor, new_last + 1);

    return macro_return_int(call, 1);
}


/* Set first to the offset of the first byte of the text of the line that is
 * not a blank, and end to the offset after its last such byte.  A line of
 * blanks gives first equal to end. */
static void
text_span(const char *text, size_t length, size_t *first, size_t *end)
{
    size_t start = 0;
    size_t stop = length;

    while (start < length && (text[start] == ' ' || text[start] == '\t')) {
        start++;
    }
    while (stop > start && (text[stop - 1] == ' ' || text[stop - 1] == '\t')) {
        stop--;
    }
    *first = start;
    *end = stop;
}


/* The column of a place of the line after the centering.  The place was at
 * "column" before; the text was between the columns old_start and old_end
 * and is now between new_start and new_end.  In the blanks before the text
 * or at its start the place goes to the start of the text, inside the text
 * it moves with the text, and after the end of the text it keeps its
 * distance from the end. */
static size_t
centered_column(size_t column, size_t old_start, size_t old_end,
                size_t new_start, size_t new_end)
{
    if (column <= old_start) {
        return new_start;
    }
    if (column >= old_end) {
        return new_end + (column - old_end);
    }

    return column - old_start + new_start;
}


/* The primitive wrap_center_line: center the line of the cursor between the
 * first column and the margin.  The cursor and the anchor of a mark which
 * stands in the line keep their place in the text (centered_column), so that
 * the blanks which the centering adds are not inside a marked block unless
 * the block really covers them.  Returns 1. */
static int
prim_center_line(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct wrap_setting *setting = setting_of(editor);
    struct buffer *buffer = editor->view->buffer;
    size_t line = editor->view->line;
    size_t length = 0;
    const char *text;
    size_t first;
    size_t end;
    size_t old_start;
    size_t old_end;
    size_t new_start;
    size_t new_end;
    size_t column = editor->view->column;
    size_t anchor_line = 0;
    size_t anchor_column = 0;
    enum mark_kind kind = MARK_NONE;
    int anchored = 0;

    if (setting == NULL) {
        return no_memory(call);
    }
    view_other_command(editor->view);
    if (line >= buffer_line_count(buffer)) {
        return macro_return_int(call, 0);
    }
    if (editor->marks != NULL) {
        kind = marks_kind(&editor->marks->marks);
        anchored = kind != MARK_NONE && kind != MARK_LINE &&
            marks_anchor(&editor->marks->marks, &anchor_line,
                         &anchor_column) == 0 && anchor_line == line;
    }
    text = buffer_line_text(buffer, line, &length);
    text_span(text, length, &first, &end);
    old_start = buffer_column_of_offset(buffer, line, first);
    old_end = buffer_column_of_offset(buffer, line, end);
    undo_edge(editor);
    if (wrap_center_between(buffer, line, setting->left,
                            setting->margin) != 0) {
        return macro_fail(call, "wrap_center_line failed (the margin or "
                          "memory)");
    }
    undo_edge(editor);
    text = buffer_line_text(buffer, line, &length);
    text_span(text, length, &first, &end);
    new_start = buffer_column_of_offset(buffer, line, first);
    new_end = buffer_column_of_offset(buffer, line, end);
    if (anchored != 0) {
        marks_drop(&editor->marks->marks, kind, line,
                   first == end ? new_start :
                   centered_column(anchor_column, old_start, old_end,
                                   new_start, new_end));
    }
    view_goto(editor->view, line,
              first == end ? new_start :
              centered_column(column, old_start, old_end, new_start,
                              new_end));

    return macro_return_int(call, 1);
}


/* The primitive wrap_typed: the macro of a key which types calls it after
 * self_insert.  When word wrap is on, a character which is not a blank has
 * just been typed at the end of a line, and the line is wider than the
 * margin, the line is broken.  Returns the number of breaks made. */
static int
prim_typed(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct wrap_setting *setting = setting_of(editor);
    struct buffer *buffer = editor->view->buffer;
    size_t line = editor->view->line;
    size_t end_line = line;
    int breaks;

    if (setting == NULL) {
        return no_memory(call);
    }
    if (setting->wrap == 0 || editor->typed[0] == '\0' ||
        editor->typed[0] == ' ' || editor->typed[0] == '\t' ||
        editor->typed[0] == '\n' || editor->typed[0] == '\r' ||
        line >= buffer_line_count(buffer) ||
        editor->view->column != buffer_end_column(buffer, line)) {
        return macro_return_int(call, 0);
    }
    breaks = wrap_break_line(buffer, line, setting->margin, &end_line);
    if (breaks < 0) {
        return no_memory(call);
    }
    if (breaks > 0) {
        view_goto(editor->view, end_line,
                  buffer_end_column(buffer, end_line));
    }

    return macro_return_int(call, breaks);
}


/* The primitive wrap_text (text, margin, justify): the text with every
 * paragraph reformatted, tab stops every 8 columns. */
static int
prim_text(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 0);
    int64_t margin = macro_arg_int(call, 1);
    char *out = NULL;
    int result;

    if (margin < WRAP_MARGIN_MIN || margin > WRAP_MARGIN_MAX) {
        return macro_fail(call, "wrap_text: the margin is a column from %u "
                          "to %u", WRAP_MARGIN_MIN, WRAP_MARGIN_MAX);
    }
    if (wrap_text(text, strlen(text), conv_size(margin),
                  macro_arg_int(call, 2) != 0, &out, NULL) != 0) {
        return no_memory(call);
    }
    result = macro_return_string(call, out);
    free(out);

    return result;
}


static const struct macro_primitive primitives[] = {
    { "wrap_set_margin", "i", prim_set_margin },
    { "wrap_inq_margin", "", prim_inq_margin },
    { "wrap_set_wrap", "i", prim_set_wrap },
    { "wrap_inq_wrap", "", prim_inq_wrap },
    { "wrap_set_justify", "i", prim_set_justify },
    { "wrap_inq_justify", "", prim_inq_justify },
    { "wrap_paragraph", "", prim_paragraph },
    { "wrap_center_line", "", prim_center_line },
    { "wrap_typed", "", prim_typed },
    { "wrap_text", "sii", prim_text }
};


int
macro_wrap_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
