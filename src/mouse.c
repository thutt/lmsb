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

/* The clicks, the key names and the state machine of the mouse. */

#include "mouse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TIME_MASK 0xfffffffful
#define WHEEL_LINES_MAX 20

static int wheel_lines = 3;
static int wheel_enabled = 1;


void
mouse_init(struct mouse *mouse)
{
    memset(mouse, 0, sizeof *mouse);
    mouse->enabled = 1;
}


void
mouse_free(struct mouse *mouse)
{
    free(mouse->clip);
    mouse->clip = NULL;
    mouse->clip_valid = 0;
}


int
mouse_click_count(struct mouse_clicks *clicks, int button, int column,
                  int row, unsigned long time, unsigned long window_ms)
{
    unsigned long elapsed = (time - clicks->time) & TIME_MASK;

    if (clicks->count > 0 && clicks->count < MOUSE_CLICK_MAX &&
        button == clicks->button && column == clicks->column &&
        row == clicks->row && elapsed <= window_ms) {
        clicks->count++;
    } else {
        clicks->count = 1;
    }
    clicks->time = time;
    clicks->button = button;
    clicks->column = column;
    clicks->row = row;

    return clicks->count;
}


void
mouse_key_name(char *name, size_t size, enum mouse_kind kind, int button,
               int mods)
{
    static const char *const kinds[] = { "Mouse", "Double", "Triple",
                                         "Drag" };
    static const char *const wheel[] = { "up", "down", "left", "right" };
    char base[24];

    name[0] = '\0';
    if (size == 0) {
        return;
    }
    if (kind == MOUSE_KIND_WHEEL) {
        if (button < 4 || button > 7) {
            return;
        }
        snprintf(base, sizeof base, "Wheel-%s", wheel[button - 4]);
    } else {
        if (button < 1 || button > 3) {
            return;
        }
        snprintf(base, sizeof base, "%s-%d", kinds[kind], button);
    }
    snprintf(name, size, "%s%s%s%s",
             (mods & MOD_SHIFT) != 0 ? "Shift-" : "",
             (mods & MOD_CTRL) != 0 ? "Ctrl-" : "",
             (mods & MOD_ALT) != 0 ? "Alt-" : "", base);
}


static void
remember(struct mouse *mouse, const struct mouse_event *event, int clicks)
{
    mouse->seen = 1;
    mouse->column = event->column;
    mouse->row = event->row;
    mouse->button = event->button;
    mouse->mods = event->mods;
    mouse->clicks = clicks;
}


static int
press(struct mouse *mouse, const struct mouse_event *event,
      struct mouse_step *step)
{
    enum mouse_kind kind;
    int clicks = event->clicks;

    if (event->button >= 4 && event->button <= 7) {
        remember(mouse, event, 1);
        step->kind = MOUSE_STEP_WHEEL;
        step->clicks = 1;
        mouse_key_name(step->name, sizeof step->name, MOUSE_KIND_WHEEL,
                       event->button, event->mods);

        return 1;
    }
    if (event->button < 1 || event->button > 3 || mouse->down != 0) {
        return 0;
    }
    if (clicks < 1) {
        clicks = 1;
    }
    if (clicks > MOUSE_CLICK_MAX) {
        clicks = MOUSE_CLICK_MAX;
    }
    mouse->down = event->button;
    mouse->dragging = 0;
    mouse->press_column = event->column;
    mouse->press_row = event->row;
    mouse->press_mods = event->mods;
    mouse->press_clicks = clicks;
    mouse->drag_column = event->column;
    mouse->drag_row = event->row;
    remember(mouse, event, clicks);
    kind = clicks == 1 ? MOUSE_KIND_PRESS :
        clicks == 2 ? MOUSE_KIND_DOUBLE : MOUSE_KIND_TRIPLE;
    step->kind = MOUSE_STEP_PRESS;
    step->clicks = clicks;
    mouse_key_name(step->name, sizeof step->name, kind, event->button,
                   event->mods);

    return 1;
}


int
mouse_step(struct mouse *mouse, const struct mouse_event *event,
           struct mouse_step *step)
{
    memset(step, 0, sizeof *step);
    step->button = event->button;
    step->mods = event->mods;
    step->column = event->column;
    step->row = event->row;
    step->clicks = 1;
    switch (event->action) {
    case MOUSE_PRESS:
        return press(mouse, event, step);
    case MOUSE_MOVE:
        if (mouse->down == 0) {
            return 0;
        }
        if (mouse->dragging == 0 && event->column == mouse->press_column &&
            event->row == mouse->press_row) {
            return 0;
        }
        if (mouse->dragging != 0 && event->column == mouse->drag_column &&
            event->row == mouse->drag_row) {
            return 0;
        }
        mouse->dragging = 1;
        mouse->drag_column = event->column;
        mouse->drag_row = event->row;
        remember(mouse, event, mouse->press_clicks);
        mouse->button = mouse->down;
        step->kind = MOUSE_STEP_DRAG;
        step->button = mouse->down;
        step->mods = mouse->press_mods;
        step->clicks = mouse->press_clicks;
        mouse_key_name(step->name, sizeof step->name, MOUSE_KIND_DRAG,
                       mouse->down, mouse->press_mods);

        return 1;
    case MOUSE_RELEASE:
        if (event->button != mouse->down || mouse->down == 0) {
            return 0;
        }
        remember(mouse, event, mouse->press_clicks);
        step->kind = MOUSE_STEP_RELEASE;
        step->mods = mouse->press_mods;
        step->clicks = mouse->press_clicks;
        mouse->down = 0;

        return 1;
    case MOUSE_HOVER:
    default:
        break;
    }

    return 0;
}


void
mouse_set_wheel_lines(int lines)
{
    if (lines < 1) {
        lines = 1;
    }
    if (lines > WHEEL_LINES_MAX) {
        lines = WHEEL_LINES_MAX;
    }
    wheel_lines = lines;
}


int
mouse_wheel_lines(void)
{
    return wheel_lines;
}


void
mouse_set_wheel_enabled(int enabled)
{
    wheel_enabled = enabled != 0;
}


int
mouse_wheel_enabled(void)
{
    return wheel_enabled;
}
