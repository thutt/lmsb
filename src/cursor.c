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

#include "cursor.h"

#include <stdint.h>

/* The last line on which the cursor can stand. */
static size_t
last_line(const struct view *view)
{
    return buffer_cursor_lines(view->buffer) - 1;
}


/* The cluster under a column of the cursor line, if it is a character of two
 * columns: returns nonzero, with where it starts and ends. */
static int
wide_at(const struct view *view, size_t column, struct column_info *info)
{
    const char *text;
    size_t length = 0;

    text = buffer_line_text(view->buffer, view->line, &length);
    buffer_find_column(view->buffer, view->line, column, info);

    return text != NULL && info->offset < length &&
        text[info->offset] != '\t' && info->end - info->start > 1;
}


/* Keep the cursor inside the window. */
static void
ensure_visible(struct view *view)
{
    if (view->height > 0) {
        if (view->line < view->top) {
            view->top = view->line;
        } else if (view->line >= view->top + view->height) {
            view->top = view->line + 1 - view->height;
        }
    }
    if (view->width > 0) {
        struct column_info info;
        size_t end = view->column + 1;

        if (view->buffer != NULL && wide_at(view, view->column, &info) != 0 &&
            view->width > 1) {
            end = info.end;
        }
        if (view->column < view->left) {
            view->left = view->column;
        } else if (end > view->left + view->width) {
            view->left = end - view->width;
        }
    }
}


void
view_init(struct view *view, struct buffer *buffer, size_t width,
          size_t height)
{
    view->buffer = buffer;
    view->top = 0;
    view->left = 0;
    view->width = width;
    view->height = height;
    view->line = 0;
    view->column = 0;
    view->wanted = 0;
    view->wrap = 0;
    view->last_move = VIEW_MOVE_OTHER;
    view->repeat = 0;
}


void
view_set_size(struct view *view, size_t width, size_t height)
{
    view->width = width;
    view->height = height;
    ensure_visible(view);
}


void
view_set_wrap(struct view *view, int wrap)
{
    view->wrap = wrap;
}


void
view_other_command(struct view *view)
{
    view->last_move = VIEW_MOVE_OTHER;
    view->repeat = 0;
}


void
view_validate(struct view *view)
{
    if (view->line > last_line(view)) {
        view->line = last_line(view);
    }
    if (view->top > view->line) {
        view->top = view->line;
    }
    ensure_visible(view);
}


/* The cursor column is where a person wants it: remember it. */
static void
settle(struct view *view)
{
    view->wanted = view->column;
    ensure_visible(view);
}


/* ---- Moves ---- */

void
view_left(struct view *view)
{
    view_other_command(view);
    if (view->column > 0) {
        struct column_info info;

        if (wide_at(view, view->column - 1, &info) != 0) {
            view->column = info.start;
        } else {
            view->column--;
        }
    } else if (view->wrap != 0 && view->line > 0) {
        view->line--;
        view->column = buffer_end_column(view->buffer, view->line);
    }
    settle(view);
}


void
view_right(struct view *view)
{
    size_t end = buffer_end_column(view->buffer, view->line);

    view_other_command(view);
    if (view->column < end + VIEW_VIRTUAL_LIMIT) {
        struct column_info info;

        if (wide_at(view, view->column, &info) != 0) {
            view->column = info.end;
        } else {
            view->column++;
        }
    }
    settle(view);
}


void
view_up(struct view *view)
{
    view_other_command(view);
    if (view->line > 0) {
        view->line--;
    }
    view->column = view->wanted;
    ensure_visible(view);
}


void
view_down(struct view *view)
{
    view_other_command(view);
    if (view->line < last_line(view)) {
        view->line++;
    }
    view->column = view->wanted;
    ensure_visible(view);
}


/* Count the moves of one key in a row. */
static unsigned int
count_move(struct view *view, enum view_move move)
{
    if (view->last_move == move) {
        view->repeat++;
    } else {
        view->last_move = move;
        view->repeat = 1;
    }

    return view->repeat;
}


void
view_home(struct view *view)
{
    unsigned int times = count_move(view, VIEW_MOVE_HOME);

    view->column = 0;
    if (times == 2) {
        view->line = view->top;
    } else if (times >= 3) {
        view->line = 0;
        view->top = 0;
    }
    settle(view);
}


void
view_end(struct view *view)
{
    unsigned int times = count_move(view, VIEW_MOVE_END);
    size_t bottom;

    if (times == 2) {
        bottom = view->top + (view->height > 0 ? view->height - 1 : 0);
        view->line = bottom < last_line(view) ? bottom : last_line(view);
    } else if (times >= 3) {
        size_t lines = buffer_line_count(view->buffer);

        view->line = lines > 0 ? lines - 1 : 0;
    }
    view->column = buffer_end_column(view->buffer, view->line);
    settle(view);
}


