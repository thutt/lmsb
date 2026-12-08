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

#include "boxdraw.h"

#include "conv.h"

#include <stddef.h>

/* The style of an arm of a line character. */
#define NONE 0
#define HEAVY 2
#define DOUBLE 3

/* The arms of a character: left, right, up and down. */
struct arms {
    uint32_t ch;
    unsigned char left;
    unsigned char right;
    unsigned char up;
    unsigned char down;
};

static const struct arms arm_table[] = {
    /* Light lines, and the dashed lines drawn as solid ones. */
    {0x2500, 1, 1, 0, 0}, {0x2502, 0, 0, 1, 1}, {0x2504, 1, 1, 0, 0},
    {0x2506, 0, 0, 1, 1}, {0x2508, 1, 1, 0, 0}, {0x250a, 0, 0, 1, 1},
    {0x254c, 1, 1, 0, 0}, {0x254e, 0, 0, 1, 1}, {0x250c, 0, 1, 0, 1},
    {0x2510, 1, 0, 0, 1}, {0x2514, 0, 1, 1, 0}, {0x2518, 1, 0, 1, 0},
    {0x251c, 0, 1, 1, 1}, {0x2524, 1, 0, 1, 1}, {0x252c, 1, 1, 0, 1},
    {0x2534, 1, 1, 1, 0}, {0x253c, 1, 1, 1, 1},
    /* Heavy lines. */
    {0x2501, 2, 2, 0, 0}, {0x2503, 0, 0, 2, 2}, {0x2505, 2, 2, 0, 0},
    {0x2507, 0, 0, 2, 2}, {0x2509, 2, 2, 0, 0}, {0x250b, 0, 0, 2, 2},
    {0x254d, 2, 2, 0, 0}, {0x254f, 0, 0, 2, 2}, {0x250f, 0, 2, 0, 2},
    {0x2513, 2, 0, 0, 2}, {0x2517, 0, 2, 2, 0}, {0x251b, 2, 0, 2, 0},
    {0x2523, 0, 2, 2, 2}, {0x252b, 2, 0, 2, 2}, {0x2533, 2, 2, 0, 2},
    {0x253b, 2, 2, 2, 0}, {0x254b, 2, 2, 2, 2},
    /* Double lines. */
    {0x2550, 3, 3, 0, 0}, {0x2551, 0, 0, 3, 3}, {0x2554, 0, 3, 0, 3},
    {0x2557, 3, 0, 0, 3}, {0x255a, 0, 3, 3, 0}, {0x255d, 3, 0, 3, 0},
    {0x2560, 0, 3, 3, 3}, {0x2563, 3, 0, 3, 3}, {0x2566, 3, 3, 0, 3},
    {0x2569, 3, 3, 3, 0}, {0x256c, 3, 3, 3, 3},
    /* Single lines with double lines. */
    {0x2552, 0, 3, 0, 1}, {0x2553, 0, 1, 0, 3}, {0x2555, 3, 0, 0, 1},
    {0x2556, 1, 0, 0, 3}, {0x2558, 0, 3, 1, 0}, {0x2559, 0, 1, 3, 0},
    {0x255b, 3, 0, 1, 0}, {0x255c, 1, 0, 3, 0}, {0x255e, 0, 3, 1, 1},
    {0x255f, 0, 1, 3, 3}, {0x2561, 3, 0, 1, 1}, {0x2562, 1, 0, 3, 3},
    {0x2564, 3, 3, 0, 1}, {0x2565, 1, 1, 0, 3}, {0x2567, 3, 3, 1, 0},
    {0x2568, 1, 1, 3, 0}, {0x256a, 3, 3, 1, 1}, {0x256b, 1, 1, 3, 3},
    /* Rounded corners, drawn square. */
    {0x256d, 0, 1, 0, 1}, {0x256e, 1, 0, 0, 1}, {0x256f, 1, 0, 1, 0},
    {0x2570, 0, 1, 1, 0}
};

