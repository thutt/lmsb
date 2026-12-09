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
 * What the core gives to the macros so that features can be written in the
 * macro language: a queue of events which are delivered to macro commands
 * from the main loop, asynchronous processes (jobs), and the small general
 * primitives of docs/MACRO-REDESIGN.txt.  Nothing here knows of a feature
 * (remote files, mail, url): the features are macro modules.
 *
 * Use.  An editor (or a test) owns one struct macro_core and calls
 * macro_core_init with its engine.  It registers the primitives with
 * macro_core_register and sets "core" in its struct macro_editor, which is
 * how the primitives find the core.  Every turn of its main loop it calls
 * macro_core_poll (read the pipes, write the queued input, start waiting
 * jobs), macro_core_deliver (run the commands of the events which are
 * queued, within a budget of time) and asks macro_core_wait_ms how long it
 * may wait for a key.
 */

#ifndef MACRO_CORE_H
#define MACRO_CORE_H

#include "jobs.h"
#include "macro.h"

#include <stddef.h>

/* The events which wait for delivery, at most. */
#define CORE_QUEUE_MAX 4096

/* The values which an event hands to its command. */
#define CORE_EVENT_ARGS 6

/* The time of one call of macro_core_deliver, in milliseconds. */
#define CORE_BUDGET_MS 20

/* The time which a command of an event may take, in milliseconds. */
#define CORE_SLICE_MS 50

/* The jobs: running at once, in all (running and waiting), kept after the
 * end (for job_state), the bytes of queued input, bytes of one chunk. */
#define MJOB_RUNNING 8
#define MJOB_TOTAL 64
#define MJOB_KEPT 64
#define MJOB_INPUT_MAX 4194304
#define MJOB_CHUNK 65536

/* The flags of job_start. */
#define JOB_SHELL 1
#define JOB_KEEP_INPUT 2
#define JOB_LINES 4
#define JOB_HEX 8
#define JOB_INPUT_FILE 16
#define JOB_NO_INPUT_PIPE 32

/* The states of a job (job_state). */
enum mjob_state {
    MJOB_NONE,
    MJOB_WAITING,
    MJOB_RUNNING_NOW,
    MJOB_ENDED
};

/* The maps (map_new): how many, how many keys each. */
#define MAP_MAX 64
#define MAP_KEYS 1048576

struct macro_core;
struct re_pattern;

/* One event which waits for delivery: a command and the values to give it. */
struct core_event {
    char *command;
    char *module;
    struct macro_value args[CORE_EVENT_ARGS];
    size_t count;
};

/* A job of the macros.  The strings of a job which waits are kept here. */
struct core_job {
    int id;                     /* Zero for a free place. */
    enum mjob_state state;
    int run_id;                 /* The id in struct jobs, while it runs. */
    struct macro_core *core;
    char *module;               /* The module of the macro which started it. */
    char *handler[3];           /* Output, error and end commands, or NULL. */
    unsigned flags;
    size_t limit;
    char **argv;
    size_t argc;
    char **env;
    size_t envc;
    char *directory;
    char *input;                /* Queued input, from input_off. */
    size_t input_length;
    size_t input_off;
    size_t input_capacity;
    char *input_file;           /* The file whose bytes are the input. */
    int file_fd;
    int close_input;            /* Close the input when it is written. */
    int input_closed;
    int quiet;                  /* A start which fails queues no event. */
    char *partial[2];           /* The incomplete line of the output, error. */
    size_t partial_length[2];
    size_t partial_capacity[2];
};

struct core_map_item {
    char *key;
    struct macro_value value;
};

struct core_map {
    int used;
    struct core_map_item *items;
    size_t count;
    size_t capacity;
    size_t *hash;               /* Open addressing table of item numbers. */
    size_t hash_size;
};

struct macro_core {
    struct macro_engine *engine;
    struct core_event *queue;   /* A ring. */
    size_t queue_head;
    size_t queue_count;
    size_t queue_capacity;
    unsigned long dropped;      /* Events lost because the queue was full. */
    struct jobs jobs;
    int jobs_started;           /* The job layer is prepared. */
    struct core_job job[MJOB_TOTAL + MJOB_KEPT];
    int next_job;
    struct core_map map[MAP_MAX];
    char error[200];            /* The reason of the last failure. */
    int delivering;             /* A command of an event is running. */
    struct re_pattern *pattern; /* The last pattern compiled for a string. */
    char *pattern_text;
    int pattern_syntax;
};


