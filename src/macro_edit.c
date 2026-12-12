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
 * The primitives of the macro language which act on a buffer and a view.  See
 * macro_edit.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_edit.h"
#include "conv.h"
#include "macro_config.h"

#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* The most tab stops which tabs takes, and the highest column of one. */
#define MAX_STOPS 128
#define MAX_STOP_COLUMN 100000



static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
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


/* A number of the macro language which counts from one, as a number which
 * counts from zero. */
static size_t
from_one(int64_t value)
{
    return value < 1 ? 0 : conv_size(value - 1);
}


/* A position minus a distance, not below zero. */
static size_t
from_unsigned_delta(size_t base, int64_t delta)
{
    uint64_t distance = 0u - macro_int_bits(delta);

    return distance > base ? 0 : base - distance;
}


/* A position plus a distance which may be negative, not below zero. */
static size_t
add_signed(size_t base, int64_t delta)
{
    if (delta < 0) {
        return from_unsigned_delta(base, delta);
    }
    if (base > SIZE_MAX - conv_size(delta)) {
        return SIZE_MAX;
    }
    return base + conv_size(delta);
}


static int
prim_insert(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char *text;
    int rc;

    if (macro_format(call, 0, &text) != 0) {
        return 1;
    }
    rc = view_insert(ed->view, text, strlen(text));
    free(text);
    if (rc != 0) {
        return macro_fail(call, "insert failed (position or memory)");
    }
    return 0;
}


static int
prim_delete_char(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t count = macro_arg_int(call, 0);
    int64_t i;

    for (i = 0; i < count; i++) {
        if (view_delete(ed->view) != 0) {
            return macro_fail(call, "delete_char failed");
        }
    }
    return 0;
}


/* Type a text over what stands under the cursor: the character there goes
 * and the text takes its place.  At the end of a line, past it and inside the
 * cells of a tab nothing is removed. */
static int
type_over(struct view *view, const char *bytes, size_t length)
{
    struct column_info info;

    buffer_find_column(view->buffer, view->line, view->column, &info);
    if (info.beyond == 0 && info.end > info.start &&
        info.start == view->column && view_delete(view) != 0) {
        return 1;
    }

    return view_insert(view, bytes, length);
}


/* Backspace in overwrite mode: the cursor goes back and blanks take the place
 * of the character, as many as it was wide, so that the text after it does not
 * move.  A tab, and a place with no text, are only passed.  At the first
 * column the cursor goes to the end of the line above and no lines are
 * joined. */
static int
backspace_over(struct view *view)
{
    struct column_info info;
    const char *text;
    size_t length = 0;
    size_t line = view->line;
    size_t cells;

    if (view->column == 0) {
        if (line > 0) {
            view_goto(view, line - 1,
                      buffer_end_column(view->buffer, line - 1));
        }

        return 0;
    }
    buffer_find_column(view->buffer, line, view->column - 1, &info);
    text = buffer_line_text(view->buffer, line, &length);
    if (info.beyond > 0 || info.end == info.start) {
        view_goto(view, line, view->column - 1);

        return 0;
    }
    if (text != NULL && text[info.offset] == '\t') {
        view_goto(view, line, info.start);

        return 0;
    }
    cells = info.end - info.start;
    if (view_backspace(view) != 0) {
        return 1;
    }
    while (cells > 0) {
        if (view_insert(view, " ", 1) != 0) {
            return 1;
        }
        cells--;
    }
    view_goto(view, line, info.start);

    return 0;
}


static int
prim_backspace(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int rc = ed->overwrite != 0 ? backspace_over(ed->view) :
        view_backspace(ed->view);

    if (rc != 0) {
        return macro_fail(call, "backspace failed");
    }
    return 0;
}


static int
prim_delete_line(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    if (line < buffer_line_count(view->buffer) &&
        buffer_delete_lines(view->buffer, line, 1) != 0) {
        return macro_fail(call, "delete_line failed");
    }
    view_validate(view);
    view_goto(view, line, column);
    return 0;
}


