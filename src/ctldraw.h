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
 * The look of the controls (worklist C94), apart from X so that it can be
 * tested with a raster of pixels.  A front end paints what this module works
 * out: for each control of the screen (screen.h) the rectangles and the
 * colors, in the colors of the palette, which come from the roles of the
 * color scheme (colors.h).  The cells of the control are drawn first, by the
 * front end, with the face and the label already in them; this module paints
 * over them what makes a control (the edges, the bevel, the ring of the
 * default button, the dotted mark of the focus, the box of a check box, the
 * arrows and the thumb of a bar, the cursor of the color grid).
 *
 * The design takes what is common to Motif, Windows 2000, GTK 2 and the
 * Macintosh of OS 9: a face a little lighter than the surface under it, a
 * light edge on top and at the left and a shaded edge below and at the right
 * (the button looks raised), the same turned round while it is pressed (it
 * looks sunk), a one pixel dark outline with the corners cut so that the
 * button looks a little round, a heavier outline in the accent color for the
 * default button (Windows and Mac OS X), a face in the accent color with a
 * dotted line at each end for the button with the focus, and a label in
 * the color which reads best on the face.  Docs: docs/CONTROLS.txt.
 */

#ifndef CTLDRAW_H
#define CTLDRAW_H

#include "screen.h"

/* Fill a rectangle of pixels with a color. */
typedef void (*ctl_rect_function)(void *context, int x, int y, int width,
                                  int height, const struct rgb *color);

/* Paint one control with the colors of the roles.  The cells are cell_width
 * by cell_height pixels. */
void
ctldraw_control(ctl_rect_function rect, void *context,
                const struct screen_colors *colors, const struct screen *screen,
                const struct screen_control *control, int cell_width,
                int cell_height);


/* The pixels which a control covers (the rectangle to draw again). */
void
ctldraw_bounds(const struct screen_control *control, int cell_width,
               int cell_height, int *x, int *y, int *width, int *height);

#endif
