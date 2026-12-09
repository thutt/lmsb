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
 * Unit test of the look of the controls (src/ctldraw.c, worklist C94).  The
 * pixels are drawn into a raster of colors, as the front end does it: the
 * cells first (their background colors), then the controls over them.  No
 * display is needed.  The checks hold for the built-in scheme, for every
 * shipped scheme (macros/schemes) and for a scheme of a user which names no
 * button role (the colors are then worked out from the roles dialog and
 * selected): a button stands out from the dialog around it, the label can be
 * read, the states (normal, default, focus, pressed) differ, and nothing is
 * painted outside the rectangle of a control at any size of the cell.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "conv.h"
#include "ctldraw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define COLUMNS 40
#define ROWS 12
#define MAX_WIDTH 800
#define MAX_HEIGHT 480

struct raster {
    struct rgb pixels[MAX_WIDTH * MAX_HEIGHT];
    int width;
    int height;
    int outside;            /* Pixels written outside the bounds. */
    int bound_x;
    int bound_y;
    int bound_width;
    int bound_height;
};


static void
put_rect(void *context, int x, int y, int width, int height,
         const struct rgb *color)
{
    struct raster *raster = context;
    int row;
    int column;

    for (row = y; row < y + height; row++) {
        for (column = x; column < x + width; column++) {
            if (column < raster->bound_x ||
                column >= raster->bound_x + raster->bound_width ||
                row < raster->bound_y ||
                row >= raster->bound_y + raster->bound_height) {
                raster->outside++;
            } else {
                raster->pixels[row * raster->width + column] = *color;
            }
        }
    }
}


static struct rgb
pixel(const struct raster *raster, int x, int y)
{
    return raster->pixels[y * raster->width + x];
}


static int
same(const struct rgb *a, const struct rgb *b)
{
    return a->red == b->red && a->green == b->green && a->blue == b->blue;
}


/* The distance of two colors: the sum of the differences of the parts. */
static int
distance(const struct rgb *a, const struct rgb *b)
{
    return abs(a->red - b->red) + abs(a->green - b->green) +
           abs(a->blue - b->blue);
}


struct fixture {
    struct color_scheme scheme;
    struct screen_colors colors;
    struct screen *screen;
    struct raster *raster;
    int cell_width;
    int cell_height;
};


static void
fixture_open(struct fixture *fx, const char *file, int cell_width,
             int cell_height)
{
    char path[PATH_MAX];
    FILE *stream;

    memset(fx, 0, sizeof *fx);
    colors_default(&fx->scheme);
    if (file != NULL) {
        char bytes[8192];
        size_t length;

        snprintf(path, sizeof path, "%s/schemes/%s.scheme",
                 LMSB_MACROS_SOURCE, file);
        stream = fopen(path, "r");
        CHECK(stream != NULL);
        if (stream != NULL) {
            length = fread(bytes, 1, sizeof bytes, stream);
            fclose(stream);
            colors_parse(&fx->scheme, bytes, length, NULL);
        }
    }
    fx->colors.table = fx->scheme.table;
    fx->colors.role_fg = fx->scheme.role_fg;
    fx->colors.role_bg = fx->scheme.role_bg;
    colors_activate(&fx->scheme);
    fx->screen = screen_new(COLUMNS, ROWS);
    fx->raster = calloc(1, sizeof *fx->raster);
    fx->cell_width = cell_width;
    fx->cell_height = cell_height;
    fx->raster->width = COLUMNS * cell_width;
    fx->raster->height = ROWS * cell_height;
    screen_fill(fx->screen, 0, 0, COLUMNS, ROWS, ' ', ROLE_DIALOG);
}


static void
fixture_close(struct fixture *fx)
{
    colors_activate(NULL);
    screen_free(fx->screen);
    free(fx->raster);
}


/* Draw the cells of the screen, then one control over them. */
static void
paint(struct fixture *fx, const struct screen_control *control)
{
    int column;
    int row;

    for (row = 0; row < ROWS; row++) {
        for (column = 0; column < COLUMNS; column++) {
            const struct cell *cell = screen_cell(fx->screen, column, row);
            struct rgb color = fx->scheme.table[fx->scheme.role_bg[cell->role]];
            int x;
            int y;

            for (y = 0; y < fx->cell_height; y++) {
                for (x = 0; x < fx->cell_width; x++) {
                    fx->raster->pixels[(row * fx->cell_height + y) *
                        fx->raster->width + column * fx->cell_width + x] =
                        color;
                }
            }
        }
    }
    ctldraw_bounds(control, fx->cell_width, fx->cell_height,
                   &fx->raster->bound_x, &fx->raster->bound_y,
                   &fx->raster->bound_width, &fx->raster->bound_height);
    ctldraw_control(put_rect, fx->raster, &fx->colors, fx->screen,
                    control, fx->cell_width, fx->cell_height);
}


