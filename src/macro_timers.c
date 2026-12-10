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
 * Timers for macros: timer_start gives a command to run after a time, once or
 * again and again, timer_cancel stops it.  The command is queued as an event
 * when the time has come (macro_core_poll) and runs from the main loop like
 * every event.  A timer whose event has not been delivered yet queues no
 * second one, so a busy window never builds a backlog.  See
 * docs/MACRO-REDESIGN.txt section 9.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TIMER_MIN_MS 10
#define TIMER_MAX_MS 86400000


static long long
clock_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}


static char *
copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }

    return copy;
}


static void
timer_clear(struct core_timer *timer)
{
    free(timer->command);
    free(timer->module);
    memset(timer, 0, sizeof *timer);
}


void
macro_timers_free(struct macro_core *core)
{
    size_t i;

    for (i = 0; i < TIMER_MAX; i++) {
        timer_clear(&core->timer[i]);
    }
}


void
macro_timers_poll(struct macro_core *core)
{
    long long now = clock_ms();
    size_t i;

    for (i = 0; i < TIMER_MAX; i++) {
        struct core_timer *timer = &core->timer[i];
        struct macro_value arg;

        if (timer->id == 0 || timer->due > now) {
            continue;
        }
        if (timer->queued == 0) {
            memset(&arg, 0, sizeof arg);
            macro_value_set_int(&arg, timer->id);
            if (macro_core_queue_timer(core, timer->id, timer->module,
                                       timer->command, &arg, 1) == 0) {
                timer->queued = 1;
            }
        }
        if (timer->repeat != 0) {
            timer->due = now + timer->period;
        } else if (timer->queued != 0) {
            timer->due = now + TIMER_MAX_MS * 2LL;
        }
    }
}


void
macro_timers_delivered(struct macro_core *core, int id)
{
    size_t i;

    for (i = 0; i < TIMER_MAX; i++) {
        struct core_timer *timer = &core->timer[i];

        if (timer->id == id) {
            timer->queued = 0;
            if (timer->repeat == 0) {
                timer_clear(timer);
            }
        }
    }
}


int
macro_timers_wait_ms(const struct macro_core *core)
{
    long long now = clock_ms();
    long long best = -1;
    size_t i;

    for (i = 0; i < TIMER_MAX; i++) {
        const struct core_timer *timer = &core->timer[i];

        if (timer->id != 0 && (timer->repeat != 0 || timer->queued == 0)) {
            long long left = timer->due - now;

            if (left < 0) {
                left = 0;
            }
            if (best < 0 || left < best) {
                best = left;
            }
        }
    }

    return best < 0 ? -1 : conv_int(best > 1000000 ? 1000000 : best);
}


/* timer_start (milliseconds, command, repeat) */
static int
prim_timer_start(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    int64_t ms = macro_arg_int(call, 0);
    const char *module = macro_core_module(call);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (ms < TIMER_MIN_MS || ms > TIMER_MAX_MS) {
        return macro_fail(call, "timer_start: the time is from %d to %d "
                          "milliseconds", TIMER_MIN_MS, TIMER_MAX_MS);
    }
    if (macro_arg_string(call, 1)[0] == '\0') {
        return macro_fail(call, "timer_start: the command is empty");
    }
    for (i = 0; i < TIMER_MAX; i++) {
        struct core_timer *timer = &core->timer[i];

        if (timer->id == 0) {
            memset(timer, 0, sizeof *timer);
            timer->command = copy_text(macro_arg_string(call, 1));
            timer->module = module != NULL ? copy_text(module) : NULL;
            if (timer->command == NULL ||
                (module != NULL && timer->module == NULL)) {
                timer_clear(timer);

                return macro_fail(call, "out of memory");
            }
            core->next_timer++;
            timer->id = core->next_timer;
            timer->period = ms;
            timer->due = clock_ms() + ms;
            timer->repeat = macro_arg_int(call, 2) != 0;

            return macro_return_int(call, timer->id);
        }
    }
    macro_core_set_error(core, "Too many timers.");

    return macro_return_int(call, 0);
}


static int
prim_timer_cancel(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    int64_t id = macro_arg_int(call, 0);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    for (i = 0; i < TIMER_MAX; i++) {
        if (id > 0 && core->timer[i].id == id) {
            /* An event which waits still runs; the timer gives no more. */
            core->timer[i].repeat = 0;
            core->timer[i].due = clock_ms() + TIMER_MAX_MS * 2LL;
            if (core->timer[i].queued == 0) {
                timer_clear(&core->timer[i]);
            }

            return macro_return_bool(call, true);
        }
    }

    return macro_return_bool(call, false);
}


static const struct macro_primitive primitives[] = {
    { "timer_start", "isi", prim_timer_start },
    { "timer_cancel", "i", prim_timer_cancel }
};


int
macro_timers_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
