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

#define _POSIX_C_SOURCE 200809L

#include "matchmark.h"

#include "colors.h"
#include "conv.h"

#include <limits.h>
#include <string.h>

#define MATCH_FG COLOR_FG(ROLE_MATCH)
#define MATCH_BG COLOR_BG(ROLE_MATCH)


/* The conversions between the sizes of the buffer (size_t) and the sizes of
 * the screen (int) are here and nowhere else. */
static int
to_int(size_t value)
{
    return value > INT_MAX ? INT_MAX : conv_uint_to_int(value);
}


static size_t
to_size(int value)
{
    return value < 0 ? 0 : conv_size(value);
}


void
matchmark_set(struct matchmark *mark, const struct buffer *buffer,
              struct re_pos start, struct re_pos end, size_t cursor_line,
              size_t cursor_column)
{
    size_t length = 0;

    mark->buffer = buffer;
    mark->line = start.line;
    mark->start = start.offset;
    mark->end = end.offset;
    if (end.line != start.line) {
        buffer_line_text(buffer, start.line, &length);
        mark->end = length;
    }
    mark->cursor_line = cursor_line;
    mark->cursor_column = cursor_column;
    mark->changes = buffer_change_count(buffer);
    mark->valid = mark->end > mark->start;
}


void
matchmark_clear(struct matchmark *mark)
{
    memset(mark, 0, sizeof *mark);
}


void
matchmark_key(struct matchmark *mark, const char *command)
{
    if (command != NULL && strncmp(command, "search::", 8) == 0) {
        return;
    }
    matchmark_clear(mark);
}


int
matchmark_shown(const struct matchmark *mark, const struct buffer *buffer,
                const struct view *view)
{
    return mark->valid != 0 && mark->buffer == buffer &&
        mark->changes == buffer_change_count(buffer) &&
        view->line == mark->cursor_line &&
        view->column == mark->cursor_column;
}


void
matchmark_paint(const struct matchmark *mark, struct screen *screen, int x,
                int y, int width, int height, const struct view *view,
                const struct buffer *buffer, int current)
{
    size_t first;
    size_t last;
    size_t column;

    if (current == 0 || matchmark_shown(mark, buffer, view) == 0 ||
        mark->line < view->top || mark->line - view->top >= to_size(height)) {
        return;
    }
    first = buffer_column_of_offset(buffer, mark->line, mark->start);
    last = buffer_column_of_offset(buffer, mark->line, mark->end);
    for (column = first; column < last; column++) {
        struct cell *cell;

        if (column < view->left || column - view->left >= to_size(width)) {
            continue;
        }
        cell = screen_cell(screen, x + to_int(column - view->left),
                           y + to_int(mark->line - view->top));
        if (cell != NULL) {
            cell->fg = MATCH_FG;
            cell->bg = MATCH_BG;
        }
    }
}