static int
prim_delete_to_eol(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    struct column_info info;
    size_t length = 0;

    if (buffer_line_text(view->buffer, view->line, &length) == NULL) {
        return 0;
    }
    buffer_find_column(view->buffer, view->line, view->column, &info);
    if (info.beyond == 0 && info.offset < length &&
        buffer_delete(view->buffer, view->line, info.offset, view->line,
                      length) != 0) {
        return macro_fail(call, "delete_to_eol failed");
    }
    return 0;
}


/* Move and tell whether the cursor changed place. */
static int
moved(struct macro_call *call, const struct view *view, size_t line,
      size_t column)
{
    return macro_return_bool(call,
                             view->line != line || view->column != column);
}


static int
prim_up(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    view_up(view);
    return moved(call, view, line, column);
}


static int
prim_down(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    view_down(view);
    return moved(call, view, line, column);
}


static int
prim_left(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    view_left(view);
    return moved(call, view, line, column);
}


static int
prim_right(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    view_right(view);
    return moved(call, view, line, column);
}


/* The primitives beginning_of_line and end_of_line are the Home and End keys:
 * called again at once they go further (see cursor.h). */
static int
prim_beginning_of_line(struct macro_call *call)
{
    view_home(editor_of(call)->view);
    return macro_return_int(call, 1);
}


static int
prim_end_of_line(struct macro_call *call)
{
    view_end_of_line(editor_of(call)->view);
    return macro_return_int(call, 1);
}


/* The words of the keys Ctrl-Left and Ctrl-Right.  The names are new: the
 * original has no primitive for them. */
static int
prim_next_word(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    view_word_right(view);
    return moved(call, view, line, column);
}


static int
prim_prev_word(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;
    size_t column = view->column;

    view_word_left(view);
    return moved(call, view, line, column);
}


/* Blanks from the cursor to the next tab stop (use_tab_char). */
static int
insert_blanks(struct view *view)
{
    size_t left = buffer_next_tab_stop(view->buffer, view->column) -
        view->column;
    int rc = 0;

    while (rc == 0 && left > 0) {
        size_t count = left < sizeof "        " - 1 ? left :
            sizeof "        " - 1;

        rc = view_insert(view, "        ", count);
        left -= count;
    }

    return rc;
}


/* The primitive self_insert puts the text of the key which is being handled
 * into the buffer: a typed character, a tab for Tab, a line break for
 * Enter.  This is the action of a key which has no assignment.  In overwrite
 * mode a character replaces the one under the cursor, Tab only moves to the
 * next tab stop and Enter to the first column of the next line. */
static int
prim_self_insert(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int rc;

    if (ed->typed[0] == '\0') {
        return macro_fail(call, "self_insert: the key has no text");
    }
    if (ed->overwrite != 0 && strcmp(ed->typed, "\n") == 0) {
        view_goto(ed->view, ed->view->line + 1, 0);
        rc = 0;
    } else if (ed->overwrite != 0 && strcmp(ed->typed, "\t") == 0) {
        view_goto(ed->view, ed->view->line,
                  buffer_next_tab_stop(ed->view->buffer, ed->view->column));
        rc = 0;
    } else if (strcmp(ed->typed, "\n") == 0) {
        rc = view_enter(ed->view);
    } else if (strcmp(ed->typed, "\t") == 0 &&
               buffer_tab_blanks(ed->view->buffer) != 0) {
        rc = insert_blanks(ed->view);
    } else if (ed->overwrite != 0) {
        rc = type_over(ed->view, ed->typed, strlen(ed->typed));
    } else {
        rc = view_insert(ed->view, ed->typed, strlen(ed->typed));
    }
    if (rc != 0) {
        return macro_fail(call, "self_insert failed (position or memory)");
    }
    return macro_return_int(call, 1);
}


/* break_line (): break the line at the cursor, as the Enter key does in plain
 * text: the cursor goes to the start of the new line (no indent, and the
 * line is not padded when the cursor is past its end).  The result is true;
 * false when the buffer is read only. */
