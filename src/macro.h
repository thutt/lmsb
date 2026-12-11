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
 * The macro language of lmsb: the public interface of the engine.
 *
 * The engine compiles source text in the language derived from CBRIEF and
 * runs it.  It knows nothing of X,
 * of the screen or of the buffers: the editor gives it primitives (functions
 * written in C, registered by name with the types of their arguments), and
 * the engine calls them.  See docs/MACRO-DESIGN.txt for the language, the
 * design and the limits, and docs/MACRO-PRIMITIVES.txt for the primitives.
 *
 * Use.  Make an engine with macro_engine_new, register primitives with
 * macro_register_primitives (macro_lib_register adds the language library,
 * macro_edit_register the primitives which act on a buffer and a view), load
 * source text with macro_load_string, and run a macro by name with
 * macro_call or macro_execute.  Every function which can fail returns zero
 * on success and nonzero on failure, and fills a struct macro_error if one
 * is given.  Nothing here aborts, whatever the macro does.
 *
 * Numbering.  Lines of source text and columns in errors count from ONE, as
 * a compiler shows them.  A column counts bytes.
 */

#ifndef MACRO_H
#define MACRO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __GNUC__
#define MACRO_PRINTF(fmt_arg, first_arg) \
    __attribute__((format(printf, fmt_arg, first_arg)))
#else
#define MACRO_PRINTF(fmt_arg, first_arg)
#endif

/* The types of values and of declarations.  ANY is only a declared type. */
enum macro_type {
    MACRO_VOID,
    MACRO_INT,
    MACRO_STRING,
    MACRO_LIST,
    MACRO_BOOL,
    MACRO_ANY
};

struct macro_list;

/*
 * The counted buffer of a string.  A string value points into it with "s".
 * Copying a value shares the buffer (one more reference); a write goes to
 * the buffer only when the value is its sole owner, otherwise to a copy.
 * "wipe" is not zero for a secret: the bytes are overwritten when the last
 * reference goes away.
 */
struct macro_strbuf {
    size_t refs;
    size_t length;
    size_t capacity;
    int wipe;
    char data[];
};

/*
 * A value.  An int is a signed 64 bit number, a string is a NUL terminated
 * string of bytes (it never holds a zero byte), and a list is a sequence of
 * ints and strings.  A value owns a reference to its string or list; copy it
 * with macro_value_copy (which shares, and is cheap) and free it with
 * macro_value_clear.  A zeroed struct is a void value.  A string value with
 * "buf" NULL and "s" not NULL is a plain block from malloc which the value
 * owns alone.
 */
struct macro_value {
    enum macro_type type;
    int64_t i;
    char *s;
    struct macro_strbuf *buf;
    struct macro_list *list;
};

struct macro_list {
    size_t refs;
    size_t count;
    size_t capacity;
    struct macro_value *items;
};

/* Where and why something failed. */
struct macro_error {
    char message[200];
    char file[80];
    int line;
    int column;
    char function[96];      /* The macro as module::macro, or empty. */
};

/* The limits of one engine; macro_limits_default gives the usual ones. */
struct macro_limits {
    size_t max_depth;           /* Nested calls of macros. */
    unsigned long max_steps;    /* Evaluation steps of one top level run. */
    size_t max_string;          /* Bytes of one string. */
    size_t max_list;            /* Items of one list. */
    size_t max_source;          /* Bytes of one source text. */
    size_t max_include_depth;   /* Nested includes. */
    size_t max_parse_depth;     /* Nested statements and expressions. */
    size_t max_locals;          /* Variables of one function. */
    unsigned long max_run_ms;   /* Wall clock of one top level run. */
};

struct macro_engine;
struct macro_call;
struct macro_var;

/*
 * A primitive.  The string "args" says which arguments it takes, with one item
 * for each argument, in order.  The letter i stands for an int, s for a
 * string, l for a list, t for a bool (a truth value) and v for a value of any
 * type.  The capital letters I, S, L, T and V stand for the same types, but
 * the argument is then a variable which the primitive sets; the capital L is
 * also read.  A star at the end says that any number of further values, also
 * none, may follow.  Every argument which is described must be given: there
 * is no mark for an optional one.
 *
 * The engine checks the number and the types before it calls the function,
 * so the function only reads what it declared.  The function returns zero on
 * success, and nonzero after macro_fail on an error.
 */
