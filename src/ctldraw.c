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

#include "ctldraw.h"

#include "colors.h"
#include "conv.h"

struct painter {
    ctl_rect_function rect;
    void *context;
    const struct screen_colors *colors;
};


static struct rgb
role_fg(const struct painter *p, enum color_role role)
{
    return p->colors->table[p->colors->role_fg[role]];
}


static struct rgb
role_bg(const struct painter *p, enum color_role role)
{
    return p->colors->table[p->colors->role_bg[role]];
}


/* The color part of the way from one color to another (per cent). */
static struct rgb
blend(const struct rgb *from, const struct rgb *to, int percent)
{
    struct rgb result;

    result.red = conv_uchar((from->red * (100 - percent) +
                             to->red * percent) / 100);
    result.green = conv_uchar((from->green * (100 - percent) +
                               to->green * percent) / 100);
    result.blue = conv_uchar((from->blue * (100 - percent) +
                              to->blue * percent) / 100);

    return result;
}


static void
fill(const struct painter *p, int x, int y, int width, int height,
     const struct rgb *color)
{
    if (width > 0 && height > 0) {
        p->rect(p->context, x, y, width, height, color);
    }
}


/* A frame of one pixel with the four corner pixels left out. */
static void
round_frame(const struct painter *p, int x, int y, int width, int height,
            const struct rgb *color)
{
    fill(p, x + 1, y, width - 2, 1, color);
    fill(p, x + 1, y + height - 1, width - 2, 1, color);
    fill(p, x, y + 1, 1, height - 2, color);
    fill(p, x + width - 1, y + 1, 1, height - 2, color);
}


/* A raised or sunk bevel of one pixel inside a rectangle. */
static void
bevel(const struct painter *p, int x, int y, int width, int height,
      const struct rgb *top_left, const struct rgb *bottom_right)
{
    fill(p, x, y, width - 1, 1, top_left);
    fill(p, x, y + 1, 1, height - 2, top_left);
    fill(p, x + 1, y + height - 1, width - 1, 1, bottom_right);
    fill(p, x + width - 1, y + 1, 1, height - 2, bottom_right);
}


/* A dotted line downward: every second pixel. */
static void
dotted_column(const struct painter *p, int x, int y, int height,
              const struct rgb *color)
{
    int i;

    for (i = 0; i < height; i += 2) {
        fill(p, x, y + i, 1, 1, color);
    }
}


/* A dotted rectangle: every second pixel. */
static void
dotted_frame(const struct painter *p, int x, int y, int width, int height,
             const struct rgb *color)
{
    int i;

    for (i = 0; i < width; i += 2) {
        fill(p, x + i, y, 1, 1, color);
        fill(p, x + i, y + height - 1, 1, 1, color);
    }
    for (i = 0; i < height; i += 2) {
        fill(p, x, y + i, 1, 1, color);
        fill(p, x + width - 1, y + i, 1, 1, color);
    }
}


