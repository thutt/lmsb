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
 * What the front end has to draw, kept apart from X so that it can be
 * tested without a display: the record of the cells which are shown (so that
 * only a cell which changed is drawn), the area of the window which was
 * exposed (so that a series of exposures is one copy), and the counters of
 * the work which the front end did (LMSB_DRAW_STATS, docs/BUILD.txt).
 */

#ifndef DAMAGE_H
#define DAMAGE_H

#include "screen.h"

#include <stdio.h>

/* The counters of the drawing, printed at exit when the environment variable
 * LMSB_DRAW_STATS is set. */
struct draw_stats {
    long expose_events;         /* Expose events which were received. */
    long configure_events;      /* ConfigureNotify events received. */
    long refreshes;             /* Calls of fe_refresh. */
    long cells_drawn;           /* Cells which were drawn. */
    long copies;                /* Copies of the picture to the window. */
    long flushes;               /* Flushes of the requests to the server. */
};


void
draw_stats_print(const struct draw_stats *stats, FILE *stream);


/* An area of pixels, the union of the rectangles which were added. */
struct damage {
    int pending;
    int left;
    int top;
    int right;                  /* One past the last column of pixels. */
    int bottom;                 /* One past the last row of pixels. */
};


void
damage_clear(struct damage *damage);


/* Add a rectangle.  One with no area is ignored. */
void
damage_add(struct damage *damage, int x, int y, int width, int height);


/* Take the area: returns nonzero, and the rectangle, if there was one, and
 * clears it. */
int
damage_take(struct damage *damage, int *x, int *y, int *width, int *height);


/* The record of the cells which the window shows. */
struct cell_cache {
    struct cell *shown;
    int columns;
    int rows;
};


/* Make the record fit a screen of this size, with every cell unknown (so
 * that all are drawn next).  Returns zero, or nonzero when memory is short
 * (and the record is unchanged). */
int
cell_cache_resize(struct cell_cache *cache, int columns, int rows);


/* Forget what is shown: every cell is drawn next. */
void
cell_cache_forget(struct cell_cache *cache);


/* Forget the cells in the rectangle of cells only. */
void
cell_cache_forget_area(struct cell_cache *cache, int column, int row,
                       int width, int height);


void
cell_cache_free(struct cell_cache *cache);


/* Whether any cell of the rectangle of cells looks different on the screen
 * from what the record says is shown (or is not shown at all). */
int
cell_cache_area_differs(const struct cell_cache *cache,
                        const struct screen *screen, int column, int row,
                        int width, int height);


/* Draws one cell. */
typedef void (*cell_draw_function)(void *context, int column, int row,
                                   const struct cell *cell);


/*
 * Call the function for each cell of the screen which differs from the
 * record, and record it.  The rectangle of the pixels of the cells which
 * were drawn (a cell is cell_width by cell_height pixels) is added to
 * changed.  Returns the number of cells which were drawn.
 */
long
cell_cache_refresh(struct cell_cache *cache, const struct screen *screen,
                   cell_draw_function draw, void *context, int cell_width,
                   int cell_height, struct damage *changed);

#endif
