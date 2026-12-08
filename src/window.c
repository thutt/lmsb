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
 * The windows.  See window.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "window.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>


static int
is_leaf(const struct window *window)
{
    return window->first == NULL;
}


static int
maximum(int a, int b)
{
    return a > b ? a : b;
}


/* The smallest width which a window or a split of windows needs. */
static int
min_width(const struct window *window)
{
    if (is_leaf(window) != 0) {
        return WINDOW_MIN_WIDTH;
    }
    if (window->split == WINDOW_SIDE_BY_SIDE) {
        return min_width(window->first) + min_width(window->second);
    }

    return maximum(min_width(window->first), min_width(window->second));
}


static int
min_height(const struct window *window)
{
    if (is_leaf(window) != 0) {
        return WINDOW_MIN_HEIGHT;
    }
    if (window->split == WINDOW_STACKED) {
        return min_height(window->first) + min_height(window->second);
    }

    return maximum(min_height(window->first), min_height(window->second));
}


/* The size of the first half of a split of the given total size. */
static int
first_size(const struct window *split, int total)
{
    int first = (total * split->ratio + WINDOW_RATIO_SCALE / 2) /
        WINDOW_RATIO_SCALE;
    int low;
    int high;

    if (split->split == WINDOW_SIDE_BY_SIDE) {
        low = min_width(split->first);
        high = total - min_width(split->second);
    } else {
        low = min_height(split->first);
        high = total - min_height(split->second);
    }
    if (low > high) {
        return total / 2;
    }
    if (first < low) {
        first = low;
    }
    if (first > high) {
        first = high;
    }

    return first;
}


static void
assign(struct windows *windows, struct window *window, int x, int y,
       int width, int height)
{
    window->x = x;
    window->y = y;
    window->width = width;
    window->height = height;
    window->border = x + width < windows->columns;
    if (is_leaf(window) != 0) {
        return;
    }
    if (window->split == WINDOW_SIDE_BY_SIDE) {
        int first = first_size(window, width);

        assign(windows, window->first, x, y, first, height);
        assign(windows, window->second, x + first, y, width - first, height);
    } else {
        int first = first_size(window, height);

        assign(windows, window->first, x, y, width, first);
        assign(windows, window->second, x, y + first, width, height - first);
    }
}


/* Every rectangle empty: for the windows hidden by a zoom. */
static void
hide(struct window *window)
{
    window->width = 0;
    window->height = 0;
    window->border = 0;
    if (is_leaf(window) == 0) {
        hide(window->first);
        hide(window->second);
    }
}


static void
collect(struct window *window, struct window **out, size_t *count,
        size_t max)
{
    if (is_leaf(window) != 0) {
        if (*count < max) {
            out[*count] = window;
        }
        (*count)++;

        return;
    }
    collect(window->first, out, count, max);
    collect(window->second, out, count, max);
}


static size_t
leaves(const struct windows *windows, struct window **out, size_t max)
{
    size_t count = 0;

    collect(windows->root, out, &count, max);

    return count < max ? count : max;
}


int
windows_has_scrollbar(const struct windows *windows,
                      const struct window *window)
{
    return windows->scrollbar != 0 && window->first == NULL &&
        window->width >= WINDOW_BAR_WIDTH &&
        window->height >= WINDOW_BAR_HEIGHT;
}


void
windows_set_scrollbar(struct windows *windows, int on)
{
    int wanted = on != 0 ? 1 : 0;

    if (windows->scrollbar != wanted) {
        windows->scrollbar = wanted;
        windows_layout(windows);
    }
}


void
windows_text_rect(const struct windows *windows, const struct window *window,
                  int *x, int *y, int *width, int *height)
{
    *x = window->x;
    *y = window->y + 1;
    *width = window->width - (window->border != 0 ||
                              windows_has_scrollbar(windows, window) != 0 ?
                              1 : 0);
    *height = window->height - 1;
    if (*width < 0) {
        *width = 0;
    }
    if (*height < 0) {
        *height = 0;
    }
}


struct view *
windows_view(const struct windows *windows, struct window *window)
{
    return window == windows->current ? windows->live : &window->view;
}


/* A size for a view: at least one cell.  The only conversion of this
 * module. */
static size_t
to_size(int value)
{
    return value > 0 ? conv_size(value) : 1;
}