/* Prepare a core for an engine; returns nonzero if memory is short. */
int
macro_core_init(struct macro_core *core, struct macro_engine *engine);


/* Kill every job (and wait for it) and free everything. */
void
macro_core_free(struct macro_core *core);


/* Register the primitives of the core (inq_core_error and the jobs).
 * Returns nonzero on an error. */
int
macro_core_register(struct macro_engine *engine);


/* Register the general primitives: maps, patterns on strings, sort and slice
 * of lists, bytes and bulk text.  They need the core too. */
int
macro_general_register(struct macro_engine *engine);


/* Free what the general primitives keep in the core. */
void
macro_general_free(struct macro_core *core);


/*
 * Queue an event: the command will run as the module "module" (may be NULL)
 * with the values appended to its arguments.  Returns zero, or nonzero when
 * the queue is full (the event is dropped and counted) or memory is short.
 */
int
macro_core_queue(struct macro_core *core, const char *module,
                 const char *command, const struct macro_value *args,
                 size_t count);


/* The same with up to four arguments given as C values: "types" has one
 * letter for each, i for an int (a long) and s for a string. */
int
macro_core_queue_values(struct macro_core *core, const char *module,
                        const char *command, const char *types, ...);


/* Whether the queue has room for more events (jobs are not read when not). */
int
macro_core_has_room(const struct macro_core *core);


/*
 * Read the pipes of the jobs, write the queued input, start the jobs which
 * wait.  Never blocks.  Returns the number of events which were queued.
 */
size_t
macro_core_poll(struct macro_core *core);


/*
 * Run the commands of the queued events, one at a time in the order of the
 * queue, until the queue is empty or "budget_ms" milliseconds have passed.
 * Each command runs with a time budget of CORE_SLICE_MS.  An error is
 * written as an error message and goes on.  Returns the number of events
 * which were delivered.
 */
size_t
macro_core_deliver(struct macro_core *core, int budget_ms);


/* How long the loop of the editor may wait, in milliseconds: zero when an
 * event waits, a short time while jobs run, minus one for any time. */
int
macro_core_wait_ms(const struct macro_core *core);


/* The core of the editor which runs the primitive, or NULL after a macro
 * error (the primitive then returns nonzero). */
struct macro_core *
macro_core_of(struct macro_call *call);


/* The module which runs the primitive (the caller's), or NULL. */
const char *
macro_core_module(struct macro_call *call);


/* The reason of the last failure of a primitive of the core. */
void
macro_core_set_error(struct macro_core *core, const char *format, ...)
    MACRO_PRINTF(2, 3);


/* A string from bytes which may hold a zero byte: a zero becomes a question
 * mark.  Returns nonzero if memory is short. */
int
core_text_value(struct macro_value *value, const char *data, size_t length);


/* Hexadecimal text (lower case) of bytes, from malloc, or NULL. */
char *
core_hex_encode(const char *data, size_t length);


/* The bytes of hexadecimal text, from malloc (one more byte for a NUL).
 * Returns 0, 1 for text which is not hexadecimal, 2 if memory is short. */
int
core_hex_decode(const char *hex, char **bytes, size_t *length);


/* The jobs. */

/* Register the primitives of the jobs; used by macro_core_register. */
int
macro_jobs_register(struct macro_engine *engine);


/* The ends of the jobs: called by macro_core_free and the exit. */
void
macro_jobs_free(struct macro_core *core);


size_t
macro_jobs_poll(struct macro_core *core);


int
macro_jobs_wait_ms(const struct macro_core *core);


/* The other groups of primitives of the core. */
int
macro_maps_register(struct macro_engine *engine);


void
macro_maps_free(struct macro_core *core);


int
macro_strings_register(struct macro_engine *engine);


void
macro_strings_free(struct macro_core *core);


int
macro_bulk_register(struct macro_engine *engine);

#endif