static void
paint_button(const struct painter *p, const struct screen_control *control,
             int x, int y, int width, int height)
{
    struct rgb dialog = role_bg(p, ROLE_DIALOG);
    struct rgb light = role_fg(p, ROLE_BUTTON_EDGE);
    struct rgb shade = role_bg(p, ROLE_BUTTON_EDGE);
    struct rgb face = role_bg(p, ROLE_BUTTON);
    struct rgb ring = dialog;
    struct rgb outline = shade;
    struct rgb inner_low;
    struct rgb inner_high = light;
    struct rgb drop;
    int pressed = (control->flags & SCREEN_CTL_PRESSED) != 0;
    int focus = (control->flags & SCREEN_CTL_FOCUS) != 0;
    int disabled = (control->flags & SCREEN_CTL_DISABLED) != 0;

    if ((control->flags & SCREEN_CTL_DEFAULT) != 0) {
        ring = role_fg(p, ROLE_BUTTON_DEFAULT);
        face = role_bg(p, ROLE_BUTTON_DEFAULT);
        outline = focus != 0 ? shade : ring;
    }
    if (focus != 0) {
        face = role_bg(p, ROLE_BUTTON_FOCUS);
        /* The outline must show against the face of the focus. */
        if (colors_contrast(&outline, &face) < 1.6) {
            outline = light;
        }
    }
    if (pressed != 0) {
        face = role_bg(p, ROLE_BUTTON_PRESSED);
        outline = shade;
    }
    if (disabled != 0) {
        face = role_bg(p, ROLE_BUTTON_DISABLED);
        outline = blend(&face, &shade, 45);
    }
    inner_low = blend(&face, &shade, 45);
    drop = blend(&dialog, &shade, 55);
    /* The outer ring: the dialog's color, or the accent for the default
     * button; the corners are always the dialog's color. */
    fill(p, x, y, width, 1, &ring);
    fill(p, x, y + height - 1, width, 1, &drop);
    fill(p, x, y + 1, 1, height - 2, &ring);
    fill(p, x + width - 1, y + 1, 1, height - 2, &drop);
    fill(p, x, y, 1, 1, &dialog);
    fill(p, x + width - 1, y, 1, 1, &dialog);
    fill(p, x, y + height - 1, 1, 1, &dialog);
    fill(p, x + width - 1, y + height - 1, 1, 1, &dialog);
    if (pressed != 0 || disabled != 0) {
        fill(p, x, y + height - 1, width, 1, &ring);
        fill(p, x + width - 1, y + 1, 1, height - 2, &ring);
    }
    round_frame(p, x + 1, y + 1, width - 2, height - 2, &outline);
    if (disabled != 0) {
        return;
    }
    if (pressed != 0) {
        inner_high = blend(&face, &shade, 55);
        bevel(p, x + 2, y + 2, width - 4, height - 4, &inner_high, &face);
    } else {
        bevel(p, x + 2, y + 2, width - 4, height - 4, &inner_high,
              &inner_low);
    }
    if (focus != 0) {
        struct rgb mark = role_fg(p, ROLE_BUTTON_FOCUS);

        /* At the two ends only: a button is one row high, and a line above
         * or below the label would run through its letters. */
        dotted_column(p, x + 4, y + 4, height - 8, &mark);
        dotted_column(p, x + width - 5, y + 4, height - 8, &mark);
    }
}


/* The pixels of a check box or radio button: the square or the disc, 13
 * pixels at most, in the left of the three cells. */
static void
paint_mark(const struct painter *p, const struct screen *screen,
           const struct screen_control *control, int x, int y, int width,
           int height)
{
    const struct cell *cell = screen_cell(screen, control->column,
                                          control->row);
    struct rgb surface = p->colors->table[p->colors->role_bg[
        cell != NULL ? cell->role : ROLE_DIALOG]];
    struct rgb inkc = p->colors->table[p->colors->role_fg[
        cell != NULL ? cell->role : ROLE_DIALOG]];
    struct rgb mark = role_fg(p, ROLE_BUTTON);
    struct rgb well;
    struct rgb light = role_fg(p, ROLE_BUTTON_EDGE);
    struct rgb shade = role_bg(p, ROLE_BUTTON_EDGE);
    struct rgb face = role_bg(p, ROLE_BUTTON);
    struct rgb white = {255, 255, 255};
    struct rgb black = {0, 0, 0};
    int side = height - 6 < 13 ? height - 6 : 13;
    int left = x + (width - side) / 2;
    int top = y + (height - side) / 2;
    int checked = (control->flags & SCREEN_CTL_CHECKED) != 0;
    int i;

    /* The well is lighter than the face if the label is dark, else darker,
     * so that the mark has the contrast of the label of a button. */
    if (colors_contrast(&mark, &white) > colors_contrast(&mark, &black)) {
        well = blend(&face, &white, 75);
    } else {
        well = blend(&face, &black, 70);
    }
    fill(p, x, y, width, height, &surface);
    if (side < 5) {
        return;
    }
    if (control->kind == SCREEN_CTL_CHECK) {
        round_frame(p, left, top, side, side, &shade);
        fill(p, left + 1, top + 1, side - 2, side - 2, &well);
        fill(p, left + 1, top + 1, side - 2, 1, &shade);
        fill(p, left + 1, top + 1, 1, side - 2, &shade);
        fill(p, left + 2, top + side - 2, side - 3, 1, &light);
        fill(p, left + side - 2, top + 2, 1, side - 3, &light);
        if (checked != 0) {
            int s = side - 8;

            /* A tick: a short stroke down to the right, a long one up. */
            for (i = 0; i < s / 2 + 1; i++) {
                fill(p, left + 3 + i, top + 3 + s / 2 + i, 1, 2, &mark);
            }
            for (i = 0; i < s; i++) {
                fill(p, left + 3 + s / 2 + i, top + 3 + s - i, 1, 2, &mark);
            }
        }
    } else {
        int radius = side / 2;
        int cx = left + radius;
        int cy = top + radius;
        int row;

        for (row = -radius; row <= radius; row++) {
            int span = 0;

            while ((span + 1) * (span + 1) + row * row <=
                   radius * radius + radius) {
                span++;
            }
            fill(p, cx - span, cy + row, 2 * span + 1, 1, &shade);
            if (row > -radius && row < radius) {
                int inside = span - 1;

                fill(p, cx - inside, cy + row, 2 * inside + 1, 1, &well);
            }
        }
        if (checked != 0) {
            for (row = -2; row <= 2; row++) {
                int span = row == 0 || row == 1 || row == -1 ? 2 : 1;

                fill(p, cx - span, cy + row, 2 * span + 1, 1, &mark);
            }
        }
    }
    if ((control->flags & SCREEN_CTL_FOCUS) != 0) {
        dotted_frame(p, left - 2, top - 2, side + 4, side + 4, &inkc);
    }
}


