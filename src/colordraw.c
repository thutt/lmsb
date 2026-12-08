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
 * Window colors, the marked block and the match.  See colordraw.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "colordraw.h"

#include "buffer.h"
#include "colors.h"
#include "macro_search.h"
#include "marks.h"
#include "conv.h"


int
colordraw_is_text_background(unsigned int number)
{
    unsigned int base = COLOR_BG(ROLE_COMMENT);

    return number == COLOR_BG(ROLE_TEXT) ||
        (number >= base && number % 2 == base % 2 &&
         number <= COLOR_BG(ROLE_SCROLLTHUMB));
}


void
colordraw_fix_roles(const struct color_scheme *scheme, struct screen *screen)
{
    int count = screen->columns * screen->rows;
    int i;

    for (i = 0; i < count; i++) {
        struct cell *cell = &screen->cells[i];
        unsigned int first = COLOR_FG(ROLE_COMMENT);

        if (cell->fg >= first && cell->fg % 2 == first % 2 &&
            cell->fg <= COLOR_FG(ROLE_SCROLLTHUMB)) {
            struct rgb fg = colors_rgb(scheme, cell->fg);
            struct rgb bg = colors_rgb(scheme, cell->bg);

            if (fg.red == bg.red && fg.green == bg.green &&
                fg.blue == bg.blue) {
                cell->fg = COLOR_FG(ROLE_TEXT);
            }
        }
    }
}


/* Change the background of the text cells of a rectangle. */
static void
recolor_text(struct screen *screen, int x, int y, int width, int height,
             uint8_t bg)
{
    int row;
    int column;

    for (row = y; row < y + height; row++) {
        for (column = x; column < x + width; column++) {
            struct cell *cell = screen_cell(screen, column, row);

            if (cell != NULL &&
                colordraw_is_text_background(cell->bg) != 0) {
                cell->bg = bg;
            }
        }
    }
}


void
colordraw_windows(const struct windows *windows, struct screen *screen)
{
    size_t count = windows_count(windows);
    size_t i;

    for (i = 0; i < count; i++) {
        struct window *window = windows_at(windows, i);
        int x;
        int y;
        int width;
        int height;

        if (window->color < 0 || window->color > WINDOW_COLOR_MAX ||
            window->width == 0 || window->height == 0) {
            continue;
        }
        windows_text_rect(windows, window, &x, &y, &width, &height);
        recolor_text(screen, x, y, width, height, conv_uchar(window->color));
    }
}


/* Whether a place of the text is marked.  The range is the one marks_range
 * gives, in lines and screen columns. */
static int
in_range(const struct mark_range *range, size_t line, size_t column)
{
    int after_first;
    int before_last;

    if (line < range->first_line || line > range->last_line) {
        return 0;
    }
    switch (range->kind) {
    case MARK_LINE:
        return 1;
    case MARK_COLUMN:
        return column >= range->first_column && column <= range->last_column;
    case MARK_NONE:
        return 0;
    case MARK_INCLUSIVE:
    case MARK_NONINCLUSIVE:
        break;
    default:
        break;
    }
    after_first = line > range->first_line || column >= range->first_column;
    if (range->kind == MARK_INCLUSIVE) {
        before_last = line < range->last_line || column <= range->last_column;
    } else {
        before_last = line < range->last_line || column < range->last_column;
    }

    return after_first != 0 && before_last != 0;
}


/* The match of the last search as lines and screen columns, when it is shown:
 * the cursor stands at its start.  Returns zero if there is nothing to show.
 * The last column is the one after the match. */
static int
shown_match(const struct editor *editor, struct mark_range *range)
{
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    const struct buffer *buffer = editor->view.buffer;

    if (macro_search_match(&editor->macros, &line, &offset, &end_line,
                           &end_offset) == 0 ||
        end_line >= buffer_line_count(buffer) ||
        line >= buffer_line_count(buffer)) {
        return 0;
    }
    range->kind = MARK_NONINCLUSIVE;
    range->first_line = line;
    range->first_column = buffer_column_of_offset(buffer, line, offset);
    range->last_line = end_line;
    range->last_column = buffer_column_of_offset(buffer, end_line,
                                                 end_offset);
    if (range->first_line != editor->view.line ||
        range->first_column != editor->view.column ||
        (range->first_line == range->last_line &&
         range->first_column == range->last_column)) {
        return 0;
    }

    return 1;
}


/* Put a role on the cells of a window which are in the range. */
static void
paint_window(const struct windows *windows, struct window *window,
             struct screen *screen, const struct mark_range *range,
             uint8_t fg, uint8_t bg, int over_block)
{
    struct view *view = windows_view(windows, window);
    int x;
    int y;
    int width;
    int height;
    int row;
    int column;

    if (window->width == 0 || window->height == 0) {
        return;
    }
    windows_text_rect(windows, window, &x, &y, &width, &height);
    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            struct cell *cell = screen_cell(screen, x + column, y + row);

            if (cell != NULL &&
                (colordraw_is_text_background(cell->bg) != 0 ||
                 (over_block != 0 && cell->bg == COLOR_BG(ROLE_BLOCK))) &&
                in_range(range, view->top + conv_size(row),
                         view->left + conv_size(column)) != 0) {
                cell->fg = fg;
                cell->bg = bg;
            }
        }
    }
}


void
colordraw_marks(struct editor *editor, struct screen *screen)
{
    const struct windows *windows = &editor->windows;
    struct mark_range range;
    size_t count = windows_count(windows);
    size_t i;

    if (marks_range(&editor->marks.marks, editor->view.line,
                    editor->view.column, &range) == 0) {
        for (i = 0; i < count; i++) {
            struct window *window = windows_at(windows, i);

            if (window->entry == windows->list->active) {
                paint_window(windows, window, screen, &range,
                             COLOR_FG(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK), 0);
            }
        }
    }
    if (shown_match(editor, &range) != 0) {
        paint_window(windows, windows->current, screen, &range,
                     COLOR_FG(ROLE_MATCH), COLOR_BG(ROLE_MATCH), 1);
    }
}
