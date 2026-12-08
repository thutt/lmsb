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
 * Unit test of the scroll wheel and the scroll bar (src/scrollbar.c): the
 * arithmetic of the thumb, the cells of the bar in a screen, the wheel with
 * its cursor rules and limits, the mouse on the arrows, the track and the
 * thumb with the times of the repeats, split windows, the configuration keys
 * and the colors of the roles in the schemes.  No display is needed, and no
 * test depends on the clock: the time is a number which the test gives.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "config.h"
#include "editor.h"
#include "keynames.h"
#include "scrollbar.h"
#include "windraw.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>

#define COLUMNS 80
#define ROWS 25

static struct editor editor;
static struct screen *screen;
static struct scrollctl ctl;
static long long now;
static long wheel_lines = 3;


static void
start(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];

    CHECK(editor_init(&editor, COLUMNS, ROWS - 1) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    screen = screen_new(COLUMNS, ROWS);
    CHECK(screen != NULL);
    windows_set_scrollbar(&editor.windows, 1);
    memset(&ctl, 0, sizeof ctl);
    now = 1000;
    wheel_lines = 3;
}


static void
stop(void)
{
    screen_free(screen);
    editor_free(&editor);
}


/* A text of "count" lines, each with the number of the line, and the cursor
 * at the first line. */
static void
load_lines(size_t count, size_t width)
{
    size_t size = count * (width + 1);
    char *text = malloc(size + 1);
    size_t i;

    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    for (i = 0; i < count; i++) {
        char *line = text + i * (width + 1);
        char label[32];
        size_t length;

        snprintf(label, sizeof label, "L%zu", i + 1);
        length = strlen(label);
        memset(line, 'x', width);
        memcpy(line, label, length < width ? length : width);
        line[width] = '\n';
    }
    buffer_load_bytes(editor.buffer, text, size);
    free(text);
    view_goto(&editor.view, 0, 0);
}


static struct window *
window_at_index(size_t index)
{
    return windows_at(&editor.windows, index);
}


static struct view *
view_of(struct window *window)
{
    return windows_view(&editor.windows, window);
}


static void
draw(void)
{
    windraw_draw(&editor.windows, screen);
}


static uint32_t
glyph(int column, int row)
{
    return screen_cell(screen, column, row)->ch;
}


/* One mouse event for the bars and the wheel. */
static int
mouse(enum scroll_action action, int button, int column, int row, int mods)
{
    return scrollctl_event(&ctl, &editor.windows, action, button, column, row,
                           mods, wheel_lines, now);
}


static int
wheel(int button, int column, int row, int mods)
{
    return mouse(SCROLL_PRESS, button, column, row, mods);
}


static void
test_thumb(void)
{
    static const size_t totals[] = { 1, 2, 10, 24, 100, 300000 };
    static const size_t visibles[] = { 1, 5, 23 };
    static const int tracks[] = { 1, 2, 3, 10, 21, 60 };
    size_t t;
    size_t v;
    size_t k;
    int start;
    int length;

    /* Values worked out by hand. */
    scrollbar_thumb(100, 0, 20, 20, &start, &length);
    CHECK(start == 0 && length == 4);
    scrollbar_thumb(100, 99, 20, 20, &start, &length);
    CHECK(start == 16 && length == 4);
    scrollbar_thumb(100, 50, 20, 20, &start, &length);
    CHECK(start == 8 && length == 4);
    scrollbar_thumb(300000, 0, 20, 21, &start, &length);
    CHECK(start == 0 && length == 1);
    scrollbar_thumb(300000, 299999, 20, 21, &start, &length);
    CHECK(start == 20 && length == 1);
    scrollbar_thumb(300000, 150000, 20, 21, &start, &length);
    CHECK(start == 10 && length == 1);
    scrollbar_thumb(10, 0, 5, 20, &start, &length);
    CHECK(start == 0 && length == 10);
    scrollbar_thumb(10, 9, 5, 20, &start, &length);
    CHECK(start == 10 && length == 10);

    /* A track with no cells, a text with no lines, and a top too far. */
    scrollbar_thumb(100, 5, 20, 0, &start, &length);
    CHECK(start == 0 && length == 0);
    scrollbar_thumb(0, 0, 20, 5, &start, &length);
    CHECK(start == 0 && length == 5);
    scrollbar_thumb(100, 5000, 20, 20, &start, &length);
    CHECK(start == 16 && length == 4);

    /* A single page fills the track. */
    scrollbar_thumb(20, 0, 20, 10, &start, &length);
    CHECK(start == 0 && length == 10);
    scrollbar_thumb(5, 0, 20, 10, &start, &length);
    CHECK(start == 0 && length == 10);

    /* The properties, for many sizes of text, window and track. */
    for (t = 0; t < sizeof totals / sizeof totals[0]; t++) {
        for (v = 0; v < sizeof visibles / sizeof visibles[0]; v++) {
            size_t total = totals[t];
            size_t visible = visibles[v];

            for (k = 0; k < sizeof tracks / sizeof tracks[0]; k++) {
                int track = tracks[k];
                size_t last = total - 1;
                size_t top;
                int before = -1;
                size_t step = last / 97 + 1;
                int range;

                for (top = 0; top <= last; top += step) {
                    scrollbar_thumb(total, top, visible, track, &start,
                                    &length);
                    CHECK(length >= 1 && length <= track);
                    CHECK(start >= 0 && start + length <= track);
                    CHECK(start >= before);
                    if (top == 0) {
                        CHECK(start == 0);
                    }
                    before = start;
                }
                scrollbar_thumb(total, last, visible, track, &start,
                                &length);
                CHECK(start + length == track);
                scrollbar_thumb(total, 0, visible, track, &start, &length);
                range = track - length;
                CHECK(start == 0);

                /* The thumb has left the first cell for the second line and
                 * has not reached the last for the one before the last. */
                if (last >= 2 && range >= 2) {
                    scrollbar_thumb(total, 1, visible, track, &start,
                                    &length);
                    CHECK(start >= 1);
                    scrollbar_thumb(total, last - 1, visible, track, &start,
                                    &length);
                    CHECK(start <= range - 1);
                }

                /* The inverse: the top for a thumb gives the same thumb. */
                for (before = 0; before <= range; before++) {
                    size_t where = scrollbar_top_for(total, track, length,
                                                     before);
                    int again;
                    int again_length;

                    CHECK(where <= last);
                    scrollbar_thumb(total, where, visible, track, &again,
                                    &again_length);
                    CHECK(again_length == length);
                    if (last >= conv_size(range)) {
                        CHECK(again == before);
                    }
                }
            }
        }
    }

    /* The ends of the inverse. */
    CHECK(scrollbar_top_for(100, 20, 4, 0) == 0);
    CHECK(scrollbar_top_for(100, 20, 4, 16) == 99);
    CHECK(scrollbar_top_for(100, 20, 4, 99) == 99);
    CHECK(scrollbar_top_for(100, 20, 4, -3) == 0);
    CHECK(scrollbar_top_for(300000, 21, 1, 20) == 299999);
    CHECK(scrollbar_top_for(1, 20, 4, 8) == 0);
    CHECK(scrollbar_top_for(100, 4, 4, 0) == 0);

    /* The bar of a big file costs the same: it is only arithmetic. */
    scrollbar_thumb(4000000000u, 3999999999u, 50, 40, &start, &length);
    CHECK(start == 39 && length == 1);
    scrollbar_thumb(4000000000u, 2000000000u, 50, 40, &start, &length);
    CHECK(start == 19 && length == 1);
}


