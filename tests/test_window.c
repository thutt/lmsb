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
 * Unit test of the window tree (src/window.c): splits both ways, closing,
 * resizing by an edge, zoom, the layout after a resize of the screen, the
 * minimum sizes, the views of the windows, the mouse, and a MODEL test: a
 * long run of random operations which must keep the tiling exact (the
 * windows cover the area, with no gap and no overlap).  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "window.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>

#define MODEL_STEPS 4000


static struct editor editor;
static unsigned long seed_state = 12345;


static unsigned long
random_below(unsigned long limit)
{
    seed_state = seed_state * 6364136223846793005ul + 1442695040888963407ul;

    return (seed_state >> 33) % limit;
}


/* A random number below a limit, as an int; the only conversion for the
 * sizes and amounts of the model. */
static int
random_int(int limit)
{
    return conv_uint_to_int(random_below(conv_ulong(limit)));
}


/* The number of cells of a screen. */
static size_t
cells_of(int columns, int rows)
{
    return conv_size(columns) * conv_size(rows);
}


static struct windows *
start(size_t columns, size_t rows)
{
    CHECK(editor_init(&editor, columns, rows) == 0);

    return &editor.windows;
}


static void
stop(void)
{
    editor_free(&editor);
}


static void
load(const char *text)
{
    buffer_load_bytes(editor.buffer, text, strlen(text));
    view_goto(&editor.view, 0, 0);
}


/* The smallest size which a subtree needs; the same rule as the module. */
static int
tree_min_width(const struct window *window)
{
    int a;
    int b;

    if (window->first == NULL) {
        return WINDOW_MIN_WIDTH;
    }
    a = tree_min_width(window->first);
    b = tree_min_width(window->second);
    if (window->split == WINDOW_SIDE_BY_SIDE) {
        return a + b;
    }

    return a > b ? a : b;
}


static int
tree_min_height(const struct window *window)
{
    int a;
    int b;

    if (window->first == NULL) {
        return WINDOW_MIN_HEIGHT;
    }
    a = tree_min_height(window->first);
    b = tree_min_height(window->second);
    if (window->split == WINDOW_STACKED) {
        return a + b;
    }

    return a > b ? a : b;
}


/* The structure of the tree is sound: parents and children agree. */
static int
tree_sound(const struct window *window, const struct window *parent)
{
    if (window->parent != parent) {
        return 0;
    }
    if (window->first == NULL) {
        return window->second == NULL && window->id > 0;
    }
    if (window->second == NULL || window->id != 0) {
        return 0;
    }

    return tree_sound(window->first, window) != 0 &&
        tree_sound(window->second, window) != 0;
}


/*
 * The windows tile the area exactly: every cell is covered by exactly one
 * window (a zoomed window covers it alone), every window has a size, and
 * when the area is large enough every window has the minimum size.
 */
static int
tiling_exact(const struct windows *windows)
{
    int columns = windows->columns;
    int rows = windows->rows;
    int *cover = calloc(cells_of(columns, rows), sizeof *cover);
    size_t count = windows_count(windows);
    size_t i;
    int ok = 1;
    int x;
    int y;
    int fits = tree_min_width(windows->root) <= columns &&
        tree_min_height(windows->root) <= rows;

    if (cover == NULL) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        const struct window *w = windows_at(windows, i);

        if (windows->zoomed != NULL && w != windows->zoomed) {
            if (w->width != 0 || w->height != 0) {
                ok = 0;
            }
            continue;
        }
        if ((fits != 0 && (w->width < 1 || w->height < 1)) || w->x < 0 ||
            w->y < 0 ||
            w->x + w->width > columns || w->y + w->height > rows) {
            ok = 0;
            continue;
        }
        if (fits != 0 && windows->zoomed == NULL &&
            (w->width < WINDOW_MIN_WIDTH || w->height < WINDOW_MIN_HEIGHT)) {
            ok = 0;
        }
        for (y = w->y; y < w->y + w->height; y++) {
            for (x = w->x; x < w->x + w->width; x++) {
                cover[y * columns + x]++;
            }
        }
    }
    for (i = 0; i < cells_of(columns, rows); i++) {
        if (cover[i] != 1) {
            ok = 0;
        }
    }
    free(cover);
    if (tree_sound(windows->root, NULL) == 0 ||
        windows_find(windows, windows->current->id) != windows->current) {
        ok = 0;
    }
    if (editor.view.buffer != editor.buffer ||
        windows->current->entry != editor.buffers.active) {
        ok = 0;
    }

    return ok;
}


