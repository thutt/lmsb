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

/* The table of the idle tasks and their primitives; see idle.h. */

#define _POSIX_C_SOURCE 200809L

#include "idle.h"

#include "conv.h"
#include "macro_core.h"
#include "macro_edit.h"

#include <stdio.h>
#include <string.h>
#include <time.h>


void
idle_init(struct idle *idle)
{
    memset(idle, 0, sizeof *idle);
    idle->next_id = 1;
}


long long
idle_now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}


int
idle_add(struct idle *idle, const char *command, int buffer,
         const char *module)
{
    size_t i;

    if (module == NULL) {
        module = "";
    }
    if (command[0] == '\0' || strlen(command) >= IDLE_COMMAND ||
        strlen(module) >= IDLE_MODULE) {
        return 0;
    }
    for (i = 0; i < IDLE_MAX; i++) {
        struct idle_task *task = &idle->tasks[i];

        if (task->id == 0) {
            memset(task, 0, sizeof *task);
            task->id = idle->next_id;
            idle->next_id++;
            task->buffer = buffer;
            snprintf(task->command, sizeof task->command, "%s", command);
            snprintf(task->module, sizeof task->module, "%s", module);
            idle->count++;

            return task->id;
        }
    }

    return 0;
}


struct idle_task *
idle_find(struct idle *idle, int id)
{
    size_t i;

    if (id == 0) {
        return NULL;
    }
    for (i = 0; i < IDLE_MAX; i++) {
        if (idle->tasks[i].id == id) {
            return &idle->tasks[i];
        }
    }

    return NULL;
}


int
idle_cancel(struct idle *idle, int id)
{
    struct idle_task *task = idle_find(idle, id);

    if (task == NULL) {
        return 0;
    }
    memset(task, 0, sizeof *task);
    idle->count--;

    return 1;
}


struct idle_task *
idle_next(struct idle *idle)
{
    size_t step;

    for (step = 0; step < IDLE_MAX; step++) {
        size_t at = (idle->turn + step) % IDLE_MAX;

        if (idle->tasks[at].id != 0) {
            idle->turn = (at + 1) % IDLE_MAX;

            return &idle->tasks[at];
        }
    }

    return NULL;
}


int
idle_has_work(const struct idle *idle)
{
    return idle->count != 0;
}


/* ---- The primitives ---- */

static struct idle *
idle_of(const struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);

    return editor->idle;
}


/*
 * idle_task (command [, buffer]): ask the editor to run the macro command
 * again and again while it is idle.  Each run is a slice of 20 milliseconds
 * at most (inq_idle_budget); the command returns 1 when it has more to do
 * and 0 when it is done, and then the task ends.  With a buffer number the
 * buffer is the current buffer during every slice, and the task ends when
 * the buffer is closed.  An error of the command ends the task and is shown
 * as the message.  Returns the number of the task, or 0 when there are
 * IDLE_MAX tasks already or the command is empty or too long.
 */
static int
prim_idle_task(struct macro_call *call)
{
    struct idle *idle = idle_of(call);
    int buffer = 0;

    if (idle == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_call_count(call) > 2 || (macro_call_count(call) == 2 &&
                                       macro_arg_present(call, 1) == 0)) {
        return macro_fail(call, "idle_task takes a command and a buffer");
    }
    if (macro_call_count(call) == 2) {
        const struct macro_value *value = macro_arg_value(call, 1);

        if (value == NULL || value->type != MACRO_INT) {
            return macro_fail(call, "idle_task: the buffer is a number");
        }
        buffer = conv_int(value->i);
    }

    return macro_return_int(call, idle_add(idle, macro_arg_string(call, 0),
                                           buffer, macro_core_module(call)));
}


/* idle_cancel (id): end a task.  Returns true, or false for no such task. */
static int
prim_idle_cancel(struct macro_call *call)
{
    struct idle *idle = idle_of(call);

    if (idle == NULL) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call,
                             idle_cancel(idle, conv_int(macro_arg_int(call,
                                                                      0))) !=
                             0);
}


/* inq_idle_budget (): the milliseconds which are left of the slice of the
 * task which runs now, or 0 when no task runs (and when the time is up). */
static int
prim_inq_idle_budget(struct macro_call *call)
{
    struct idle *idle = idle_of(call);
    long long left;

    if (idle == NULL || idle->current == 0) {
        return macro_return_int(call, 0);
    }
    left = idle->deadline_ms - idle_now_ms();

    return macro_return_int(call, left > 0 ? left : 0);
}


/* inq_idle_task (): the number of the task which runs now, or 0. */
static int
prim_inq_idle_task(struct macro_call *call)
{
    struct idle *idle = idle_of(call);

    return macro_return_int(call, idle == NULL ? 0 : idle->current);
}


/* inq_idle_count (): how many tasks there are. */
static int
prim_inq_idle_count(struct macro_call *call)
{
    struct idle *idle = idle_of(call);

    return macro_return_int(call, idle == NULL ? 0 : conv_i64(idle->count));
}


static const struct macro_primitive primitives[] = {
    { "idle_task", "s*", prim_idle_task },
    { "idle_cancel", "i", prim_idle_cancel },
    { "inq_idle_budget", "", prim_inq_idle_budget },
    { "inq_idle_task", "", prim_inq_idle_task },
    { "inq_idle_count", "", prim_inq_idle_count }
};


int
idle_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