struct geometry {
    box_fill_function fill;
    void *context;
    int width;
    int height;
    int thin;
};


static int
maximum(int a, int b)
{
    return a > b ? a : b;
}


static void
rectangle(const struct geometry *g, int x0, int y0, int x1, int y1)
{
    x0 = maximum(x0, 0);
    y0 = maximum(y0, 0);
    x1 = x1 > g->width ? g->width : x1;
    y1 = y1 > g->height ? g->height : y1;
    if (x1 > x0 && y1 > y0) {
        g->fill(g->context, x0, y0, x1 - x0, y1 - y0, 100);
    }
}


/* The thickness of a line of the given style. */
static int
thickness(const struct geometry *g, int style)
{
    return style == HEAVY ? g->thin * 2 : g->thin;
}


/* The offset of the outer line of a double line, and zero for the others. */
static int
spread(const struct geometry *g, int style)
{
    return style == DOUBLE ? g->thin : 0;
}


static int
present(int style)
{
    return style != NONE;
}


/*
 * Draw the lines of one arm.  An arm has one line, or two when it is double.
 * The arms along the other axis decide where each line stops: a line goes
 * on to the track of the other axis on its own side if there is an arm
 * there, and to the far track if there is not, as the corners of double
 * lines need.
 *
 * "horizontal" says that the arm lies along the horizontal axis.  "toward"
 * is minus one for the left or up arm, which come from the low side, and one
 * for the right or down arm.  "before" and "after" are the arms of the other
 * axis on the low and the high side.
 */
static void
draw_arm(const struct geometry *g, int horizontal, int toward, int style,
         int before, int after)
{
    int length = horizontal ? g->width : g->height;
    int across = horizontal ? g->height : g->width;
    int centre = length / 2;
    int middle = across / 2;
    int other = maximum(before, after);
    int own_thick = thickness(g, style);
    int own_spread = spread(g, style);
    int other_thick = thickness(g, other);
    int other_spread = spread(g, other);
    int lines = style == DOUBLE ? 2 : 1;
    int line;

    for (line = 0; line < lines; line++) {
        int side = lines == 2 ? (line == 0 ? -1 : 1) : 0;
        int position = middle + side * own_spread;
        int near_track = centre + toward * other_spread;
        int far_track = centre - toward * other_spread;
        int track;
        int start;
        int end;

        if (present(before) == 0 && present(after) == 0) {
            track = centre;
        } else if (side == 0) {
            track = (present(before) != 0 && present(after) != 0) ? near_track :
                far_track;
        } else if ((side < 0 && present(before) != 0) ||
                   (side > 0 && present(after) != 0)) {
            track = near_track;
        } else {
            track = far_track;
        }

        if (toward < 0) {
            start = 0;
            if (present(other) == 0) {
                end = centre + own_thick - own_thick / 2;
            } else {
                end = track + other_thick - other_thick / 2;
            }
        } else {
            end = length;
            if (present(other) == 0) {
                start = centre - own_thick / 2;
            } else {
                start = track - other_thick / 2;
            }
        }

        if (horizontal) {
            rectangle(g, start, position - own_thick / 2, end,
                      position - own_thick / 2 + own_thick);
        } else {
            rectangle(g, position - own_thick / 2, start,
                      position - own_thick / 2 + own_thick, end);
        }
    }
}


static void
draw_lines(const struct geometry *g, const struct arms *a)
{
    if (present(a->left) != 0) {
        draw_arm(g, 1, -1, a->left, a->up, a->down);
    }
    if (present(a->right) != 0) {
        draw_arm(g, 1, 1, a->right, a->up, a->down);
    }
    if (present(a->up) != 0) {
        draw_arm(g, 0, -1, a->up, a->left, a->right);
    }
    if (present(a->down) != 0) {
        draw_arm(g, 0, 1, a->down, a->left, a->right);
    }
}