void
view_end_of_line(struct view *view)
{
    view_other_command(view);
    view->column = buffer_end_column(view->buffer, view->line);
    settle(view);
}


void
view_page_up(struct view *view)
{
    size_t step = view->height > 0 ? view->height : 1;
    size_t target = view->line >= step ? view->line - step : 0;
    size_t moved = view->line - target;

    view_other_command(view);
    view->line = target;
    view->top = view->top >= moved ? view->top - moved : 0;
    view->column = view->wanted;
    ensure_visible(view);
}


void
view_page_down(struct view *view)
{
    size_t step = view->height > 0 ? view->height : 1;
    size_t target = view->line + step;
    size_t moved;

    view_other_command(view);
    if (target > last_line(view)) {
        target = last_line(view);
    }
    moved = target - view->line;
    view->line = target;
    view->top += moved;
    view->column = view->wanted;
    ensure_visible(view);
}


/* ---- Words ---- */

static int
is_word_code(uint32_t c)
{
    if (c < 0x80) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_';
    }
    if (c < 0xc0) {
        return c == 0xaa || c == 0xb5 || c == 0xba;
    }
    if (c < 0x100) {
        return c != 0xd7 && c != 0xf7;
    }
    if ((c >= 0x2000 && c <= 0x2bff) || (c >= 0x3000 && c <= 0x303f) ||
        (c >= 0xfe30 && c <= 0xfe4f) || (c >= 0xff00 && c <= 0xff0f) ||
        (c >= 0xff1a && c <= 0xff20) || (c >= 0x1f000 && c <= 0x1faff)) {
        return 0;
    }

    return 1;
}


/* True if the character at the offset is a word character. */
static int
word_at(const char *text, size_t length, size_t offset)
{
    size_t size = buffer_char_length(text, length, offset);
    uint32_t code = 0;

    if (size == 0) {
        return 0;
    }
    if (size == 1 && (text[offset] & 0x80) != 0) {
        return 0;
    }

    buffer_decode(text, length, offset, &code);

    return is_word_code(code);
}


/* The offset where the character before the offset starts. */
static size_t
previous_offset(const char *text, size_t length, size_t offset)
{
    size_t candidate = offset - 1;

    while (candidate > 0 && offset - candidate < 4 &&
           (text[candidate] & 0xc0) == 0x80) {
        candidate--;
    }
    if (candidate + buffer_char_length(text, length, candidate) == offset) {
        return candidate;
    }

    return offset - 1;
}


/* The byte offset of the cursor in its line (the end of the text in virtual
 * space). */
static size_t
cursor_offset(const struct view *view)
{
    struct column_info info;

    buffer_find_column(view->buffer, view->line, view->column, &info);

    return info.offset;
}


void
view_word_right(struct view *view)
{
    size_t lines = buffer_line_count(view->buffer);
    size_t line = view->line;
    size_t offset;
    size_t length = 0;
    const char *text;

    view_other_command(view);
    if (lines == 0) {
        return;
    }
    if (line >= lines) {
        line = lines - 1;
        offset = SIZE_MAX;
    } else {
        offset = cursor_offset(view);
    }

    text = buffer_line_text(view->buffer, line, &length);
    if (offset > length) {
        offset = length;
    }

    /* Leave the word the cursor is in, then pass what is between words. */
    while (offset < length && word_at(text, length, offset) != 0) {
        offset += buffer_char_length(text, length, offset);
    }
    for (;;) {
        while (offset < length && word_at(text, length, offset) == 0) {
            offset += buffer_char_length(text, length, offset);
        }
        if (offset < length) {
            break;
        }
        if (line + 1 >= lines) {
            break;
        }
        line++;
        offset = 0;
        text = buffer_line_text(view->buffer, line, &length);
    }

    view->line = line;
    view->column = buffer_column_of_offset(view->buffer, line, offset);
    settle(view);
}


void
view_word_left(struct view *view)
{
    size_t lines = buffer_line_count(view->buffer);
    size_t line = view->line;
    size_t offset;
    size_t length = 0;
    const char *text;

    view_other_command(view);
    if (lines == 0) {
        return;
    }
    if (line >= lines) {
        line = lines - 1;
        offset = SIZE_MAX;
    } else {
        offset = cursor_offset(view);
    }
    text = buffer_line_text(view->buffer, line, &length);
    if (offset > length) {
        offset = length;
    }

    /* Step back over what is between words, to the end of a word. */
    for (;;) {
        if (offset == 0) {
            if (line == 0) {
                break;
            }
            line--;
            text = buffer_line_text(view->buffer, line, &length);
            offset = length;
            continue;
        }
        if (word_at(text, length,
                    previous_offset(text, length, offset)) != 0) {
            break;
        }
        offset = previous_offset(text, length, offset);
    }
    /* Then to the start of that word. */
    while (offset > 0 &&
           word_at(text, length, previous_offset(text, length, offset)) != 0) {
        offset = previous_offset(text, length, offset);
    }

    view->line = line;
    view->column = buffer_column_of_offset(view->buffer, line, offset);
    settle(view);
}