static void
test_layout_and_cells(void)
{
    struct window *window;
    struct scrollbar bar;
    int x;
    int y;
    int width;
    int height;
    int row;

    start();
    window = window_at_index(0);
    windows_text_rect(&editor.windows, window, &x, &y, &width, &height);
    CHECK(windows_has_scrollbar(&editor.windows, window) != 0);
    CHECK(x == 0 && y == 1 && width == COLUMNS - 1 && height == ROWS - 1);
    CHECK(view_of(window)->width == COLUMNS - 1);
    CHECK(view_of(window)->height == conv_size(height));

    /* A short text: the bar is plain. */
    load_lines(5, 20);
    draw();
    CHECK(scrollbar_layout(&editor.windows, window, &bar) == 0);
    CHECK(bar.plain != 0 && bar.column == COLUMNS - 1 && bar.row == 1);
    CHECK(bar.rows == height && bar.track == height - 2);
    for (row = 1; row <= height; row++) {
        CHECK(glyph(COLUMNS - 1, row) == SCROLL_TRACK);
        CHECK(screen_cell(screen, COLUMNS - 1, row)->fg ==
              COLOR_FG(ROLE_SCROLLBAR));
        CHECK(screen_cell(screen, COLUMNS - 1, row)->bg ==
              COLOR_BG(ROLE_SCROLLBAR));
    }
    CHECK(glyph(COLUMNS - 2, 1) == 'L' || glyph(COLUMNS - 2, 1) == ' ');
    CHECK(scrollbar_part_at(&bar, 1) == SCROLL_NONE);
    CHECK(screen->control_count == 1);
    CHECK((screen->controls[0].flags & SCREEN_CTL_PLAIN) != 0);

    /* A long text: arrows, track and thumb. */
    load_lines(100, 20);
    draw();
    CHECK(scrollbar_layout(&editor.windows, window, &bar) == 0);
    CHECK(bar.plain == 0 && bar.start == 0 && bar.length >= 1);
    CHECK(glyph(COLUMNS - 1, bar.row) == SCROLL_ARROW_UP);
    CHECK(glyph(COLUMNS - 1, bar.row + bar.rows - 1) == SCROLL_ARROW_DOWN);
    CHECK(screen_cell(screen, COLUMNS - 1, bar.row)->fg ==
          COLOR_FG(ROLE_BORDER));
    CHECK(screen_cell(screen, COLUMNS - 1, bar.row)->bg ==
          COLOR_BG(ROLE_BORDER));
    for (row = 0; row < bar.track; row++) {
        struct cell *cell = screen_cell(screen, COLUMNS - 1,
                                        bar.row + 1 + row);

        if (row >= bar.start && row < bar.start + bar.length) {
            CHECK(cell->ch == SCROLL_THUMB);
            CHECK(cell->fg == COLOR_FG(ROLE_SCROLLTHUMB));
            CHECK(cell->bg == COLOR_BG(ROLE_SCROLLTHUMB));
        } else {
            CHECK(cell->ch == SCROLL_TRACK);
            CHECK(cell->fg == COLOR_FG(ROLE_SCROLLBAR));
            CHECK(cell->bg == COLOR_BG(ROLE_SCROLLBAR));
        }
    }
    /* The bar is also a control of the screen (worklist C94): the front
     * end paints it, with the place of the thumb. */
    CHECK(screen->control_count == 1);
    CHECK(screen->controls[0].kind == SCREEN_CTL_BAR);
    CHECK(screen->controls[0].column == bar.column &&
          screen->controls[0].row == bar.row);
    CHECK(screen->controls[0].height == bar.rows &&
          screen->controls[0].width == 1);
    CHECK(screen->controls[0].start == bar.start &&
          screen->controls[0].length == bar.length);
    CHECK((screen->controls[0].flags & SCREEN_CTL_WINDOW) != 0);
    CHECK((screen->controls[0].flags & SCREEN_CTL_PLAIN) == 0);
    CHECK(scrollbar_part_at(&bar, bar.row) == SCROLL_UP_ARROW);
    CHECK(scrollbar_part_at(&bar, bar.row + bar.rows - 1) ==
          SCROLL_DOWN_ARROW);
    CHECK(scrollbar_part_at(&bar, bar.row + 1) == SCROLL_THUMB_PART);
    CHECK(scrollbar_part_at(&bar, bar.row + bar.rows - 2) ==
          SCROLL_PAGE_DOWN);
    CHECK(scrollbar_part_at(&bar, bar.row + 1 + bar.start + bar.length) ==
          SCROLL_PAGE_DOWN);
    CHECK(scrollbar_part_at(&bar, bar.row + bar.start + bar.length) ==
          SCROLL_THUMB_PART);
    CHECK(scrollbar_part_at(&bar, bar.row - 1) == SCROLL_NONE);
    CHECK(scrollbar_part_at(&bar, bar.row + bar.rows) == SCROLL_NONE);

    /* A text of exactly the lines of the window is plain; one more is not. */
    load_lines(conv_size(height - 1), 20);
    CHECK(buffer_cursor_lines(editor.buffer) == conv_size(height));
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.plain != 0);
    load_lines(conv_size(height), 20);
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.plain == 0);
    load_lines(100, 20);
    draw();
    scrollbar_layout(&editor.windows, window, &bar);

    /* The title row of the window is not part of the bar. */
    CHECK(glyph(COLUMNS - 1, 0) != SCROLL_ARROW_UP);

    /* At the last line the thumb is at the bottom of the track. */
    view_goto_line(&editor.view, 99);
    editor_command(&editor, "end_of_buffer");
    draw();
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.start + bar.length <= bar.track);
    CHECK(bar.start > 0);

    /* The setting off: no bar, and the text has the whole width. */
    windows_set_scrollbar(&editor.windows, 0);
    windows_text_rect(&editor.windows, window, &x, &y, &width, &height);
    CHECK(width == COLUMNS);
    CHECK(windows_has_scrollbar(&editor.windows, window) == 0);
    CHECK(view_of(window)->width == COLUMNS);
    CHECK(scrollbar_layout(&editor.windows, window, &bar) != 0);
    draw();
    for (row = 1; row < ROWS; row++) {
        CHECK(glyph(COLUMNS - 1, row) != SCROLL_THUMB);
        CHECK(glyph(COLUMNS - 1, row) != SCROLL_TRACK);
        CHECK(glyph(COLUMNS - 1, row) != SCROLL_ARROW_UP);
    }
    windows_set_scrollbar(&editor.windows, 1);
    CHECK(windows_has_scrollbar(&editor.windows, window) != 0);
    CHECK(view_of(window)->width == COLUMNS - 1);
    stop();
}


