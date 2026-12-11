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
 * The interpreter of the macro language.  Internal to the macro engine: the
 * structures of the engine, which the library of primitives (macro_lib.c) also
 * uses.  The public interface is macro.h.
 */

#ifndef MACRO_VM_H
#define MACRO_VM_H

#include "macro.h"

#include <signal.h>
#include "macro_lex.h"
#include "macro_parse.h"

#define NAME_BUCKETS 509
#define MAX_MESSAGES 256
#define MAX_REGISTERED 64

/*
 * A name in the table of macros.  A macro of a module is entered under its
 * full name, module::name, and a primitive under its plain name, so that a
 * macro never takes the place of a primitive.  The entry stays when its macro
 * goes (the module is unloaded); "func" is then NULL.
 */
struct macro_name {
    char *name;
    struct macro_func *func;
    struct macro_name *chain;
};

struct macro_arg {
    struct macro_value value;
    struct macro_var *ref;      /* The variable the argument names, or NULL. */
    int present;
};

/* One running macro.  "module" is the module whose code runs. */
struct macro_frame {
    struct macro_func *func;
    struct macro_module *module;
    int first;
    struct macro_var *locals;
    struct macro_arg *args;
    size_t arg_count;
    struct macro_value result;
    int returning;
    struct macro_frame *caller;
    /* The name which inq_called gives in the macros which this one calls, or
     * NULL for its own name (set_calling_name). */
    char *called_as;
};

struct macro_call {
    struct macro_engine *engine;
    const char *name;
    struct macro_arg *args;
    size_t count;
    struct macro_value result;
    struct macro_node *node;
};

/*
 * A command kept for a key or an event, with the name of the module which
 * gave it (or NULL): the macros of that module, also the static ones, can be
 * named in the command.
 */
struct macro_command {
    char *command;
    char *module;
};

struct macro_key {
    char *key;
    struct macro_command command;
};

struct macro_message {
    char *text;
    int is_error;
};

#define MAX_LINT_PLACES 512

/* A place which the lint of conditions has reported. */
struct macro_lint_place {
    char file[80];
    int line;
};

struct macro_engine {
    struct macro_limits limits;
    struct macro_name *names[NAME_BUCKETS];
    struct macro_module *modules;       /* In the order of loading. */
    /* Modules which delete_macro removed while a macro ran: their code and
     * variables stay until the outermost run ends. */
    struct macro_module *dead;
    int loading;                        /* Initializers of a load run. */
    macro_loader loader;
    void *loader_context;
    macro_message_sink sink;
    void *sink_context;
    void *user;
    unsigned long (*refusals)(void);    /* Counts refused changes, or NULL. */
    const char *refusal_text;           /* The message of a refusal. */
    unsigned long refusal_handled;      /* The count already reported. */
    int refused_in_run;                 /* A refusal in the running macro. */
    int refusal_last;                   /* The last message is the refusal. */

    size_t depth;
    unsigned long steps;
    long long deadline_ms;              /* End of the run, 0 for none. */
    unsigned long budget_ms;            /* Slice budget of the next run. */
    unsigned long run_budget_ms;        /* The budget of this run, or 0. */
    volatile sig_atomic_t stop_requested;
    struct macro_frame *frame;
    struct macro_error error;
    int failed;
    int running;
    enum macro_condition_mode condition_mode;
    int coverage;                       /* Count the statements run. */
    struct macro_lint_place lint_seen[MAX_LINT_PLACES];
    size_t lint_count;

    struct macro_key *keys;
    size_t key_count;
    size_t key_capacity;
    struct macro_command registered[MACRO_EVENTS][MAX_REGISTERED];
    size_t registered_count[MACRO_EVENTS];
    struct macro_message messages[MAX_MESSAGES];
    size_t message_count;
};


/* Report an error at a node of the running macro; returns 1. */
int
macro_vm_error(struct macro_engine *engine, struct macro_node *node,
               const char *format, ...) MACRO_PRINTF(3, 4);


/* The values of the library: a message, written through the sink. */
int
macro_engine_message(struct macro_engine *engine, int is_error,
                     const char *text);


struct macro_name *
macro_find_name(const struct macro_engine *engine, const char *name);


/* The loaded module of a name, or NULL. */
struct macro_module *
macro_find_module(const struct macro_engine *engine, const char *name);


/* The running macro (the one which called the primitive). */
struct macro_frame *
macro_current_frame(struct macro_engine *engine);


/*
 * Look at a command (as macro_run_command takes it) before it runs: "text"
 * gets "" when the number and the types of the arguments fit what the macro
 * or primitive takes, else a sentence for the person who typed it.  A name
 * which is no command gives "", so that running it reports it.  The error
 * state of a running macro is not changed.
 */
void
macro_command_problem(struct macro_engine *engine,
                      const struct macro_module *context, const char *command,
                      char *text, size_t size);


/*
 * Run a command given as a name and arguments in one string.  The name is a
 * full name, module::name, or the plain name of a primitive.  "context" is
 * the module which gave the command, or NULL: it may name its own static
 * macros.
 */
int
macro_run_command(struct macro_engine *engine, struct macro_node *node,
                  const struct macro_module *context, const char *command,
                  struct macro_arg *extra, size_t extra_count,
                  struct macro_value *result);


/*
 * Unload a module, also while a macro runs (delete_macro).  Its macros are
 * gone at once; its memory is freed when the outermost run ends, so that the
 * macros of it which still run can go on.  Returns nonzero if there is no
 * such module or a load is running its initializers.
 */
int
macro_delete_module(struct macro_engine *engine, const char *module);


/* Define an autoload stub for a full name, module::name. */
int
macro_define_autoload(struct macro_engine *engine, const char *name,
                      const char *file);


/* Register an event command, given by the module "module" (or NULL); and the
 * other way. */
int
macro_event_register(struct macro_engine *engine, size_t event,
                     const char *name,
                     const char *module);


int
macro_event_unregister(struct macro_engine *engine, size_t event,
                       const char *name);


/* Assign a command to a key name, given by the module "module" (or NULL). */
int
macro_key_assign(struct macro_engine *engine, const char *key,
                 const char *command, const char *module);


/* Assign a value to a variable, checking its declared type. */
int
macro_var_assign(struct macro_engine *engine, struct macro_node *node,
                 struct macro_var *var, const struct macro_value *value);


/* Free what the library of primitives keeps in the engine. */
void
macro_lib_cleanup(struct macro_engine *engine);

#endif