void
windows_layout(struct windows *windows)
{
    struct window *all[WINDOW_MAX];
    size_t count;
    size_t i;

    assign(windows, windows->root, 0, 0, windows->columns, windows->rows);
    if (windows->zoomed != NULL) {
        hide(windows->root);
        windows->zoomed->x = 0;
        windows->zoomed->y = 0;
        windows->zoomed->width = windows->columns;
        windows->zoomed->height = windows->rows;
        windows->zoomed->border = 0;
    }
    count = leaves(windows, all, WINDOW_MAX);
    for (i = 0; i < count; i++) {
        int x;
        int y;
        int width;
        int height;

        if (all[i]->width == 0 || all[i]->height == 0) {
            continue;
        }
        windows_text_rect(windows, all[i], &x, &y, &width, &height);
        view_set_size(windows_view(windows, all[i]), to_size(width),
                      to_size(height));
    }
}


static struct window *
node_new(void)
{
    struct window *window = calloc(1, sizeof (struct window));

    if (window != NULL) {
        window->color = WINDOW_NO_COLOR;
    }

    return window;
}


/* A size of the screen from a size of the editor. */
static int
screen_size(size_t value)
{
    return value > 30000 ? 30000 : conv_uint_to_int(value);
}


int
windows_init(struct windows *windows, struct bufferlist *list,
             struct view *live, size_t columns, size_t rows)
{
    struct window *root = node_new();

    memset(windows, 0, sizeof *windows);
    if (root == NULL) {
        return 1;
    }
    windows->next_id = 1;
    windows->display = 1;
    root->id = windows->next_id;
    windows->next_id++;
    root->entry = list->active;
    root->view = *live;
    root->ratio = WINDOW_RATIO_SCALE / 2;
    windows->root = root;
    windows->current = root;
    windows->columns = screen_size(columns);
    windows->rows = screen_size(rows);
    windows->list = list;
    windows->live = live;
    windows_layout(windows);

    return 0;
}


static void
free_tree(struct window *window)
{
    if (window == NULL) {
        return;
    }
    free_tree(window->first);
    free_tree(window->second);
    free(window);
}


void
windows_free(struct windows *windows)
{
    free_tree(windows->root);
    windows->root = NULL;
    windows->current = NULL;
    windows->zoomed = NULL;
}


void
windows_resize(struct windows *windows, int columns, int rows)
{
    windows->columns = columns;
    windows->rows = rows;
    windows_layout(windows);
}


size_t
windows_count(const struct windows *windows)
{
    struct window *all[WINDOW_MAX];
    size_t count = 0;

    collect(windows->root, all, &count, 0);

    return count;
}


struct window *
windows_at(const struct windows *windows, size_t index)
{
    struct window *all[WINDOW_MAX];
    size_t count = leaves(windows, all, WINDOW_MAX);

    return index < count ? all[index] : NULL;
}


size_t
windows_index(const struct windows *windows, const struct window *window)
{
    struct window *all[WINDOW_MAX];
    size_t count = leaves(windows, all, WINDOW_MAX);
    size_t i;

    for (i = 0; i < count; i++) {
        if (all[i] == window) {
            return i;
        }
    }

    return 0;
}


struct window *
windows_find(const struct windows *windows, int id)
{
    struct window *all[WINDOW_MAX];
    size_t count = leaves(windows, all, WINDOW_MAX);
    size_t i;

    for (i = 0; i < count; i++) {
        if (all[i]->id == id) {
            return all[i];
        }
    }

    return NULL;
}


struct window *
windows_window_at(const struct windows *windows, int column, int row)
{
    struct window *all[WINDOW_MAX];
    size_t count = leaves(windows, all, WINDOW_MAX);
    size_t i;

    for (i = 0; i < count; i++) {
        const struct window *w = all[i];

        if (column >= w->x && column < w->x + w->width && row >= w->y &&
            row < w->y + w->height) {
            return all[i];
        }
    }

    return NULL;
}


int
windows_visible(const struct windows *windows, const struct window *window)
{
    return windows->zoomed == NULL || windows->zoomed == window;
}


