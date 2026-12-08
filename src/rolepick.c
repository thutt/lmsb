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
 * The choice of the colors of the language roles.  See rolepick.h.
 */

#include "rolepick.h"

#define DOS_COLORS 16
#define PREFERRED_MAX 8

struct preference {
    const char *name;
    int colors[PREFERRED_MAX];  /* Preferred colors, ended by minus one. */
};

/* What each role likes, first choice first: comments are green or cyan,
 * strings brown or yellow, keywords bright cyan or bright white, numbers
 * bright magenta, characters bright green, the preprocessor magenta.  The
 * last colors of a list are dark ones, for a light background. */
static const struct preference preferences[ROLEPICK_COUNT] = {
    { "comment", { 2, 3, 10, 11, 6, 8, -1, -1 } },
    { "string", { 6, 14, 10, 11, 12, 4, -1, -1 } },
    { "keyword", { 11, 15, 14, 9, 1, 3, -1, -1 } },
    { "number", { 13, 12, 14, 15, 5, 4, -1, -1 } },
    { "character", { 10, 11, 14, 12, 2, 3, -1, -1 } },
    { "preprocessor", { 5, 13, 12, 9, 4, 1, -1, -1 } }
};

/* Tried after the preferred colors, in this order. */
static const int fallback[DOS_COLORS] = {
    15, 14, 11, 10, 13, 12, 9, 7, 6, 5, 4, 3, 2, 1, 0, 8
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

    return preferences[role].name;
}


/* Whether the color may be given to the role with the colors so far. */
static int
allowed(int color, int background, int text, const int *chosen, int count)
{
    int i;

    if (color == text || rolepick_contrast(color, background) == 0) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (chosen[i] == color) {
            return 0;
        }
    }

    return 1;
}


int
rolepick_choose(int background, int text, int chosen[ROLEPICK_COUNT])
{
    int role;

    if (background < 0 || background >= DOS_COLORS || text < 0 ||
        text >= DOS_COLORS) {
        return -1;
    }
    for (role = 0; role < ROLEPICK_COUNT; role++) {
        int pick = -1;
        int i;

        for (i = 0; i < PREFERRED_MAX && pick < 0 &&
                 preferences[role].colors[i] >= 0; i++) {
            if (allowed(preferences[role].colors[i], background, text,
                        chosen, role) != 0) {
                pick = preferences[role].colors[i];
            }
        }
        for (i = 0; i < DOS_COLORS && pick < 0; i++) {
            if (allowed(fallback[i], background, text, chosen, role) != 0) {
                pick = fallback[i];
            }
        }
        chosen[role] = pick;
    }

    return 0;
}