static int
prim_break_line(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int rc = view_enter(ed->view);

    if (rc == BUFFER_READ_ONLY) {
        return macro_return_bool(call, false);
    }
    if (rc != 0) {
        return macro_fail(call, "break_line failed (memory)");
    }

    return macro_return_bool(call, true);
}


/* insert_mode () gives 1 when typing inserts and 0 when it types over.  With
 * a number the mode is set (0 is overwrite, any other number insert) and the
 * mode of before is the result. */
static int
prim_insert_mode(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int before = ed->overwrite == 0;

    if (macro_call_count(call) > 1 || (macro_call_count(call) == 1 &&
        macro_arg_value(call, 0)->type != MACRO_INT)) {
        return macro_fail(call, "insert_mode takes at most one number");
    }
    if (macro_call_count(call) == 1) {
        ed->overwrite = macro_arg_int(call, 0) == 0;
    }

    return macro_return_int(call, before);
}


/* inq_mode () is the mode of typing as the original gives it: 1 when typing
 * inserts and 0 when it types over (the same number as insert_mode ()). */
static int
prim_inq_mode(struct macro_call *call)
{
    return macro_return_bool(call, editor_of(call)->overwrite == 0);
}


/* The longest line which the original lets a person make: the setting
 * editor::line_length (144 at first), rounded up to a multiple of 16 and kept
 * from 80 to 512 as the flag -l of the original does.  lmsb does not limit
 * the length of a line; the number only tells a macro what a macro written
 * for the original expects (the probe notes, probe 51). */
#define LINE_LENGTH_DEFAULT 144
#define LINE_LENGTH_MIN 80
#define LINE_LENGTH_MAX 512
#define LINE_LENGTH_STEP 16

static int
prim_inq_line_length(struct macro_call *call)
{
    long wanted = macro_config_int("editor::line_length", LINE_LENGTH_DEFAULT);

    if (wanted < LINE_LENGTH_MIN) {
        wanted = LINE_LENGTH_MIN;
    }
    if (wanted > LINE_LENGTH_MAX) {
        wanted = LINE_LENGTH_MAX;
    }
    wanted = (wanted + LINE_LENGTH_STEP - 1) / LINE_LENGTH_STEP *
        LINE_LENGTH_STEP;

    return macro_return_int(call, wanted);
}


/*
 * goto_old_line (n) goes to the line which had the number n when the text
 * was loaded or last saved, wherever it is now (the probe notes, probe
 * 53).  The column is kept.  The result is 1 when the cursor moved, and 0
 * when it did not: it is on the line already, or that line was taken away.
 * A number beyond the lines of the text goes to the last line.  A number
 * below one is an error (the original goes to a line 0 which does not exist).
 */
static int
prim_goto_old_line(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    int64_t number = macro_arg_int(call, 0);
    size_t line = 0;
    int found;

    if (number < 1) {
        return macro_fail(call, "goto_old_line takes a line number of 1 or "
                          "more");
    }
    found = buffer_old_line(view->buffer, conv_size(number), &line);
    if (found == BUFFER_OLD_UNKNOWN) {
        return macro_fail(call, "goto_old_line cannot follow the lines of a "
                          "buffer which is this big");
    }
    if (found == BUFFER_OLD_GONE || line == view->line) {
        return macro_return_bool(call, false);
    }
    view_goto_line(view, line);

    return macro_return_bool(call, true);
}


/*
 * The place of the cursor as the offset in its line: a place beyond the end
 * of the line (virtual space) is the end of the line, and a place inside a
 * tab is the tab.
 */
static size_t
char_offset(const struct view *view)
{
    struct column_info info;

    buffer_find_column(view->buffer, view->line, view->column, &info);

    return info.offset;
}


/* Move the cursor one character forward: the next character of the line, or
 * the first column of the next line from the end of a line.  Returns zero at
 * the end of the text. */