static void
test_small_windows(void)
{
    struct window *window;

    start();
    window = window_at_index(0);
    windows_resize(&editor.windows, WINDOW_BAR_WIDTH - 1, 24);
    CHECK(windows_has_scrollbar(&editor.windows, window) == 0);
    CHECK(view_of(window)->width == WINDOW_BAR_WIDTH - 1);
    windows_resize(&editor.windows, WINDOW_BAR_WIDTH, 24);
    CHECK(windows_has_scrollbar(&editor.windows, window) != 0);
    CHECK(view_of(window)->width == WINDOW_BAR_WIDTH - 1);
    windows_resize(&editor.windows, 40, WINDOW_BAR_HEIGHT - 1);
    CHECK(windows_has_scrollbar(&editor.windows, window) == 0);
    windows_resize(&editor.windows, 40, WINDOW_BAR_HEIGHT);
    CHECK(windows_has_scrollbar(&editor.windows, window) != 0);
    load_lines(50, 10);
    draw();

    /* The smallest bar: two arrows and one cell of track. */
    CHECK(glyph(39, 1) == SCROLL_ARROW_UP);
    CHECK(glyph(39, 3) == SCROLL_ARROW_DOWN);
    CHECK(glyph(39, 2) == SCROLL_THUMB);
    stop();
}


