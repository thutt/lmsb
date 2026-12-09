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
 * The windows of lmsb: a tiling of the screen.
 *
 * The tiled area is a grid of columns by rows.  It is split in two, side by
 * side (WINDOW_SIDE_BY_SIDE: a vertical edge between the two) or one above
 * the other (WINDOW_STACKED: a horizontal edge), and each half may be split
 * again, so the windows are the leaves of a binary tree.  The windows cover
 * the area with no gap and no overlap, always (tests/test_window.c checks it
 * with random operations).
 *
 * A window has a rectangle (x, y, width, height in cells).  Its first row is
 * the title row, which has the name of the buffer; the cells under it show
 * the text.  A window which does not touch the right side of the area has a
 * border column as the last column of its rectangle.  The title row of the
 * window below is the border between two stacked windows.  So the text
 * rectangle of a window is
 *
 *     x, y + 1, width - (1 if there is a border column), height - 1.
 *
 * Sizes.  A window is at least WINDOW_MIN_WIDTH by WINDOW_MIN_HEIGHT cells
 * (including the title row and the border column) when the area allows it; a
 * split is refused when the halves would be smaller.  A split keeps the
 * share of its first half as a ratio (WINDOW_RATIO_SCALE is the whole), so
 * that the layout follows the size of the area in proportion when the screen
 * is resized, within the minimum sizes.
 *
 * Views.  Every window has a view of the buffer it shows.  The view of the
 * CURRENT window is the view of the editor (the "live" view, editor.view),
 * and the buffer of the table which it shows is the current buffer (the
 * slot of bufferlist.h); the views of the other windows are kept in the
 * windows.  Changing the current window, or the buffer of the current
 * window, saves one view and loads the other.  The same buffer may be in any
 * number of windows, each with its own cursor; an edit moves the cursors of
 * the windows which are not current as the text moves (windows_changed).
 *
 * Zoom.  One window may be zoomed: it fills the area and the others are not
 * drawn (their rectangles are empty) until it is unzoomed.  Splitting and
 * closing unzoom first.
 */

#ifndef WINDOW_H
#define WINDOW_H

struct color_scheme;

#include "bufferlist.h"
#include "cursor.h"

#define WINDOW_MIN_WIDTH 8
#define WINDOW_MIN_HEIGHT 3
#define WINDOW_RATIO_SCALE 65536
#define WINDOW_MAX 64
#define WINDOW_BAR_WIDTH 10
#define WINDOW_BAR_HEIGHT 4

/* The background color of a window: the DOS colors 0 to 7, or none. */
#define WINDOW_NO_COLOR -1
#define WINDOW_COLOR_MAX 7

enum window_orientation {
    WINDOW_SIDE_BY_SIDE,
    WINDOW_STACKED
};

enum window_direction {
    WINDOW_LEFT,
    WINDOW_RIGHT,
    WINDOW_UP,
    WINDOW_DOWN
};

struct window {
    struct window *parent;
    struct window *first;       /* NULL for a window (a leaf). */
    struct window *second;
    enum window_orientation split;
    int ratio;                  /* Share of the first half, of the scale. */
    int x;
    int y;
    int width;
    int height;
    int border;                 /* There is a border column. */
    int id;                     /* Of a leaf, from one, never reused. */
    int color;                  /* Background: 0 to 7, or -1 for none. */
    int term;                   /* The terminal shown live, or zero. */
    struct bufent *entry;       /* What the leaf shows. */
    struct view view;           /* Of a leaf which is not the current one. */
};

struct matchmark;
struct screen;

struct windows {
    struct window *root;
    struct window *current;
    struct window *zoomed;
    int columns;
    int rows;
    int next_id;
    int display;                /* Zero: draw no windows (display_windows). */
    int scrollbar;              /* Nonzero: windows have a scroll bar. */
    struct bufferlist *list;
    struct view *live;
    struct highlight *highlight;    /* NULL: no syntax colors. */
    const struct matchmark *match;  /* The match to draw, or NULL. */
    /* The colors of the scheme, for the colors a person chose for the classes
     * of a language (item C174), or NULL for none. */
    const struct color_scheme *scheme;
    /* Draws a window which shows a terminal live (termwin.h), or NULL. */
    void (*draw_term)(void *context, const struct window *window,
                      struct screen *screen, int x, int y, int width,
                      int height, int current);
    void *term_context;
};


/* One window which shows the current buffer.  "live" is the view of the
 * editor.  The area is columns by rows (a size beyond 30000 is cut).  Returns
 * nonzero if memory is short. */
int
windows_init(struct windows *windows, struct bufferlist *list,
             struct view *live, size_t columns, size_t rows);


void
windows_free(struct windows *windows);


/* Compute the rectangles again and give every view the size of its text
 * rectangle. */
void
windows_layout(struct windows *windows);


/* Change the size of the area; the layout follows in proportion. */
void
windows_resize(struct windows *windows, int columns, int rows);


/* How many windows (leaves). */
size_t
windows_count(const struct windows *windows);