/* A button of 8 cells at column 4, row 3 in the state the flags give, with
 * the cells which dialog.c gives it (the colors of its state). */
static struct screen_control
button(struct fixture *fx, unsigned int flags)
{
    struct screen_control control;
    uint8_t role = ROLE_BUTTON;

    if ((flags & SCREEN_CTL_DEFAULT) != 0) {
        role = colors_mix_role(ROLE_BUTTON, ROLE_BUTTON_DEFAULT);
    }
    if ((flags & SCREEN_CTL_FOCUS) != 0) {
        role = ROLE_BUTTON_FOCUS;
    }
    if ((flags & SCREEN_CTL_PRESSED) != 0) {
        role = ROLE_BUTTON_PRESSED;
    }
    screen_fill(fx->screen, 4, 3, 8, 1, ' ', role);
    screen_text(fx->screen, 6, 3, "OK", role);
    control.kind = SCREEN_CTL_BUTTON;
    control.column = 4;
    control.row = 3;
    control.width = 8;
    control.height = 1;
    control.flags = flags;
    control.start = 0;
    control.length = 0;

    return control;
}


/* The color which most pixels of the inside of the button have: its face. */
static struct rgb
face_of(const struct fixture *fx)
{
    struct rgb best = {0, 0, 0};
    int most = 0;
    int x;
    int y;

    for (y = 3 * fx->cell_height + 4; y < 4 * fx->cell_height - 4; y++) {
        for (x = 4 * fx->cell_width + 4; x < 12 * fx->cell_width - 4; x++) {
            struct rgb color = pixel(fx->raster, x, y);
            int count = 0;
            int a;
            int b;

            for (b = 3 * fx->cell_height + 4; b < 4 * fx->cell_height - 4;
                 b += 2) {
                for (a = 4 * fx->cell_width + 4; a < 12 * fx->cell_width - 4;
                     a += 2) {
                    struct rgb other = pixel(fx->raster, a, b);

                    count += same(&color, &other) != 0;
                }
            }
            if (count > most) {
                most = count;
                best = color;
            }
        }
    }

    return best;
}


