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
 * Drawing of the windows into a screen (screen.h): the title row of every
 * window with the name of its buffer, the modified mark and the cursor
 * place, the text, and the border columns.  It draws nothing else: the
 * status row of the editor, the layers of the dialogs and the cursor of the
 * front end are the business of main.c.
 *
 * With one window the title row is the title bar of the editor: " lmsb - " and
 * the whole name of the file, and "  [modified]" for a buffer with changes.
 * With several windows it is the name of the buffer, a star when it has
 * changes, and the line and column from one at the right end.  The current
 * window has the title color and the other windows the inactive border
 * color; the cell under the cursor of the current window has the colors of
 * the cursor.  Control characters and invalid bytes are drawn as pictures,
 * as the editor has always done.
 */

#ifndef WINDRAW_H
#define WINDRAW_H

#include "screen.h"
#include "window.h"

/* Draw every visible window.  The cells of the area are all written. */
void
windraw_draw(const struct windows *windows, struct screen *screen);


/* The foreground color number of the cells which have a role of the scanner
 * (an enum lang_role value); the text color for the role normal. */
uint8_t
windraw_role_color(unsigned int role);


/* The glyph shown for a character of the text. */
uint32_t
windraw_glyph(uint32_t code, int valid);


/* The title of a window as drawn, for tests and the dump of the screen. */
void
windraw_title(const struct windows *windows, const struct window *window,
              char *text, size_t size);

#endif
