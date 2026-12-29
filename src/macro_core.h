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

#include "askpass.h"
#include "buffer.h"
#include "files.h"
#include "jobs.h"
#include "layer.h"
#include "macro.h"

#include <stddef.h>

/* How the file handlers reach the table of buffers.  Numbers are the numbers
 * of bufferlist.h, from one; zero is never a buffer. */
struct file_buffers {
    /* The number of the buffer which owns a file (the file of the slot is the
     * current buffer's), or zero. */
    int (*owner)(void *context, const struct file *file);
    /* The buffer and file of a number; zero if there is such a buffer. */
    int (*lookup)(void *context, int id, struct buffer **buffer,
                  struct file **file);
    /* Make a scratch buffer with a name; returns its number or zero. */
    int (*create)(void *context, const char *name);
    /* Show a buffer in the current window. */
    void (*show)(void *context, int id);
    /* The text of a buffer was replaced by something which arrived. */
    void (*loaded)(void *context, int id);
    /* Put the cursor of every view of the buffer at a line and a column (a
     * file which was read again keeps the place of the person); may be NULL. */
    void (*restore)(void *context, int id, size_t line, size_t column);
    /* Where the cursor of the buffer is to be put after the read of a file,
     * or zero (the start of the text).  "reload" is not zero when the buffer
     * holds this very file already.  May be NULL. */
    int (*view)(void *context, int id, const char *path, int reload,
                size_t *line, size_t *column);
    void *context;
};

/* The events which wait for delivery, at most. */
#define CORE_QUEUE_MAX 4096

/* The values which an event hands to its command. */
#define CORE_EVENT_ARGS 8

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
#define JOB_DAEMON 64

/* The states of a job (job_state). */
enum mjob_state {
    MJOB_NONE,
    MJOB_WAITING,
    MJOB_RUNNING_NOW,
    MJOB_ENDED
};

/* The sockets (socket_listen): in all, bytes of queued output for one
 * connection, the longest line by default, bytes of one read, the backlog of
 * a listener, and the time between two looks in milliseconds. */
#define SOCK_MAX 16
#define SOCK_OUT_MAX 16777216
#define SOCK_LINE_DEFAULT 4194304
#define SOCK_CHUNK 65536
#define SOCK_BACKLOG 8
#define SOCK_POLL_MS 20

/* The JSON trees (json_parse): how many, values in one tree, the depth of
 * nesting which a macro may allow, and bytes of one text. */
#define JSON_MAX 16
#define JSON_NODES 262144
#define JSON_DEPTH 64
#define JSON_TEXT_MAX 16777216

/* The flag of json_parse: a surrogate without its pair is an error. */
#define JSON_STRICT 1

/* The flag of socket_listen and socket_connect: give input by lines. */
#define SOCK_LINES 1

/* The maps (map_new): how many, how many keys each. */
#define MAP_MAX 64
#define MAP_KEYS 1048576

struct macro_core;
struct re_pattern;
struct core_sockets;
struct core_jsons;

/* The patterns of the primitives on strings which are kept compiled, so that
 * a macro which tries a few patterns on every line does not compile them
 * again for each line. */
#define CORE_PATTERNS 32

struct core_pattern {
    struct re_pattern *pattern;
    char *text;
    int syntax;
};

