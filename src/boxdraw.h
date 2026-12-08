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
 * lmsb draws the lines, boxes, blocks and shading of Unicode (U+2500 to U+259F)
 * itself, so that lines join in every font.  This module works out which
 * rectangles make up a character.  A front end supplies the function which
 * fills a rectangle.  Three more characters are drawn here because fonts differ
 * in having them: the triangles U+25B2 and U+25BC of the scroll bar, and the
 * replacement character U+FFFD (a half shaded cell).  See DISPLAY-CHARS.txt.
  */

#ifndef BOXDRAW_H
#define BOXDRAW_H

#include <stdint.h>

/* Fill the rectangle with the foreground colour mixed with the background
 * colour: percent is 100 for the foreground only, and 0 for the background
 * only.  The rectangle lies inside the cell, at the given offset. */
typedef void (*box_fill_function)(void *context, int x, int y, int width,
                                  int height, int percent);


/* Draw the character in a cell of the given size.  Returns nonzero if the
 * character is one that this module draws, and zero if the font must supply
 * it. */
int
box_draw(box_fill_function fill, void *context, uint32_t ch, int cell_width,
         int cell_height);

#endif
