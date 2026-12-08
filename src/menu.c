/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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

#include "menu.h"

#include "buffer.h"
#include "keynames.h"
#include "mouse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BOX_HORIZONTAL 0x2500u
#define BOX_VERTICAL 0x2502u
#define BOX_TOP_LEFT 0x250cu
#define BOX_TOP_RIGHT 0x2510u
#define BOX_BOTTOM_LEFT 0x2514u
#define BOX_BOTTOM_RIGHT 0x2518u
#define BOX_TEE_RIGHT 0x251cu
#define BOX_TEE_LEFT 0x2524u

struct menu {
    struct layer *layer;
    const struct menu_def *def;
    char title[MENU_LABEL];
    size_t *entries;
    int entry_count;
    int depth;
    int selected;           /* A position in "entries", or minus one. */
    int top;
    int visible;
    int columns;
    int rows;
    int has_marker;
    struct menu *parent;
    struct menu *child;
    int done;
    int result;
    menu_done_function on_done;
    void *on_done_context;
};

static void
level_draw(struct menu *menu);


static void
handle_key(struct layer *layer, const struct layer_event *event);


static void
handle_mouse(struct layer *layer, const struct layer_event *event);


static void
handle_close(struct layer *layer);


static const struct layer_ops menu_ops = {
    handle_key,
    handle_mouse,
    handle_close,
    NULL
};


static int
parse_fail(char *error, size_t size, int line, const char *what)
{
    snprintf(error, size, "line %d: %s", line, what);

    return 1;
}


/* Read the label with its marks into the item.  Returns nonzero if the label
 * is empty or too long. */
static int
parse_label(const char *text, struct menu_item *item)
{
    return layer_parse_label(text, item->label, sizeof item->label,
                             &item->hot_offset, &item->hot);
}


int
menu_parse(const char *text, struct menu_def *def, char *error, size_t size)
{
    struct menu_item *items;
    size_t count = 0;
    const char *at = text;
    int line = 0;
    size_t i;

    def->items = NULL;
    def->count = 0;
    items = calloc(MENU_ITEMS_MAX, sizeof *items);
    if (items == NULL) {
        snprintf(error, size, "line 0: out of memory");

        return 1;
    }
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        struct menu_item *item = &items[count];
        char entry[MENU_LABEL * 2 + 8];
        size_t indent = 0;
        int rc;

        line++;
        if (count >= MENU_ITEMS_MAX) {
            free(items);

            return parse_fail(error, size, line, "too many entries");
        }
        if (memchr(at, '\t', length) != NULL) {
            free(items);

            return parse_fail(error, size, line, "a tab is not allowed");
        }
        while (indent < length && at[indent] == ' ') {
            indent++;
        }
        if (indent == length) {
            free(items);

            return parse_fail(error, size, line, "empty entry");
        }
        if (indent % 2 != 0) {
            free(items);

            return parse_fail(error, size, line,
                              "indentation is not a multiple of two blanks");
        }
        if (length - indent >= sizeof entry) {
            free(items);

            return parse_fail(error, size, line, "entry is too long");
        }
        memcpy(entry, at + indent, length - indent);
        entry[length - indent] = '\0';
        memset(item, 0, sizeof *item);
        item->depth = 0;
        for (i = 0; i < indent; i += 2) {
            item->depth++;
        }
        item->line = line;
        item->hot_offset = -1;
        if (item->depth > 0 && count == 0) {
            free(items);

            return parse_fail(error, size, line,
                              "the first entry must not be indented");
        }
        if (count > 0 && item->depth > items[count - 1].depth + 1) {
            free(items);

            return parse_fail(error, size, line,
                              "indented by more than one level");
        }
        if (strcmp(entry, "-") == 0) {
            item->separator = 1;
            rc = 0;
        } else {
            const char *label = entry;

            if (entry[0] == '~') {
                item->disabled = 1;
                label++;
            }
            rc = parse_label(label, item);
            if (rc != 0) {
                free(items);

                return parse_fail(error, size, line,
                                  "the label is empty or too long");
            }
        }
        count++;
        at += length;
        if (*at == '\n') {
            at++;
        }
    }
    if (count == 0) {
        free(items);

        return parse_fail(error, size, 1, "the menu has no entries");
    }
    for (i = 0; i + 1 < count; i++) {
        if (items[i + 1].depth == items[i].depth + 1) {
            if (items[i].separator != 0) {
                int where = items[i].line;

                free(items);

                return parse_fail(error, size, where,
                                  "a separator has no sub-menu");
            }
            items[i].has_children = 1;
        }
    }
    def->items = items;
    def->count = count;

    return 0;
}


