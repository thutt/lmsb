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
 * The names of colors of the X Window System (the file rgb.txt), such as
 * salmon or lightsalmon, which a color of lmsb may be written with as
 * "X11::salmon" (docs/CONFIG-FORMAT.txt).  A name is in lower case without
 * blanks.  The table is src/x11colors.c, made by scripts/mkx11colors.py.
 */

#ifndef X11COLORS_H
#define X11COLORS_H

#include "screen.h"

/* The longest name of the table, with the NUL, and room to spare. */
#define X11_NAME_MAX 40

struct x11_color {
    const char *name;           /* Lower case, no blanks. */
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    uint8_t shown;              /* One for the name which lmsb shows. */
};

/* The table, sorted by name, and its length. */
extern const struct x11_color x11_colors[];
extern const unsigned x11_color_count;


/*
 * The color of a name (any case; no blanks).  Returns nonzero when X11 has no
 * such name.
 */
int
x11_color_find(const char *name, struct rgb *color);


/*
 * The name which lmsb shows for a color, or NULL when X11 gives the color no
 * name.  Of several names for one color the shortest is shown ("red", not
 * "red1").
 */
const char *
x11_color_name(const struct rgb *color);


#endif