static int
step_forward(struct view *view)
{
    size_t length = 0;
    const char *text = buffer_line_text(view->buffer, view->line, &length);
    size_t offset = char_offset(view);

    if (text != NULL && offset < length) {
        offset += buffer_char_length(text, length, offset);
        view_goto(view, view->line, buffer_column_of_offset(view->buffer,
                                                             view->line,
                                                             offset));

        return 1;
    }
    if (view->line + 1 >= buffer_cursor_lines(view->buffer)) {
        return 0;
    }
    view_goto(view, view->line + 1, 0);

    return 1;
}


/* Move the cursor one character back: the character before it, or the end of
 * the line above from the first character of a line.  Returns zero at the
 * start of the text. */
static int
step_back(struct view *view)
{
    size_t length = 0;
    const char *text = buffer_line_text(view->buffer, view->line, &length);
    size_t offset = char_offset(view);

    if (text == NULL) {
        offset = 0;
    }
    if (offset > 0) {
        offset--;
        while (offset > 0 && (text[offset] & 0xc0) == 0x80) {
            offset--;
        }
        view_goto(view, view->line, buffer_column_of_offset(view->buffer,
                                                             view->line,
                                                             offset));

        return 1;
    }
    if (view->line == 0) {
        return 0;
    }
    view_goto(view, view->line - 1,
              buffer_end_column(view->buffer, view->line - 1));

    return 1;
}


/*
 * next_char (n) and prev_char (n) move the cursor n characters (one without
 * n), counting the end of a line as one character and a tab as one
 * (the probe notes, probe 52).  The result is 1 when all the steps were
 * made, 0 when none was (at the end or the start of the text, or for a count
 * which is not above zero) and -1 when some were made and the text ended.
 * The original goes on past the end of the text, on lines which do not
 * exist; lmsb stops at the last line on which a cursor can stand.
 */
static int
walk(struct macro_call *call, int forward)
{
    struct view *view = editor_of(call)->view;
    int64_t count = 1;
    int64_t done = 0;

    if (macro_call_count(call) > 1 || (macro_call_count(call) == 1 &&
        macro_arg_value(call, 0)->type != MACRO_INT)) {
        return macro_fail(call, forward != 0 ?
                          "next_char takes at most one number" :
                          "prev_char takes at most one number");
    }
    if (macro_call_count(call) == 1) {
        count = macro_arg_int(call, 0);
    }
    while (done < count &&
           (forward != 0 ? step_forward(view) : step_back(view)) != 0) {
        done++;
    }
    if (done == 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, done == count ? 1 : -1);
}


static int
prim_next_char(struct macro_call *call)
{
    return walk(call, 1);
}


static int
prim_prev_char(struct macro_call *call)
{
    return walk(call, 0);
}


/* distance_to_tab (): how many columns it is from the cursor to the next tab
 * stop of the buffer. */
static int
prim_distance_to_tab(struct macro_call *call)
{
    const struct view *view = editor_of(call)->view;

    return macro_return_int(call, to_int(
        buffer_next_tab_stop(view->buffer, view->column) - view->column, 0));
}


/*
 * Set the tab stops from columns counted from one, in rising order.  One stop
 * N sets a stop every N - 1 columns (N, 2N - 1, ...); after the last of
 * several stops they go on at the distance of the last two.  Returns nonzero
 * if the list is not good.
 */
static int
set_stops(struct buffer *buffer, const int64_t *stops, size_t count)
{
    size_t columns[MAX_STOPS];
    size_t last = 0;
    size_t i;

    if (count == 0 || count > MAX_STOPS) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        if (stops[i] < 1 || stops[i] > MAX_STOP_COLUMN ||
            (i > 0 && stops[i] <= stops[i - 1])) {
            return 1;
        }
        columns[i] = from_one(stops[i]);
    }
    if (count == 1) {
        if (columns[0] == 0) {
            return 1;
        }
        buffer_set_tab_interval(buffer, columns[0]);

        return 0;
    }
    last = columns[count - 1] - columns[count - 2];
    buffer_set_tab_interval(buffer, last);

    return buffer_set_tab_stops(buffer, columns, count);
}