static void
test_split_windows(void)
{
    struct window *left;
    struct window *right;
    struct window *lower;
    struct scrollbar bar_left;
    struct scrollbar bar_right;
    int x;
    int y;
    int width;
    int height;

    start();
    load_lines(200, 20);
    left = window_at_index(0);
    right = windows_split(&editor.windows, left, WINDOW_SIDE_BY_SIDE);
    CHECK(right != NULL);
    windows_layout(&editor.windows);
    draw();

    /* The bar of the left window takes the place of the border column, so
     * the text is as wide as it was with the border. */
    windows_text_rect(&editor.windows, left, &x, &y, &width, &height);
    CHECK(left->border != 0 && width == left->width - 1);
    CHECK(scrollbar_layout(&editor.windows, left, &bar_left) == 0);
    CHECK(bar_left.column == left->x + left->width - 1);
    CHECK(glyph(bar_left.column, 0) == 0x2502);
    CHECK(glyph(bar_left.column, 1) == SCROLL_ARROW_UP);
    windows_text_rect(&editor.windows, right, &x, &y, &width, &height);
    CHECK(right->border == 0 && width == right->width - 1);
    CHECK(scrollbar_layout(&editor.windows, right, &bar_right) == 0);
    CHECK(bar_right.column == COLUMNS - 1);
    CHECK(glyph(COLUMNS - 1, 1) == SCROLL_ARROW_UP);

    /* Each window has a bar of its own, with its own thumb. */
    CHECK(scrollbar_scroll_lines(&editor.windows, right, 1, 100) != 0);
    draw();
    scrollbar_layout(&editor.windows, left, &bar_left);
    scrollbar_layout(&editor.windows, right, &bar_right);
    CHECK(bar_left.start == 0);
    CHECK(bar_right.start > 0);
    CHECK(glyph(COLUMNS - 1, 1 + 1 + bar_right.start) == SCROLL_THUMB);
    CHECK(glyph(left->width - 1, 1 + 1 + bar_left.start) == SCROLL_THUMB);

    /* Stacked: the bar is under the title row of each window. */
    lower = windows_split(&editor.windows, left, WINDOW_STACKED);
    CHECK(lower != NULL);
    windows_layout(&editor.windows);
    draw();
    CHECK(scrollbar_layout(&editor.windows, left, &bar_left) == 0);
    CHECK(bar_left.row == left->y + 1);
    CHECK(bar_left.rows == left->height - 1);
    CHECK(glyph(bar_left.column, left->y) == 0x2502);
    CHECK(scrollbar_layout(&editor.windows, lower, &bar_right) == 0);
    CHECK(bar_right.row == lower->y + 1);
    CHECK(bar_right.column == lower->x + lower->width - 1);
    CHECK(glyph(bar_right.column, lower->y + 1) == SCROLL_ARROW_UP);

    /* A click on the bar of a window which is not the current one. */
    CHECK(window_at_index(0) == left);
    CHECK(editor.windows.current == left);
    CHECK(mouse(SCROLL_PRESS, 1, bar_right.column, bar_right.row +
                bar_right.rows - 1, 0) == 1);
    mouse(SCROLL_RELEASE, 1, bar_right.column, bar_right.row, 0);
    CHECK(view_of(lower)->top == 1);
    CHECK(editor.windows.current == left);
    stop();
}


static void
test_wheel(void)
{
    struct window *window;
    struct view *view;

    start();
    load_lines(100, 30);
    window = window_at_index(0);
    view = view_of(window);
    CHECK(view->top == 0 && view->line == 0);

    /* Three lines per notch, the cursor goes to the first line shown. */
    CHECK(wheel(SCROLL_WHEEL_DOWN, 10, 5, 0) == 1);
    CHECK(view->top == 3 && view->line == 3);
    CHECK(wheel(SCROLL_WHEEL_UP, 10, 5, 0) == 1);
    CHECK(view->top == 0 && view->line == 3);

    /* The cursor stays at its place in the text while it is shown. */
    view_goto(view, 10, 7);
    view->wanted = 7;
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 3 && view->line == 10 && view->column == 7);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 12 && view->line == 12 && view->column == 7);
    view_goto(view, 60, 7);

    /* Up: the cursor goes to the last line shown, with the wanted column. */
    {
        size_t before;

        view->top = view->line + 1 - view->height;
        before = view->top;
        CHECK(view->line == 60 && before + view->height == 61);
        wheel(SCROLL_WHEEL_UP, 10, 5, 0);
        CHECK(view->top == before - 3);
        CHECK(view->line == view->top + view->height - 1);
        CHECK(view->line == 57);
        CHECK(view->column == 7);
    }

    /* The setting of the number of lines. */
    view->top = 0;
    wheel_lines = 7;
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 7);
    wheel_lines = 1;
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 8);
    wheel_lines = 20;
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 28);
    wheel_lines = 0;
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 31);
    wheel_lines = 3;

    /* Shift or Ctrl with the wheel scrolls a page: the height less one. */
    view->top = 0;
    wheel(SCROLL_WHEEL_DOWN, 10, 5, MOD_SHIFT);
    CHECK(view->top == view->height - 1);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, MOD_CTRL);
    CHECK(view->top == 2 * (view->height - 1));
    wheel(SCROLL_WHEEL_UP, 10, 5, MOD_SHIFT | MOD_CTRL);
    CHECK(view->top == view->height - 1);
    wheel(SCROLL_WHEEL_UP, 10, 5, MOD_CTRL);
    CHECK(view->top == 0);

    /* The first line is the limit, and so is the last. */
    wheel(SCROLL_WHEEL_UP, 10, 5, 0);
    CHECK(view->top == 0);
    wheel(SCROLL_WHEEL_UP, 10, 5, MOD_SHIFT);
    CHECK(view->top == 0);
    {
        int i;
        size_t last = buffer_cursor_lines(editor.buffer) - 1;

        for (i = 0; i < 100; i++) {
            wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
        }
        CHECK(view->top == last);
        CHECK(view->line == last);
        wheel(SCROLL_WHEEL_DOWN, 10, 5, MOD_SHIFT);
        CHECK(view->top == last);
        CHECK(wheel(SCROLL_WHEEL_DOWN, 10, 5, 0) == 1);
        CHECK(view->top == last);
    }

    /* The wheel works over the bar. */
    view->top = 0;
    CHECK(wheel(SCROLL_WHEEL_DOWN, COLUMNS - 1, 5, 0) == 1);
    CHECK(view->top == 3);
    CHECK(wheel(SCROLL_WHEEL_DOWN, COLUMNS - 1, 1, 0) == 1);
    CHECK(view->top == 6);

    /* Outside every window, and with the bar off: still the window. */
    CHECK(wheel(SCROLL_WHEEL_DOWN, 10, ROWS + 5, 0) == 0);
    windows_set_scrollbar(&editor.windows, 0);
    CHECK(wheel(SCROLL_WHEEL_UP, COLUMNS - 1, 5, 0) == 1);
    CHECK(view->top == 3);

    /* Other buttons are not for the wheel code. */
    CHECK(mouse(SCROLL_PRESS, 2, 10, 5, 0) == 0);
    CHECK(mouse(SCROLL_PRESS, 3, 10, 5, 0) == 0);
    CHECK(mouse(SCROLL_PRESS, 1, 10, 5, 0) == 0);
    CHECK(mouse(SCROLL_RELEASE, 4, 10, 5, 0) == 0);
    CHECK(view->top == 3);
    stop();
}


