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
 * The scroll wheel and the scroll bar.  See scrollbar.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "scrollbar.h"

#include "colors.h"
#include "keynames.h"
#include "conv.h"

#include <stdint.h>

#define FG_TRACK COLOR_FG(ROLE_SCROLLBAR)
#define BG_TRACK COLOR_BG(ROLE_SCROLLBAR)
#define FG_THUMB COLOR_FG(ROLE_SCROLLTHUMB)
#define BG_THUMB COLOR_BG(ROLE_SCROLLTHUMB)


/* The conversion from the cells of the screen (int) to sizes is here. */
static size_t
to_size(long value)
{
    return value > 0 ? conv_size(value) : 0;
}


static int
to_int(uint64_t value)
{
    return value > INT32_MAX ? INT32_MAX : conv_uint_to_int(value);
}


void
scrollbar_thumb(size_t total, size_t top, size_t visible, int track,
                int *start, int *length)
{
    uint64_t lines = total > 0 ? total : 1;
    uint64_t shown = visible < lines ? visible : lines;
    uint64_t last = lines - 1;
    uint64_t cells = to_size(track);
    uint64_t size;
    uint64_t range;
    uint64_t place;
    uint64_t at = top < last ? top : last;

    *start = 0;
    *length = 0;
    if (cells == 0) {
        return;
    }
    size = cells * shown / lines;
    if (size < 1) {
        size = 1;
    }
    range = cells - size;
    place = 0;
    if (last > 0 && range > 0) {
        place = range * at / last;
        if (at >= last) {
            place = range;
        } else if (at > 0 && range >= 2) {
            if (place < 1) {
                place = 1;
            } else if (place > range - 1) {
                place = range - 1;
            }
        }
    }
    *start = to_int(place);
    *length = to_int(size);
}


size_t
scrollbar_top_for(size_t total, int track, int length, int start)
{
    uint64_t last = total > 0 ? total - 1 : 0;
    uint64_t range = to_size(track) > to_size(length) ?
        to_size(track) - to_size(length) : 0;
    uint64_t place = to_size(start);

    if (range == 0 || last == 0) {
        return 0;
    }
    if (place >= range) {
        return last;
    }

    return (place * last + range - 1) / range;
}


int
scrollbar_layout(const struct windows *windows, struct window *window,
                 struct scrollbar *bar)
{
    const struct view *view;
    size_t total;

    if (windows_has_scrollbar(windows, window) == 0) {
        return 1;
    }
    view = windows_view(windows, window);
    total = buffer_cursor_lines(window->entry->buffer);
    bar->column = window->x + window->width - 1;
    bar->row = window->y + 1;
    bar->rows = window->height - 1;
    bar->track = bar->rows - 2;
    bar->plain = window->term != 0 ||
        (view->top == 0 && total <= view->height);
    bar->start = 0;
    bar->length = 0;
    if (bar->plain == 0) {
        scrollbar_thumb(total, view->top, view->height, bar->track,
                        &bar->start, &bar->length);
    }

    return 0;
}


enum scroll_part
scrollbar_part_at(const struct scrollbar *bar, int row)
{
    int cell;

    if (bar->plain != 0 || row < bar->row || row >= bar->row + bar->rows) {
        return SCROLL_NONE;
    }
    if (row == bar->row) {
        return SCROLL_UP_ARROW;
    }
    if (row == bar->row + bar->rows - 1) {
        return SCROLL_DOWN_ARROW;
    }
    cell = row - bar->row - 1;
    if (cell < bar->start) {
        return SCROLL_PAGE_UP;
    }
    if (cell >= bar->start + bar->length) {
        return SCROLL_PAGE_DOWN;
    }

    return SCROLL_THUMB_PART;
}


int
scrollbar_scroll_lines(const struct windows *windows, struct window *window,
                       int down, size_t lines)
{
    struct view *view = windows_view(windows, window);
    size_t total = buffer_cursor_lines(window->entry->buffer);
    size_t before = view->top;

    if (window->term != 0 || lines == 0 ||
        (view->top == 0 && total <= view->height)) {
        return 0;
    }
    if (down != 0) {
        view_scroll_down(view, lines);
    } else {
        view_scroll_up(view, lines);
    }

    return view->top != before;
}


/* The column after the last character of the widest line which is shown. */
static size_t
widest_shown(const struct view *view)
{
    size_t lines = buffer_line_count(view->buffer);
    size_t widest = 0;
    size_t i;

    for (i = 0; i < view->height && view->top + i < lines; i++) {
        size_t end = buffer_end_column(view->buffer, view->top + i);

        if (end > widest) {
            widest = end;
        }
    }

    return widest;
}


