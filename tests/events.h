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

/*
 * Scripted events for the tests of the layers, the menus, the dialogs and the
 * prompt: a list of key and mouse events which a layer host gives out one by
 * one, and a screen of a fixed size.  No display is needed.
 */

#ifndef EVENTS_H
#define EVENTS_H

#include "layer.h"
#include "keynames.h"
#include "unused.h"

#include <stdio.h>
#include <string.h>

#define SCRIPT_MAX 512
#define SCREEN_COLUMNS 80
#define SCREEN_ROWS 24

struct script {
    struct layer_event events[SCRIPT_MAX];
    int count;
    int next;
    int drawn;                  /* How many times an event was asked for. */
};


static inline void
script_reset(struct script *script)
{
    script->count = 0;
    script->next = 0;
    script->drawn = 0;
}


static inline struct layer_event *
script_add(struct script *script)
{
    struct layer_event *event = &script->events[script->count];

    memset(event, 0, sizeof *event);
    if (script->count < SCRIPT_MAX - 1) {
        script->count++;
    }

    return event;
}


/* A key: its name, the text it makes and the modifiers. */
static inline void
script_key(struct script *script, const char *name, const char *text,
           int mods)
{
    struct layer_event *event = script_add(script);

    event->type = LAYER_EVENT_KEY;
    snprintf(event->name, sizeof event->name, "%s", name);
    snprintf(event->text, sizeof event->text, "%s", text);
    event->mods = mods;
}


/* The keys of a string: a character is a key which makes it, a space is the
 * key "space". */
static inline void
script_type(struct script *script, const char *text)
{
    size_t at = 0;

    while (text[at] != '\0') {
        char one[8];
        size_t size = 1;

        if ((text[at] & 0xc0) == 0xc0) {
            while ((text[at + size] & 0xc0) == 0x80) {
                size++;
            }
        }
        memcpy(one, text + at, size);
        one[size] = '\0';
        at += size;
        if (one[0] == ' ') {
            script_key(script, "space", " ", 0);
        } else {
            script_key(script, one, one, 0);
        }
    }
}


static inline void
script_mouse(struct script *script, enum layer_mouse_action action,
             int button, int column, int row)
{
    struct layer_event *event = script_add(script);

    event->type = LAYER_EVENT_MOUSE;
    event->action = action;
    event->button = button;
    event->column = column;
    event->row = row;
}


/* A click: press and release of the left button. */
static inline void
script_click(struct script *script, int column, int row)
{
    script_mouse(script, LAYER_PRESS, 1, column, row);
    script_mouse(script, LAYER_RELEASE, 1, column, row);
}


static inline void
script_close(struct script *script)
{
    struct layer_event *event = script_add(script);

    event->type = LAYER_EVENT_CLOSE;
}


/* The functions of a layer host. */
static inline int
script_next(void *context, struct layer_event *event)
{
    struct script *script = context;

    script->drawn++;
    if (script->next >= script->count) {
        return 0;
    }
    *event = script->events[script->next];
    script->next++;

    return 1;
}


static inline void
script_size(void *context, int *columns, int *rows)
{
    LMSB_UNUSED(context);
    *columns = SCREEN_COLUMNS;
    *rows = SCREEN_ROWS;
}


/* Set up a host which reads the script. */
static inline void
script_host(struct layer_host *host, struct layer_stack *stack,
            struct script *script)
{
    host->stack = stack;
    host->next_event = script_next;
    host->size = script_size;
    host->context = script;
}


/* The text of a row of the screen, from column "from" for "count" cells, as
 * UTF-8 ASCII only: a character which is not ASCII is shown as a question
 * mark. */
static inline void
screen_row_text(const struct screen *screen, int row, int from, int count,
                char *out, size_t size)
{
    static const char ascii[] =
        " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_"
        "`abcdefghijklmnopqrstuvwxyz{|}~";
    int i;
    size_t used = 0;

    for (i = 0; i < count && used + 1 < size; i++) {
        const struct cell *cell = screen_cell(screen, from + i, row);

        out[used] = cell != NULL && cell->ch >= 0x20 && cell->ch < 0x7f ?
            ascii[cell->ch - 0x20] : '?';
        used++;
    }
    out[used] = '\0';
}

#endif
