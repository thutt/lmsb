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
 * The record of what is shown, the exposed area and the counters of the
 * drawing.  See damage.h.
 */

#include "damage.h"
#include "conv.h"

#include <stdlib.h>

#define NOT_SHOWN 0xffffffffu


void
draw_stats_print(const struct draw_stats *stats, FILE *stream)
{
    fprintf(stream,
            "lmsb: draw stats: expose %ld, configure %ld, refresh %ld, "
            "cells %ld, copies %ld, flushes %ld\n",
            stats->expose_events, stats->configure_events, stats->refreshes,
            stats->cells_drawn, stats->copies, stats->flushes);
}


void
damage_clear(struct damage *damage)
{
    damage->pending = 0;
    damage->left = 0;
    damage->top = 0;
    damage->right = 0;
    damage->bottom = 0;
}


void
damage_add(struct damage *damage, int x, int y, int width, int height)
{
    if (width <= 0 || height <= 0) {
        return;
    }
    if (damage->pending == 0) {
        damage->left = x;
        damage->top = y;
        damage->right = x + width;
        damage->bottom = y + height;
        damage->pending = 1;

        return;
    }
    if (x < damage->left) {
        damage->left = x;
    }
    if (y < damage->top) {
        damage->top = y;
    }
    if (x + width > damage->right) {
        damage->right = x + width;
    }
    if (y + height > damage->bottom) {
        damage->bottom = y + height;
    }
}


int
damage_take(struct damage *damage, int *x, int *y, int *width, int *height)
{
    if (damage->pending == 0) {
        return 0;
    }
    *x = damage->left;
    *y = damage->top;
    *width = damage->right - damage->left;
    *height = damage->bottom - damage->top;
    damage_clear(damage);

    return 1;
}


int
cell_cache_resize(struct cell_cache *cache, int columns, int rows)
{
    struct cell *shown = malloc(sizeof *shown * conv_size(columns) *
                                conv_size(rows));

    if (shown == NULL) {
        return -1;
    }
    free(cache->shown);
    cache->shown = shown;
    cache->columns = columns;
    cache->rows = rows;
    cell_cache_forget(cache);

    return 0;
}


void
cell_cache_forget(struct cell_cache *cache)
{
    cell_cache_forget_area(cache, 0, 0, cache->columns, cache->rows);
}


void
cell_cache_forget_area(struct cell_cache *cache, int column, int row,
                       int width, int height)
{
    int x;
    int y;

    for (y = row; y < row + height && y < cache->rows; y++) {
        for (x = column; x < column + width && x < cache->columns; x++) {
            if (x >= 0 && y >= 0) {
                cache->shown[y * cache->columns + x].ch = NOT_SHOWN;
            }
        }
    }
}


void
cell_cache_free(struct cell_cache *cache)
{
    free(cache->shown);
    cache->shown = NULL;
    cache->columns = 0;
    cache->rows = 0;
}


/* Whether the two cells look different. */
static int
cell_differs(const struct cell *cell, const struct cell *shown)
{
    int i;

    /* A forgotten cell has no marks, so it differs without comparing them. */
    if (shown->ch == NOT_SHOWN) {
        return 1;
    }

    for (i = 0; i < SCREEN_MARKS; i++) {
        if (cell->mark[i] != shown->mark[i]) {
            return 1;
        }
    }

    return cell->ch != shown->ch || cell->role != shown->role ||
        cell->attr != shown->attr;
}


int
cell_cache_area_differs(const struct cell_cache *cache,
                        const struct screen *screen, int column, int row,
                        int width, int height)
{
    int x;
    int y;

    if (cache->columns != screen->columns || cache->rows != screen->rows) {
        return 1;
    }
    for (y = row; y < row + height && y < cache->rows; y++) {
        for (x = column; x < column + width && x < cache->columns; x++) {
            if (x >= 0 && y >= 0 &&
                cell_differs(&screen->cells[y * screen->columns + x],
                             &cache->shown[y * cache->columns + x]) != 0) {
                return 1;
            }
        }
    }

    return 0;
}


long
cell_cache_refresh(struct cell_cache *cache, const struct screen *screen,
                   cell_draw_function draw, void *context, int cell_width,
                   int cell_height, struct damage *changed)
{
    long drawn = 0;
    int row;
    int column;

    for (row = 0; row < screen->rows && row < cache->rows; row++) {
        for (column = 0; column < screen->columns &&
                 column < cache->columns; column++) {
            const struct cell *cell = screen_cell(screen, column, row);
            struct cell *shown = &cache->shown[row * cache->columns + column];

            if (cell_differs(cell, shown) != 0) {
                draw(context, column, row, cell);
                *shown = *cell;
                drawn++;
                damage_add(changed, column * cell_width, row * cell_height,
                           cell_width, cell_height);
            }
        }
    }

    return drawn;
}