/* The numbers of a line of text, separated by blanks.  Returns how many, or
 * zero when the text holds anything else or too many. */
static size_t
parse_stops(const char *text, int64_t *stops)
{
    size_t count = 0;

    while (*text != '\0') {
        int64_t number = 0;

        if (*text == ' ') {
            text++;
            continue;
        }
        if (*text < '0' || *text > '9' || count == MAX_STOPS) {
            return 0;
        }
        while (*text >= '0' && *text <= '9') {
            if (number <= MAX_STOP_COLUMN) {
                number = number * 10 + (*text - '0');
            }
            text++;
        }
        stops[count] = number;
        count++;
    }

    return count;
}


/*
 * tabs (stop, ...): set the tab stops of the buffer, columns counted from one,
 * as "tabs 5 8 11" of the original does.  With no arguments it asks for them.
 * Returns true, or false with a message when the list is not good.
 */
static int
prim_tabs(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t stops[MAX_STOPS];
    size_t count = macro_call_count(call);
    size_t i;

    if (count == 0) {
        char line[MACRO_EDIT_COMMAND];

        line[0] = '\0';
        if (ed->prompt == NULL ||
            ed->prompt(ed->hook_context, "Tab stops: ", "", line,
                       sizeof line) != 0) {
            return macro_return_bool(call, false);
        }
        count = parse_stops(line, stops);
    } else {
        if (count > MAX_STOPS) {
            count = 0;
        }
        for (i = 0; i < count; i++) {
            if (macro_arg_value(call, i)->type != MACRO_INT) {
                return macro_fail(call, "tabs: the stops are numbers");
            }
            stops[i] = macro_arg_int(call, i);
        }
    }
    if (set_stops(ed->view->buffer, stops, count) != 0) {
        macro_call_message(call, 1, "tabs: the stops must be rising columns, "
                           "and one alone at least 2.");

        return macro_return_bool(call, false);
    }
    view_validate(ed->view);

    return macro_return_bool(call, true);
}


/*
 * use_tab_char (setting): whether the Tab key and the filling of empty places
 * use tab characters in this buffer.  The setting is "y" or "n", or a number
 * (0 blanks, anything else tab characters).  With no argument it toggles and
 * says which it is now.  Returns what the setting was before, in the type of
 * the argument.
 */
static int
prim_use_tab_char(struct macro_call *call)
{
    struct buffer *buffer = editor_of(call)->view->buffer;
    int old = buffer_tab_blanks(buffer) == 0;
    const struct macro_value *value;

    if (macro_call_count(call) == 0) {
        buffer_set_tab_blanks(buffer, old);
        macro_call_message(call, 0, old != 0 ? "Tab inserts blanks." :
                           "Tab inserts tab characters.");

        return macro_return_int(call, old);
    }
    if (macro_call_count(call) > 1) {
        return macro_fail(call, "use_tab_char takes one argument");
    }
    value = macro_arg_value(call, 0);
    if (value->type == MACRO_INT) {
        buffer_set_tab_blanks(buffer, value->i == 0);

        return macro_return_int(call, old);
    }
    if (value->type != MACRO_STRING ||
        (strcmp(value->s, "y") != 0 && strcmp(value->s, "n") != 0)) {
        return macro_fail(call, "use_tab_char: give \"y\", \"n\" or a "
                          "number");
    }
    buffer_set_tab_blanks(buffer, strcmp(value->s, "n") == 0);

    return macro_return_string(call, old != 0 ? "y" : "n");
}


static int
prim_top_of_buffer(struct macro_call *call)
{
    view_top_of_buffer(editor_of(call)->view);
    return macro_return_int(call, 1);
}


static int
prim_end_of_buffer(struct macro_call *call)
{
    view_end_of_buffer(editor_of(call)->view);
    return macro_return_int(call, 1);
}


static int
prim_page_down(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;

    view_page_down(view);
    return macro_return_bool(call, view->line != line);
}