typedef int (*macro_primitive_fn)(struct macro_call *call);

struct macro_primitive {
    const char *name;
    const char *args;
    macro_primitive_fn function;
};

/*
 * Gets the text of a source file or an included file by its name.  Returns
 * zero and a block from malloc (the engine frees it), or nonzero if there is
 * no such file.  "system" is nonzero for the form #include <name>.
 */
typedef int (*macro_loader)(void *context, const char *name, int system,
                            char **text, size_t *length);

/* Gets a message which a macro wrote; "is_error" is nonzero for error. */
typedef void (*macro_message_sink)(void *context, int is_error,
                                   const char *text);

/* The number of events a macro can register for (register_macro). */
#define MACRO_EVENTS 8


/* Values. */

/*
 * The conversions between an int of the language and its 64 bits.  The bits
 * are the two's complement form, so that an operation on ints can be
 * computed on unsigned numbers, where overflow is defined and wraps.  Neither
 * conversion needs a cast, and neither depends on how the compiler converts
 * a number which does not fit.
 */
int64_t
macro_int_from_bits(uint64_t bits);


uint64_t
macro_int_bits(int64_t number);


void
macro_value_clear(struct macro_value *value);


/* Copy a value (also a string or list) by sharing it, so the cost does not
 * depend on the size; returns nonzero if memory is short (only for a plain
 * block), and then "to" is void. */
int
macro_value_copy(struct macro_value *to, const struct macro_value *from);


void
macro_value_set_int(struct macro_value *value, int64_t number);


void
macro_value_set_bool(struct macro_value *value, bool truth);


/* Returns nonzero if memory is short. */
int
macro_value_set_string(struct macro_value *value, const char *text);


/* Set a string of "length" bytes (which hold no zero byte). */
int
macro_value_set_string_n(struct macro_value *value, const char *text,
                         size_t length);


/*
 * Append bytes to a string value.  The value changes in place, with
 * amortised constant cost for each byte, when it is the only owner of its
 * buffer; otherwise it first gets a buffer of its own.  Returns nonzero if
 * memory is short.
 */
int
macro_string_append(struct macro_value *value, const char *text,
                    size_t length);


/* The length of a string value in bytes, in constant time. */
size_t
macro_string_length(const struct macro_value *value);


/* Make the buffer of a string a secret (wiped when freed). */
void
macro_string_set_secret(struct macro_value *value);


/*
 * Make sure that the list of a list value has no other owner (copy it if
 * needed), so that it can be changed.  Returns nonzero if memory is short.
 */
int
macro_list_unshare(struct macro_value *value);


/*
 * Append an int or string to the list of a list value, in place when the
 * value is the only owner of the list, in amortised constant time.  Returns
 * nonzero if memory is short or the item is not an int or string.
 */
int
macro_value_list_append(struct macro_value *value,
                        const struct macro_value *item);


/* Makes an empty list value; returns nonzero if memory is short. */
int
macro_value_set_list(struct macro_value *value);


/* Append a copy of an int or string value; returns nonzero if memory is short
 * or the value is not an int or string. */
int
macro_list_append(struct macro_list *list, const struct macro_value *value);


/* The engine. */

void
macro_limits_default(struct macro_limits *limits);


/* Returns NULL if memory is short. */
struct macro_engine *
macro_engine_new(void);


void
macro_engine_free(struct macro_engine *engine);


/*
 * What a condition (if, while, for, do, ?:, !, && and ||) does with an int.
 * A condition is a bool.  MACRO_CONDITION_LAX accepts an int (nonzero is
 * true) without a word; MACRO_CONDITION_WARN accepts it and reports the
 * place once (the file, the line and the macro) through the message sink and
 * to the file which the environment variable LMSB_CONDITION_LINT names, if
 * it is set; MACRO_CONDITION_STRICT refuses it with the error "a condition
 * must be true or false".  A new engine is in the mode strict, unless the
 * environment variable LMSB_CONDITION_MODE names lax or warn.
 */
