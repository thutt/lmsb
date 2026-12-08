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
 * The colors of the language roles after the command Color.  The roles
 * comment, string, keyword, number, character and preprocessor are drawn over
 * the background of the text, so each needs a DOS color (0 to 15) which can
 * be read on that background and which is not the color of the text or of
 * another role.  This code makes the choice from a list of preferred colors
 * for each role.  It knows nothing of the scheme or the display, so that every
 * pair of background and text color can be tested.
 *
 * A DOS color is light when it is 7 (white, the light grey of the PC) or 9 to
 * 15, and dark when it is 0 to 6 or 8.  A color has enough contrast with the
 * background when the two differ and one is light and the other dark.
 */

#ifndef ROLEPICK_H
#define ROLEPICK_H

#include "screen.h"

#define ROLEPICK_COUNT 6

/* The index of each role in the result of rolepick_choose, in the order in
 * which the roles choose (a role never takes a color of an earlier one). */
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


/*
 * Choose a color for each of the six roles for this background and text
 * color (both 0 to 15).  Each chosen color differs from the background, from
 * the text and from the colors chosen before it, and has enough contrast with
 * the background.  Returns zero, or nonzero (and nothing is chosen) when the
 * background or the text is not a DOS color.
 */
int
rolepick_choose(int background, int text, int chosen[ROLEPICK_COUNT]);

#endif