/* ---- Jumps and scrolling ---- */

void
view_goto_line(struct view *view, size_t line)
{
    view_other_command(view);
    if (line > last_line(view)) {
        line = last_line(view);
    }
    view->line = line;
    if (line < view->top || (view->height > 0 &&
                             line >= view->top + view->height)) {
        view->top = line > view->height / 2 ? line - view->height / 2 : 0;
    }
    view->column = view->wanted;
    ensure_visible(view);
}


void
view_goto(struct view *view, size_t line, size_t column)
{
    view_goto_line(view, line);
    view->column = column;
    settle(view);
}


void
view_top_of_buffer(struct view *view)
{
    view_other_command(view);
    view->line = 0;
    view->top = 0;
    view->column = 0;
    settle(view);
}


void
view_end_of_buffer(struct view *view)
{
    size_t lines = buffer_line_count(view->buffer);

    view_other_command(view);
    view->line = lines > 0 ? lines - 1 : 0;
    view->column = buffer_end_column(view->buffer, view->line);
    settle(view);
}


/* Scroll by the lines, down or up; the cursor stays on its line if that line
 * is in the window afterwards, and goes to the edge of the window if not. */
static void
scroll(struct view *view, size_t lines, int down)
{
    size_t bottom;
    size_t last = last_line(view);

    view_other_command(view);
    if (down == 0) {
        view->top = view->top >= lines ? view->top - lines : 0;
    } else {
        view->top = lines > last - view->top ? last : view->top + lines;
    }
    bottom = view->top + (view->height > 0 ? view->height - 1 : 0);
    if (view->line < view->top) {
        view->line = view->top;
    } else if (view->line > bottom) {
        view->line = bottom < last ? bottom : last;
    }
    view->column = view->wanted;
}


void
view_scroll_up(struct view *view, size_t lines)
{
    scroll(view, lines, 0);
}


void
view_scroll_down(struct view *view, size_t lines)
{
    scroll(view, lines, 1);
}


/* ---- Editing at the cursor ---- */

int
view_insert(struct view *view, const char *bytes, size_t length)
{
    size_t end_line;
    size_t end_offset;
    int result;

    view_other_command(view);
    result = buffer_insert_at_column(view->buffer, view->line, view->column,
                                     bytes, length, &end_line, &end_offset);
    if (result == 0) {
        view->line = end_line;
        view->column = buffer_column_of_offset(view->buffer, end_line,
                                               end_offset);
        settle(view);
    }

    return result;
}


int
view_enter(struct view *view)
{
    size_t offset = cursor_offset(view);
    int result;

    view_other_command(view);
    result = buffer_split_line(view->buffer, view->line, offset);
    if (result == 0) {
        view->line++;
        view->column = 0;
        settle(view);
    }

    return result;
}


int
view_backspace(struct view *view)
{
    struct column_info info;
    size_t length = 0;
    size_t size;
    int result;

    view_other_command(view);
    if (view->column == 0) {
        size_t end;

        if (view->line == 0) {
            return 0;
        }
        end = buffer_end_column(view->buffer, view->line - 1);
        result = buffer_join_lines(view->buffer, view->line - 1);
        if (result == 0) {
            view->line--;
            view->column = end;
            settle(view);
        }

        return result;
    }

    buffer_find_column(view->buffer, view->line, view->column - 1, &info);
    if (info.end == info.start) {
        view->column--;
        settle(view);

        return 0;
    }
    {
        const char *text = buffer_line_text(view->buffer, view->line,
                                            &length);

        size = buffer_cluster_length(text, length, info.offset);
    }
    result = buffer_delete(view->buffer, view->line, info.offset, view->line,
                           info.offset + size);
    if (result == 0) {
        view->column = info.start;
        settle(view);
    }

    return result;
}


int
view_delete(struct view *view)
{
    struct column_info info;
    size_t length = 0;
    size_t size;
    int result;

    view_other_command(view);
    buffer_find_column(view->buffer, view->line, view->column, &info);
    if (info.beyond > 0) {
        return 0;
    }
    if (info.end == info.start) {
        /* At the end of the text: the next line comes up.  Lines count from
         * zero, so on the last line there is no next line and nothing is
         * deleted. */
        if (view->line + 1 >= buffer_line_count(view->buffer)) {
            return 0;
        }

        return buffer_join_lines(view->buffer, view->line);
    }
    {
        const char *text = buffer_line_text(view->buffer, view->line,
                                            &length);

        size = buffer_cluster_length(text, length, info.offset);
    }
    result = buffer_delete(view->buffer, view->line, info.offset, view->line,
                           info.offset + size);
    if (result == 0) {
        view->column = info.start;
        settle(view);
    }

    return result;
}