/* Put the view of a leaf into the live view: the leaf is the current one. */
static void
load(struct windows *windows, struct window *window)
{
    struct bufferlist *list = windows->list;
    int wrap = windows->live->wrap;

    if (window->entry != list->active) {
        bufferlist_activate(list, window->entry);
    }
    bufferlist_touch(list, window->entry);
    *windows->live = window->view;
    windows->live->buffer = window->entry->buffer;
    windows->live->wrap = wrap;
    view_validate(windows->live);
}


/* Remember where the cursor of the current window is. */
static void
leave(struct windows *windows)
{
    struct window *window = windows->current;

    window->view = *windows->live;
    window->entry->last = *windows->live;
}


struct window *
windows_split(struct windows *windows, struct window *window,
              enum window_orientation how)
{
    struct window *parent;
    struct window *fresh;
    struct window *above;

    windows->zoomed = NULL;
    windows_layout(windows);
    if (is_leaf(window) == 0 || windows_count(windows) >= WINDOW_MAX) {
        return NULL;
    }
    if ((how == WINDOW_SIDE_BY_SIDE && window->width < 2 * WINDOW_MIN_WIDTH) ||
        (how == WINDOW_STACKED && window->height < 2 * WINDOW_MIN_HEIGHT)) {
        return NULL;
    }
    parent = node_new();
    fresh = node_new();
    if (parent == NULL || fresh == NULL) {
        free(parent);
        free(fresh);

        return NULL;
    }
    if (window == windows->current) {
        leave(windows);
    }
    fresh->id = windows->next_id;
    windows->next_id++;
    fresh->entry = window->entry;
    fresh->color = window->color;
    fresh->term = window->term;
    fresh->view = window->view;
    fresh->ratio = WINDOW_RATIO_SCALE / 2;
    parent->split = how;
    parent->ratio = WINDOW_RATIO_SCALE / 2;
    above = window->parent;
    parent->parent = above;
    if (above == NULL) {
        windows->root = parent;
    } else if (above->first == window) {
        above->first = parent;
    } else {
        above->second = parent;
    }
    parent->first = window;
    parent->second = fresh;
    window->parent = parent;
    fresh->parent = parent;
    windows_layout(windows);

    return fresh;
}


static struct window *
first_leaf(struct window *window)
{
    while (is_leaf(window) == 0) {
        window = window->first;
    }

    return window;
}


static struct window *
last_leaf(struct window *window)
{
    while (is_leaf(window) == 0) {
        window = window->second;
    }

    return window;
}


struct window *
windows_close(struct windows *windows, struct window *window)
{
    struct window *parent = window->parent;
    struct window *sibling;
    struct window *above;
    struct window *target = NULL;

    if (parent == NULL) {
        return NULL;
    }
    windows->zoomed = NULL;
    sibling = parent->first == window ? parent->second : parent->first;
    if (window == windows->current) {
        window->entry->last = *windows->live;
        target = parent->first == window ? first_leaf(sibling) :
            last_leaf(sibling);
    }
    above = parent->parent;
    sibling->parent = above;
    if (above == NULL) {
        windows->root = sibling;
    } else if (above->first == parent) {
        above->first = sibling;
    } else {
        above->second = sibling;
    }
    free(window);
    free(parent);
    if (target != NULL) {
        windows->current = target;
        load(windows, target);
    }
    windows_layout(windows);

    return sibling;
}


void
windows_focus(struct windows *windows, struct window *window)
{
    if (is_leaf(window) == 0) {
        return;
    }
    if (window != windows->current) {
        leave(windows);
        windows->current = window;
        load(windows, window);
    }
    if (windows->zoomed != NULL) {
        windows->zoomed = window;
    }
    windows_layout(windows);
}


void
windows_attach(struct windows *windows, struct window *window,
               struct bufent *entry)
{
    struct bufferlist *list = windows->list;

    if (is_leaf(window) == 0) {
        return;
    }
    if (window == windows->current) {
        leave(windows);
        bufferlist_activate(list, entry);
        window->entry = entry;
        window->view = entry->last;
        load(windows, window);
    } else {
        window->entry->last = window->view;
        window->entry = entry;
        window->view = entry->last;
        window->view.buffer = entry->buffer;
        view_validate(&window->view);
    }
    windows_layout(windows);
}


struct window *
windows_neighbor(const struct windows *windows, const struct window *window,
                 enum window_direction direction)
{
    int x = window->x;
    int y = window->y;