int
scrollbar_scroll_columns(const struct windows *windows, struct window *window,
                         int right, size_t columns)
{
    struct view *view = windows_view(windows, window);
    size_t before = view->left;
    size_t widest;

    if (window->term != 0 || columns == 0) {
        return 0;
    }
    if (right == 0) {
        view->left = view->left > columns ? view->left - columns : 0;
    } else {
        /* The text scrolls until the end of the widest line shown is at the
         * right edge, and not when everything is shown already. */
        widest = widest_shown(view);
        if (widest > view->width && view->left < widest - view->width) {
            view->left = columns > widest - view->width - view->left ?
                widest - view->width : view->left + columns;
        }
    }
    if (view->left == before) {
        return 0;
    }
    view_other_command(view);
    if (view->column < view->left) {
        view->column = view->left;
        view->wanted = view->column;
    } else if (view->width > 0 && view->column >= view->left + view->width) {
        view->column = view->left + view->width - 1;
        view->wanted = view->column;
    }

    return 1;
}


void
scrollbar_draw(const struct windows *windows, struct window *window,
               struct screen *screen)
{
    struct scrollbar bar;
    int current = window == windows->current;
    uint8_t fg = current != 0 ? COLOR_FG(ROLE_BORDER) :
        COLOR_FG(ROLE_BORDER_INACTIVE);
    uint8_t bg = current != 0 ? COLOR_BG(ROLE_BORDER) :
        COLOR_BG(ROLE_BORDER_INACTIVE);
    struct screen_control control;

    if (scrollbar_layout(windows, window, &bar) != 0) {
        return;
    }
    control.kind = SCREEN_CTL_BAR;
    control.column = bar.column;
    control.row = bar.row;
    control.width = 1;
    control.height = bar.rows;
    control.flags = SCREEN_CTL_WINDOW | (bar.plain != 0 ? SCREEN_CTL_PLAIN : 0);
    control.start = bar.start;
    control.length = bar.length;
    screen_control_add(screen, &control);
    if (bar.plain != 0) {
        screen_fill(screen, bar.column, bar.row, 1, bar.rows, SCROLL_TRACK,
                    FG_TRACK, BG_TRACK);

        return;
    }
    screen_put(screen, bar.column, bar.row, SCROLL_ARROW_UP, fg, bg);
    screen_fill(screen, bar.column, bar.row + 1, 1, bar.track, SCROLL_TRACK,
                FG_TRACK, BG_TRACK);
    screen_fill(screen, bar.column, bar.row + 1 + bar.start, 1, bar.length,
                SCROLL_THUMB, FG_THUMB, BG_THUMB);
    screen_put(screen, bar.column, bar.row + bar.rows - 1, SCROLL_ARROW_DOWN,
               fg, bg);
}


/* The lines of a page of a window: its height less one line. */
static size_t
page_lines(const struct windows *windows, struct window *window)
{
    size_t height = windows_view(windows, window)->height;

    return height > 1 ? height - 1 : 1;
}


/* Scroll for a part of the bar once. */
static int
part_scroll(const struct windows *windows, struct window *window,
            enum scroll_part part)
{
    size_t page = page_lines(windows, window);

    if (part == SCROLL_UP_ARROW) {
        return scrollbar_scroll_lines(windows, window, 0, 1);
    }
    if (part == SCROLL_DOWN_ARROW) {
        return scrollbar_scroll_lines(windows, window, 1, 1);
    }
    if (part == SCROLL_PAGE_UP) {
        return scrollbar_scroll_lines(windows, window, 0, page);
    }
    if (part == SCROLL_PAGE_DOWN) {
        return scrollbar_scroll_lines(windows, window, 1, page);
    }

    return 0;
}


static void
ctl_clear(struct scrollctl *ctl)
{
    ctl->window_id = 0;
    ctl->part = SCROLL_NONE;
    ctl->grab = 0;
    ctl->row = 0;
    ctl->next = 0;
}


/* The wheel over a window. */
static int
wheel(const struct windows *windows, int button, int column, int row,
      int mods, long lines)
{
    struct window *window = windows_window_at(windows, column, row);
    size_t amount = to_size(lines > 0 ? lines : SCROLL_LINES_DEFAULT);

    if (window == NULL || window->term != 0) {
        return 0;
    }
    if ((mods & (MOD_SHIFT | MOD_CTRL)) != 0) {
        amount = page_lines(windows, window);
    }
    if (button == SCROLL_WHEEL_UP || button == SCROLL_WHEEL_DOWN) {
        scrollbar_scroll_lines(windows, window,
                               button == SCROLL_WHEEL_DOWN, amount);
    } else {
        scrollbar_scroll_columns(windows, window,
                                 button == SCROLL_WHEEL_RIGHT,
                                 SCROLL_COLUMNS);
    }

    return 1;
}