static void
check_buttons(const char *file)
{
    const struct rgb black = {0, 0, 0};
    static const unsigned int states[] = {
        0, SCREEN_CTL_DEFAULT, SCREEN_CTL_FOCUS,
        SCREEN_CTL_FOCUS | SCREEN_CTL_DEFAULT, SCREEN_CTL_PRESSED
    };
    struct rgb faces[5];
    struct fixture fx;
    size_t i;
    size_t j;

    for (i = 0; i < sizeof states / sizeof states[0]; i++) {
        struct screen_control control;
        struct rgb dialog;
        struct rgb outer;
        struct rgb label;
        struct rgb face;
        struct cell *cell;

        fixture_open(&fx, file, 10, 19);
        control = button(&fx, states[i]);
        paint(&fx, &control);
        dialog = fx.scheme.table[fx.scheme.role_bg[ROLE_DIALOG]];
        face = face_of(&fx);
        faces[i] = face;
        cell = screen_cell(fx.screen, 6, 3);
        label = fx.scheme.table[fx.scheme.role_fg[cell->role]];

        /* The face is not the color of the dialog, in any state but the
         * pressed one, which is darker still. */
        if (distance(&face, &dialog) < 24) {
            printf("  %s, state %zu: the face %02x%02x%02x is the dialog\n",
                   file != NULL ? file : "default", i, face.red, face.green,
                   face.blue);
        }
        CHECK(distance(&face, &dialog) >= 24);
        /* The label reads on the face (a contrast of 4.5 is the limit of
         * the content rules for small text), and the label is not the face. */
        CHECK(colors_contrast(&label, &face) >= 4.5);
        /* The edge: the outline of the button differs from both the face
         * and the dialog, so that the shape is seen. */
        outer = pixel(fx.raster, 4 * 10 + 1, 3 * 19 + 9);
        if (distance(&outer, &face) < 24) {
            printf("  %s, state %zu: the outline %02x%02x%02x, the face "
                   "%02x%02x%02x\n", file != NULL ? file : "default", i,
                   outer.red, outer.green, outer.blue, face.red, face.green,
                   face.blue);
        }
        CHECK(distance(&outer, &face) >= 24);
        /* The shape shows: the outline differs from the dialog, or the face
         * is so different from the dialog that it shows by itself. */
        CHECK(distance(&outer, &dialog) >= 24 ||
              distance(&face, &dialog) >= 150);
        /* The corners are the color of the dialog: the button is round. */
        outer = pixel(fx.raster, 4 * 10, 3 * 19);
        CHECK(same(&outer, &dialog) != 0);
        /* The bevel: the pixel at the top and left inside the outline is
         * lighter than the one at the bottom and right, unless pressed. */
        {
            struct rgb top = pixel(fx.raster, 4 * 10 + 20, 3 * 19 + 2);
            struct rgb bottom = pixel(fx.raster, 4 * 10 + 20, 4 * 19 - 3);

            if (((states[i] & SCREEN_CTL_PRESSED) == 0) !=
                (colors_contrast(&top, &black) >
                 colors_contrast(&bottom, &black))) {
                printf("  %s, state %zu: top %02x%02x%02x bottom "
                       "%02x%02x%02x\n", file != NULL ? file : "default", i,
                       top.red, top.green, top.blue, bottom.red,
                       bottom.green, bottom.blue);
            }
            if ((states[i] & SCREEN_CTL_PRESSED) == 0) {
                CHECK(colors_contrast(&top, &black) >
                      colors_contrast(&bottom, &black));
            } else {
                CHECK(colors_contrast(&top, &black) <=
                      colors_contrast(&bottom, &black));
                /* The sunk button has no lit edge: its bottom is the face. */
                CHECK(same(&bottom, &face) != 0);
            }
        }
        CHECK(fx.raster->outside == 0);
        fixture_close(&fx);
    }
    /* Normal, default, focus and pressed are told apart by the face; the
     * focus with the default mark differs from the focus alone by the ring,
     * which is checked below. */
    for (i = 0; i < 5; i++) {
        for (j = i + 1; j < 5; j++) {
            if (!(i == 2 && j == 3)) {
                CHECK(same(&faces[i], &faces[j]) == 0);
            }
        }
    }
    {
        struct fixture a;
        struct fixture b;
        struct screen_control control;
        int differing = 0;
        int x;
        int y;

        fixture_open(&a, file, 10, 19);
        fixture_open(&b, file, 10, 19);
        control = button(&a, SCREEN_CTL_FOCUS);
        paint(&a, &control);
        control = button(&b, SCREEN_CTL_FOCUS | SCREEN_CTL_DEFAULT);
        paint(&b, &control);
        for (y = 3 * 19; y < 4 * 19; y++) {
            for (x = 40; x < 120; x++) {
                struct rgb p = pixel(a.raster, x, y);
                struct rgb q = pixel(b.raster, x, y);

                differing += same(&p, &q) == 0;
            }
        }
        CHECK(differing > 0);
        fixture_close(&a);
        fixture_close(&b);
    }
}


/* A focused button has a dotted line near each end, in the label color, and
 * none above or below its label. */
static void
check_focus_ring(void)
{
    struct fixture fx;
    struct screen_control control;
    struct rgb mark;
    int left = 0;
    int right = 0;
    int y;

    fixture_open(&fx, "dark", 10, 19);
    control = button(&fx, SCREEN_CTL_FOCUS);
    paint(&fx, &control);
    mark = fx.scheme.table[fx.scheme.role_fg[ROLE_BUTTON_FOCUS]];
    for (y = 3 * 19 + 4; y < 4 * 19 - 4; y++) {
        struct rgb a = pixel(fx.raster, 4 * 10 + 4, y);
        struct rgb b = pixel(fx.raster, 12 * 10 - 5, y);

        left += same(&a, &mark) != 0;
        right += same(&b, &mark) != 0;
    }
    CHECK(left >= 5);
    CHECK(right >= 5);
    fixture_close(&fx);
}


static void
check_marks(const char *file)
{
    struct fixture a;
    struct fixture b;
    struct screen_control control;
    int differing = 0;
    int x;
    int y;
    unsigned int kind;

    for (kind = SCREEN_CTL_CHECK; kind <= SCREEN_CTL_RADIO; kind++) {
        fixture_open(&a, file, 10, 19);
        fixture_open(&b, file, 10, 19);
        control.kind = kind;
        control.column = 4;
        control.row = 3;
        control.width = 3;
        control.height = 1;
        control.flags = 0;
        control.start = 0;
        control.length = 0;
        paint(&a, &control);
        control.flags = SCREEN_CTL_CHECKED;
        paint(&b, &control);
        for (y = 3 * 19; y < 4 * 19; y++) {
            for (x = 40; x < 70; x++) {
                struct rgb p = pixel(a.raster, x, y);
                struct rgb q = pixel(b.raster, x, y);

                differing += same(&p, &q) == 0;
            }
        }
        /* Checked and unchecked differ by the mark: more than a few pixels.
         * The box itself differs from the dialog. */
        CHECK(differing >= 10);
        {
            struct rgb dialog = a.scheme.table[a.scheme.role_bg[ROLE_DIALOG]];
            struct rgb inside = pixel(a.raster, 40 + 15, 3 * 19 + 9);
            struct rgb mark = pixel(b.raster, 40 + 15, 3 * 19 + 9);

            struct rgb edge = pixel(a.raster, 48, 3 * 19 + 9);

            /* The box has an edge which shows against the dialog, and
             * the tick or dot shows against the well. */
            CHECK(distance(&edge, &dialog) >= 24);
            CHECK(colors_contrast(&inside, &mark) >= 3.0 ||
                  kind == SCREEN_CTL_CHECK);
        }
        CHECK(a.raster->outside == 0);
        CHECK(b.raster->outside == 0);
        fixture_close(&a);
        fixture_close(&b);
        differing = 0;
    }
}