enum macro_condition_mode {
    MACRO_CONDITION_LAX,
    MACRO_CONDITION_WARN,
    MACRO_CONDITION_STRICT
};


void
macro_set_condition_mode(struct macro_engine *engine,
                         enum macro_condition_mode mode);


/*
 * Give the next top level run a time budget of "ms" milliseconds instead of
 * the limit of steps (a slice of an idle task, a job or a timer: the limit
 * of steps applies to one call of a handler only in this mode through the
 * time).  The budget is for ONE run and is cleared when it ends; 0 clears
 * it.  A run which exceeds it stops with the error "slice budget of N ms
 * exceeded".
 */
void
macro_set_run_budget(struct macro_engine *engine, unsigned long ms);


/*
 * Ask the running macro to stop: it ends with the error "stopped" at its
 * next check (every 4096 steps).  This is the only function of the engine
 * which may be called from a signal handler or another thread.
 */
void
macro_request_stop(struct macro_engine *engine);


void
macro_set_limits(struct macro_engine *engine,
                 const struct macro_limits *limits);


void
macro_set_loader(struct macro_engine *engine, macro_loader loader,
                 void *context);


void
macro_set_message_sink(struct macro_engine *engine, macro_message_sink sink,
                       void *context);


/*
 * Tell the engine how to see that a primitive was refused a change of text
 * (a read only buffer).  "refusals" returns a count which only rises, at
 * every refusal.  When it is higher after a primitive than before, the
 * engine does not treat what the primitive did as an error: it writes "text"
 * as an error message, once for every refusal, and the primitive gives the
 * result 0.  NULL turns this off.
 */
void
macro_set_refusal(struct macro_engine *engine,
                  unsigned long (*refusals)(void), const char *text);


/* The pointer which primitives get with macro_call_user. */
void
macro_set_user(struct macro_engine *engine, void *user);


/*
 * Register primitives.  A name which is already registered is an error, and
 * nothing of the table is registered.  Returns nonzero on an error.
 */
int
macro_register_primitives(struct macro_engine *engine,
                          const struct macro_primitive *table, size_t count);


/* Register the primitives of the language library: strings, lists, formats,
 * messages, arguments by number, events, key assignment, autoload and
 * execute_macro.  Returns nonzero on an error. */
int
macro_lib_register(struct macro_engine *engine);


/* Writes "file:line:column: message (in function)" into a buffer. */
void
macro_error_format(const struct macro_error *error, char *text, size_t size);


/*
 * Compile the text of a macro file, which holds exactly one "module NAME {
 * ... }" where NAME is the base name of the file (t.cb defines the module
 * t), define its macros and variables, run the initializers of its variables
 * and then its macro _init, if it has one.  "file" is the name of the file,
 * which errors show; loading a file again first unloads the earlier module
 * of that file, with its _final.  _init and _final belong to the module and
 * are not entered in the table of macros, so every module may have them.
 *
 * A module which the text includes (#include outside the module block) is
 * loaded first, unless it is loaded already.  Nothing is defined if there is
 * an error: the modules which the text brought in are unloaded again.
 */
int
macro_load_string(struct macro_engine *engine, const char *file,
                  const char *text, size_t length, struct macro_error *error);


/* The same for a file which the loader gives. */
int
macro_load_file(struct macro_engine *engine, const char *name,
                struct macro_error *error);


/*
 * One finding of the static check of the types: the file, the line, the
 * column and the message.  The check calls the sink once for each finding.
 */
typedef void (*macro_finding_sink)(void *context, const char *file,
                                   int line, int column,
                                   const char *message);


/*
 * Turn the count of the statements run on or off.  The count is kept per
 * statement, and it costs nothing when it is off (the default).
 */
void
macro_set_coverage(struct macro_engine *engine, int on);


/*
 * Write the count of every module now, as macro_coverage_note_free does when
 * a module goes (see macro_parse.h).  A program which may be stopped from
 * outside before it frees the engine calls it as early as it can; a line
 * which is written twice is harmless.  It does nothing in a release build or
 * when LMSB_COVERAGE_OUT is not set.
 */