/* An arrow button of a bar: a face with a bevel and a triangle. */
static void
arrow_button(const struct painter *p, int x, int y, int width, int height,
             int up, const struct rgb *face, const struct rgb *ink,
             int enabled)
{
    const struct rgb white = {255, 255, 255};
    const struct rgb black = {0, 0, 0};
    struct rgb light = blend(face, &white, 45);
    struct rgb shade = blend(face, &black, 45);
    int size = width / 3;
    int i;

    fill(p, x, y, width, height, face);
    if (enabled != 0) {
        bevel(p, x, y, width, height, &light, &shade);
    }
    if (size < 2) {
        size = 2;
    }
    for (i = 0; i < size; i++) {
        int row = up != 0 ? y + height / 2 - size / 2 + i :
                  y + height / 2 + size / 2 - i - 1;

        fill(p, x + width / 2 - i, row, 2 * i + 1, 1, ink);
    }
}


static void
paint_bar(const struct painter *p, const struct screen_control *control,
          int x, int y, int width, int height, int cell_height)
{
    struct rgb track;
    struct rgb face;
    struct rgb ink;
    int window = (control->flags & SCREEN_CTL_WINDOW) != 0;
    int plain = (control->flags & SCREEN_CTL_PLAIN) != 0;
    int track_top = y + cell_height;
    int track_height = height - 2 * cell_height;
    int thumb_top;
    int thumb_height;
    const struct rgb white = {255, 255, 255};
    const struct rgb black = {0, 0, 0};
    struct rgb light;
    struct rgb shade;

    if (window != 0) {
        struct rgb back = role_bg(p, ROLE_SCROLLBAR);
        struct rgb line = role_fg(p, ROLE_SCROLLBAR);

        track = blend(&back, &line, 45);
        face = role_fg(p, ROLE_SCROLLTHUMB);
        ink = role_bg(p, ROLE_SCROLLTHUMB);
    } else {
        struct rgb dialog = role_bg(p, ROLE_DIALOG);

        track = blend(&dialog, &black, 22);
        face = role_bg(p, ROLE_BUTTON);
        ink = role_fg(p, ROLE_BUTTON);
    }
    if (plain != 0) {
        face = blend(&face, &track, 60);
    }
    light = blend(&face, &white, 45);
    shade = blend(&face, &black, 45);
    arrow_button(p, x, y, width, cell_height, 1, &face, &ink, plain == 0);
    arrow_button(p, x, y + height - cell_height, width, cell_height, 0, &face,
                 &ink, plain == 0);
    fill(p, x, track_top, width, track_height, &track);
    if (plain != 0 || track_height < 1) {
        return;
    }
    thumb_top = track_top + control->start * cell_height;
    thumb_height = control->length * cell_height;
    if (thumb_top + thumb_height > track_top + track_height) {
        thumb_height = track_top + track_height - thumb_top;
    }
    fill(p, x + 1, thumb_top, width - 2, thumb_height, &face);
    bevel(p, x + 1, thumb_top, width - 2, thumb_height, &light, &shade);
}