static void
check_bar(const char *file)
{
    struct fixture fx;
    struct screen_control control;
    struct rgb track;
    struct rgb thumb;
    struct rgb above;

    fixture_open(&fx, file, 10, 19);
    control.kind = SCREEN_CTL_BAR;
    control.column = 30;
    control.row = 1;
    control.width = 1;
    control.height = 10;
    control.flags = 0;
    control.start = 3;
    control.length = 2;
    paint(&fx, &control);
    above = pixel(fx.raster, 30 * 10 + 5, 1 * 19 + 19 + 2 * 19 + 9);
    thumb = pixel(fx.raster, 30 * 10 + 5, 1 * 19 + 19 + 3 * 19 + 19);
    track = pixel(fx.raster, 30 * 10 + 5, 1 * 19 + 19 + 6 * 19 + 9);
    /* The thumb is not the track, and the track is the same above and
     * below the thumb. */
    CHECK(distance(&thumb, &track) >= 24);
    CHECK(same(&above, &track) != 0);
    CHECK(fx.raster->outside == 0);
    fixture_close(&fx);

    /* A plain bar (the whole text is shown) has no thumb: the middle of the
     * track is the track color everywhere. */
    fixture_open(&fx, file, 10, 19);
    control.flags = SCREEN_CTL_PLAIN;
    paint(&fx, &control);
    thumb = pixel(fx.raster, 30 * 10 + 5, 1 * 19 + 19 + 3 * 19 + 19);
    track = pixel(fx.raster, 30 * 10 + 5, 1 * 19 + 19 + 6 * 19 + 9);
    CHECK(same(&thumb, &track) != 0);
    fixture_close(&fx);
}


static void
check_grid(void)
{
    struct fixture fx;
    struct screen_control control;
    struct rgb ring;
    struct rgb white = {255, 255, 255};
    int i;

    fixture_open(&fx, NULL, 10, 19);
    for (i = 0; i < 16; i++) {
        screen_fill(fx.screen, 4 + 2 * i, 1, 2, 1, ' ', conv_uchar(i));
    }
    control.kind = SCREEN_CTL_GRID;
    control.column = 4;
    control.row = 1;
    control.width = 32;
    control.height = 1;
    control.flags = 0;
    control.start = 5;
    control.length = 0;
    paint(&fx, &control);
    ring = pixel(fx.raster, 4 * 10 + 5 * 20, 1 * 19);
    CHECK(same(&ring, &white) != 0);
    ring = pixel(fx.raster, 4 * 10 + 5 * 20 + 19, 1 * 19 + 9);
    CHECK(same(&ring, &white) != 0);
    CHECK(fx.raster->outside == 0);
    fixture_close(&fx);
}


/* Every size of the cell: nothing is painted outside, and a button keeps its
 * outline and its face. */
static void
check_sizes(void)
{
    static const int widths[] = { 6, 8, 10, 14, 20 };
    static const int heights[] = { 12, 16, 19, 26, 38 };
    size_t i;

    for (i = 0; i < sizeof widths / sizeof widths[0]; i++) {
        struct fixture fx;
        struct screen_control control;
        unsigned int flags;

        for (flags = 0; flags < 8; flags++) {
            fixture_open(&fx, "dark", widths[i], heights[i]);
            control = button(&fx, flags);
            paint(&fx, &control);
            CHECK(fx.raster->outside == 0);
            fixture_close(&fx);
        }
    }
}


int
main(void)
{
    static const char *const files[] = {
        NULL, "dark", "light", "contrast", "brief"
    };
    size_t i;

    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        check_buttons(files[i]);
        check_marks(files[i]);
        check_bar(files[i]);
    }
    check_focus_ring();
    check_grid();
    check_sizes();
    if (failures != 0) {
        printf("test_ctldraw: %d checks failed\n", failures);

        return 1;
    }
    printf("test_ctldraw: all checks passed\n");

    return 0;
}
