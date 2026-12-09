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
 * Unit test of the record of the drawing (src/damage.c): which cells are
 * drawn, the union of the exposed area, and the counters.  No display is
 * needed.  The series of 50 Expose and ConfigureNotify events of worklist
 * item C37 is played here as the front end handles it: an Expose adds its
 * area, a ConfigureNotify of the same size does nothing, and one refresh
 * copies the union once.
 */

#define _POSIX_C_SOURCE 200809L

#include "colors.h"
#include "check.h"
#include "damage.h"

#include <stdlib.h>

#define COLUMNS 20
#define ROWS 6

struct counts {
    int drawn[COLUMNS * ROWS];
    long total;
};


static void
count_draw(void *context, int column, int row, const struct cell *cell)
{
    struct counts *counts = context;

    CHECK(cell != NULL);
    counts->drawn[row * COLUMNS + column]++;
    counts->total++;
}


static int
most_draws_of_a_cell(const struct counts *counts)
{
    int most = 0;
    int i;

    for (i = 0; i < COLUMNS * ROWS; i++) {
        if (counts->drawn[i] > most) {
            most = counts->drawn[i];
        }
    }

    return most;
}


static void
test_damage(void)
{
    struct damage damage;
    int x;
    int y;
    int width;
    int height;
    int i;

    damage_clear(&damage);
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 0);

    /* A rectangle with no area is nothing. */
    damage_add(&damage, 5, 5, 0, 10);
    damage_add(&damage, 5, 5, 10, 0);
    damage_add(&damage, 5, 5, -3, 4);
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 0);

    damage_add(&damage, 10, 20, 30, 40);
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 1);
    CHECK(x == 10 && y == 20 && width == 30 && height == 40);
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 0);

    /* The union grows in every direction. */
    damage_add(&damage, 10, 10, 10, 10);
    damage_add(&damage, 50, 5, 10, 10);
    damage_add(&damage, 0, 40, 5, 20);
    damage_add(&damage, 12, 12, 2, 2);
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 1);
    CHECK(x == 0 && y == 5 && width == 60 && height == 55);

    /* Fifty exposures are one rectangle, the union. */
    for (i = 0; i < 50; i++) {
        damage_add(&damage, i, i * 2, 100, 50);
    }
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 1);
    CHECK(x == 0 && y == 0 && width == 149 && height == 148);
    CHECK(damage_take(&damage, &x, &y, &width, &height) == 0);
}


/* A combining mark which comes or goes is a change of its cell. */
static void
test_marks_of_cells(void)
{
    struct cell_cache cache = { NULL, 0, 0 };
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct counts counts;
    struct damage changed;

    CHECK(screen != NULL);
    CHECK(cell_cache_resize(&cache, COLUMNS, ROWS) == 0);
    damage_clear(&changed);
    memset(&counts, 0, sizeof counts);
    cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                       &changed);
    screen_add_mark(screen, 3, 2, 0x301);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    screen_clear_marks(screen_cell(screen, 3, 2));
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    cell_cache_free(&cache);
    screen_free(screen);
}


static void
test_cache(void)
{
    struct cell_cache cache = { NULL, 0, 0 };
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct counts counts;
    struct damage changed;
    struct damage exposed;
    int x;
    int y;
    int width;
    int height;
    int event;

    CHECK(screen != NULL);
    CHECK(cell_cache_resize(&cache, COLUMNS, ROWS) == 0);
    damage_clear(&changed);
    damage_clear(&exposed);

    /* The first draw shows every cell once. */
    memset(&counts, 0, sizeof counts);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == COLUMNS * ROWS);
    CHECK(counts.total == COLUMNS * ROWS);
    CHECK(most_draws_of_a_cell(&counts) == 1);
    CHECK(damage_take(&changed, &x, &y, &width, &height) == 1);
    CHECK(x == 0 && y == 0 && width == COLUMNS * 10 && height == ROWS * 19);

    /* An idle editor draws nothing, however often it looks. */
    memset(&counts, 0, sizeof counts);
    for (event = 0; event < 50; event++) {
        CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                                 &changed) == 0);
    }
    CHECK(counts.total == 0);
    CHECK(damage_take(&changed, &x, &y, &width, &height) == 0);

    /* Fifty Expose events (and ConfigureNotify events of the same size,
     * which add nothing) are one copy of the union and draw no cell. */
    for (event = 0; event < 50; event++) {
        damage_add(&exposed, 0, 0, COLUMNS * 10, ROWS * 19);
        CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                                 &changed) == 0);
    }
    CHECK(counts.total == 0);
    CHECK(damage_take(&exposed, &x, &y, &width, &height) == 1);
    CHECK(damage_take(&exposed, &x, &y, &width, &height) == 0);

    /* One changed cell draws one cell, and its pixels are the area. */
    screen_put(screen, 3, 2, 'x', ROLE_TEXT);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    CHECK(counts.total == 1);
    CHECK(damage_take(&changed, &x, &y, &width, &height) == 1);
    CHECK(x == 30 && y == 38 && width == 10 && height == 19);

    /* Each of the fields of a cell makes it differ. */
    memset(&counts, 0, sizeof counts);
    screen_put_styled(screen, 3, 2, 'x', ROLE_TEXT, CELL_BOLD);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    screen_put_styled(screen, 3, 2, 'x', ROLE_CURSOR, CELL_BOLD);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    screen_put_styled(screen, 3, 2, 'x', ROLE_STATUS, CELL_BOLD);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    screen_put_styled(screen, 3, 2, 'y', ROLE_STATUS, CELL_BOLD);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 0);
    CHECK(counts.total == 4);
    damage_clear(&changed);

    /* Forgetting an area draws just that area; forgetting all draws all. */
    memset(&counts, 0, sizeof counts);
    cell_cache_forget_area(&cache, 2, 1, 3, 2);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 6);
    CHECK(most_draws_of_a_cell(&counts) == 1);
    cell_cache_forget_area(&cache, COLUMNS - 1, ROWS - 1, 10, 10);
    cell_cache_forget_area(&cache, -5, -5, 3, 3);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == 1);
    cell_cache_forget(&cache);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == COLUMNS * ROWS);

    /* A resize forgets everything, and the screen may be larger or smaller
     * than the record (only the cells of both are looked at). */
    CHECK(cell_cache_resize(&cache, COLUMNS - 5, ROWS - 2) == 0);
    memset(&counts, 0, sizeof counts);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == (COLUMNS - 5) * (ROWS - 2));
    CHECK(cell_cache_resize(&cache, COLUMNS, ROWS) == 0);
    CHECK(cell_cache_refresh(&cache, screen, count_draw, &counts, 10, 19,
                             &changed) == COLUMNS * ROWS);

    cell_cache_free(&cache);
    CHECK(cache.shown == NULL);
    screen_free(screen);
}


static void
test_stats(void)
{
    struct draw_stats stats = { 1, 2, 3, 4, 5, 6 };
    char *buffer = NULL;
    size_t size = 0;
    FILE *stream = open_memstream(&buffer, &size);

    CHECK(stream != NULL);
    draw_stats_print(&stats, stream);
    fclose(stream);
    CHECK_TEXT(buffer, "lmsb: draw stats: expose 1, configure 2, refresh 3, "
               "cells 4, copies 5, flushes 6\n");
    free(buffer);
}


int
main(void)
{
    test_damage();
    test_cache();
    test_marks_of_cells();
    test_stats();
    if (failures != 0) {
        printf("test_damage: %d checks failed\n", failures);

        return 1;
    }
    printf("test_damage: all checks passed\n");

    return 0;
}
