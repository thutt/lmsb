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
 * The scroll wheel and the scroll bar of the edit windows (worklist C49).
 *
 * The wheel.  The buttons 4 and 5 (up and down) scroll the window under the
 * mouse, not the current window, by a number of lines (the setting
 * mouse::wheel_lines); Shift or Ctrl with the wheel scrolls a page, which is
 * the height of the window less one line.  The buttons 6 and 7 (left and
 * right) scroll by SCROLL_COLUMNS columns.  The text cursor stays at its
 * place in the text while it is in the window; if it would leave, it goes to
 * the nearest line (or column) which is shown, and keeps the wanted column.
 * The first and the last line are the limits, and the last line may reach the
 * top row, as with the scrolling commands of the view (view_scroll_down).  A
 * window whose whole text is shown does not scroll.
 *
 * The bar.  A window which has one (windows_has_scrollbar) shows a vertical
 * scroll bar in the last column under its title row: the first cell is an up
 * arrow, the last a down arrow, and between them is the track with the thumb.
 * The thumb is as long as the share of the text which the window shows, but at
 * least one cell, and it stands where the first line shown stands among the
 * lines; it is worked out from the numbers of lines only, never by looking at
 * the text, so a file of any size costs the same.  Its position is the first
 * line shown over the last line on which the view can scroll to, so the thumb
 * is at the top for the first line, at the bottom for the last, and always
 * inside the track.  When the whole text is shown the bar is plain: all cells
 * are track, and a click does nothing.  The window of a terminal has a plain
 * bar.
 *
 * The mouse.  A press on an arrow scrolls one line, a press on the track
 * above or below the thumb scrolls a page toward it, a press on the thumb
 * starts a drag in which the thumb follows the mouse and the text scrolls
 * proportionally.  Arrows and track repeat while the button is held: the
 * first repeat after SCROLL_FIRST_MS, then every SCROLL_REPEAT_MS; a repeat
 * on the track stops when the thumb has reached the mouse.  The module never
 * reads the clock: the caller gives the time in milliseconds, and asks how
 * long it may wait for the next repeat.
 */

#ifndef SCROLLBAR_H
#define SCROLLBAR_H

#include "screen.h"
#include "window.h"

#include <stddef.h>

#define SCROLL_WHEEL_UP 4
#define SCROLL_WHEEL_DOWN 5
#define SCROLL_WHEEL_LEFT 6
#define SCROLL_WHEEL_RIGHT 7
#define SCROLL_COLUMNS 8
#define SCROLL_FIRST_MS 400
#define SCROLL_REPEAT_MS 100
#define SCROLL_LINES_DEFAULT 3

#define SCROLL_ARROW_UP 0x25b2u
#define SCROLL_ARROW_DOWN 0x25bcu
#define SCROLL_TRACK 0x2591u
#define SCROLL_THUMB 0x2588u

enum scroll_part {
    SCROLL_NONE,
    SCROLL_UP_ARROW,
    SCROLL_DOWN_ARROW,
    SCROLL_PAGE_UP,
    SCROLL_PAGE_DOWN,
    SCROLL_THUMB_PART
};

enum scroll_action {
    SCROLL_PRESS,
    SCROLL_RELEASE,
    SCROLL_MOVE
};

/* Where the bar of a window is, in cells of the screen. */
struct scrollbar {
    int column;
    int row;                    /* The up arrow. */
    int rows;                   /* All cells, the arrows included. */
    int track;                  /* The cells between the arrows. */
    int start;                  /* The first cell of the thumb in the track. */
    int length;                 /* The cells of the thumb. */
    int plain;                  /* The whole text is shown: track only. */
};

/* What a held mouse button does on a bar, between a press and the release. */
struct scrollctl {
    int window_id;              /* The window of the bar, or zero. */
    enum scroll_part part;      /* The part which is held. */
    int grab;                   /* Cells from the thumb start to the mouse. */
    int row;                    /* The last row of the mouse. */
    long long next;             /* The time of the next repeat. */
};


/* The thumb of a bar of "track" cells for a text of "total" lines of which
 * "visible" are shown from line "top" (from zero).  Sets the first cell and
 * the length of the thumb; the thumb is inside the track and at least one cell
 * long; start is zero only if top is zero, and the last cell is used only if
 * top is the last line on which the view scrolls.  A track of no cells gives
 * zeros. */
void
scrollbar_thumb(size_t total, size_t top, size_t visible, int track,
                int *start, int *length);


/* The top line for the thumb which starts at a cell: the inverse of
 * scrollbar_thumb. */
size_t
scrollbar_top_for(size_t total, int track, int length, int start);


/* Where the bar of a window is.  Returns nonzero if the window has none. */
int
scrollbar_layout(const struct windows *windows, struct window *window,
                 struct scrollbar *bar);


/* The part of a bar at a row, or SCROLL_NONE when it is plain or the row is
 * outside. */
enum scroll_part
scrollbar_part_at(const struct scrollbar *bar, int row);


/* Scroll the view of a window by lines, down (toward the last line) or up,
 * and by columns, right or left.  The cursor rules are in the comment above.
 * Return nonzero if the text moved. */
int
scrollbar_scroll_lines(const struct windows *windows, struct window *window,
                       int down, size_t lines);


int
scrollbar_scroll_columns(const struct windows *windows, struct window *window,
                         int right, size_t columns);


/* Draw the bar of a window (nothing for a window with none). */
void
scrollbar_draw(const struct windows *windows, struct window *window,
               struct screen *screen);


/* A mouse event.  Returns nonzero if the bar or the wheel used it: a wheel
 * press anywhere in a window, any event of the bar of a window and the events
 * of a thumb drag which began on it.  "mods" has MOD_SHIFT and MOD_CTRL
 * (keynames.h), "lines" is mouse::wheel_lines and "now" the time in
 * milliseconds. */
int
scrollctl_event(struct scrollctl *ctl, const struct windows *windows,
                enum scroll_action action, int button, int column, int row,
                int mods, long lines, long long now);


/* Do what a repeat is due.  Returns nonzero if the text moved. */
int
scrollctl_tick(struct scrollctl *ctl, const struct windows *windows,
               long long now);


/* The milliseconds until the next repeat, or -1 if there is none. */
int
scrollctl_wait(const struct scrollctl *ctl, long long now);

#endif