/* The window with this index in the order of the layout (left to right, top
 * to bottom, depth first), or NULL. */
struct window *
windows_at(const struct windows *windows, size_t index);


size_t
windows_index(const struct windows *windows, const struct window *window);


struct window *
windows_find(const struct windows *windows, int id);


/* The window which covers a cell, or NULL (a zoomed window covers all). */
struct window *
windows_window_at(const struct windows *windows, int column, int row);


/* The text rectangle of a window. */
void
windows_text_rect(const struct windows *windows, const struct window *window,
                  int *x, int *y, int *width, int *height);


/*
 * Whether a window has a scroll bar: the setting is on (windows_set_scrollbar)
 * and the window is at least WINDOW_BAR_WIDTH columns wide and
 * WINDOW_BAR_HEIGHT rows high, the title row and the border column included.
 * The bar is the last column of the window, under the title row: it takes the
 * place of the border column when there is one, and takes a column of the
 * text otherwise, so the text rectangle is one column narrower than the
 * window in both cases.
 */
int
windows_has_scrollbar(const struct windows *windows,
                      const struct window *window);


/* Turn the scroll bars on or off; the layout is made again if this changes
 * the setting. */
void
windows_set_scrollbar(struct windows *windows, int on);


/* The view of a window (the live view for the current one) and the entry. */
struct view *
windows_view(const struct windows *windows, struct window *window);


/*
 * Split a window in two halves.  The new window shows what the old one does,
 * with a copy of its view, and is the second half (right or below); it does
 * not become current.  A zoom is ended first.  Returns the new window, or
 * NULL when the halves would be below the minimum or memory is short.
 */
struct window *
windows_split(struct windows *windows, struct window *window,
              enum window_orientation how);


/*
 * Close a window: its neighbour takes the space.  If it was the current
 * window, the window which took its place becomes current and its view the
 * live one.  Returns the window which took the space, or NULL for the only
 * window.
 */
struct window *
windows_close(struct windows *windows, struct window *window);


/* Make a window the current one; the views are saved and loaded. */
void
windows_focus(struct windows *windows, struct window *window);


/* Show an entry in a window (the current buffer too, if it is the current
 * window). */
void
windows_attach(struct windows *windows, struct window *window,
               struct bufent *entry);


/* The window next to this one in a direction, at the top or left end of the
 * touching side, or NULL. */
struct window *
windows_neighbor(const struct windows *windows, const struct window *window,
                 enum window_direction direction);


/* The next and previous window in the order of the layout, round the end. */
struct window *
windows_next(const struct windows *windows, const struct window *window);


struct window *
windows_prev(const struct windows *windows, const struct window *window);


/*
 * Move the edge of a window in a direction by "delta" cells (a positive
 * number moves the edge in that direction, so the window grows for the edge
 * on its own side; a negative one moves it back).  The movement stops at the
 * minimum sizes.  Returns the number of cells moved (which may be zero, and
 * is zero for the edge of the screen).
 */
int
windows_move_edge(struct windows *windows, struct window *window,
                  enum window_direction direction, int delta);


/* The split whose edge is at a cell (the border column or the title row of
 * the second half), or NULL; for the mouse. */
struct window *
windows_edge_at(const struct windows *windows, int column, int row);


/* Put the edge of a split so that its first half has this size (a width for
 * side by side, a height for stacked); the minimum sizes apply. */
void
windows_edge_set(struct windows *windows, struct window *split, int first);


/* Zoom the window (one) or end the zoom (zero).  Returns nonzero when
 * nothing changed. */
int
windows_zoom(struct windows *windows, int on);


/* Is a window of the tree visible (not hidden by a zoom). */
int
windows_visible(const struct windows *windows, const struct window *window);


/* The window of an edit: told to the windows (bufferlist_change) so that the
 * cursors of the windows which show the entry and are not current follow. */
void
windows_changed(void *context, struct bufent *entry,
                const struct change *change);


/*
 * Take a buffer out of the table: every window which shows it shows the next
 * buffer (a new empty buffer if there is no other) and the buffer is freed.
 * Returns the entry now current, or NULL if memory is short.
 */
struct bufent *
windows_delete_buffer(struct windows *windows, struct bufent *entry);


/*
 * The mouse.  A press of the left button on an edge starts a drag of that
 * edge (*drag is set to the split); a press in a window makes it the current
 * window and, in its text, moves the cursor there.  Returns nonzero if the
 * press was for a window or an edge.  A move with a drag in progress puts the
 * edge at the cell (windows_mouse_move); the release is up to the caller,
 * which forgets *drag.
 */
int
windows_mouse_press(struct windows *windows, int column, int row,
                    struct window **drag);


void
windows_mouse_move(struct windows *windows, struct window *drag, int column,
                   int row);


/* Set the share of the first half of a split (of WINDOW_RATIO_SCALE); the
 * layout is made again.  For the restoring of a saved layout. */
void
windows_set_ratio(struct windows *windows, struct window *split,
                  int ratio);

#endif