static int
prim_page_up(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = view->line;

    view_page_up(view);
    return macro_return_bool(call, view->line != line);
}


/* The first line of the window, with the column kept. */
static int
prim_top_of_window(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;

    view_goto(view, view->top, view->column);
    return macro_return_int(call, 1);
}


/*
 * The number of times in a row that the command of the key being handled has
 * run: 1 for the first, 2 for the second with no other command between, and
 * so on.  A macro uses it to do something different for each press of a key.
 */
static int
prim_key_repeat(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);

    return macro_return_int(call, editor->repeat > 0 ? editor->repeat : 1);
}


/* The last line of the window which has text or can hold the cursor. */
static int
prim_end_of_window(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t last = view->top + view->height - 1;

    if (view->height == 0) {
        last = view->top;
    }
    view_goto(view, last, view->column);
    return macro_return_int(call, 1);
}


static int
prim_goto_line(struct macro_call *call)
{
    view_goto_line(editor_of(call)->view, from_one(macro_arg_int(call, 0)));
    return macro_return_int(call, 1);
}


static int
prim_inq_position(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;

    if (macro_out_int(call, 0, to_int(view->line, 1)) != 0 ||
        macro_out_int(call, 1, to_int(view->column, 1)) != 0) {
        return 1;
    }
    return 0;
}


static int
prim_move_abs(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line;
    size_t column;

    line = from_one(macro_arg_int(call, 0));
    column = from_one(macro_arg_int(call, 1));
    view_goto(view, line, column);
    return macro_return_int(call, 1);
}


static int
prim_move_rel(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    size_t line = add_signed(view->line, macro_arg_int(call, 0));
    size_t column = add_signed(view->column, macro_arg_int(call, 1));

    view_goto(view, line, column);
    return macro_return_int(call, 1);
}


static int
prim_save_position(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (ed->saved_count == MACRO_EDIT_SAVED) {
        return macro_fail(call, "save_position: more than %d positions "
                          "saved", MACRO_EDIT_SAVED);
    }
    ed->saved_line[ed->saved_count] = ed->view->line;
    ed->saved_column[ed->saved_count] = ed->view->column;
    ed->saved_count++;
    return 0;
}


/* The primitive restore_position goes back to the last saved position; with
 * the argument zero it only forgets that position. */
static int
prim_restore_position(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int move = macro_arg_int(call, 0) != 0;

    if (ed->saved_count == 0) {
        macro_call_message(call, 1, "restore_position: no saved position.");
        return macro_return_bool(call, false);
    }
    ed->saved_count--;
    if (move) {
        view_goto(ed->view, ed->saved_line[ed->saved_count],
                  ed->saved_column[ed->saved_count]);
    }
    return macro_return_bool(call, true);
}


/* The primitive read gives the text from the cursor to the end of the line,
 * with the line end if the line has one, and at most "count" characters. */
static int
prim_read(struct macro_call *call)
{
    struct view *view = editor_of(call)->view;
    struct column_info info;
    size_t length = 0;
    const char *text = buffer_line_text(view->buffer, view->line, &length);
    int64_t wanted;
    size_t limit;
    size_t at;
    size_t chars = 0;
    char *copy;
    int rc;
    int has_end;

    wanted = macro_arg_int(call, 0);
    limit = conv_size(wanted);
    if (text == NULL) {
        return macro_return_string(call, "");
    }
    buffer_find_column(view->buffer, view->line, view->column, &info);
    at = info.beyond != 0 ? length : info.offset;
    copy = malloc(length - at + 2);
    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    length -= at;
    memcpy(copy, text + at, length);
    {
        size_t used = 0;

        while (used < length && chars < limit) {
            used += buffer_char_length(copy, length, used);
            chars++;
        }
        length = used;
    }
    has_end = buffer_line_end(view->buffer, view->line) != LINE_END_NONE;
    if (has_end && chars < limit) {
        copy[length] = '\n';
        length++;
    }
    copy[length] = '\0';
    rc = macro_return_string(call, copy);
    free(copy);
    return rc;
}


