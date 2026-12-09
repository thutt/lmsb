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
 * Idle tasks: long work which a macro does in small slices while the editor
 * is idle, so that the window never waits for it (worklist item C181).
 *
 * A macro asks for a task with idle_task (command [, buffer]).  The editor
 * then runs the command again and again, from the idle step of its main
 * loop, one task for each turn, until the command returns 0, the macro calls
 * idle_cancel (id), the buffer of the task is closed, or the command fails.
 * Each run is a slice with a budget of IDLE_BUDGET_MS milliseconds: the
 * command reads inq_idle_budget (), does a part of its work, stops in time,
 * keeps what it knows for the next slice in variables of its module, and
 * returns 1 when there is more to do.  A key or a mouse event is handled
 * before any slice, and while a task has work the loop does not wait for an
 * event, so that there is no busy waiting when no task has work.
 *
 * This module is the table of the tasks and the primitives.  The editor
 * (editor.c) runs the slices, because a slice runs a macro command with the
 * buffer of the task as the current buffer.
 */

#ifndef IDLE_H
#define IDLE_H

#include "macro.h"

#include <stddef.h>

#define IDLE_MAX 8              /* Tasks at most. */
#define IDLE_COMMAND 256        /* Bytes of the command, with its end. */
#define IDLE_MODULE 64          /* Bytes of the module name, with its end. */
#define IDLE_BUDGET_MS 20       /* The time of one slice. */
#define IDLE_RUN_BUDGET_MS 200  /* The most time which a slice may take. */

struct idle_task {
    int id;                     /* From one, never used again; 0 is free. */
    int buffer;                 /* The number of its buffer, or 0 for none. */
    char command[IDLE_COMMAND];
    char module[IDLE_MODULE];   /* The module which asked, or empty. */
    unsigned long runs;         /* How many slices were run. */
};

struct idle {
    struct idle_task tasks[IDLE_MAX];
    size_t count;
    int next_id;
    size_t turn;                /* Where the next search for work starts. */
    long long deadline_ms;      /* The end of the slice which runs. */
    int current;                /* The id of the task which runs, or 0. */
};


void
idle_init(struct idle *idle);


/* The milliseconds of the monotonic clock. */
long long
idle_now_ms(void);


/* Add a task.  The command runs as a command of the module (NULL or "" for
 * none), so that it may name a static macro of that module.  Returns its
 * number, or 0 if the command is empty or too long or all IDLE_MAX places
 * are used. */
int
idle_add(struct idle *idle, const char *command, int buffer,
         const char *module);


/* End a task.  Returns 1, or 0 if there is no such task. */
int
idle_cancel(struct idle *idle, int id);


/* The task with the number, or NULL. */
struct idle_task *
idle_find(struct idle *idle, int id);


/* The task to run now, which is the next one after the last one which ran,
 * or NULL if there is none. */
struct idle_task *
idle_next(struct idle *idle);


/* Whether any task has work: the loop must then not wait. */
int
idle_has_work(const struct idle *idle);


/* The primitives idle_task, idle_cancel, inq_idle_budget, inq_idle_task and
 * inq_idle_count.  Returns nonzero if a name is registered twice. */
int
idle_register(struct macro_engine *engine);

#endif