static void
test_one_window(void)
{
    struct windows *ws = start(80, 24);
    const struct window *w = windows_at(ws, 0);
    int x;
    int y;
    int width;
    int height;

    CHECK(windows_count(ws) == 1);
    CHECK(ws->columns == 80 && ws->rows == 25);
    CHECK(w == ws->current && w == ws->root);
    CHECK(w->x == 0 && w->y == 0 && w->width == 80 && w->height == 25);
    CHECK(w->border == 0);
    windows_text_rect(ws, w, &x, &y, &width, &height);
    CHECK(x == 0 && y == 1 && width == 80 && height == 24);
    CHECK(editor.view.width == 80 && editor.view.height == 24);
    CHECK(w->id == 1);
    CHECK(windows_close(ws, ws->root) == NULL);
    CHECK(windows_neighbor(ws, w, WINDOW_LEFT) == NULL);
    CHECK(windows_move_edge(ws, ws->root, WINDOW_RIGHT, 3) == 0);
    CHECK(windows_zoom(ws, 1) != 0);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_split_side_by_side(void)
{
    struct windows *ws = start(80, 24);
    struct window *first = ws->root;
    struct window *second = windows_split(ws, first, WINDOW_SIDE_BY_SIDE);
    int x;
    int y;
    int width;
    int height;

    CHECK(second != NULL);
    CHECK(windows_count(ws) == 2);
    CHECK(ws->current == first);
    CHECK(second->id == 2);
    CHECK(first->x == 0 && first->width == 40 && first->height == 25);
    CHECK(second->x == 40 && second->width == 40 && second->height == 25);
    CHECK(first->border == 1 && second->border == 0);
    windows_text_rect(ws, first, &x, &y, &width, &height);
    CHECK(x == 0 && y == 1 && width == 39 && height == 24);
    windows_text_rect(ws, second, &x, &y, &width, &height);
    CHECK(x == 40 && width == 40);
    CHECK(windows_at(ws, 0) == first && windows_at(ws, 1) == second);
    CHECK(second->entry == first->entry);
    CHECK(windows_view(ws, first) == &editor.view);
    CHECK(windows_view(ws, second) == &second->view);
    CHECK(editor.view.width == 39);
    CHECK(second->view.width == 40 && second->view.height == 24);
    CHECK(windows_neighbor(ws, first, WINDOW_RIGHT) == second);
    CHECK(windows_neighbor(ws, second, WINDOW_LEFT) == first);
    CHECK(windows_neighbor(ws, first, WINDOW_LEFT) == NULL);
    CHECK(windows_neighbor(ws, first, WINDOW_UP) == NULL);
    CHECK(windows_neighbor(ws, first, WINDOW_DOWN) == NULL);
    CHECK(windows_next(ws, first) == second);
    CHECK(windows_next(ws, second) == first);
    CHECK(windows_prev(ws, first) == second);
    CHECK(windows_window_at(ws, 39, 5) == first);
    CHECK(windows_window_at(ws, 40, 5) == second);
    CHECK(windows_window_at(ws, 80, 5) == NULL);
    CHECK(windows_window_at(ws, 0, 25) == NULL);
    CHECK(windows_index(ws, second) == 1);
    CHECK(windows_find(ws, 2) == second);
    CHECK(windows_find(ws, 9) == NULL);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_split_stacked_and_nested(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_STACKED);
    struct window *c;

    CHECK(b != NULL);
    CHECK(a->y == 0 && a->height == 13 && b->y == 13 && b->height == 12);
    CHECK(a->width == 80 && b->width == 80);
    CHECK(a->border == 0 && b->border == 0);
    c = windows_split(ws, b, WINDOW_SIDE_BY_SIDE);
    CHECK(c != NULL);
    CHECK(b->y == 13 && c->y == 13 && b->width == 40 && c->width == 40);
    CHECK(windows_neighbor(ws, a, WINDOW_DOWN) == b);
    CHECK(windows_neighbor(ws, c, WINDOW_UP) == a);
    CHECK(windows_neighbor(ws, b, WINDOW_RIGHT) == c);
    CHECK(windows_count(ws) == 3);
    CHECK(windows_at(ws, 0) == a && windows_at(ws, 1) == b &&
          windows_at(ws, 2) == c);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_minimum_sizes(void)
{
    struct windows *ws = start(WINDOW_MIN_WIDTH * 2, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);

    CHECK(b != NULL);
    CHECK(a->width == WINDOW_MIN_WIDTH && b->width == WINDOW_MIN_WIDTH);
    CHECK(windows_split(ws, a, WINDOW_SIDE_BY_SIDE) == NULL);
    CHECK(windows_split(ws, b, WINDOW_SIDE_BY_SIDE) == NULL);
    CHECK(windows_count(ws) == 2);
    CHECK(windows_move_edge(ws, a, WINDOW_RIGHT, 5) == 0);
    CHECK(windows_move_edge(ws, a, WINDOW_RIGHT, -5) == 0);
    CHECK(tiling_exact(ws));
    stop();

    ws = start(80, WINDOW_MIN_HEIGHT * 2 - 2);
    CHECK(windows_split(ws, ws->root, WINDOW_STACKED) == NULL);
    CHECK(windows_split(ws, ws->root, WINDOW_SIDE_BY_SIDE) != NULL);
    stop();

    /* The exact limit: two minimum windows stacked just fit. */
    ws = start(80, WINDOW_MIN_HEIGHT * 2 - 1);
    CHECK(ws->rows == WINDOW_MIN_HEIGHT * 2);
    CHECK(windows_split(ws, ws->root, WINDOW_STACKED) != NULL);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_close(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    struct window *c = windows_split(ws, b, WINDOW_STACKED);
    struct window *taken;

    CHECK(b != NULL && c != NULL);
    CHECK(windows_count(ws) == 3);

    /* Closing c gives its space to b. */
    taken = windows_close(ws, c);
    CHECK(taken == b);
    CHECK(windows_count(ws) == 2);
    CHECK(b->x == 40 && b->y == 0 && b->width == 40 && b->height == 25);
    CHECK(tiling_exact(ws));

    /* Closing the current window moves the cursor to its neighbour. */
    CHECK(ws->current == a);
    taken = windows_close(ws, a);
    CHECK(taken == b);
    CHECK(ws->current == b);
    CHECK(windows_count(ws) == 1);
    CHECK(b->x == 0 && b->width == 80 && b->border == 0);
    CHECK(editor.view.width == 80);
    CHECK(tiling_exact(ws));

    /* An id is never used again. */
    a = windows_split(ws, b, WINDOW_STACKED);
    CHECK(a != NULL && a->id == 4);
    stop();

    /* Closing a window next to a split gives the whole split the space. */
    ws = start(80, 24);
    a = ws->root;
    b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    c = windows_split(ws, b, WINDOW_STACKED);
    windows_close(ws, a);
    CHECK(b->x == 0 && b->width == 80 && c->x == 0 && c->width == 80);
    CHECK(b->height + c->height == 25);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_close_current_with_subtree(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    struct window *c = windows_split(ws, b, WINDOW_STACKED);
    struct bufent *other;

    /* Closing the first window: the first window of the sibling is current. */
    CHECK(b != NULL && c != NULL);
    CHECK(ws->current == a);
    windows_close(ws, a);
    CHECK(ws->current == b);
    CHECK(tiling_exact(ws));
    stop();

    /* Closing the second window: the last window of the sibling is current. */
    ws = start(80, 24);
    a = ws->root;
    b = windows_split(ws, a, WINDOW_STACKED);
    c = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    CHECK(b != NULL && c != NULL);
    windows_focus(ws, b);
    CHECK(ws->current == b);
    windows_close(ws, b);
    CHECK(ws->current == c);
    CHECK(tiling_exact(ws));
    stop();

    /* The place of the cursor of a closed window comes back with its buffer. */
    ws = start(80, 24);
    load("1\n2\n3\n4\n5\n6\n7\n8\n");
    a = ws->root;
    other = bufferlist_add(&editor.buffers, "other", 0);
    b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    CHECK(other != NULL && b != NULL);
    windows_attach(ws, b, other);
    view_goto(&editor.view, 5, 0);
    windows_close(ws, a);
    CHECK(ws->current == b && editor.buffers.active == other);
    windows_attach(ws, b, bufferlist_at(&editor.buffers, 0));
    CHECK(editor.view.line == 5);
    stop();
}


static void
test_resize_edges(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    struct window *c = windows_split(ws, b, WINDOW_STACKED);

    /* The right edge of a moves to the right: a grows by 5. */
    CHECK(windows_move_edge(ws, a, WINDOW_RIGHT, 5) == 5);
    CHECK(a->width == 45 && b->x == 45 && b->width == 35);
    CHECK(c->x == 45 && c->width == 35);

    /* The left edge of b is the same edge: moved to the left by 3. */
    CHECK(windows_move_edge(ws, b, WINDOW_LEFT, 3) == 3);
    CHECK(a->width == 42 && b->x == 42);

    /* A negative number moves it back. */
    CHECK(windows_move_edge(ws, b, WINDOW_LEFT, -2) == 2);
    CHECK(a->width == 44);

    /* The edges of the screen cannot move. */
    CHECK(windows_move_edge(ws, a, WINDOW_LEFT, 3) == 0);
    CHECK(windows_move_edge(ws, b, WINDOW_RIGHT, 3) == 0);
    CHECK(windows_move_edge(ws, b, WINDOW_UP, 3) == 0);
    CHECK(windows_move_edge(ws, c, WINDOW_DOWN, 3) == 0);

    /* The edge between b and c is horizontal. */
    CHECK(windows_move_edge(ws, b, WINDOW_DOWN, 4) == 4);
    CHECK(b->height == 17 && c->y == 17 && c->height == 8);
    CHECK(windows_move_edge(ws, c, WINDOW_UP, 2) == 2);
    CHECK(b->height == 15 && c->height == 10);

    /* The movement stops at the minimum sizes. */
    CHECK(windows_move_edge(ws, a, WINDOW_RIGHT, 1000) ==
          80 - WINDOW_MIN_WIDTH - 44);
    CHECK(b->width == WINDOW_MIN_WIDTH);
    CHECK(windows_move_edge(ws, a, WINDOW_RIGHT, -1000) ==
          80 - WINDOW_MIN_WIDTH - WINDOW_MIN_WIDTH);
    CHECK(a->width == WINDOW_MIN_WIDTH);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_window_limit(void)
{
    struct windows *ws = start(1000, 198);
    int guard;

    /* Split the largest window again and again: the limit is WINDOW_MAX. */
    for (guard = 0; guard < 200; guard++) {
        struct window *best = windows_at(ws, 0);
        size_t i;

        for (i = 1; i < windows_count(ws); i++) {
            struct window *w = windows_at(ws, i);

            if (w->width * w->height > best->width * best->height) {
                best = w;
            }
        }
        if (windows_split(ws, best, best->width >= best->height * 3 ?
                          WINDOW_SIDE_BY_SIDE : WINDOW_STACKED) == NULL) {
            break;
        }
    }
    CHECK(windows_count(ws) == WINDOW_MAX);
    CHECK(windows_split(ws, ws->current, WINDOW_STACKED) == NULL);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_zoom(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);

    CHECK(windows_zoom(ws, 0) != 0);
    windows_focus(ws, b);
    CHECK(windows_zoom(ws, 1) == 0);
    CHECK(ws->zoomed == b);
    CHECK(b->x == 0 && b->y == 0 && b->width == 80 && b->height == 25);
    CHECK(a->width == 0 && a->height == 0);
    CHECK(windows_visible(ws, b) != 0 && windows_visible(ws, a) == 0);
    CHECK(windows_window_at(ws, 5, 5) == b);
    CHECK(windows_neighbor(ws, b, WINDOW_LEFT) == NULL);
    CHECK(windows_move_edge(ws, b, WINDOW_LEFT, 2) == 0);
    CHECK(editor.view.width == 80 && editor.view.height == 24);
    CHECK(tiling_exact(ws));

    /* Changing the window while zoomed zooms the other one. */
    windows_focus(ws, a);
    CHECK(ws->zoomed == a);
    CHECK(a->width == 80 && b->width == 0);
    CHECK(tiling_exact(ws));

    /* Ending the zoom brings back the layout. */
    CHECK(windows_zoom(ws, 0) == 0);
    CHECK(a->width == 40 && b->x == 40 && b->width == 40);
    CHECK(tiling_exact(ws));

    /* A split and a close end the zoom first. */
    CHECK(windows_zoom(ws, 1) == 0);
    CHECK(windows_split(ws, a, WINDOW_STACKED) != NULL);
    CHECK(ws->zoomed == NULL);
    CHECK(windows_zoom(ws, 1) == 0);
    windows_close(ws, windows_at(ws, 1));
    CHECK(ws->zoomed == NULL);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_screen_resize(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    struct window *c = windows_split(ws, b, WINDOW_STACKED);

    windows_resize(ws, 160, 49);
    CHECK(ws->columns == 160 && ws->rows == 49);
    CHECK(a->width == 80 && b->x == 80 && b->width == 80);
    CHECK(b->height + c->height == 49);
    CHECK(b->height == 25 && c->height == 24);
    CHECK(editor.view.width == 79);
    CHECK(tiling_exact(ws));

    /* An edge which was moved keeps its share. */
    windows_move_edge(ws, a, WINDOW_RIGHT, 40);
    CHECK(a->width == 120);
    windows_resize(ws, 80, 25);
    CHECK(a->width == 60 && b->width == 20);
    CHECK(tiling_exact(ws));

    /* Smaller than the minimum: still an exact tiling, the halves equal. */
    windows_resize(ws, 10, 4);
    CHECK(tiling_exact(ws));
    CHECK(a->width == 5 && b->x == 5 && b->width == 5);
    windows_resize(ws, 1, 1);
    CHECK(tiling_exact(ws));
    windows_resize(ws, 120, 40);
    CHECK(tiling_exact(ws));
    CHECK(a->width >= WINDOW_MIN_WIDTH && b->width >= WINDOW_MIN_WIDTH);
    stop();
}


static void
test_views_and_buffers(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b;
    struct bufent *other;

    load("one\ntwo\nthree\nfour\n");
    view_goto(&editor.view, 2, 1);
    b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    CHECK(b != NULL);

    /* The second window starts with a copy of the cursor. */
    CHECK(b->view.line == 2 && b->view.column == 1);

    /* Each window has its own cursor. */
    windows_focus(ws, b);
    CHECK(ws->current == b);
    view_goto(&editor.view, 0, 2);
    windows_focus(ws, a);
    CHECK(editor.view.line == 2 && editor.view.column == 1);
    CHECK(b->view.line == 0 && b->view.column == 2);

    /* An edit in one window moves the cursor of the other with the text. */
    view_goto(&editor.view, 0, 0);
    CHECK(editor_command(&editor, "insert \"new\\n\"") == 0);
    CHECK(buffer_line_count(editor.buffer) == 5);
    CHECK(b->view.line == 0);
    windows_focus(ws, b);
    view_goto(&editor.view, 3, 0);
    windows_focus(ws, a);
    view_goto(&editor.view, 0, 0);
    CHECK(editor_command(&editor, "insert \"x\\ny\\n\"") == 0);
    CHECK(b->view.line == 5);
    CHECK(editor_command(&editor, "delete_char 4") == 0);
    CHECK(b->view.line == 4 || b->view.line == 5);

    /* A different buffer in the other window. */
    other = bufferlist_add(&editor.buffers, "other", 0);
    CHECK(other != NULL);
    windows_attach(ws, b, other);
    CHECK(b->entry == other);
    CHECK(windows_view(ws, b)->buffer == other->buffer);
    windows_focus(ws, b);
    CHECK(editor.buffer == other->buffer);
    CHECK(editor.view.buffer == other->buffer);
    CHECK(editor_command(&editor, "insert \"abc\"") == 0);
    CHECK(buffer_size(other->buffer) == 3);
    windows_focus(ws, a);
    CHECK(editor.buffer != other->buffer);
    CHECK(editor.buffers.active != other);

    /* Deleting the buffer of the other window shows the next buffer. */
    CHECK(windows_delete_buffer(ws, other) == editor.buffers.active);
    CHECK(bufferlist_count(&editor.buffers) == 1);
    CHECK(b->entry == a->entry);
    CHECK(windows_view(ws, b)->buffer == editor.buffer);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_delete_middle_buffer(void)
{
    struct windows *ws = start(80, 24);
    struct bufent *first = editor.buffers.active;
    struct bufent *b = bufferlist_add(&editor.buffers, "b", 0);
    struct bufent *c = bufferlist_add(&editor.buffers, "c", 0);
    struct window *other;

    CHECK(b != NULL && c != NULL);
    windows_attach(ws, ws->current, b);
    other = windows_split(ws, ws->current, WINDOW_SIDE_BY_SIDE);
    CHECK(other != NULL);

    /* The buffers which showed the deleted one show the next of the table. */
    CHECK(windows_delete_buffer(ws, b) == c);
    CHECK(ws->current->entry == c && other->entry == c);
    CHECK(editor.buffers.active == c);
    CHECK(bufferlist_count(&editor.buffers) == 2);
    CHECK(bufferlist_at(&editor.buffers, 0) == first);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_delete_last_buffer(void)
{
    struct windows *ws = start(80, 24);
    struct bufent *first = editor.buffers.active;
    struct bufent *now;

    load("text\n");
    now = windows_delete_buffer(ws, first);
    CHECK(now != NULL && now != first);
    CHECK(bufferlist_count(&editor.buffers) == 1);
    CHECK(buffer_size(editor.buffer) == 0);
    CHECK(strncmp(now->name, "untitled", 8) == 0);
    CHECK(ws->root->entry == now);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_mouse(void)
{
    struct windows *ws = start(80, 24);
    struct window *a = ws->root;
    struct window *b;
    struct window *drag = NULL;

    load("0123456789\nabcdefghij\nABCDEFGHIJ\n");
    b = windows_split(ws, a, WINDOW_SIDE_BY_SIDE);
    CHECK(b != NULL);

    /* A press in the text of the other window makes it current. */
    CHECK(windows_mouse_press(ws, 45, 3, &drag) != 0);
    CHECK(drag == NULL);
    CHECK(ws->current == b);
    CHECK(editor.view.line == 2 && editor.view.column == 5);

    /* A press on the title row only changes the window. */
    CHECK(windows_mouse_press(ws, 3, 0, &drag) != 0);
    CHECK(ws->current == a);

    /* A press beyond the windows (the status row) is not for them. */
    CHECK(windows_mouse_press(ws, 3, 25, &drag) == 0);

    /* The border is an edge: dragging it resizes. */
    CHECK(windows_edge_at(ws, 39, 7) == ws->root);
    CHECK(windows_edge_at(ws, 38, 7) == NULL);
    CHECK(windows_mouse_press(ws, 39, 7, &drag) != 0);
    CHECK(drag == ws->root);
    windows_mouse_move(ws, drag, 29, 7);
    CHECK(a->width == 30 && b->x == 30);
    windows_mouse_move(ws, drag, 0, 7);
    CHECK(a->width == WINDOW_MIN_WIDTH);
    windows_mouse_move(ws, drag, 200, 7);
    CHECK(b->width == WINDOW_MIN_WIDTH);
    CHECK(tiling_exact(ws));

    /* The title row of the lower window is the edge of a stacked split. */
    windows_close(ws, b);
    b = windows_split(ws, ws->root, WINDOW_STACKED);
    CHECK(b != NULL && b->y == 13);
    CHECK(windows_edge_at(ws, 5, 13) == ws->root);
    CHECK(windows_edge_at(ws, 5, 12) == NULL);
    CHECK(windows_mouse_press(ws, 5, 13, &drag) != 0);
    windows_mouse_move(ws, drag, 5, 8);
    CHECK(ws->root->first->height == 8 && b->y == 8);
    CHECK(tiling_exact(ws));
    stop();
}


static void
test_model(void)
{
    struct windows *ws = start(80, 24);
    static const enum window_direction directions[4] = {
        WINDOW_LEFT, WINDOW_RIGHT, WINDOW_UP, WINDOW_DOWN
    };
    int step;
    int splits = 0;
    int closes = 0;
    int moves = 0;

    for (step = 0; step < MODEL_STEPS; step++) {
        size_t count = windows_count(ws);
        struct window *w = windows_at(ws, random_below(count));
        unsigned long operation = random_below(100);

        if (operation < 30) {
            if (windows_split(ws, w, random_below(2) == 0 ?
                              WINDOW_SIDE_BY_SIDE : WINDOW_STACKED) != NULL) {
                splits++;
            }
        } else if (operation < 50) {
            if (windows_close(ws, w) != NULL) {
                closes++;
            }
        } else if (operation < 75) {
            if (windows_move_edge(ws, w, directions[random_int(4)],
                                  random_int(21) - 10) != 0) {
                moves++;
            }
        } else if (operation < 82) {
            windows_zoom(ws, random_int(2));
        } else if (operation < 90) {
            windows_focus(ws, w);
        } else if (operation < 97) {
            windows_resize(ws, random_int(180) + 1, random_int(60) + 1);
        } else {
            windows_attach(ws, w, editor.buffers.active);
        }
        if (tiling_exact(ws) == 0) {
            printf("FAILED model step %d (operation %lu)\n", step,
                   operation);
            failures++;

            break;
        }
        if (step % 500 == 499) {
            windows_resize(ws, 80, 25);
        }
    }
    CHECK(splits > 100);
    CHECK(closes > 100);
    CHECK(moves > 100);
    stop();
}


int
main(void)
{
    test_one_window();
    test_split_side_by_side();
    test_split_stacked_and_nested();
    test_minimum_sizes();
    test_close();
    test_close_current_with_subtree();
    test_resize_edges();
    test_window_limit();
    test_zoom();
    test_screen_resize();
    test_views_and_buffers();
    test_delete_middle_buffer();
    test_delete_last_buffer();
    test_mouse();
    test_model();
    if (failures != 0) {
        printf("test_window: %d checks failed\n", failures);

        return 1;
    }
    printf("test_window: all checks passed\n");

    return 0;
}