int
menu_def_from_strings(char *const *labels, size_t count,
                      struct menu_def *def)
{
    size_t i;
    int line = 1;

    def->items = NULL;
    def->count = 0;
    if (count == 0) {
        return 1;
    }
    if (count > MENU_ITEMS_MAX) {
        count = MENU_ITEMS_MAX;
    }
    def->items = calloc(count, sizeof *def->items);
    if (def->items == NULL) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        struct menu_item *item = &def->items[i];
        size_t length = strlen(labels[i]);
        size_t used = 0;

        while (used < length) {
            size_t size = buffer_char_length(labels[i], length, used);

            if (used + size >= MENU_LABEL) {
                break;
            }
            used += size;
        }
        memcpy(item->label, labels[i], used);
        item->label[used] = '\0';
        item->hot_offset = -1;
        item->line = line;
        line++;
    }
    def->count = count;

    return 0;
}


void
menu_def_free(struct menu_def *def)
{
    free(def->items);
    def->items = NULL;
    def->count = 0;
}


static const struct menu_item *
entry_item(const struct menu *menu, int position)
{
    return &menu->def->items[menu->entries[position]];
}


/* Whether the entry at the position can be chosen. */
static int
selectable(const struct menu *menu, int position)
{
    const struct menu_item *item = entry_item(menu, position);

    return item->separator == 0 && item->disabled == 0;
}


static void
ensure_visible(struct menu *menu)
{
    if (menu->selected < 0) {
        return;
    }
    if (menu->selected < menu->top) {
        menu->top = menu->selected;
    }
    if (menu->selected >= menu->top + menu->visible) {
        menu->top = menu->selected - menu->visible + 1;
    }
}


static void
clamp_place(struct menu *menu, int x, int y)
{
    int width = menu->layer->surface->columns;
    int height = menu->layer->surface->rows;

    if (x < 0) {
        x = (menu->columns - width) / 2;
    }
    if (y < 0) {
        y = (menu->rows - height) / 2;
    }
    if (x + width > menu->columns) {
        x = menu->columns - width;
    }
    if (y + height > menu->rows) {
        y = menu->rows - height;
    }
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    layer_move(menu->layer, x, y);
}


/* The first item index after the entry "index" which is not inside it. */
static size_t
level_end(const struct menu_def *def, size_t index)
{
    size_t end = index + 1;
    int depth = def->items[index].depth;

    while (end < def->count && def->items[end].depth > depth) {
        end++;
    }

    return end;
}


/* Make the menu of one level: the items from "begin" up to "end" which have
 * the given depth. */
static struct menu *
level_new(const struct menu_def *def, const char *title, size_t begin,
          size_t end, int depth, int columns, int rows)
{
    struct menu *menu = calloc(1, sizeof *menu);
    int label_width = 0;
    int inner;
    int width;
    int position;
    size_t i;

    if (menu == NULL) {
        return NULL;
    }
    menu->entries = calloc(end - begin, sizeof *menu->entries);
    if (menu->entries == NULL) {
        free(menu);

        return NULL;
    }
    for (i = begin; i < end; i++) {
        if (def->items[i].depth == depth) {
            int w = layer_text_width(def->items[i].label);

            menu->entries[menu->entry_count] = i;
            menu->entry_count++;
            if (w > label_width) {
                label_width = w;
            }
            if (def->items[i].has_children != 0) {
                menu->has_marker = 1;
            }
        }
    }
    snprintf(menu->title, sizeof menu->title, "%s", title);
    menu->def = def;
    menu->depth = depth;
    menu->columns = columns;
    menu->rows = rows;
    menu->selected = -1;
    inner = label_width + (menu->has_marker != 0 ? 2 : 0) + 2;
    if (menu->title[0] != '\0' && layer_text_width(menu->title) + 4 > inner) {
        inner = layer_text_width(menu->title) + 4;
    }
    width = inner + 2;
    menu->visible = rows - 2;
    if (menu->visible > menu->entry_count) {
        menu->visible = menu->entry_count;
    }
    if (menu->visible < 1) {
        menu->visible = 1;
    }
    menu->layer = layer_new(0, 0, width, menu->visible + 2, &menu_ops, menu);
    if (menu->layer == NULL) {
        free(menu->entries);
        free(menu);

        return NULL;
    }
    for (position = 0; position < menu->entry_count; position++) {
        if (selectable(menu, position) != 0) {
            menu->selected = position;
            break;
        }
    }

    return menu;
}