    if (windows->zoomed != NULL) {
        return NULL;
    }
    switch (direction) {
    case WINDOW_LEFT:
        x = window->x - 1;
        break;
    case WINDOW_RIGHT:
        x = window->x + window->width;
        break;
    case WINDOW_UP:
        y = window->y - 1;
        break;
    case WINDOW_DOWN:
        y = window->y + window->height;
        break;
    default:
        break;
    }

    return windows_window_at(windows, x, y);
}


struct window *
windows_next(const struct windows *windows, const struct window *window)
{
    size_t count = windows_count(windows);

    return windows_at(windows, (windows_index(windows, window) + 1) % count);
}


struct window *
windows_prev(const struct windows *windows, const struct window *window)
{
    size_t count = windows_count(windows);

    return windows_at(windows,
                      (windows_index(windows, window) + count - 1) % count);
}


/* The ratio which makes first_size give "first" of "total". */
static int
ratio_for(int first, int total)
{
    if (total <= 0) {
        return WINDOW_RATIO_SCALE / 2;
    }

    return (first * WINDOW_RATIO_SCALE + total - 1) / total;
}


/* The split whose edge a window's edge is in a direction, or NULL. */
static struct window *
edge_split(const struct window *window, enum window_direction direction)
{
    enum window_orientation wanted =
        direction == WINDOW_LEFT || direction == WINDOW_RIGHT ?
        WINDOW_SIDE_BY_SIDE : WINDOW_STACKED;
    int first = direction == WINDOW_RIGHT || direction == WINDOW_DOWN;
    const struct window *node = window;

    while (node->parent != NULL) {
        struct window *parent = node->parent;

        if (parent->split == wanted &&
            (first != 0 ? parent->first == node : parent->second == node)) {
            return parent;
        }
        node = parent;
    }

    return NULL;
}


/* Move the edge of a split to give the first half this size; returns the
 * cells moved. */
static int
set_first(struct windows *windows, struct window *split, int want)
{
    int total = split->split == WINDOW_SIDE_BY_SIDE ? split->width :
        split->height;
    int have = split->split == WINDOW_SIDE_BY_SIDE ? split->first->width :
        split->first->height;
    int low = split->split == WINDOW_SIDE_BY_SIDE ?
        min_width(split->first) : min_height(split->first);
    int high = total - (split->split == WINDOW_SIDE_BY_SIDE ?
                        min_width(split->second) :
                        min_height(split->second));
    int moved;

    if (low > high) {
        return 0;
    }
    if (want < low) {
        want = low;
    }
    if (want > high) {
        want = high;
    }
    if (want == have) {
        return 0;
    }
    moved = want > have ? want - have : have - want;
    split->ratio = ratio_for(want, total);
    windows_layout(windows);

    return moved;
}


int
windows_move_edge(struct windows *windows, struct window *window,
                  enum window_direction direction, int delta)
{
    struct window *split;
    int have;

    if (windows->zoomed != NULL) {
        return 0;
    }
    split = edge_split(window, direction);
    if (split == NULL) {
        return 0;
    }
    have = split->split == WINDOW_SIDE_BY_SIDE ? split->first->width :
        split->first->height;
    if (direction == WINDOW_RIGHT || direction == WINDOW_DOWN) {
        return set_first(windows, split, have + delta);
    }

    return set_first(windows, split, have - delta);
}


struct window *
windows_edge_at(const struct windows *windows, int column, int row)
{
    struct window *stack[WINDOW_MAX * 2];
    size_t top = 0;

    if (windows->zoomed != NULL) {
        return NULL;
    }
    stack[top] = windows->root;
    top++;
    while (top > 0) {
        struct window *node;

        top--;
        node = stack[top];
        if (is_leaf(node) != 0) {
            continue;
        }
        if (node->split == WINDOW_SIDE_BY_SIDE &&
            column == node->first->x + node->first->width - 1 &&
            row >= node->y && row < node->y + node->height) {
            return node;
        }
        if (node->split == WINDOW_STACKED && row == node->second->y &&
            column >= node->x && column < node->x + node->width) {
            return node;
        }
        if (top + 2 <= WINDOW_MAX * 2) {
            stack[top] = node->first;
            top++;
            stack[top] = node->second;
            top++;
        }
    }

    return NULL;
}


void
windows_edge_set(struct windows *windows, struct window *split, int first)
{
    if (is_leaf(split) == 0) {
        set_first(windows, split, first);
    }
}


