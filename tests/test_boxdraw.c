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
 * Unit test of the drawing of lines and blocks.  The rectangles which the
 * drawing code asks for are painted into a small picture of a cell, so that
 * the shapes can be checked.
  */

#include "boxdraw.h"
#include "check.h"

#define WIDTH 12
#define HEIGHT 24
#define LARGE_WIDTH 28
#define LARGE_HEIGHT 56
#define MAXIMUM_WIDTH 28
#define MAXIMUM_HEIGHT 56

/* The lengths of the rows of the up triangle in a cell of 12 by 24. */
static const int triangle_rows[12] = { 1, 1, 2, 3, 3, 4, 5, 6, 6, 7, 8, 9 };

struct picture {
    int pixel[MAXIMUM_HEIGHT][MAXIMUM_WIDTH];
};


static void
paint(void *context, int x, int y, int width, int height, int percent)
{
    struct picture *picture = context;
    int i;
    int j;

    CHECK(x >= 0 && y >= 0 && x + width <= MAXIMUM_WIDTH &&
          y + height <= MAXIMUM_HEIGHT);
    for (j = y; j < y + height && j < MAXIMUM_HEIGHT; j++) {
        for (i = x; i < x + width && i < MAXIMUM_WIDTH; i++) {
            picture->pixel[j][i] = percent;
        }
    }
}


static int
draw_sized(struct picture *picture, uint32_t ch, int width, int height)
{
    int j;
    int i;

    for (j = 0; j < MAXIMUM_HEIGHT; j++) {
        for (i = 0; i < MAXIMUM_WIDTH; i++) {
            picture->pixel[j][i] = 0;
        }
    }

    return box_draw(paint, picture, ch, width, height);
}


static int
draw(struct picture *picture, uint32_t ch)
{
    return draw_sized(picture, ch, WIDTH, HEIGHT);
}


/* The number of pixels which are on in a row or column. */
static int
row_count(const struct picture *p, int row)
{
    int i;
    int count = 0;

    for (i = 0; i < MAXIMUM_WIDTH; i++) {
        count += p->pixel[row][i] != 0;
    }

    return count;
}


static int
column_count(const struct picture *p, int column)
{
    int j;
    int count = 0;

    for (j = 0; j < MAXIMUM_HEIGHT; j++) {
        count += p->pixel[j][column] != 0;
    }

    return count;
}