static void
paint_grid(const struct painter *p, const struct screen *screen,
           const struct screen_control *control, int x, int y, int cell_width,
           int cell_height)
{
    struct rgb dialog = role_bg(p, ROLE_DIALOG);
    struct rgb white = {255, 255, 255};
    struct rgb black = {0, 0, 0};
    int tile_width = 2 * cell_width;
    int tiles = control->width / 2;
    int i;
    int cx = x + control->start * tile_width;
    int cy = y + control->length * cell_height;
    const struct cell *cell = screen_cell(screen,
        control->column + 2 * control->start, control->row + control->length);

    /* A thin line of the dialog's color between the tiles. */
    for (i = 1; i < tiles; i++) {
        fill(p, x + i * tile_width - 1, y, 1, control->height * cell_height,
             &dialog);
    }
    for (i = 1; i < control->height; i++) {
        fill(p, x, y + i * cell_height - 1, tiles * tile_width, 1, &dialog);
    }
    if (screen->grid_table != NULL) {
        int k;

        /* Every tile has its exact color of the table, whatever the cells
         * under the grid hold. */
        for (k = 0; k < tiles * control->height; k++) {
            fill(p, x + (k % tiles) * tile_width,
                 y + (k / tiles) * cell_height, tile_width - 1,
                 cell_height - 1, &screen->grid_table[k % COLORS_TABLE_SIZE]);
        }
    }
    if (cell != NULL) {
        struct rgb under = p->colors->table[p->colors->role_bg[cell->role]];

        if (screen->grid_table != NULL) {
            under = screen->grid_table[(control->length * tiles +
                                        control->start) %
                                       COLORS_TABLE_SIZE];
        }
        fill(p, cx, cy, tile_width, cell_height, &under);
    }
    /* The cursor: a ring of white around a ring of black, so that it shows
     * on a tile of any color. */
    fill(p, cx, cy, tile_width, 1, &white);
    fill(p, cx, cy + cell_height - 1, tile_width, 1, &white);
    fill(p, cx, cy, 1, cell_height, &white);
    fill(p, cx + tile_width - 1, cy, 1, cell_height, &white);
    fill(p, cx + 1, cy + 1, tile_width - 2, 1, &black);
    fill(p, cx + 1, cy + cell_height - 2, tile_width - 2, 1, &black);
    fill(p, cx + 1, cy + 1, 1, cell_height - 2, &black);
    fill(p, cx + tile_width - 2, cy + 1, 1, cell_height - 2, &black);
    if ((control->flags & SCREEN_CTL_FOCUS) != 0) {
        struct rgb accent = role_bg(p, ROLE_SELECTED);

        fill(p, cx + 2, cy + 2, tile_width - 4, 1, &accent);
        fill(p, cx + 2, cy + cell_height - 3, tile_width - 4, 1, &accent);
        fill(p, cx + 2, cy + 2, 1, cell_height - 4, &accent);
        fill(p, cx + tile_width - 3, cy + 2, 1, cell_height - 4, &accent);
    }
}


void
ctldraw_bounds(const struct screen_control *control, int cell_width,
               int cell_height, int *x, int *y, int *width, int *height)
{
    *x = control->column * cell_width;
    *y = control->row * cell_height;
    *width = control->width * cell_width;
    *height = control->height * cell_height;
}


void
ctldraw_control(ctl_rect_function rect, void *context,
                const struct screen_colors *colors,
                const struct screen *screen,
                const struct screen_control *control, int cell_width,
                int cell_height)
{
    struct painter painter;
    int x;
    int y;
    int width;
    int height;

    painter.rect = rect;
    painter.context = context;
    painter.colors = colors;
    ctldraw_bounds(control, cell_width, cell_height, &x, &y, &width, &height);
    switch (control->kind) {
    case SCREEN_CTL_BUTTON:
        paint_button(&painter, control, x, y, width, height);
        break;
    case SCREEN_CTL_CHECK:
    case SCREEN_CTL_RADIO:
        paint_mark(&painter, screen, control, x, y, width, height);
        break;
    case SCREEN_CTL_BAR:
        paint_bar(&painter, control, x, y, width, height, cell_height);
        break;
    case SCREEN_CTL_GRID:
        paint_grid(&painter, screen, control, x, y, cell_width, cell_height);
        break;
    case SCREEN_CTL_PATCH:
    {
        struct rgb edge = role_fg(&painter, ROLE_DIALOG);

        if ((control->flags & SCREEN_CTL_TABLE) != 0 &&
            screen->grid_table != NULL) {
            fill(&painter, x, y, width, height,
                 &screen->grid_table[control->start % COLORS_TABLE_SIZE]);
        }
        round_frame(&painter, x, y + 1, width, height - 2, &edge);
        break;
    }
    default:
        break;
    }
}