void
windows_set_ratio(struct windows *windows, struct window *split,
                  int ratio)
{
    if (is_leaf(split) == 0 && ratio >= 0 && ratio <= WINDOW_RATIO_SCALE) {
        split->ratio = ratio;
        windows_layout(windows);
    }
}


int
windows_zoom(struct windows *windows, int on)
{
    if (on != 0) {
        if (windows->zoomed == windows->current ||
            windows->root == windows->current) {
            return 1;
        }
        windows->zoomed = windows->current;
    } else {
        if (windows->zoomed == NULL) {
            return 1;
        }
        windows->zoomed = NULL;
    }
    windows_layout(windows);

    return 0;
}


/* Move a line number for an insertion of "added" lines at "line". */
static size_t
shift_insert(size_t position, size_t line, size_t added)
{
    return position > line ? position + added : position;
}


static size_t
shift_delete(size_t position, size_t line, size_t end_line, size_t removed)
{
    if (position > end_line) {
        return position - removed;
    }

    return position > line ? line : position;
}


void
windows_changed(void *context, struct bufent *entry,
                const struct change *change)
{
    struct windows *windows = context;
    struct window *all[WINDOW_MAX];
    size_t count;
    size_t i;

    if (windows->root == NULL) {
        return;
    }
    count = leaves(windows, all, WINDOW_MAX);
    for (i = 0; i < count; i++) {
        struct view *view = &all[i]->view;

        if (all[i] == windows->current || all[i]->entry != entry) {
            continue;
        }
        if (change->kind == CHANGE_INSERT) {
            size_t added = change->end_line - change->line;

            view->line = shift_insert(view->line, change->line, added);
            view->top = shift_insert(view->top, change->line, added);
        } else if (change->kind == CHANGE_DELETE) {
            size_t removed = change->end_line - change->line;

            view->line = shift_delete(view->line, change->line,
                                      change->end_line, removed);
            view->top = shift_delete(view->top, change->line,
                                     change->end_line, removed);
        }
    }
}


struct bufent *
windows_delete_buffer(struct windows *windows, struct bufent *entry)
{
    struct bufferlist *list = windows->list;
    struct bufent *replacement;
    struct window *all[WINDOW_MAX];
    size_t count;
    size_t i;

    if (bufferlist_count(list) > 1) {
        replacement = bufferlist_next(list, entry);
    } else {
        replacement = bufferlist_add(list, "untitled", 0);
        if (replacement == NULL) {
            return NULL;
        }
    }
    count = leaves(windows, all, WINDOW_MAX);
    for (i = 0; i < count; i++) {
        if (all[i]->entry == entry) {
            windows_attach(windows, all[i], replacement);
        }
    }
    bufferlist_remove(list, entry);

    return list->active;
}


int
windows_mouse_press(struct windows *windows, int column, int row,
                    struct window **drag)
{
    struct window *edge = windows_edge_at(windows, column, row);
    struct window *window;
    int x;
    int y;
    int width;
    int height;

    *drag = NULL;
    if (edge != NULL) {
        *drag = edge;

        return 1;
    }
    window = windows_window_at(windows, column, row);
    if (window == NULL) {
        return 0;
    }
    windows_focus(windows, window);
    windows_text_rect(windows, window, &x, &y, &width, &height);
    if (column >= x && column < x + width && row >= y && row < y + height) {
        view_goto(windows->live, windows->live->top + to_size(row - y + 1) - 1,
                  windows->live->left + to_size(column - x + 1) - 1);
    }

    return 1;
}


/* Whether a node is in the tree. */
static int
in_tree(const struct window *node, const struct window *wanted)
{
    if (node == wanted) {
        return 1;
    }
    if (is_leaf(node) != 0) {
        return 0;
    }

    return in_tree(node->first, wanted) != 0 ||
        in_tree(node->second, wanted) != 0;
}


void
windows_mouse_move(struct windows *windows, struct window *drag, int column,
                   int row)
{
    if (drag == NULL || in_tree(windows->root, drag) == 0) {
        return;
    }
    if (drag->split == WINDOW_SIDE_BY_SIDE) {
        windows_edge_set(windows, drag, column - drag->first->x + 1);
    } else {
        windows_edge_set(windows, drag, row - drag->first->y);
    }
}