static int
prim_inq_modified(struct macro_call *call)
{
    return macro_return_bool(call,
                             buffer_modified(editor_of(call)->view->buffer) !=
                             0);
}


/* The primitive set_modified (flag) sets the modified flag of the current
 * buffer (nonzero: modified, zero: unmodified) and returns the old flag. */
static int
prim_set_modified(struct macro_call *call)
{
    struct buffer *buffer = editor_of(call)->view->buffer;
    int old = buffer_set_modified(buffer, macro_arg_int(call, 0) != 0);

    return macro_return_int(call, old);
}


/* The primitive set_read_only (flag) sets the read only flag of the current
 * buffer (nonzero: no command can change its text) and returns the old
 * flag. */
static int
prim_set_read_only(struct macro_call *call)
{
    struct buffer *buffer = editor_of(call)->view->buffer;
    int old = buffer_set_read_only(buffer, macro_arg_int(call, 0) != 0);

    return macro_return_int(call, old);
}


/* The primitive inq_read_only () gives the read only flag of the current
 * buffer, 0 or 1. */
static int
prim_inq_read_only(struct macro_call *call)
{
    return macro_return_bool(call,
                             buffer_read_only(editor_of(call)->view->buffer));
}


static const struct macro_primitive primitives[] = {
    { "insert", "s*", prim_insert },
    { "delete_char", "i", prim_delete_char },
    { "backspace", "", prim_backspace },
    { "delete_line", "", prim_delete_line },
    { "delete_to_eol", "", prim_delete_to_eol },
    { "up", "", prim_up },
    { "down", "", prim_down },
    { "left", "", prim_left },
    { "right", "", prim_right },
    { "beginning_of_line", "", prim_beginning_of_line },
    { "end_of_line", "", prim_end_of_line },
    { "top_of_buffer", "", prim_top_of_buffer },
    { "end_of_buffer", "", prim_end_of_buffer },
    { "page_down", "", prim_page_down },
    { "page_up", "", prim_page_up },
    { "top_of_window", "", prim_top_of_window },
    { "end_of_window", "", prim_end_of_window },
    { "key_repeat", "", prim_key_repeat },
    { "goto_line", "i", prim_goto_line },
    { "inq_position", "II", prim_inq_position },
    { "move_abs", "ii", prim_move_abs },
    { "move_rel", "ii", prim_move_rel },
    { "save_position", "", prim_save_position },
    { "restore_position", "i", prim_restore_position },
    { "read", "i", prim_read },
    { "inq_modified", "", prim_inq_modified },
    { "set_modified", "i", prim_set_modified },
    { "set_read_only", "i", prim_set_read_only },
    { "inq_read_only", "", prim_inq_read_only },
    { "next_word", "", prim_next_word },
    { "prev_word", "", prim_prev_word },
    { "self_insert", "", prim_self_insert },
    { "break_line", "", prim_break_line },
    { "insert_mode", "*", prim_insert_mode },
    { "inq_mode", "", prim_inq_mode },
    { "inq_line_length", "", prim_inq_line_length },
    { "goto_old_line", "i", prim_goto_old_line },
    { "next_char", "*", prim_next_char },
    { "prev_char", "*", prim_prev_char },
    { "distance_to_tab", "", prim_distance_to_tab },
    { "tabs", "*", prim_tabs },
    { "use_tab_char", "*", prim_use_tab_char }
};


void
macro_editor_init(struct macro_editor *editor, struct view *view)
{
    memset(editor, 0, sizeof *editor);
    editor->view = view;
}


void
macro_editor_restore_view(struct macro_editor *editor, const char *path,
                          size_t line, size_t column)
{
    snprintf(editor->restore_path, sizeof editor->restore_path, "%s", path);
    editor->restore = 1;
    editor->restore_line = line;
    editor->restore_column = column;
}


int
macro_edit_register(struct macro_engine *engine, struct macro_editor *editor)
{
    macro_set_user(engine, editor);
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
