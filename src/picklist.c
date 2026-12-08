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

#define _POSIX_C_SOURCE 200809L

#include "picklist.h"
#include "conv.h"
#include "mouse.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PICKLIST_ROWS 15
#define PICKLIST_MIN_WIDTH 40

struct picklist {
    struct layer *layer;
    char title[256];
    char **lines;
    size_t count;
    size_t *shown;              /* The matching lines, in order. */
    size_t matches;
    size_t selected;            /* An index into "shown". */
    size_t top;                 /* The first line drawn. */
    size_t result;
    char filter[PICKLIST_FILTER];
    size_t filter_length;
    int columns;
    int body;                   /* The rows of the list. */
    int may_delete;
    int deleting;
};


static void
list_key(struct layer *layer, const struct layer_event *event);


static void
list_mouse(struct layer *layer, const struct layer_event *event);


static void
list_close(struct layer *layer);


static const struct layer_ops list_ops = {
    list_key,
    list_mouse,
    list_close,
    NULL
};


/* Whether the line contains the filter, without regard to case. */
static int
line_matches(const char *line, const char *filter)
{
    size_t length = strlen(filter);

    if (length == 0) {
        return 1;
    }
    for (; line[0] != '\0'; line++) {
        if (strncasecmp(line, filter, length) == 0) {
            return 1;
        }
    }

    return 0;
}


/* Find the lines which match, and put the choice on the first. */
static void
refilter(struct picklist *list)
{
    size_t i;

    list->matches = 0;
    for (i = 0; i < list->count; i++) {
        if (line_matches(list->lines[i], list->filter) != 0) {
            list->shown[list->matches] = i;
            list->matches++;
        }
    }
    list->selected = 0;
    list->top = 0;
}


/* Keep the chosen line in sight. */
static void
scroll_to_selected(struct picklist *list)
{
    size_t body = conv_size(list->body);

    if (list->selected < list->top) {
        list->top = list->selected;
    }
    if (list->selected >= list->top + body) {
        list->top = list->selected - body + 1;
    }
}


static void
draw(struct picklist *list)
{
    struct screen *surface = list->layer->surface;
    char shown[PICKLIST_FILTER + 16];
    int row;

    screen_fill(surface, 0, 0, list->columns, 1, ' ', LAYER_PROMPT_FG,
                LAYER_PROMPT_BG);
    screen_text(surface, 1, 0, list->title, LAYER_PROMPT_FG, LAYER_PROMPT_BG);
    snprintf(shown, sizeof shown, "Filter: %s_", list->filter);
    screen_fill(surface, 0, 1, list->columns, 1, ' ', LAYER_MENU_FG,
                LAYER_MENU_BG);
    screen_text(surface, 1, 1, shown, LAYER_MENU_FG, LAYER_MENU_BG);
    for (row = 0; row < list->body; row++) {
        size_t at = list->top + conv_size(row);
        int chosen = at == list->selected;
        uint8_t fg = LAYER_MENU_FG;
        uint8_t bg = LAYER_MENU_BG;

        if (chosen != 0) {
            layer_highlight(LAYER_SELECT_FG, LAYER_SELECT_BG, LAYER_MENU_FG,
                            LAYER_MENU_BG, &fg, &bg);
        }

        screen_fill(surface, 0, row + 2, list->columns, 1, ' ', fg, bg);
        if (at < list->matches) {
            screen_text(surface, 1, row + 2, list->lines[list->shown[at]], fg,
                        bg);
        }
    }
}


static void
finish(struct picklist *list, size_t result)
{
    list->result = result;
    list->layer->finished = 1;
}


static void
move(struct picklist *list, size_t to)
{
    if (list->matches == 0) {
        return;
    }
    list->selected = to < list->matches ? to : list->matches - 1;
    scroll_to_selected(list);
}


/* The keys which ask to delete a line, also with Alt still down. */
static int
is_delete_key(const char *name)
{
    if (strncmp(name, "Alt-", 4) == 0) {
        name += 4;
    }

    return strcmp(name, "Del") == 0 || strcmp(name, "Keypad-Del") == 0 ||
           strcmp(name, "Ctrl-minus") == 0 ||
           strcmp(name, "Ctrl-Keypad-minus") == 0;
}


static void
list_key(struct layer *layer, const struct layer_event *event)
{
    struct picklist *list = layer->data;
    const char *name = event->name;
    size_t page = conv_size(list->body > 1 ? list->body - 1 : 1);

    /* A person who keeps Alt down after Alt-B sends Alt-Down and Alt-Enter:
     * the moving keys and Enter mean the same with the Alt state. */
    if (strncmp(name, "Alt-", 4) == 0 &&
        (strcmp(name + 4, "Up") == 0 || strcmp(name + 4, "Down") == 0 ||
         strcmp(name + 4, "PgUp") == 0 || strcmp(name + 4, "PgDn") == 0 ||
         strcmp(name + 4, "Home") == 0 || strcmp(name + 4, "End") == 0 ||
         strcmp(name + 4, "Enter") == 0 ||
         strcmp(name + 4, "Keypad-Enter") == 0)) {
        name += 4;
    }
    if (list->may_delete != 0 && is_delete_key(event->name) != 0) {
        if (list->matches > 0) {
            list->deleting = 1;
            finish(list, list->shown[list->selected] + 1);
        }
    } else if (strcmp(name, "Esc") == 0 || strcmp(name, "Ctrl-g") == 0) {
        finish(list, 0);
    } else if (strcmp(name, "Enter") == 0 ||
               strcmp(name, "Keypad-Enter") == 0) {
        finish(list, list->matches > 0 ?
               list->shown[list->selected] + 1 : 0);
    } else if (strcmp(name, "Up") == 0) {
        move(list, list->selected > 0 ? list->selected - 1 : 0);
    } else if (strcmp(name, "Down") == 0) {
        move(list, list->selected + 1);
    } else if (strcmp(name, "PgUp") == 0) {
        move(list, list->selected > page ? list->selected - page : 0);
    } else if (strcmp(name, "PgDn") == 0) {
        move(list, list->selected + page);
    } else if (strcmp(name, "Home") == 0) {
        move(list, 0);
    } else if (strcmp(name, "End") == 0) {
        move(list, list->matches);
    } else if (strcmp(name, "Backspace") == 0) {
        if (list->filter_length > 0) {
            while (list->filter_length > 0 &&
                   (list->filter[list->filter_length - 1] & 0xc0) == 0x80) {
                list->filter_length--;
            }
            if (list->filter_length > 0) {
                list->filter_length--;
            }
            list->filter[list->filter_length] = '\0';
            refilter(list);
        }
    } else if (strncmp(name, "Ctrl-", 5) != 0 &&
               strncmp(name, "Alt-", 4) != 0) {
        const char *text = strcmp(name, "space") == 0 ? " " : event->text;
        size_t size = strlen(text);
        unsigned int first = text[0] & 0xff;

        if (first >= ' ' && first != 0x7f && size > 0) {
            if (list->filter_length + size < sizeof list->filter) {
                memcpy(list->filter + list->filter_length, text, size);
                list->filter_length += size;
                list->filter[list->filter_length] = '\0';
                refilter(list);
            }
        }
    }
    draw(list);
}