void
macro_coverage_flush(struct macro_engine *engine);


/*
 * One statement of a macro, found by macro_coverage_report: the macro as
 * module::name, the line, and whether the statement ran since the engine was
 * made with the count on.  Several statements of one line give one call.
 */
typedef void (*macro_coverage_sink)(void *context, const char *macro,
                                    int line, int ran);


/*
 * Give, for each user macro of the module loaded from "file", each line which
 * has a statement, and whether any statement of that line ran.  A "file" of
 * NULL gives the macros of every module.  "macros" receives the number of
 * macros given.  Returns zero, or nonzero if no module has that file; 2 if
 * memory ran out.
 */
int
macro_coverage_report(struct macro_engine *engine, const char *file,
                      macro_coverage_sink sink, void *context,
                      size_t *macros);


/*
 * Check the types of every macro and every variable initializer of the
 * module loaded from "file" (the name given to macro_load_file), without
 * running any of them.  A type which is not known statically is not an
 * error.  Each finding goes to the sink.  "macros" receives the number of
 * macros checked.  Returns zero, or nonzero if no module has that file.
 */
int
macro_check_types(struct macro_engine *engine, const char *file,
                  macro_finding_sink sink, void *context, size_t *macros);


/*
 * Unload a module by its name: run its _final, if it has one, and remove it
 * and its macros.  An error in _final is written as an error message and
 * does not stop the unloading.  Returns nonzero if there is no such module
 * or a macro is running.
 */
int
macro_unload(struct macro_engine *engine, const char *module);


/*
 * Run the macro "name", which is a full name, module::name (or the plain name
 * of a primitive), with arguments (values; none is a variable, so a macro
 * cannot hand a result back through an argument).  A module which is not
 * loaded is loaded through the loader by its name.  A static macro cannot be
 * named from here.  The result is the value the macro returns, void if it
 * returns none.  The caller clears it.
 */
int
macro_call(struct macro_engine *engine, const char *name,
           const struct macro_value *args, size_t count,
           struct macro_value *result, struct macro_error *error);


/*
 * Run a command in the form execute_macro and a key assignment take: a name
 * and arguments, separated by blanks.  The name is a full name,
 * module::name, or the plain name of a primitive.  An argument is a number, a
 * string in double quotes, or a word which is taken as a string.
 */
int
macro_execute(struct macro_engine *engine, const char *command,
              struct macro_value *result, struct macro_error *error);


/* Whether a macro (by its full name), a primitive (by its plain name) or an
 * autoload of the name exists. */
int
macro_exists(const struct macro_engine *engine, const char *name);


/* Call every macro registered for the event, most recently registered first.
 * Stops at the first error. */
int
macro_fire_event(struct macro_engine *engine, int event,
                 struct macro_error *error);


/* The primitive with the number "index" and its description of the
 * arguments, or NULL if there are not so many; the order is not defined.
 * For the check that the reference names every primitive. */
const char *
macro_primitive_at(const struct macro_engine *engine, size_t index,
                   const char **args);


/* Called by macro_names for every name. */
typedef void (*macro_name_function)(void *context, const char *name,
                                    int is_primitive);


/*
 * Call the function for the name of every macro which a command may name
 * (its full name, module::name; static macros are left out, and _init and
 * _final are not macros of the table; a macro of a module which loads on
 * first use is included) and of
 * every primitive (its plain name, "is_primitive" is then nonzero).  The
 * order is not defined, and a name is given once.
 */
void
macro_names(const struct macro_engine *engine, macro_name_function function,
            void *context);


/* The command assigned to a key name by assign_to_key, or NULL. */
const char *
macro_key_command(const struct macro_engine *engine, const char *key);


/*
 * Run the command assigned to a key name, as the module which assigned it
 * (which may name its own static macros in it).  Fails if the key has no
 * command.
 */
int
macro_key_execute(struct macro_engine *engine, const char *key,
                  struct macro_value *result, struct macro_error *error);