static void
test_wheel_short_text(void)
{
    struct window *window;
    struct view *view;

    start();
    load_lines(5, 30);
    window = window_at_index(0);
    view = view_of(window);
    view_goto(view, 2, 4);
    CHECK(wheel(SCROLL_WHEEL_DOWN, 10, 5, 0) == 1);
    CHECK(view->top == 0 && view->line == 2 && view->column == 4);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, MOD_SHIFT);
    CHECK(view->top == 0 && view->line == 2);
    wheel(SCROLL_WHEEL_UP, 10, 5, 0);
    CHECK(view->top == 0 && view->line == 2);
    wheel(SCROLL_WHEEL_RIGHT, 10, 5, 0);
    CHECK(view->left == 0 && view->column == 4);

    /* Exactly one page: every line is shown, so nothing scrolls.  One line
     * more and it does. */
    load_lines(view->height - 1, 10);
    CHECK(buffer_cursor_lines(editor.buffer) == view->height);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 0);
    load_lines(view->height, 10);
    wheel(SCROLL_WHEEL_DOWN, 10, 5, 0);
    CHECK(view->top == 3);
    stop();
}


static void
test_wheel_in_other_window(void)
{
    struct window *left;
    struct window *right;
    struct view *left_view;
    struct view *right_view;

    start();
    load_lines(100, 30);
    left = window_at_index(0);
    right = windows_split(&editor.windows, left, WINDOW_SIDE_BY_SIDE);
    CHECK(right != NULL);
    windows_layout(&editor.windows);
    left_view = view_of(left);
    right_view = view_of(right);

    /* The wheel over the right window scrolls it, not the current one. */
    CHECK(editor.windows.current == left);
    CHECK(wheel(SCROLL_WHEEL_DOWN, 60, 5, 0) == 1);
    CHECK(right_view->top == 3);
    CHECK(left_view->top == 0);
    CHECK(editor.windows.current == left);
    CHECK(wheel(SCROLL_WHEEL_DOWN, 10, 5, 0) == 1);
    CHECK(left_view->top == 3 && right_view->top == 3);
    wheel(SCROLL_WHEEL_DOWN, left->width - 1, 5, 0);
    CHECK(left_view->top == 6 && right_view->top == 3);
    wheel(SCROLL_WHEEL_UP, 60, 5, MOD_SHIFT);
    CHECK(right_view->top == 0 && left_view->top == 6);

    /* The cursor of the other window follows the same rules. */
    right_view->line = 0;
    wheel(SCROLL_WHEEL_DOWN, 60, 5, 0);
    CHECK(right_view->top == 3 && right_view->line == 3);
    stop();
}


static void
test_wheel_columns(void)
{
    struct window *window;
    struct view *view;

    start();
    load_lines(40, 200);
    window = window_at_index(0);
    view = view_of(window);
    CHECK(wheel(SCROLL_WHEEL_RIGHT, 10, 5, 0) == 1);
    CHECK(view->left == 8 && view->top == 0);

    /* The cursor which would leave the window goes to the nearest column. */
    CHECK(view->column == 8 && view->wanted == 8);
    wheel(SCROLL_WHEEL_RIGHT, 10, 5, 0);
    CHECK(view->left == 16);
    wheel(SCROLL_WHEEL_LEFT, 10, 5, 0);
    CHECK(view->left == 8);
    wheel(SCROLL_WHEEL_LEFT, 10, 5, 0);
    wheel(SCROLL_WHEEL_LEFT, 10, 5, 0);
    CHECK(view->left == 0);
    wheel(SCROLL_WHEEL_LEFT, 10, 5, 0);
    CHECK(view->left == 0);

    /* The cursor in the window stays where it is. */
    view_goto(view, 3, 20);
    wheel(SCROLL_WHEEL_RIGHT, 10, 5, 0);
    CHECK(view->left == 8 && view->column == 20 && view->line == 3);

    /* The right end: the last column of the longest line is shown. */
    {
        int i;

        for (i = 0; i < 100; i++) {
            wheel(SCROLL_WHEEL_RIGHT, 10, 5, 0);
        }
        CHECK(view->left == 200 - view->width);
        CHECK(view->column < view->left + view->width);
        CHECK(view->column >= view->left);
    }

    /* The cursor at the right of the window goes to the last column shown. */
    view->left = 100;
    view_goto(view, 3, 100 + view->width - 1);
    wheel(SCROLL_WHEEL_LEFT, 10, 5, 0);
    CHECK(view->left == 92);
    CHECK(view->column == 92 + view->width - 1);
    stop();
}