struct menu *
menu_new(const struct menu_def *def, const char *title, int columns, int rows,
         int x, int y)
{
    struct menu *menu;

    if (def->count == 0) {
        return NULL;
    }
    menu = level_new(def, title, 0, def->count, 0, columns, rows);
    if (menu == NULL) {
        return NULL;
    }
    clamp_place(menu, x, y);
    level_draw(menu);

    return menu;
}


void
menu_free(struct menu *menu)
{
    if (menu == NULL) {
        return;
    }
    menu_free(menu->child);
    if (menu->parent != NULL && menu->parent->child == menu) {
        menu->parent->child = NULL;
    }
    layer_free(menu->layer);
    free(menu->entries);
    free(menu);
}


struct layer *
menu_layer(const struct menu *menu)
{
    return menu->layer;
}


int
menu_done(const struct menu *menu)
{
    return menu->done;
}


int
menu_result(const struct menu *menu)
{
    return menu->result;
}


int
menu_selected_line(const struct menu *menu)
{
    if (menu->selected < 0) {
        return 0;
    }

    return entry_item(menu, menu->selected)->line;
}


void
menu_set_done(struct menu *menu, menu_done_function function, void *context)
{
    menu->on_done = function;
    menu->on_done_context = context;
}


void
menu_place(struct menu *menu, int x, int y)
{
    clamp_place(menu, x, y);
}


static void
level_draw(struct menu *menu)
{
    struct screen *surface = menu->layer->surface;
    int width = surface->columns;
    int height = surface->rows;
    int title_width = layer_text_width(menu->title);
    int column;
    int r;

    screen_fill(surface, 0, 0, width, height, ' ', LAYER_MENU_FG,
                LAYER_MENU_BG);
    for (column = 1; column < width - 1; column++) {
        screen_put(surface, column, 0, BOX_HORIZONTAL, LAYER_MENU_FG,
                   LAYER_MENU_BG);
        screen_put(surface, column, height - 1, BOX_HORIZONTAL, LAYER_MENU_FG,
                   LAYER_MENU_BG);
    }
    for (r = 1; r < height - 1; r++) {
        screen_put(surface, 0, r, BOX_VERTICAL, LAYER_MENU_FG, LAYER_MENU_BG);
        screen_put(surface, width - 1, r, BOX_VERTICAL, LAYER_MENU_FG,
                   LAYER_MENU_BG);
    }
    screen_put(surface, 0, 0, BOX_TOP_LEFT, LAYER_MENU_FG, LAYER_MENU_BG);
    screen_put(surface, width - 1, 0, BOX_TOP_RIGHT, LAYER_MENU_FG,
               LAYER_MENU_BG);
    screen_put(surface, 0, height - 1, BOX_BOTTOM_LEFT, LAYER_MENU_FG,
               LAYER_MENU_BG);
    screen_put(surface, width - 1, height - 1, BOX_BOTTOM_RIGHT, LAYER_MENU_FG,
               LAYER_MENU_BG);
    if (title_width > 0) {
        int start = (width - title_width - 2) / 2;

        screen_put(surface, start, 0, ' ', LAYER_MENU_FG, LAYER_MENU_BG);
        screen_text(surface, start + 1, 0, menu->title, LAYER_MENU_FG,
                    LAYER_MENU_BG);
        screen_put(surface, start + 1 + title_width, 0, ' ', LAYER_MENU_FG,
                   LAYER_MENU_BG);
    }
    for (r = 0; r < menu->visible; r++) {
        int position = menu->top + r;
        const struct menu_item *item;
        uint8_t fg = LAYER_MENU_FG;
        uint8_t bg = LAYER_MENU_BG;

        if (position >= menu->entry_count) {
            break;
        }
        item = entry_item(menu, position);
        if (item->separator != 0) {
            screen_put(surface, 0, r + 1, BOX_TEE_RIGHT, LAYER_MENU_FG,
                       LAYER_MENU_BG);
            for (column = 1; column < width - 1; column++) {
                screen_put(surface, column, r + 1, BOX_HORIZONTAL,
                           LAYER_MENU_FG, LAYER_MENU_BG);
            }
            screen_put(surface, width - 1, r + 1, BOX_TEE_LEFT, LAYER_MENU_FG,
                       LAYER_MENU_BG);
            continue;
        }
        if (item->disabled != 0) {
            fg = LAYER_DISABLED_FG;
        }
        if (position == menu->selected) {
            layer_highlight(LAYER_SELECT_FG, LAYER_SELECT_BG, LAYER_MENU_FG,
                            LAYER_MENU_BG, &fg, &bg);
        }
        screen_fill(surface, 1, r + 1, width - 2, 1, ' ', fg, bg);
        screen_text(surface, 2, r + 1, item->label, fg, bg);
        if (item->hot_offset >= 0 && item->disabled == 0) {
            struct cell *cell = screen_cell(surface, 2 + item->hot_offset,
                                            r + 1);

            if (cell != NULL) {
                cell->fg = LAYER_HOT_FG;
                cell->attr |= CELL_BOLD;
            }
        }
        if (item->has_children != 0) {
            screen_put(surface, width - 3, r + 1, '>', fg, bg);
        }
    }
    if (menu->top > 0) {
        screen_put(surface, width - 1, 1, '^', LAYER_MENU_FG, LAYER_MENU_BG);
    }
    if (menu->top + menu->visible < menu->entry_count) {
        screen_put(surface, width - 1, height - 2, 'v', LAYER_MENU_FG,
                   LAYER_MENU_BG);
    }
}


