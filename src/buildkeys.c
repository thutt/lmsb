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


/* The keys during a foreground build.  See buildkeys.h. */

#include "buildkeys.h"

#include <string.h>


void
buildkeys_init(struct buildkeys *keys, buildkeys_read_fn read,
               buildkeys_draw_fn draw, void *context)
{
    memset(keys, 0, sizeof *keys);
    keys->read = read;
    keys->draw = draw;
    keys->context = context;
}


int
buildkeys_is_stop(const struct event *event)
{
    if (event->type != EVENT_KEY || event->key.pressed == 0) {
        return 0;
    }

    return strcmp(event->key.name, "Esc") == 0 ||
        strcmp(event->key.name, "Ctrl-Pause") == 0 ||
        strcmp(event->key.name, "Ctrl-Break") == 0;
}


int
buildkeys_idle(void *context)
{
    struct buildkeys *keys = context;
    struct event event;
    int stop = 0;

    if (keys->draw != NULL) {
        keys->draw(keys->context);
    }
    while (keys->read != NULL && keys->read(keys->context, &event) != 0) {
        if (buildkeys_is_stop(&event) != 0) {
            stop = 1;
        } else if (event.type == EVENT_KEY && event.key.pressed == 0) {
            continue;
        } else if (keys->count < BUILDKEYS_MAX) {
            keys->queue[(keys->head + keys->count) % BUILDKEYS_MAX] = event;
            keys->count++;
        } else {
            keys->dropped++;
        }
    }

    return stop;
}


int
buildkeys_take(struct buildkeys *keys, struct event *event)
{
    if (keys->count == 0) {
        return 0;
    }
    *event = keys->queue[keys->head];
    keys->head = (keys->head + 1) % BUILDKEYS_MAX;
    keys->count--;

    return 1;
}
