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
 * The keys during a foreground build.  A foreground compile holds the editor
 * until the build ends; build_wait calls buildkeys_idle every few
 * milliseconds, which draws the window (so the message row shows the
 * progress), reads the events which are waiting without waiting, and turns
 * Esc and Ctrl-Break (Ctrl-Pause as the keyboard gives it) into a request to
 * stop the build.  Every other event is kept in a queue and handed back after
 * the build (buildkeys_take), in order, so that no key which was typed during
 * a long build is lost.  The window system is behind two functions given to
 * buildkeys_init, so that a test needs no display.
 */

#ifndef BUILDKEYS_H
#define BUILDKEYS_H

#include "frontend.h"

#include <stddef.h>

#define BUILDKEYS_MAX 256

/* Read one event without waiting; nonzero if one was stored. */
typedef int (*buildkeys_read_fn)(void *context, struct event *event);

/* Draw the window. */
typedef void (*buildkeys_draw_fn)(void *context);

struct buildkeys {
    struct event queue[BUILDKEYS_MAX];
    size_t head;
    size_t count;
    size_t dropped;             /* Events lost because the queue was full. */
    buildkeys_read_fn read;
    buildkeys_draw_fn draw;
    void *context;
};


void
buildkeys_init(struct buildkeys *keys, buildkeys_read_fn read,
               buildkeys_draw_fn draw, void *context);


/* Whether an event is the key which stops a build. */
int
buildkeys_is_stop(const struct event *event);


/* The idle function of a build (build_idle_fn): draw, read the waiting events
 * and keep them.  Returns 1 if one asked to stop the build, else 0.  The
 * context is the struct buildkeys. */
int
buildkeys_idle(void *context);


/* Take the oldest kept event.  Returns zero if there is none. */
int
buildkeys_take(struct buildkeys *keys, struct event *event);

#endif