/*
 * Run a command (as macro_execute does) as the module "module", which may be
 * NULL: the command may name the static macros of that module.  When a
 * primitive calls it and the command fails, the error is returned (and set in
 * "error") but the macro which called the primitive goes on.
 */
int
macro_execute_in(struct macro_engine *engine, const char *module,
                 const char *command, struct macro_value *result,
                 struct macro_error *error);


/*
 * Run a command as macro_execute_in does, with the values "args" appended
 * after the arguments which the command text names.  For events: the core
 * gives the facts of the event as arguments.  "module" may be NULL.
 */
int
macro_execute_args(struct macro_engine *engine, const char *module,
                   const char *command, const struct macro_value *args,
                   size_t count, struct macro_value *result,
                   struct macro_error *error);


/* Whether the engine is running a macro now. */
int
macro_running(const struct macro_engine *engine);


/* The messages written by message and error since the last clear. */
size_t
macro_message_count(const struct macro_engine *engine);


const char *
macro_message_text(const struct macro_engine *engine, size_t index,
                   int *is_error);


void
macro_message_clear(struct macro_engine *engine);


/* The value of a variable of a module, by its full name module::name (also a
 * static one), or NULL if there is none. */
const struct macro_value *
macro_variable(const struct macro_engine *engine, const char *name);


/* Writing a primitive. */

void *
macro_call_user(const struct macro_call *call);


size_t
macro_call_count(const struct macro_call *call);


/* Whether argument "n" (from zero) was given: n is less than the count. */
int
macro_arg_present(const struct macro_call *call, size_t n);


int64_t
macro_arg_int(const struct macro_call *call, size_t n);


/* The truth of a bool argument. */
bool
macro_arg_bool(const struct macro_call *call, size_t n);


const char *
macro_arg_string(const struct macro_call *call, size_t n);


const struct macro_list *
macro_arg_list(const struct macro_call *call, size_t n);


const struct macro_value *
macro_arg_value(const struct macro_call *call, size_t n);


/* Set the variable of an out argument.  Returns nonzero (after macro_fail) on
 * a failure. */
int
macro_out_int(struct macro_call *call, size_t n, int64_t number);


int
macro_out_bool(struct macro_call *call, size_t n, bool truth);


int
macro_out_string(struct macro_call *call, size_t n, const char *text);


int
macro_out_value(struct macro_call *call, size_t n,
                const struct macro_value *value);


/*
 * Get the list which the variable of argument "n" (an L argument) holds, for
 * a change in place: it is made sure that the variable is the only owner.
 * "*list" is NULL when the argument is not a variable (nothing is stored
 * then).  The argument value is released: the primitive must not read it
 * afterwards.  Returns nonzero after macro_fail.
 */
int
macro_out_list_open(struct macro_call *call, size_t n,
                    struct macro_list **list);


/*
 * Append an int or string to the list which the variable of argument "n"
 * (an L argument) holds, in place and in amortised constant time when the
 * variable is the only owner.  The argument value is released: the
 * primitive must not read it afterwards.  Returns nonzero after macro_fail.
 */
int
macro_out_list_append(struct macro_call *call, size_t n,
                      const struct macro_value *item);


int
macro_return_int(struct macro_call *call, int64_t number);


/* Return a bool. */
int
macro_return_bool(struct macro_call *call, bool truth);


int
macro_return_string(struct macro_call *call, const char *text);


int
macro_return_value(struct macro_call *call, const struct macro_value *value);


/*
 * Format the arguments of a call from the argument "fmt" on (a format string,
 * then the values it uses), the way sprintf and message do: %d %i %u %x %X
 * %o %c take an int, %s a string, %% is a percent sign; a flag (- 0 + space),
 * a width and a precision may stand between.  Returns zero and a block from
 * malloc, or nonzero after macro_fail.
 */
int
macro_format(struct macro_call *call, size_t fmt, char **text);


/* Write a message (or an error message) as the message and error primitives
 * do. */
void
macro_call_message(struct macro_call *call, int is_error, const char *text);


/* Report an error of the primitive; returns 1 so that one can write
 * "return macro_fail (...)". */
int
macro_fail(struct macro_call *call, const char *format, ...)
    MACRO_PRINTF(2, 3);

#endif
