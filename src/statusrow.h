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
 * The status row, the last row of the window: the name of the file of the
 * current buffer with a star when it has changes and a percent sign before
 * it when the buffer is read only, the message of the message
 * line (prompt.h) and the position "Line: N  Col: N" at the right end.  A
 * message which is an error is marked with a bang in the first column and is
 * drawn in the colors of the role error; any other message has the colors
 * of the role message.  A message which does not fit is cut at the place
 * where the position starts, always at a whole UTF-8 character.  The module
 * needs no display, so it is tested alone.
 */

#ifndef STATUSROW_H
#define STATUSROW_H

#include "prompt.h"
#include "screen.h"

#include <stddef.h>


/* The bits of the state of the buffer which the status row shows.  Zero
 * is a buffer with no change which can be changed; 1 (the old meaning of the
 * argument) is a buffer with changes. */
#define STATUS_MODIFIED 1
#define STATUS_READ_ONLY 2
#define STATUS_OVERWRITE 4


/*
 * Draw the status row into the given row of the screen.  "state" is made of
 * STATUS_MODIFIED (a star after the name) and STATUS_READ_ONLY (a percent
 * sign before it); STATUS_OVERWRITE puts "Ovr" before the position, the mark
 * of the overwrite mode.  "line" and "column" count from one.  The message
 * may be NULL.
 */
void
statusrow_draw(struct screen *screen, int row, const char *name, int state,
               size_t line, size_t column, const struct message_line *message);


/* The number of cells which the text of the position (without the mark of
 * the overwrite mode) takes at the right end
 * of the row, with the blank on its left; it is the room which the name and
 * the message must leave. */
int
statusrow_position_width(size_t line, size_t column);

#endif