static void
test_bar_buttons(void)
{
    struct window *window;
    struct view *view;
    struct scrollbar bar;
    int column = COLUMNS - 1;
    size_t page;

    start();
    load_lines(300, 20);
    window = window_at_index(0);
    view = view_of(window);
    page = view->height - 1;
    scrollbar_layout(&editor.windows, window, &bar);

    /* The down arrow: one line at once, then the repeats. */
    now = 5000;
    CHECK(mouse(SCROLL_PRESS, 1, column, bar.row + bar.rows - 1, 0) == 1);
    CHECK(view->top == 1 && view->line == 1);
    CHECK(scrollctl_wait(&ctl, now) == SCROLL_FIRST_MS);
    CHECK(scrollctl_tick(&ctl, &editor.windows, now + SCROLL_FIRST_MS - 1) ==
          0);
    CHECK(view->top == 1);
    CHECK(scrollctl_wait(&ctl, now + 100) == SCROLL_FIRST_MS - 100);
    CHECK(scrollctl_wait(&ctl, now + 100000) == 0);
    now += SCROLL_FIRST_MS;
    CHECK(scrollctl_tick(&ctl, &editor.windows, now) != 0);
    CHECK(view->top == 2);
    CHECK(scrollctl_wait(&ctl, now) == SCROLL_REPEAT_MS);
    CHECK(scrollctl_tick(&ctl, &editor.windows, now + SCROLL_REPEAT_MS - 1) ==
          0);
    now += SCROLL_REPEAT_MS;
    CHECK(scrollctl_tick(&ctl, &editor.windows, now) != 0);
    CHECK(view->top == 3);
    now += 5 * SCROLL_REPEAT_MS;
    CHECK(scrollctl_tick(&ctl, &editor.windows, now) != 0);
    CHECK(view->top == 4);

    /* The release stops the repeats. */
    CHECK(mouse(SCROLL_RELEASE, 1, column, bar.row + bar.rows - 1, 0) == 1);
    CHECK(scrollctl_wait(&ctl, now) == -1);
    now += 1000;
    CHECK(scrollctl_tick(&ctl, &editor.windows, now) == 0);
    CHECK(view->top == 4);
    CHECK(mouse(SCROLL_RELEASE, 1, column, bar.row, 0) == 0);

    /* The up arrow. */
    CHECK(mouse(SCROLL_PRESS, 1, column, bar.row, 0) == 1);
    CHECK(view->top == 3);
    mouse(SCROLL_RELEASE, 1, column, bar.row, 0);
    mouse(SCROLL_PRESS, 1, column, bar.row, 0);
    mouse(SCROLL_RELEASE, 1, column, bar.row, 0);
    mouse(SCROLL_PRESS, 1, column, bar.row, 0);
    mouse(SCROLL_RELEASE, 1, column, bar.row, 0);
    mouse(SCROLL_PRESS, 1, column, bar.row, 0);
    mouse(SCROLL_RELEASE, 1, column, bar.row, 0);
    CHECK(view->top == 0);
    mouse(SCROLL_PRESS, 1, column, bar.row, 0);
    CHECK(view->top == 0);
    now += 400;
    scrollctl_tick(&ctl, &editor.windows, now);
    CHECK(view->top == 0);
    mouse(SCROLL_RELEASE, 1, column, bar.row, 0);

    /* The track below the thumb: a page, repeating until the thumb is there
     * (the thumb of 300 lines in 22 rows is one cell, the track 21). */
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.length == 1 && bar.start == 0);
    CHECK(mouse(SCROLL_PRESS, 1, column, bar.row + 4, 0) == 1);
    CHECK(view->top == page);
    CHECK(scrollctl_wait(&ctl, now) == SCROLL_FIRST_MS);
    {
        int ticks = 0;

        for (;;) {
            size_t before = view->top;

            now += SCROLL_REPEAT_MS + SCROLL_FIRST_MS;
            scrollctl_tick(&ctl, &editor.windows, now);
            if (view->top == before) {
                break;
            }
            ticks++;
            CHECK(ticks < 50);
            if (ticks >= 50) {
                break;
            }
        }
        CHECK(ticks >= 1);
        scrollbar_layout(&editor.windows, window, &bar);
        CHECK(scrollbar_part_at(&bar, bar.row + 4) == SCROLL_THUMB_PART);
        CHECK(scrollctl_wait(&ctl, now) == -1);
    }
    mouse(SCROLL_RELEASE, 1, column, bar.row + 4, 0);

    /* The track above the thumb scrolls a page back. */
    {
        size_t before = view->top;

        scrollbar_layout(&editor.windows, window, &bar);
        CHECK(mouse(SCROLL_PRESS, 1, column, bar.row + 1, 0) == 1);
        CHECK(view->top == before - page);
        mouse(SCROLL_RELEASE, 1, column, bar.row + 1, 0);
    }

    /* A press on the title row or on the text is not for the bar. */
    CHECK(mouse(SCROLL_PRESS, 1, column, 0, 0) == 0);
    CHECK(mouse(SCROLL_PRESS, 1, column - 1, 5, 0) == 0);
    CHECK(mouse(SCROLL_PRESS, 3, column, 5, 0) == 0);
    CHECK(mouse(SCROLL_MOVE, 0, column, 5, 0) == 0);
    stop();
}


static void
test_bar_plain_and_terminal(void)
{
    struct window *window;
    struct view *view;
    struct scrollbar bar;

    start();
    load_lines(5, 20);
    window = window_at_index(0);
    view = view_of(window);
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.plain != 0);

    /* A press on a plain bar does nothing, and nothing repeats. */
    CHECK(mouse(SCROLL_PRESS, 1, COLUMNS - 1, bar.row, 0) == 1);
    CHECK(mouse(SCROLL_PRESS, 1, COLUMNS - 1, bar.row + 5, 0) == 1);
    CHECK(view->top == 0);
    CHECK(scrollctl_wait(&ctl, now) == -1);
    CHECK(scrollctl_tick(&ctl, &editor.windows, now + 5000) == 0);
    CHECK(mouse(SCROLL_RELEASE, 1, COLUMNS - 1, bar.row, 0) == 0);

    /* The window of a terminal has a plain bar and no wheel here. */
    window->term = 1;
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.plain != 0);
    load_lines(100, 20);
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.plain != 0);
    CHECK(wheel(SCROLL_WHEEL_DOWN, 10, 5, 0) == 0);
    CHECK(view->top == 0);
    CHECK(scrollbar_scroll_lines(&editor.windows, window, 1, 5) == 0);
    window->term = 0;
    stop();
}


