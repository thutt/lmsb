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
 * The measures of the colors of the language roles after the command Color.
 * The roles comment, string, keyword, number, character and preprocessor are
 * drawn over the background of the text, so each needs a DOS color (0 to 15)
 * which can be read on that background.  The choice of the color of each role
 * is made by the macro module rolepick (macros/rolepick.cb), which asks these
 * measures.  The measures are in C because the drawing uses them for each
 * cell (the ratio, in src/termwin.c and src/layer.c).
 *
 * A DOS color is light when it is 7 (white, the light grey of the PC) or 9 to
 * 15, and dark when it is 0 to 6 or 8.  A color has enough contrast with the
 * background when the two differ and one is light and the other dark.
 */

#ifndef ROLEPICK_H
#define ROLEPICK_H

#include "screen.h"

#define ROLEPICK_COUNT 6

/* The index of each role in the lists of the macro module and in
 * rolepick_name, in the order in which the roles choose. */
enum rolepick_role {
    ROLEPICK_COMMENT,
    ROLEPICK_STRING,
    ROLEPICK_KEYWORD,
    ROLEPICK_NUMBER,
    ROLEPICK_CHARACTER,
    ROLEPICK_PREPROCESSOR
};


/* Nonzero if the DOS color (0 to 15) is light. */
int
rolepick_is_light(int color);


/* Nonzero if a color can be read on a background: the two differ and one is
 * light and the other dark. */
int
rolepick_contrast(int color, int background);


/*
 * The ratio of contrast of two colors, from 1 (the same) to 21 (black on
 * white): (L1 + 0.05) / (L2 + 0.05), with L1 the greater of the two
 * luminances.  The luminance is 0.2126 R + 0.7152 G + 0.0722 B for channels
 * R, G and B between 0 and 1, each the square of its value divided by 255
 * (the square stands for the curve of the display, so that no mathematics
 * library is needed).
 */
double
rolepick_ratio(const struct rgb *first, const struct rgb *second);


/* The name of a role as the scheme files write it ("comment"). */
const char *
rolepick_name(int role);

#endif
