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
 * Colors which are put over the cells that windraw.c has drawn: the
 * background color of a window (window_color), the marked block and the
 * match of the last search.  They are passes of their own so that the drawing
 * of the text of a window (windraw.c) does not need to know them.
 *
 * Window colors.  A window whose color is a number from 0 to 7 has that DOS
 * color, the palette number of the same value, as the background of every
 * text cell which has the background of the text (the role text or one of the
 * roles of a language: comment, string and the like); cells of other roles
 * (the cursor, the block, the match) keep theirs.  A window with no color
 * (a negative number) is not changed, so it has the background of the scheme.
 *
 * Marked block.  The cells of the block of the current buffer have the colors
 * of the role block, in every window which shows the buffer.  The cell of the
 * cursor keeps the colors of the cursor.
 *
 * Match.  After a search which found something, the characters of the match
 * have the colors of the role match, in the current window, as long as the
 * cursor is at the start of the match; the first key which moves it ends the
 * show.  The match wins over the block.
 */

#ifndef COLORDRAW_H
#define COLORDRAW_H

#include "colors.h"
#include "editor.h"
#include "screen.h"
#include "window.h"

/* Give the windows which have a color their background. */
void
colordraw_windows(const struct windows *windows, struct screen *screen);


/* Draw the block and the match.  Call after windraw_draw. */
void
colordraw_marks(struct editor *editor, struct screen *screen);


/*
 * Never draw a language role (comment, string, keyword, number, character,
 * preprocessor) in a color which is the color of the background of its cell:
 * such a cell has the foreground of the role text instead (the text color).
 * The colors are compared as the scheme gives them, so the passes which
 * change the background (window colors, the scheme) are taken into account.
 * Call after all the passes which change colors, before colors_style_screen.
 */
void
colordraw_fix_roles(const struct color_scheme *scheme, struct screen *screen);


/* Nonzero if a role is the role of the text of a window: the role text, a
 * role of a language, the scroll bar, or a role of the pool which has the
 * background of the text. */
int
colordraw_is_text_role(unsigned int role);

#endif