/* Draw a block character, or return zero if ch is not one. */
static int
draw_block(const struct geometry *g, uint32_t ch)
{
    int w = g->width;
    int h = g->height;
    int half_w = w / 2;
    int half_h = h / 2;
    int index = conv_int(ch);

    if (ch == 0x2580) {
        rectangle(g, 0, 0, w, half_h);
    } else if (ch >= 0x2581 && ch <= 0x2588) {
        rectangle(g, 0, h - h * (index - 0x2580) / 8, w, h);
    } else if (ch >= 0x2589 && ch <= 0x258f) {
        rectangle(g, 0, 0, w * (0x2590 - index) / 8, h);
    } else if (ch == 0x2590) {
        rectangle(g, half_w, 0, w, h);
    } else if (ch >= 0x2591 && ch <= 0x2593) {
        g->fill(g->context, 0, 0, w, h, 25 * (index - 0x2590));
    } else if (ch == 0x2594) {
        rectangle(g, 0, 0, w, maximum(1, h / 8));
    } else if (ch == 0x2595) {
        rectangle(g, w - maximum(1, w / 8), 0, w, h);
    } else if (ch >= 0x2596 && ch <= 0x259f) {
        /* Quadrants: 1 upper left, 2 upper right, 4 lower left and 8 lower
         * right. */
        static const unsigned char quadrants[10] = {
            4, 8, 1, 13, 9, 7, 11, 2, 6, 14
        };
        unsigned int mask = quadrants[ch - 0x2596];

        if ((mask & 1u) != 0) {
            rectangle(g, 0, 0, half_w, half_h);
        }
        if ((mask & 2u) != 0) {
            rectangle(g, half_w, 0, w, half_h);
        }
        if ((mask & 4u) != 0) {
            rectangle(g, 0, half_h, half_w, h);
        }
        if ((mask & 8u) != 0) {
            rectangle(g, half_w, half_h, w, h);
        }
    } else {
        return 0;
    }

    return 1;
}


/* Draw a triangle which points up or down, with its base at the bottom or at
 * the top, in the middle of the cell.  The base is three quarters of the width
 * of the cell and the triangle is half of the height of the cell. */
static void
draw_triangle(const struct geometry *g, int points_up)
{
    int top = g->height / 4;
    int rows = g->height / 2;
    int base = g->width - g->width / 4;
    int row;

    for (row = 0; row < rows; row++) {
        int step = points_up != 0 ? row : rows - 1 - row;
        int length = rows > 1 ? 1 + (base - 1) * step / (rows - 1) : base;
        int left = (g->width - length) / 2;

        rectangle(g, left, top + row, left + length, top + row + 1);
    }
}


/* Draw a character outside the range of the box characters which lmsb draws
 * itself because fonts differ in having it (docs/DISPLAY-CHARS.txt), or return
 * zero if ch is not one. */
static int
draw_symbol(const struct geometry *g, uint32_t ch)
{
    if (ch == 0x25b2) {
        draw_triangle(g, 1);
    } else if (ch == 0x25bc) {
        draw_triangle(g, 0);
    } else if (ch == 0xfffd) {
        g->fill(g->context, 0, 0, g->width, g->height, 50);
    } else {
        return 0;
    }

    return 1;
}


int
box_draw(box_fill_function fill, void *context, uint32_t ch, int cell_width,
         int cell_height)
{
    struct geometry g;
    size_t i;

    g.fill = fill;
    g.context = context;
    g.width = cell_width;
    g.height = cell_height;
    g.thin = maximum(1, cell_height / 14);

    if (ch < 0x2500 || ch > 0x259f) {
        return draw_symbol(&g, ch);
    }
    for (i = 0; i < sizeof arm_table / sizeof arm_table[0]; i++) {
        if (arm_table[i].ch == ch) {
            draw_lines(&g, &arm_table[i]);

            return 1;
        }
    }

    return draw_block(&g, ch);
}