static void
test_thumb_drag(void)
{
    struct window *window;
    struct view *view;
    struct scrollbar bar;
    int column = COLUMNS - 1;
    size_t total;
    size_t last;
    int row;

    start();
    load_lines(200, 20);
    window = window_at_index(0);
    view = view_of(window);
    total = buffer_cursor_lines(editor.buffer);
    last = total - 1;
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.length >= 1 && bar.track - bar.length >= 2);

    /* Press on the thumb: nothing moves, nothing repeats. */
    CHECK(mouse(SCROLL_PRESS, 1, column, bar.row + 1, 0) == 1);
    CHECK(view->top == 0);
    CHECK(scrollctl_wait(&ctl, now) == -1);
    CHECK(scrollctl_tick(&ctl, &editor.windows, now + 5000) == 0);

    /* Drag by cells: the thumb follows the mouse, the text follows the
     * thumb. */
    for (row = 1; row <= bar.track - bar.length; row++) {
        struct scrollbar after;

        CHECK(mouse(SCROLL_MOVE, 0, column, bar.row + 1 + row, 0) == 1);
        scrollbar_layout(&editor.windows, window, &after);
        CHECK(after.start == row);
        CHECK(view->top == scrollbar_top_for(total, bar.track, bar.length,
                                             row));
    }
    CHECK(view->top == last);

    /* Beyond the end of the track the thumb stays at the end, and beyond the
     * top it stays at the top. */
    CHECK(mouse(SCROLL_MOVE, 0, column, ROWS + 10, 0) == 1);
    CHECK(view->top == last);
    CHECK(mouse(SCROLL_MOVE, 0, 3, bar.row + 5, 0) == 1);
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.start == 4);
    CHECK(mouse(SCROLL_MOVE, 0, column, 0, 0) == 1);
    CHECK(view->top == 0);
    CHECK(mouse(SCROLL_RELEASE, 1, column, 0, 0) == 1);

    /* After the release a move is not for the bar. */
    CHECK(mouse(SCROLL_MOVE, 0, column, bar.row + 8, 0) == 0);
    CHECK(view->top == 0);

    /* A press low on the thumb keeps the grip: the thumb does not jump. */
    scrollbar_layout(&editor.windows, window, &bar);
    if (bar.length > 1) {
        CHECK(mouse(SCROLL_PRESS, 1, column, bar.row + bar.length, 0) == 1);
        CHECK(mouse(SCROLL_MOVE, 0, column, bar.row + bar.length, 0) == 1);
        CHECK(view->top == 0);
        mouse(SCROLL_RELEASE, 1, column, bar.row + bar.length, 0);
    }

    /* The cursor goes with the window when the thumb pushes it out. */
    view_goto(view, 0, 5);
    scrollbar_layout(&editor.windows, window, &bar);
    mouse(SCROLL_PRESS, 1, column, bar.row + 1, 0);
    mouse(SCROLL_MOVE, 0, column, bar.row + 1 + (bar.track - bar.length) / 2,
          0);
    CHECK(view->top > 0);
    CHECK(view->line >= view->top && view->line < view->top + view->height);
    CHECK(view->column == 5);
    mouse(SCROLL_RELEASE, 1, column, 0, 0);

    stop();
}


static void
test_drag_in_split(void)
{
    struct window *left;
    struct window *right;
    struct scrollbar bar;

    start();
    load_lines(200, 20);
    left = window_at_index(0);
    right = windows_split(&editor.windows, left, WINDOW_SIDE_BY_SIDE);
    windows_layout(&editor.windows);
    scrollbar_layout(&editor.windows, right, &bar);
    CHECK(mouse(SCROLL_PRESS, 1, bar.column, bar.row + 1, 0) == 1);
    CHECK(mouse(SCROLL_MOVE, 0, bar.column, bar.row + 8, 0) == 1);
    CHECK(view_of(right)->top > 0);
    CHECK(view_of(left)->top == 0);
    mouse(SCROLL_RELEASE, 1, bar.column, bar.row + 8, 0);

    /* The window of the drag is closed: the next move changes nothing. */
    scrollbar_layout(&editor.windows, right, &bar);
    mouse(SCROLL_PRESS, 1, bar.column, bar.row + bar.start + 1, 0);
    windows_close(&editor.windows, right);
    windows_layout(&editor.windows);
    CHECK(mouse(SCROLL_MOVE, 0, bar.column, bar.row + 2, 0) == 1);
    CHECK(view_of(window_at_index(0))->top == 0);
    mouse(SCROLL_RELEASE, 1, bar.column, bar.row + 2, 0);
    CHECK(scrollctl_wait(&ctl, now) == -1);
    stop();
}


