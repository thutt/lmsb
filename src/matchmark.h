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
 * The match of the last search, drawn in the colors of the role match.  After
 * a search has found its text, the cursor stands at the start of the match
 * and the text of the match is drawn in the colors of the role match until
 * the next key which is not a search key, or the cursor moves, or the text of
 * the buffer changes.  The module keeps the place of the match and paints the
 * cells of a window which windraw.c has drawn; it needs no display, so it is
 * tested alone.  A match lies in one line (a match which reaches into the
 * next line is cut at the end of its first line).
 */

#ifndef MATCHMARK_H
#define MATCHMARK_H

#include "buffer.h"
#include "cursor.h"
#include "pattern.h"
#include "screen.h"

#include <stddef.h>

struct matchmark {
    const struct buffer *buffer;
    size_t line;
    size_t start;           /* The byte offsets of the match in its line. */
    size_t end;
    size_t cursor_line;     /* Where the cursor stood after the search. */
    size_t cursor_column;
    unsigned long changes;  /* The change count of the buffer then. */
    int valid;
};


/* Keep a match, with the place of the cursor after the search. */
void
matchmark_set(struct matchmark *mark, const struct buffer *buffer,
              struct re_pos start, struct re_pos end, size_t cursor_line,
              size_t cursor_column);


/* Forget the match. */
void
matchmark_clear(struct matchmark *mark);


/*
 * A key is about to run the command (a full name, or NULL for a key with no
 * command): the match stays only for a search command, which is a command of
 * the module search (search::forward and the others).
 */
void
matchmark_key(struct matchmark *mark, const char *command);


/*
 * Whether the match is to be shown for the view of the buffer: it is valid,
 * the buffer is the same and has not changed, and the cursor has not moved.
 */
int
matchmark_shown(const struct matchmark *mark, const struct buffer *buffer,
                const struct view *view);


/*
 * Paint the match into the screen, after the text of a window has been drawn:
 * the text rectangle of the window starts at (x, y), is "width" by "height"
 * cells, and shows the buffer from the line view->top and the column
 * view->left.  Only the colors of the cells change.  "current" is nonzero for
 * the current window, the only one which shows the match.
 */
void
matchmark_paint(const struct matchmark *mark, struct screen *screen, int x,
                int y, int width, int height, const struct view *view,
                const struct buffer *buffer, int current);

#endif