static void
list_mouse(struct layer *layer, const struct layer_event *event)
{
    struct picklist *list = layer->data;
    int row = event->row - layer->y - 2;

    if (event->action != LAYER_PRESS) {
        return;
    }
    if ((event->button == 4 || event->button == 5) &&
        mouse_wheel_enabled() == 0) {
        return;
    }
    if (event->button == 4) {
        move(list, list->selected > 0 ? list->selected - 1 : 0);
    } else if (event->button == 5) {
        move(list, list->selected + 1);
    } else if (event->button == 1 && row >= 0 && row < list->body &&
               list->top + conv_size(row) < list->matches) {
        finish(list, list->shown[list->top + conv_size(row)] + 1);
    }
    draw(list);
}


static void
list_close(struct layer *layer)
{
    struct picklist *list = layer->data;

    finish(list, 0);
}


struct picklist *
picklist_new(const char *title, char *const *lines, size_t count, size_t first,
             int columns, int rows)
{
    struct picklist *list = calloc(1, sizeof *list);
    int widest = 0;
    size_t wanted;
    size_t room;
    size_t i;
    int width;
    int height;

    if (list == NULL) {
        return NULL;
    }
    if (rows < 3) {
        free(list);

        return NULL;
    }
    list->lines = calloc(count + 1, sizeof *list->lines);
    list->shown = calloc(count + 1, sizeof *list->shown);
    if (list->lines == NULL || list->shown == NULL) {
        picklist_free(list);

        return NULL;
    }
    for (i = 0; i < count; i++) {
        int length = layer_text_width(lines[i]);

        list->lines[i] = malloc(strlen(lines[i]) + 1);
        if (list->lines[i] == NULL) {
            picklist_free(list);

            return NULL;
        }
        strcpy(list->lines[i], lines[i]);
        list->count = i + 1;
        if (length > widest) {
            widest = length;
        }
    }
    snprintf(list->title, sizeof list->title, "%s", title);
    width = widest + 4 > PICKLIST_MIN_WIDTH ? widest + 4 : PICKLIST_MIN_WIDTH;
    if (width > columns) {
        width = columns;
    }
    wanted = count < PICKLIST_ROWS ? count : PICKLIST_ROWS;
    room = conv_size(rows - 2);
    if (wanted > room) {
        wanted = room;
    }
    list->body = 1;
    for (i = 1; i < wanted; i++) {
        list->body++;
    }
    height = list->body + 2;
    list->columns = width;
    list->layer = layer_new((columns - width) / 2, (rows - height) / 2, width,
                            height, &list_ops, list);
    if (list->layer == NULL) {
        picklist_free(list);

        return NULL;
    }
    refilter(list);
    if (first > 1 && first <= count) {
        move(list, first - 1);
    }
    draw(list);

    return list;
}


void
picklist_free(struct picklist *list)
{
    size_t i;

    if (list == NULL) {
        return;
    }
    for (i = 0; i < list->count; i++) {
        free(list->lines[i]);
    }
    free(list->lines);
    free(list->shown);
    if (list->layer != NULL) {
        layer_free(list->layer);
    }
    free(list);
}


void
picklist_allow_delete(struct picklist *list)
{
    list->may_delete = 1;
}


int
picklist_deleting(const struct picklist *list)
{
    return list->deleting;
}


void
picklist_restore(struct picklist *list, const char *filter, size_t first)
{
    size_t at = 0;

    if (strlen(filter) < sizeof list->filter) {
        strcpy(list->filter, filter);
        list->filter_length = strlen(filter);
        refilter(list);
    }
    while (at < list->matches && list->shown[at] + 1 < first) {
        at++;
    }
    move(list, at);
    draw(list);
}


struct layer *
picklist_layer(const struct picklist *list)
{
    return list->layer;
}


size_t
picklist_result(const struct picklist *list)
{
    return list->result;
}


const char *
picklist_filter(const struct picklist *list)
{
    return list->filter;
}


size_t
picklist_matches(const struct picklist *list)
{
    return list->matches;
}


size_t
picklist_match_at(const struct picklist *list, size_t index)
{
    return index < list->matches ? list->shown[index] + 1 : 0;
}


size_t
picklist_selected(const struct picklist *list)
{
    return list->selected;
}