static void
test_big_file(void)
{
    struct window *window;
    struct view *view;
    struct scrollbar bar;
    int column = COLUMNS - 1;
    size_t total;

    start();
    load_lines(300000, 55);
    window = window_at_index(0);
    view = view_of(window);
    total = buffer_cursor_lines(editor.buffer);
    CHECK(total >= 300000);
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.length == 1 && bar.start == 0);

    /* The thumb in the middle of the track is in the middle of the file. */
    mouse(SCROLL_PRESS, 1, column, bar.row + 1, 0);
    mouse(SCROLL_MOVE, 0, column, bar.row + 1 + bar.track / 2, 0);
    mouse(SCROLL_RELEASE, 1, column, 0, 0);
    CHECK(view->top > total / 3 && view->top < total / 3 * 2);
    mouse(SCROLL_PRESS, 1, column, 0, 0);
    scrollbar_layout(&editor.windows, window, &bar);
    mouse(SCROLL_PRESS, 1, column, bar.row + 1 + bar.start, 0);
    mouse(SCROLL_MOVE, 0, column, bar.row + bar.rows + 3, 0);
    mouse(SCROLL_RELEASE, 1, column, 0, 0);
    CHECK(view->top == total - 1);
    draw();
    scrollbar_layout(&editor.windows, window, &bar);
    CHECK(bar.start + bar.length == bar.track);
    CHECK(glyph(column, bar.row + bar.rows - 2) == SCROLL_THUMB);
    wheel(SCROLL_WHEEL_UP, 5, 5, MOD_SHIFT);
    CHECK(view->top == total - 1 - (view->height - 1));
    stop();
}


static void
test_config_keys(void)
{
    struct config config;

    config_init(&config);
    CHECK(config_key_known("window::scrollbar") != 0);
    CHECK(config_key_known("mouse::wheel_lines") != 0);
    CHECK(config_set(&config, "window::scrollbar", "false") == CONFIG_SET_OK);
    CHECK(config_bool(&config, "window::scrollbar", 1) == 0);
    CHECK(config_set(&config, "window::scrollbar", "true") == CONFIG_SET_OK);
    CHECK(config_bool(&config, "window::scrollbar", 0) == 1);
    CHECK(config_set(&config, "window::scrollbar", "sometimes") !=
          CONFIG_SET_OK);
    CHECK(config_set(&config, "mouse::wheel_lines", "0") != CONFIG_SET_OK);
    CHECK(config_set(&config, "mouse::wheel_lines", "21") != CONFIG_SET_OK);
    CHECK(config_set(&config, "mouse::wheel_lines", "1") == CONFIG_SET_OK);
    CHECK(config_int(&config, "mouse::wheel_lines", 3) == 1);
    CHECK(config_set(&config, "mouse::wheel_lines", "20") == CONFIG_SET_OK);
    CHECK(config_int(&config, "mouse::wheel_lines", 3) == 20);
    CHECK(config_set(&config, "mouse::wheel_lines", "2.5") != CONFIG_SET_OK);
    CHECK(config_int(&config, "mouse::wheel_lines", 3) == 20);
    config_free(&config);
}


/* The brightness of a color, from the squares of its channels. */
static double
brightness(struct rgb color)
{
    double red = color.red / 255.0;
    double green = color.green / 255.0;
    double blue = color.blue / 255.0;

    return 0.2126 * red * red + 0.7152 * green * green +
        0.0722 * blue * blue;
}


static double
contrast(struct rgb first, struct rgb second)
{
    double a = brightness(first) + 0.05;
    double b = brightness(second) + 0.05;

    return a > b ? a / b : b / a;
}


static void
test_scheme_colors(void)
{
    static const char *const names[] = {
        "default", "dark", "light", "brief", "contrast"
    };
    char dirs[3][PATH_MAX];
    size_t i;

    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    CHECK(strcmp(colors_role_name(ROLE_SCROLLBAR), "scrollbar") == 0);
    CHECK(strcmp(colors_role_name(ROLE_SCROLLTHUMB), "scrollthumb") == 0);
    CHECK(colors_role_find("scrollbar") == ROLE_SCROLLBAR);
    CHECK(colors_role_find("scrollthumb") == ROLE_SCROLLTHUMB);
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        struct color_scheme scheme;
        struct colors_report report;
        char message[PATH_MAX + 200];
        struct rgb text_fg;
        struct rgb text_bg;
        struct rgb track_fg;
        struct rgb track_bg;
        struct rgb thumb_fg;
        struct rgb thumb_bg;

        colors_default(&scheme);
        CHECK(colors_load(&scheme, dirs, 1, names[i], &report, message,
                          sizeof message) == COLORS_OK);
        colors_get_role(&scheme, ROLE_TEXT, &text_fg, &text_bg);
        colors_get_role(&scheme, ROLE_SCROLLBAR, &track_fg, &track_bg);
        colors_get_role(&scheme, ROLE_SCROLLTHUMB, &thumb_fg, &thumb_bg);

        /* The track and the thumb stand out from the background of the text,
         * and the thumb stands out from the track. */
        CHECK(contrast(track_fg, track_bg) >= 1.4);
        CHECK(contrast(thumb_fg, thumb_bg) >= 3.0);
        CHECK(contrast(thumb_fg, track_fg) >= 2.5);
        CHECK(contrast(thumb_bg, text_bg) < 1.2);
        CHECK(contrast(track_bg, text_bg) < 1.2);
    }
}


int
main(void)
{
    test_thumb();
    test_layout_and_cells();
    test_small_windows();
    test_split_windows();
    test_wheel();
    test_wheel_short_text();
    test_wheel_in_other_window();
    test_wheel_columns();
    test_bar_buttons();
    test_bar_plain_and_terminal();
    test_thumb_drag();
    test_drag_in_split();
    test_big_file();
    test_config_keys();
    test_scheme_colors();
    if (failures != 0) {
        printf("test_scrollbar: %d checks failed\n", failures);

        return 1;
    }
    printf("test_scrollbar: all checks passed\n");

    return 0;
}