/* One event which waits for delivery: a command and the values to give it. */
struct core_event {
    int timer;                  /* The timer which queued it, or zero. */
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
    int has_tag;                /* The tag is given to every event command. */
    struct macro_value tag;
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

/* The file handlers: the prefixes of names which macros serve. */
#define FH_MAX 32
#define FH_PREFIX 64
#define FH_COMMANDS 6
#define FOP_MAX 64
#define FOP_TEXT_MAX 1073741824
#define FOP_WATCH 32

/* The commands of a handler, in the order of file_handler_register. */
enum fh_command {
    FH_OPEN,
    FH_SAVE,
    FH_CHECK,
    FH_IDENTITY,
    FH_SET_PATH,
    FH_LIST
};

struct core_handler {
    int used;
    char prefix[FH_PREFIX];
    char *module;
    char *command[FH_COMMANDS];
};

enum fop_kind {
    FOP_FREE,
    FOP_OPEN,
    FOP_SAVE,
    FOP_IDENTITY,
    FOP_DIR
};

/* An operation of a file handler which has not ended. */
struct core_fop {
    int token;                  /* Zero for a free place. */
    enum fop_kind kind;
    int buffer;                 /* The number of the buffer, or zero. */
    char *path;
    char *name;                 /* The name of the file after an open. */
    int restore;                /* Put the cursor back after the read. */
    size_t restore_line;
    size_t restore_column;
    char *text;                 /* Staged text (open), snapshot (save). */
    size_t length;
    size_t capacity;
    size_t *lines;              /* Offsets of the lines of a snapshot. */
    size_t line_count;
    int lines_known;
    size_t changes;             /* The change count of a saved buffer. */
    int force;
    int have_identity;
    struct file_identity identity;
    char *callback;             /* The command of a directory list. */
    char *callback_module;
    struct macro_value entries;
};

/* What is known of the identity of the file of a buffer on the other end. */
struct core_watch {
    int buffer;                 /* Zero for a free place. */
    int running;
    int fresh;                  /* An answer which was not given yet. */
    int have;                   /* An answer is known (for the check). */
    int missing;
    struct file_identity answer;
};

/* Questions to the person (ask_user): the dialogs are the business of the
 * front end, which gives the answers back with macro_core_answer. */
#define ASK_MAX 16
#define ASK_ID_BASE ASKPASS_MACRO_ID

enum ask_kind {
    ASK_KIND_SECRET,
    ASK_KIND_YESNO,
    ASK_KIND_INFO
};

struct core_asker {
    /* Show a question; returns zero if it is shown (or queued). */
    int (*ask)(void *context, int id, enum ask_kind kind, const char *prompt);
    /* Withdraw a question which is not answered yet. */
    void (*cancel)(void *context, int id);
    void *context;
};

struct core_question {
    int id;                     /* Zero for a free place. */
    char *command;
    char *module;
    char *tag;
};

/* The timers (timer_start): how many. */
#define TIMER_MAX 32

struct core_timer {
    int id;                     /* Zero for a free place. */
    long long due;              /* The monotonic time of the next run. */
    long long period;           /* In milliseconds. */
    int repeat;
    int queued;                 /* An event of it waits for delivery. */
    char *command;
    char *module;
};

/* The layers of macros (layer_push): how many may be open. */
#define MLAYER_MAX 8

struct core_layer {
    int id;                     /* Zero for a free place. */
    struct macro_core *core;
    char *module;
    char *command[3];           /* Key, draw and close. */
    char *mouse;                /* The mouse command, or NULL. */
    struct layer *layer;
    int width;
    int height;
    int closed;                 /* The close command was run. */
};

/* The events which the core fires (event_register). */
enum core_event_id {
    EV_STARTUP,
    EV_SHUTDOWN,
    EV_FILE_OPENED,
    EV_FILE_SAVED,
    EV_FILE_CLOSED,
    EV_BUFFER_CREATED,
    EV_BUFFER_DELETED,
    EV_BUFFER_CHANGED,
    EV_LANGUAGE_SET,
    EV_IDLE,
    EV_KEY,
    EV_MOUSE,
    EV_RESIZE,
    EV_KEY_FILTER,
    EV_COMMAND,
    EV_COUNT
};

#define EV_HANDLERS 16

struct core_ev_handler {
    char *command;
    char *module;
};

/* A change of a buffer which is not queued yet: the changes of one command
 * are one event. */
struct core_change {
    int pending;
    int buffer;
    int kind;                   /* 0 insert, 1 delete. */
    size_t line;                /* From one. */
    size_t column;              /* From one, in bytes. */
    size_t length;
    size_t end_line;            /* From one; the end of the range. */
    size_t end_column;          /* From one, in bytes. */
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
    struct core_jsons *json;        /* The JSON trees, made when first used. */
    struct core_sockets *sockets;   /* The sockets, made when first used. */
    struct core_map map[MAP_MAX];
    char error[200];            /* The reason of the last failure. */
    int delivering;             /* A command of an event is running. */
    int filtering;              /* A key filter command is running. */
    int commanding;             /* A command event command is running. */
    int modal;                  /* Events may run while a primitive waits. */
    struct core_timer timer[TIMER_MAX];
    int next_timer;
    struct core_layer mlayer[MLAYER_MAX];
    int next_mlayer;
    struct layer_stack *layers;
    const struct layer_host *host;      /* For layer_wait, or NULL. */
    struct core_ev_handler ev[EV_COUNT][EV_HANDLERS];
    size_t ev_count[EV_COUNT];
    struct core_change change;
    struct core_asker asker;
    struct core_question question[ASK_MAX];
    int next_question;
    struct askpass service;     /* The questions of ssh, for the macros. */
    int service_on;
    char *service_command;
    char *service_module;
    char helper[PATH_MAX];      /* The program which ssh runs to ask. */
    struct core_handler handler[FH_MAX];
    struct core_fop fop[FOP_MAX];
    struct core_watch watch[FOP_WATCH];
    int next_token;
    const struct file_buffers *buffers; /* How to reach the buffers. */
    int watch_ready;            /* An answer of a look at a file came. */
    struct core_pattern pattern[CORE_PATTERNS]; /* The patterns compiled. */
    size_t pattern_next;        /* The slot which the next one replaces. */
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


/* The JSON trees (macro_json.c). */
int
macro_json_register(struct macro_engine *engine);


void
macro_json_free(struct macro_core *core);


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


/* The number of jobs which have not ended and are not daemons (JOB_DAEMON). */
int
macro_jobs_busy(const struct macro_core *core);


/* The sockets (macro_socket.c). */

/* Register the primitives of the sockets. */
int
macro_sockets_register(struct macro_engine *engine);


/* Accept, read and write without waiting; queue the events. */
void
macro_sockets_poll(struct macro_core *core);


/* How long the loop may wait while sockets exist, or -1. */
int
macro_sockets_wait_ms(const struct macro_core *core);


/* Close every socket, remove the socket files and the private directories. */
void
macro_sockets_free(struct macro_core *core);


/* The file handlers (macro_filehandler.c). */

/* Register the primitives of the file handlers. */
int
macro_filehandler_register(struct macro_engine *engine);


/* Tie the core to the table of buffers (the hooks must stay valid) and make
 * the file layer ask the handlers.  NULL hooks make no buffer reachable.
 * Without a call the handlers cannot open a file. */
void
macro_filehandler_attach(struct macro_core *core,
                         const struct file_buffers *buffers);


/* Whether an answer of a look at the identity of a file came since the last
 * call (the editor then collects the answers); clears the mark. */
int
macro_filehandler_take_ready(struct macro_core *core);


/* How many reads and saves of the file handlers have not ended. */
size_t
macro_filehandler_active(const struct macro_core *core);


/* Remove the hook and free the operations and the handlers. */
void
macro_filehandler_free(struct macro_core *core);


/* Events of the core (macro_events.c). */

int
macro_events_register(struct macro_engine *engine);


void
macro_events_free(struct macro_core *core);


/* Whether any command is registered for the event (a cheap test, so that the
 * callers fire nothing when nobody listens). */
int
macro_core_listens(const struct macro_core *core, enum core_event_id event);


/*
 * Queue the event for every command registered for it.  "types" has a letter
 * for each argument: i for an int (a long), s for a string.  Returns the
 * number of commands which were queued.
 */
size_t
macro_core_fire(struct macro_core *core, enum core_event_id event,
                const char *types, ...);


/* Note a change of a buffer: kind 0 insert, 1 delete; line and column count
 * from one.  The range is from (line, column) to (end_line, end_column): for
 * an insertion the end of the new text in the text as it is after, for a
 * deletion the end of the removed text in the text as it was before.  Changes
 * of a buffer in a row which are of the same kind and continue each other
 * (typed text, repeated deletion of one line) are one event. */
void
macro_core_note_change(struct macro_core *core, int buffer, int kind,
                       size_t line, size_t column, size_t length,
                       size_t end_line, size_t end_column);


/* Run the commands of the event key_filter for a key, at once.  Returns 1
 * when a command consumed the key (it gave 1), else 0.  A command which
 * fails is reported and does not consume the key. */
int
macro_core_key_filter(struct macro_core *core, const char *name,
                      const char *text);


/* Run the commands of the event command for a command which is about to
 * run, at once, with the text of the command.  A command which fails is
 * reported.  While these commands run, the event is not fired again, so a
 * command which runs another command does not start a second event. */
void
macro_core_command(struct macro_core *core, const char *command);


/* Queue the event of the changes which were noted. */
void
macro_core_flush_changes(struct macro_core *core);


/* Timers (macro_timers.c) and layers (macro_layers.c). */

int
macro_timers_register(struct macro_engine *engine);


/* Queue the events of the timers which are due; called by the poll. */
void
macro_timers_poll(struct macro_core *core);


/* Milliseconds until the next timer is due, or -1 for none. */
int
macro_timers_wait_ms(const struct macro_core *core);


void
macro_timers_free(struct macro_core *core);


/* A timer event was delivered: the timer may queue the next one. */
void
macro_timers_delivered(struct macro_core *core, int id);


/* Queue the command of a timer; the event remembers the timer. */
int
macro_core_queue_timer(struct macro_core *core, int id, const char *module,
                       const char *command, const struct macro_value *args,
                       size_t count);


int
macro_layers_register(struct macro_engine *engine);


/* The stack of layers of the front end, where the layers of macros go. */
void
macro_core_set_layers(struct macro_core *core, struct layer_stack *stack);


/* The host which runs the layers while a macro waits for one (layer_wait). */
void
macro_core_set_host(struct macro_core *core, const struct layer_host *host);


/* Free the layers which were finished or taken off, and the open ones. */
void
macro_layers_poll(struct macro_core *core);


void
macro_layers_free(struct macro_core *core);


/* The number of the current buffer of an editor (1 without a table). */
struct macro_editor;
int
macro_core_buffer_id(const struct macro_editor *editor);


/* Questions and secrets (macro_askpass.c). */

int
macro_askpass_register(struct macro_engine *engine);


/* Whether a handler of the macros serves the name of a file. */
int
macro_filehandler_claims(struct macro_core *core, const char *path);


/* The front end shows the questions; NULL for none. */
void
macro_core_set_asker(struct macro_core *core, const struct core_asker *asker);


/* The program which ssh runs to ask a question (askpass_env gives it). */
void
macro_core_set_helper(struct macro_core *core, const char *path);


/*
 * The front end gives the answer to a question of ask_user: the text, or NULL
 * for a cancel.  The command of the question is queued with the answer, and
 * the copy of the answer which the core made is wiped.
 */
void
macro_core_answer(struct macro_core *core, int id, const char *answer);


/* Read the questions of the programs which ssh runs; called by the poll. */
void
macro_askpass_poll(struct macro_core *core);


/* Cancel the questions, stop the service; called when the core is freed. */
void
macro_askpass_free(struct macro_core *core);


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