int
main(void)
{
    struct picture p;
    uint32_t ch;
    int j;

    /* Characters of the font are not drawn. */
    CHECK(draw(&p, 'A') == 0);
    CHECK(draw(&p, 0x263a) == 0);

    /* A horizontal line reaches both edges of the cell, and a vertical line
     * reaches the top and the bottom, so that neighbours join. */
    CHECK(draw(&p, 0x2500) == 1);
    CHECK(p.pixel[HEIGHT / 2][0] != 0 && p.pixel[HEIGHT / 2][WIDTH - 1] != 0);
    CHECK(draw(&p, 0x2502) == 1);
    CHECK(p.pixel[0][WIDTH / 2] != 0 && p.pixel[HEIGHT - 1][WIDTH / 2] != 0);

    /* The two lines of a double line are apart. */
    CHECK(draw(&p, 0x2550) == 1);
    CHECK(p.pixel[HEIGHT / 2][3] == 0);
    CHECK(row_count(&p, HEIGHT / 2 - 1) == WIDTH ||
          row_count(&p, HEIGHT / 2 - 2) == WIDTH);

    /* A double corner has an outer and an inner angle. */
    CHECK(draw(&p, 0x2554) == 1);
    CHECK(p.pixel[HEIGHT - 1][WIDTH / 2 - 1] != 0);
    CHECK(p.pixel[HEIGHT - 1][WIDTH / 2 + 1] != 0);
    CHECK(p.pixel[0][0] == 0 && p.pixel[0][WIDTH - 1] == 0);

    /*
     * The shapes of double lines.  In a cell 12 pixels wide and 24 high the
     * lines are one pixel thick, and the two lines of a double line are at
     * 5 and 7 across, and at 11 and 13 down.
     */

    /* A line is thicker in a larger cell: one pixel for each 14 rows. */
    CHECK(draw_sized(&p, 0x2500, LARGE_WIDTH, LARGE_HEIGHT) == 1);
    CHECK(row_count(&p, LARGE_HEIGHT / 2 - 3) == 0);
    CHECK(row_count(&p, LARGE_HEIGHT / 2 - 2) == LARGE_WIDTH);
    CHECK(row_count(&p, LARGE_HEIGHT / 2 + 1) == LARGE_WIDTH);
    CHECK(row_count(&p, LARGE_HEIGHT / 2 + 2) == 0);
    CHECK(draw_sized(&p, 0x2502, LARGE_WIDTH, LARGE_HEIGHT) == 1);
    CHECK(column_count(&p, LARGE_WIDTH / 2 - 2) == LARGE_HEIGHT);
    CHECK(column_count(&p, LARGE_WIDTH / 2 + 1) == LARGE_HEIGHT);
    CHECK(column_count(&p, LARGE_WIDTH / 2 - 3) == 0);
    CHECK(column_count(&p, LARGE_WIDTH / 2 + 2) == 0);

    /* The corner: the outer lines meet, and the inner lines meet. */
    CHECK(draw(&p, 0x2554) == 1);
    CHECK(p.pixel[11][5] != 0 && p.pixel[11][11] != 0);
    CHECK(p.pixel[11][4] == 0);
    CHECK(p.pixel[12][5] != 0 && p.pixel[13][5] != 0);
    CHECK(p.pixel[13][7] != 0 && p.pixel[13][11] != 0);
    CHECK(p.pixel[13][6] == 0 && p.pixel[13][5] != 0);
    CHECK(p.pixel[12][7] == 0 && p.pixel[12][6] == 0);
    CHECK(p.pixel[23][7] != 0 && p.pixel[23][5] != 0);
    CHECK(p.pixel[11][7] != 0);

    /* The cross: the middle is empty, and each line stops at the next. */
    CHECK(draw(&p, 0x256c) == 1);
    CHECK(p.pixel[12][6] == 0 && p.pixel[11][6] == 0 && p.pixel[13][6] == 0);
    CHECK(p.pixel[11][5] != 0 && p.pixel[11][7] != 0);
    CHECK(p.pixel[11][0] != 0 && p.pixel[11][11] != 0);
    CHECK(p.pixel[10][5] != 0 && p.pixel[14][7] != 0);
    CHECK(p.pixel[12][5] == 0 && p.pixel[12][7] == 0);

    /* The tee which opens to the right: the left side is one line. */
    CHECK(draw(&p, 0x2560) == 1);
    CHECK(p.pixel[12][5] != 0 && p.pixel[8][5] != 0 && p.pixel[16][5] != 0);
    CHECK(p.pixel[12][7] == 0 && p.pixel[8][7] != 0 && p.pixel[16][7] != 0);
    CHECK(p.pixel[11][11] != 0 && p.pixel[13][11] != 0);
    CHECK(p.pixel[11][3] == 0 && p.pixel[13][3] == 0);

    /* The tee which opens downwards: the bottom line goes across. */
    CHECK(draw(&p, 0x2569) == 1);
    CHECK(p.pixel[13][0] != 0 && p.pixel[13][6] != 0 && p.pixel[13][11] != 0);
    CHECK(p.pixel[11][6] == 0 && p.pixel[11][5] != 0 && p.pixel[11][7] != 0);
    CHECK(p.pixel[20][5] == 0);

    /* A single line on a double line: the stem reaches the far line. */
    CHECK(draw(&p, 0x2552) == 1);
    CHECK(p.pixel[11][6] != 0 && p.pixel[13][6] != 0);
    CHECK(p.pixel[23][6] != 0 && p.pixel[11][11] != 0);
    CHECK(p.pixel[11][5] == 0);

    /* Every box character of the DOS set is drawn. */
    for (ch = 0x2500; ch <= 0x257f; ch++) {
        draw(&p, ch);
    }
    CHECK(draw(&p, 0x253c) == 1);
    CHECK(draw(&p, 0x256c) == 1);
    CHECK(draw(&p, 0x2552) == 1);
    CHECK(draw(&p, 0x2568) == 1);

    /* Blocks: full, halves, and the shades, which are given in percent. */
    CHECK(draw(&p, 0x2588) == 1);
    CHECK(row_count(&p, 0) == WIDTH && row_count(&p, HEIGHT - 1) == WIDTH);
    CHECK(draw(&p, 0x2580) == 1);
    CHECK(row_count(&p, 0) == WIDTH && row_count(&p, HEIGHT - 1) == 0);
    CHECK(row_count(&p, HEIGHT / 2 - 1) == WIDTH);
    CHECK(row_count(&p, HEIGHT / 2) == 0);
    CHECK(draw(&p, 0x2584) == 1);
    CHECK(row_count(&p, 0) == 0 && row_count(&p, HEIGHT - 1) == WIDTH);
    CHECK(row_count(&p, HEIGHT / 2) == WIDTH);
    CHECK(row_count(&p, HEIGHT / 2 - 1) == 0);
    CHECK(draw(&p, 0x258c) == 1);
    CHECK(column_count(&p, 0) == HEIGHT && column_count(&p, WIDTH - 1) == 0);
    CHECK(column_count(&p, WIDTH / 2 - 1) == HEIGHT);
    CHECK(column_count(&p, WIDTH / 2) == 0);
    CHECK(draw(&p, 0x2590) == 1);
    CHECK(column_count(&p, 0) == 0 && column_count(&p, WIDTH - 1) == HEIGHT);
    CHECK(column_count(&p, WIDTH / 2) == HEIGHT);
    CHECK(column_count(&p, WIDTH / 2 - 1) == 0);
    CHECK(draw(&p, 0x2591) == 1 && p.pixel[3][3] == 25);
    CHECK(draw(&p, 0x2592) == 1 && p.pixel[3][3] == 50);
    CHECK(draw(&p, 0x2593) == 1 && p.pixel[3][3] == 75);

    /* The triangles of the scroll bar and the replacement character are drawn
     * by lmsb, so that no font is needed.  The up triangle is narrow at the
     * top and wide at the bottom, symmetric, inside the cell, and the down
     * triangle is the same upside down. */
    CHECK(draw(&p, 0x25b2) == 1);
    CHECK(row_count(&p, 0) == 0 && row_count(&p, HEIGHT - 1) == 0);
    CHECK(row_count(&p, HEIGHT / 4) == 1);
    CHECK(row_count(&p, HEIGHT / 4 + HEIGHT / 2 - 1) == WIDTH - WIDTH / 4);
    CHECK(column_count(&p, 0) == 0 && column_count(&p, WIDTH - 1) == 0);
    for (j = HEIGHT / 4; j < HEIGHT / 4 + HEIGHT / 2 - 1; j++) {
        CHECK(row_count(&p, j) <= row_count(&p, j + 1));
        CHECK(p.pixel[j][WIDTH / 2] != 0 || p.pixel[j][WIDTH / 2 - 1] != 0);
    }
    CHECK(p.pixel[HEIGHT / 4 + 3][WIDTH / 2 - 4] == 0);

    /* In a cell of 12 by 24 the triangle has 12 rows, from the sixth, and the
     * rows have these lengths, each centred. */
    for (j = 0; j < 12; j++) {
        int length = triangle_rows[j];
        int left = (WIDTH - length) / 2;

        CHECK(row_count(&p, HEIGHT / 4 + j) == length);
        CHECK(p.pixel[HEIGHT / 4 + j][left] != 0);
        CHECK(p.pixel[HEIGHT / 4 + j][left + length - 1] != 0);
        CHECK(left == 0 || p.pixel[HEIGHT / 4 + j][left - 1] == 0);
        CHECK(p.pixel[HEIGHT / 4 + j][left + length] == 0);
    }
    CHECK(row_count(&p, HEIGHT / 4 - 1) == 0);
    CHECK(row_count(&p, HEIGHT / 4 + 12) == 0);
    CHECK(draw(&p, 0x25bc) == 1);
    for (j = 0; j < 12; j++) {
        CHECK(row_count(&p, HEIGHT / 4 + j) == triangle_rows[11 - j]);
    }
    CHECK(row_count(&p, HEIGHT / 4 - 1) == 0);
    CHECK(row_count(&p, HEIGHT / 4 + 12) == 0);

    /* A cell five rows high gives a triangle of two rows: a point and the
     * base. */
    CHECK(draw_sized(&p, 0x25b2, WIDTH, 5) == 1);
    CHECK(row_count(&p, 0) == 0 && row_count(&p, 1) == 1);
    CHECK(row_count(&p, 2) == WIDTH - WIDTH / 4 && row_count(&p, 3) == 0);
    CHECK(draw(&p, 0x25bc) == 1);
    CHECK(row_count(&p, 0) == 0 && row_count(&p, HEIGHT - 1) == 0);
    CHECK(row_count(&p, HEIGHT / 4) == WIDTH - WIDTH / 4);
    CHECK(row_count(&p, HEIGHT / 4 + HEIGHT / 2 - 1) == 1);
    for (j = HEIGHT / 4; j < HEIGHT / 4 + HEIGHT / 2 - 1; j++) {
        CHECK(row_count(&p, j) >= row_count(&p, j + 1));
    }
    CHECK(draw_sized(&p, 0x25b2, 1, 2) == 1);
    CHECK(draw_sized(&p, 0x25bc, LARGE_WIDTH, LARGE_HEIGHT) == 1);
    CHECK(row_count(&p, LARGE_HEIGHT / 4) == LARGE_WIDTH - LARGE_WIDTH / 4);
    CHECK(draw(&p, 0xfffd) == 1);
    CHECK(p.pixel[0][0] == 50 && p.pixel[HEIGHT - 1][WIDTH - 1] == 50);
    CHECK(row_count(&p, HEIGHT / 2) == WIDTH);

    /* Other characters outside the range are left to the font. */
    CHECK(draw(&p, 0x25b3) == 0);
    CHECK(draw(&p, 0x25b1) == 0);
    CHECK(draw(&p, 0x25bd) == 0);
    CHECK(draw(&p, 0xfffc) == 0);
    CHECK(draw(&p, 0xfffe) == 0);
    CHECK(draw(&p, 0x24ff) == 0);
    CHECK(draw(&p, 0x25a0) == 0);
    CHECK(draw(&p, 0x259f) == 1);
    CHECK(draw(&p, 0x2500) == 1);

    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