/* The thumb of a drag goes where the mouse is: scroll to the line. */
static void
drag_to(struct scrollctl *ctl, const struct windows *windows, int row)
{
    struct window *window = windows_find(windows, ctl->window_id);
    struct scrollbar bar;
    struct view *view;
    size_t total;
    size_t top;
    int start;

    if (window == NULL || scrollbar_layout(windows, window, &bar) != 0) {
        ctl_clear(ctl);

        return;
    }
    view = windows_view(windows, window);
    total = buffer_cursor_lines(window->entry->buffer);
    start = row - bar.row - 1 - ctl->grab;
    if (start < 0) {
        start = 0;
    }
    if (start > bar.track - bar.length) {
        start = bar.track - bar.length;
    }
    top = scrollbar_top_for(total, bar.track, bar.length, start);
    if (top < view->top) {
        scrollbar_scroll_lines(windows, window, 0, view->top - top);
    } else if (top > view->top) {
        scrollbar_scroll_lines(windows, window, 1, top - view->top);
    }
}


/* A press of the left button on a bar. */
static int
bar_press(struct scrollctl *ctl, const struct windows *windows, int column,
          int row, long long now)
{
    struct window *window = windows_window_at(windows, column, row);
    struct scrollbar bar;

    ctl_clear(ctl);
    if (window == NULL || scrollbar_layout(windows, window, &bar) != 0 ||
        column != bar.column || row < bar.row || row >= bar.row + bar.rows) {
        return 0;
    }
    ctl->part = scrollbar_part_at(&bar, row);
    if (ctl->part == SCROLL_NONE) {
        return 1;
    }
    ctl->window_id = window->id;
    ctl->row = row;
    if (ctl->part == SCROLL_THUMB_PART) {
        ctl->grab = row - bar.row - 1 - bar.start;

        return 1;
    }
    part_scroll(windows, window, ctl->part);
    ctl->next = now + SCROLL_FIRST_MS;

    return 1;
}


int
scrollctl_event(struct scrollctl *ctl, const struct windows *windows,
                enum scroll_action action, int button, int column, int row,
                int mods, long lines, long long now)
{
    if (action == SCROLL_PRESS && button >= SCROLL_WHEEL_UP &&
        button <= SCROLL_WHEEL_RIGHT) {
        return wheel(windows, button, column, row, mods, lines);
    }
    if (action == SCROLL_PRESS && button == 1) {
        return bar_press(ctl, windows, column, row, now);
    }
    if (ctl->part == SCROLL_NONE) {
        return 0;
    }
    if (action == SCROLL_MOVE) {
        ctl->row = row;
        if (ctl->part == SCROLL_THUMB_PART) {
            drag_to(ctl, windows, row);
        }

        return 1;
    }
    if (action == SCROLL_RELEASE && button == 1) {
        ctl_clear(ctl);

        return 1;
    }

    return 0;
}


int
scrollctl_tick(struct scrollctl *ctl, const struct windows *windows,
               long long now)
{
    struct window *window;
    struct scrollbar bar;
    int moved;

    if (ctl->part == SCROLL_NONE || ctl->part == SCROLL_THUMB_PART ||
        now < ctl->next) {
        return 0;
    }
    window = windows_find(windows, ctl->window_id);
    if (window == NULL || scrollbar_layout(windows, window, &bar) != 0) {
        ctl_clear(ctl);

        return 0;
    }
    if ((ctl->part == SCROLL_PAGE_UP || ctl->part == SCROLL_PAGE_DOWN) &&
        scrollbar_part_at(&bar, ctl->row) != ctl->part) {
        /* The thumb has reached the mouse: the track stops repeating. */
        ctl->part = SCROLL_NONE;

        return 0;
    }
    moved = part_scroll(windows, window, ctl->part);
    ctl->next = now + SCROLL_REPEAT_MS;

    return moved;
}


int
scrollctl_wait(const struct scrollctl *ctl, long long now)
{
    long long wait;

    if (ctl->part == SCROLL_NONE || ctl->part == SCROLL_THUMB_PART) {
        return -1;
    }
    wait = ctl->next - now;

    return wait < 0 ? 0 : wait > INT32_MAX ? INT32_MAX : conv_int(wait);
}
