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
 * The measures of the colors of the language roles, which the choice of the
 * roles needs and the drawing uses.  See rolepick.h.  The choice itself is
 * in the macro module rolepick.
 */

#include "rolepick.h"

/* The names of the roles, in the order of enum rolepick_role. */
static const char *const names[ROLEPICK_COUNT] = {
    "comment", "string", "keyword", "number", "character", "preprocessor"
};


int
rolepick_is_light(int color)
{
    return color == 7 || (color >= 9 && color <= 15);
}


int
rolepick_contrast(int color, int background)
{
    return color != background &&
        rolepick_is_light(color) != rolepick_is_light(background);
}


/* The luminance of a color, from 0 to 1. */
static double
luminance(const struct rgb *color)
{
    double red = color->red / 255.0;
    double green = color->green / 255.0;
    double blue = color->blue / 255.0;

    return 0.2126 * red * red + 0.7152 * green * green +
           0.0722 * blue * blue;
}


double
rolepick_ratio(const struct rgb *first, const struct rgb *second)
{
    double a = luminance(first);
    double b = luminance(second);

    if (a < b) {
        double swap = a;

        a = b;
        b = swap;
    }

    return (a + 0.05) / (b + 0.05);
}


const char *
rolepick_name(int role)
{
    if (role < 0 || role >= ROLEPICK_COUNT) {
        return "";
    }

    return names[role];
}