/* Mark the menu done.  The function of the menu runs once. */
static void
finish_one(struct menu *menu, int result)
{
    if (menu->done != 0) {
        return;
    }
    menu->done = 1;
    menu->result = result;
    menu->layer->finished = 1;
    if (menu->on_done != NULL) {
        menu->on_done(menu->on_done_context, menu);
    }
}


/* Finish this menu and the menus which opened it. */
static void
finish_chain(struct menu *menu, int result)
{
    struct menu *m;

    for (m = menu; m != NULL; m = m->parent) {
        finish_one(m, result);
    }
}


/* Move the highlight to the next entry which can be chosen, in the direction
 * (plus or minus one), wrapping around. */
static void
move_selection(struct menu *menu, int direction)
{
    int position = menu->selected;
    int tries;

    for (tries = 0; tries < menu->entry_count; tries++) {
        if (position < 0) {
            position = direction > 0 ? 0 : menu->entry_count - 1;
        } else {
            position += direction;
            if (position < 0) {
                position = menu->entry_count - 1;
            } else if (position >= menu->entry_count) {
                position = 0;
            }
        }
        if (selectable(menu, position) != 0) {
            menu->selected = position;
            ensure_visible(menu);

            return;
        }
    }
}


/* Move to the first or last entry which can be chosen. */
static void
move_to_end(struct menu *menu, int last)
{
    int position;

    for (position = 0; position < menu->entry_count; position++) {
        int at = last != 0 ? menu->entry_count - 1 - position : position;

        if (selectable(menu, at) != 0) {
            menu->selected = at;
            ensure_visible(menu);

            return;
        }
    }
}


/* Move by a page, to the nearest entry which can be chosen. */
static void
move_page(struct menu *menu, int direction)
{
    int target = menu->selected < 0 ? 0 : menu->selected;
    int step;

    target += direction * menu->visible;
    if (target < 0) {
        target = 0;
    }
    if (target >= menu->entry_count) {
        target = menu->entry_count - 1;
    }
    for (step = 0; step < menu->entry_count; step++) {
        int at = target - direction * step;

        if (at >= 0 && at < menu->entry_count && selectable(menu, at) != 0) {
            menu->selected = at;
            ensure_visible(menu);

            return;
        }
    }
}


static void
open_child(struct menu *menu, int position)
{
    size_t index = menu->entries[position];
    const struct menu_item *item = &menu->def->items[index];
    struct menu *child;
    struct layer *layer;
    int x;
    int y;

    if (menu->child != NULL) {
        menu_free(menu->child);
    }
    child = level_new(menu->def, item->label, index + 1,
                      level_end(menu->def, index), item->depth + 1,
                      menu->columns, menu->rows);
    if (child == NULL) {
        return;
    }
    child->parent = menu;
    menu->child = child;
    layer = menu->layer;
    x = layer->x + layer->surface->columns - 1;
    if (x + child->layer->surface->columns > menu->columns) {
        x = layer->x - child->layer->surface->columns + 1;
    }
    y = layer->y + 1 + (position - menu->top) - 1;
    clamp_place(child, x, y);
    level_draw(child);
    if (layer->stack != NULL) {
        layer_stack_push(layer->stack, child->layer);
    }
}


/* Choose the entry at the position: open its sub-menu or finish. */
static void
choose(struct menu *menu, int position)
{
    const struct menu_item *item = entry_item(menu, position);

    if (selectable(menu, position) == 0) {
        return;
    }
    menu->selected = position;
    if (item->has_children != 0) {
        level_draw(menu);
        open_child(menu, position);

        return;
    }
    finish_chain(menu, item->line);
}


static void
handle_key(struct layer *layer, const struct layer_event *event)
{
    struct menu *menu = layer->data;
    const char *name = event->name;

    if (menu->done != 0) {
        return;
    }
    if (layer_key_is(name, "Esc") != 0) {
        if (menu->parent != NULL) {
            finish_one(menu, 0);
        } else {
            finish_chain(menu, 0);
        }

        return;
    }
    if (layer_key_is(name, "Left") != 0) {
        if (menu->parent != NULL) {
            finish_one(menu, 0);
        }

        return;
    }
    if (layer_key_is(name, "Up") != 0) {
        move_selection(menu, -1);
    } else if (layer_key_is(name, "Down") != 0) {
        move_selection(menu, 1);
    } else if (layer_key_is(name, "Home") != 0) {
        move_to_end(menu, 0);
    } else if (layer_key_is(name, "End") != 0) {
        move_to_end(menu, 1);
    } else if (layer_key_is(name, "PgUp") != 0) {
        move_page(menu, -1);
    } else if (layer_key_is(name, "PgDn") != 0) {
        move_page(menu, 1);
    } else if (layer_key_is(name, "Enter") != 0) {
        if (menu->selected >= 0) {
            choose(menu, menu->selected);
        }

        return;
    } else if (layer_key_is(name, "Right") != 0) {
        if (menu->selected >= 0 &&
            entry_item(menu, menu->selected)->has_children != 0) {
            choose(menu, menu->selected);
        }

        return;
    } else if ((event->mods & (MOD_CTRL | MOD_ALT)) == 0 &&
               event->text[0] != '\0') {
        uint32_t code;
        int position;

        buffer_decode(event->text, strlen(event->text), 0, &code);
        code = layer_fold(code);
        for (position = 0; position < menu->entry_count; position++) {
            if (entry_item(menu, position)->hot == code && code != 0) {
                choose(menu, position);

                return;
            }
        }

        return;
    }
    level_draw(menu);
}


/* The position of the entry under the row of the screen, or minus one. */
static int
entry_at(const struct menu *menu, int column, int row)
{
    const struct layer *layer = menu->layer;
    int r = row - layer->y - 1;

    int last = layer->x + layer->surface->columns - 1;

    if (column <= layer->x || column >= last || r < 0 ||
        r >= menu->visible || menu->top + r >= menu->entry_count) {
        return -1;
    }

    return menu->top + r;
}


static void
scroll(struct menu *menu, int delta)
{
    int most = menu->entry_count - menu->visible;

    menu->top += delta;
    if (menu->top > most) {
        menu->top = most;
    }
    if (menu->top < 0) {
        menu->top = 0;
    }
    if (menu->selected >= 0 && menu->selected < menu->top) {
        int position;

        menu->selected = -1;
        for (position = menu->top; position < menu->top + menu->visible &&
             position < menu->entry_count; position++) {
            if (selectable(menu, position) != 0) {
                menu->selected = position;
                break;
            }
        }
    }
    if (menu->selected >= menu->top + menu->visible) {
        int position;

        menu->selected = -1;
        for (position = menu->top + menu->visible - 1; position >= 0;
             position--) {
            if (selectable(menu, position) != 0) {
                menu->selected = position;
                break;
            }
        }
    }
}


static void
handle_mouse(struct layer *layer, const struct layer_event *event)
{
    struct menu *menu = layer->data;
    int position;

    if (menu->done != 0) {
        return;
    }
    if (event->button == 4 || event->button == 5) {
        if (event->action == LAYER_PRESS && mouse_wheel_enabled() != 0) {
            scroll(menu, event->button == 4 ? -1 : 1);
            level_draw(menu);
        }

        return;
    }
    if (event->action == LAYER_RELEASE) {
        return;
    }
    position = entry_at(menu, event->column, event->row);
    if (event->action == LAYER_MOVE) {
        if (position >= 0 && selectable(menu, position) != 0) {
            menu->selected = position;
            level_draw(menu);
        }

        return;
    }
    if (layer_contains(layer, event->column, event->row) != 0) {
        if (event->button == 1 && position >= 0) {
            choose(menu, position);
        }

        return;
    }

    /* A click outside: a menu below which holds the place gets the click. */
    {
        struct menu *ancestor;

        for (ancestor = menu->parent; ancestor != NULL;
             ancestor = ancestor->parent) {
            if (layer_contains(ancestor->layer, event->column,
                               event->row) != 0) {
                struct menu *m;

                for (m = menu; m != ancestor; m = m->parent) {
                    finish_one(m, 0);
                }
                handle_mouse(ancestor->layer, event);

                return;
            }
        }
    }
    finish_chain(menu, 0);
}


static void
handle_close(struct layer *layer)
{
    finish_chain(layer->data, 0);
}
