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

/* The primitives which run a line of the shell and read the environment:
 * run_command, dos, inq_environment and inq_cmd_line, and the line which
 * runs a command on another computer.  See macro_build.h.  The build itself
 * (the table of commands, the job, the error list) is the macro module
 * build (macros/build.cb). */

#define _POSIX_C_SOURCE 200809L

#include "macro_build.h"

#include "files.h"
#include "jobs.h"
#include "macro_edit.h"
#include "macro_vm.h"
#include "conv.h"
#include "remname.h"
#include "unused.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The most lines which a list gets, and the most bytes of a line in it. */
#define LIST_LINES_MAX 100000
#define LIST_LINE_BYTES 8192

/* The most bytes of output which run_command keeps. */
#define RUN_LIMIT 4194304

/* The room for the sentence of a failure. */
#define RUN_MESSAGE (PATH_MAX * 2 + 512)


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/* The name of the file of the buffer, or NULL. */
static const char *
file_name(const struct macro_call *call)
{
    const struct macro_editor *editor = editor_of(call);

    if (editor->file == NULL) {
        return NULL;
    }

    return editor->file->path;
}


/* Calls a function of the module remote which returns the command line of
 * a remote command, with the arguments in "extra" (which are cleared here).
 * The line is from malloc; "message" gets the reason when there is none. */
static int
run_remote_line(struct macro_call *call, const char *function,
                struct macro_arg *extra, size_t count, char **line,
                char *message, size_t size)
{
    struct macro_value result;
    size_t i;
    int rc;

    *line = NULL;
    memset(&result, 0, sizeof result);
    rc = macro_run_command(call->engine, call->node, NULL, function, extra,
                           count, &result);
    for (i = 0; i < count; i++) {
        macro_value_clear(&extra[i].value);
    }
    if (rc != 0 || result.type != MACRO_STRING) {
        macro_value_clear(&result);
        snprintf(message, size, "Commands on another computer need the macro "
                 "module remote.");

        return 1;
    }
    if (result.s[0] == '!') {
        snprintf(message, size, "%s", result.s + 1);
        macro_value_clear(&result);

        return 1;
    }
    *line = malloc(strlen(result.s) + 1);
    if (*line == NULL) {
        macro_value_clear(&result);
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    memcpy(*line, result.s, strlen(result.s) + 1);
    macro_value_clear(&result);

    return 0;
}


int
macro_remote_line(struct macro_call *call, const char *host,
                  const char *directory, const char *command, int terminal,
                  char **line, char *message, size_t size)
{
    struct macro_arg extra[4];
    size_t i;

    memset(extra, 0, sizeof extra);
    macro_value_set_string(&extra[0].value, host);
    macro_value_set_string(&extra[1].value, directory);
    macro_value_set_string(&extra[2].value, command);
    macro_value_set_int(&extra[3].value, terminal);
    for (i = 0; i < 4; i++) {
        extra[i].present = 1;
    }

    return run_remote_line(call, "remote::command_line", extra, 4, line,
                           message, size);
}


/* The command line of a command in the directory of a file on another
 * computer, given the whole name of the file (see remote::file_command_line).
 * Returns zero with the line from malloc, or nonzero with a sentence. */
static int
remote_file_line(struct macro_call *call, const char *name,
                 const char *command, char **line, char *message, size_t size)
{
    struct macro_arg extra[3];
    size_t i;

    memset(extra, 0, sizeof extra);
    macro_value_set_string(&extra[0].value, name);
    macro_value_set_string(&extra[1].value, command);
    macro_value_set_int(&extra[2].value, 0);
    for (i = 0; i < 3; i++) {
        extra[i].present = 1;
    }

    return run_remote_line(call, "remote::file_command_line", extra, 3, line,
                           message, size);
}


/*
 * When the file of the buffer has a remote name (/ssh:HOST:/PATH), the line
 * which runs "command" on the other computer, in the directory of the file,
 * through the shared connection of the host (item C167); "line" is then from
 * malloc.  For a local file the line stays NULL and the command runs here.
 * Returns nonzero with a sentence in "message" if the line cannot be made.
 */
static int
remote_line(struct macro_call *call, const char *command, char **line,
            char *message, size_t size)
{
    const char *name = file_name(call);

    *line = NULL;
    if (name == NULL || remote_is_name(name) == 0) {
        return 0;
    }

    return remote_file_line(call, name, command, line, message, size);
}


/* Running a command to its end. */

struct run_state {
    struct linestore *lines;
    int failed;
    int done;
    struct job_result result;
};


static void
run_output(void *context, int id, const char *data, size_t length)
{
    struct run_state *run = context;

    LMSB_UNUSED(id);
    if (lines_feed(run->lines, data, length) < 0) {
        run->failed = 1;
    }
}


static void
run_done(void *context, int id, const struct job_result *result)
{
    struct run_state *run = context;

    LMSB_UNUSED(id);
    run->result = *result;
    run->done = 1;
}


/*
 * Run a line with the shell to its end and keep its output as lines.
 * Returns zero if the command ran, with its exit status in "status" (the
 * number of the signal plus 256 if a signal ended it), or nonzero with a
 * sentence in "message".
 */
static int
run_line(const char *command, struct linestore *lines, int *status,
         char *message, size_t size)
{
    static const char *const environment[] = {
        "LC_MESSAGES=C", "TERM=dumb", NULL
    };
    struct jobs jobs;
    struct job_spec spec;
    struct run_state run;

    lines_clear(lines);
    memset(&run, 0, sizeof run);
    run.lines = lines;
    memset(&spec, 0, sizeof spec);
    spec.shell = command;
    spec.env = environment;
    spec.limit = RUN_LIMIT;
    spec.output = run_output;
    spec.done = run_done;
    spec.context = &run;
    jobs_init(&jobs);
    if (jobs_start(&jobs, &spec, message, size) == 0) {
        return 1;
    }
    while (run.done == 0) {
        jobs_poll(&jobs, -1);
    }
    if (lines_finish(lines) < 0 || run.failed != 0) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    *status = run.result.status + (run.result.signaled != 0 ? 256 : 0);

    return 0;
}


/* Set the variable "n" to a list of the lines of a store. */
static int
out_lines(struct macro_call *call, size_t n, const struct linestore *store)
{
    struct macro_value list;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    for (i = 0; i < store->count && i < LIST_LINES_MAX; i++) {
        struct macro_value item;
        char text[LIST_LINE_BYTES + 1];
        size_t length = strlen(store->line[i]);

        if (length > LIST_LINE_BYTES) {
            length = LIST_LINE_BYTES;
        }
        memcpy(text, store->line[i], length);
        text[length] = '\0';
        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, text) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            macro_value_clear(&item);
            macro_value_clear(&list);

            return macro_fail(call, "Out of memory.");
        }
        macro_value_clear(&item);
    }
    rc = macro_out_value(call, n, &list);
    macro_value_clear(&list);

    return rc;
}


/*
 * The primitive run_command (command, output) runs a line with the shell, in
 * the working directory, wait for it, and put its output (standard output
 * and standard error, as lines) into the list variable.  Returns the exit
 * status of the command, 256 and the signal number if a signal ended it, or
 * -1 with a message if it could not run.
 */
static int
prim_run_command(struct macro_call *call)
{
    struct linestore store;
    char message[RUN_MESSAGE];
    char *line = NULL;
    int status = 0;
    int rc;

    if (remote_line(call, macro_arg_string(call, 0), &line, message,
                    sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, -1);
    }
    lines_init(&store);
    rc = run_line(line != NULL ? line : macro_arg_string(call, 0), &store,
                  &status, message, sizeof message);
    free(line);
    if (rc != 0) {
        lines_free(&store);
        complain(call, message);

        return macro_return_int(call, -1);
    }
    rc = out_lines(call, 1, &store);
    lines_free(&store);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, status);
}


/*
 * dos (command): run a line with the shell in the working directory and wait
 * for it; the lines which it writes go to the messages.  Returns the exit
 * status, 256 and the signal number if a signal ended it, or -1 with a message
 * if it could not run.  With no argument, or an empty one, it opens a terminal
 * window (the macro term::shell) and returns 0.
 */
static int
prim_dos(struct macro_call *call)
{
    struct linestore store;
    char message[RUN_MESSAGE];
    const char *command = "";
    int status = 0;
    size_t i;

    if (macro_call_count(call) > 1) {
        return macro_fail(call, "dos takes one argument");
    }
    if (macro_call_count(call) == 1) {
        if (macro_arg_value(call, 0)->type != MACRO_STRING) {
            return macro_fail(call, "dos: the command is a string");
        }
        command = macro_arg_string(call, 0);
    }
    if (command[0] == '\0') {
        struct macro_value result;

        memset(&result, 0, sizeof result);
        status = macro_run_command(call->engine, call->node, NULL,
                                   "term::shell", NULL, 0, &result);
        macro_value_clear(&result);
        if (status != 0) {
            return 1;
        }

        return macro_return_int(call, 0);
    }
    {
        char *line = NULL;
        int failed;

        if (remote_line(call, command, &line, message, sizeof message) != 0) {
            complain(call, message);

            return macro_return_int(call, -1);
        }
        lines_init(&store);
        failed = run_line(line != NULL ? line : command, &store, &status,
                          message, sizeof message);
        free(line);
        if (failed != 0) {
            lines_free(&store);
            complain(call, message);

            return macro_return_int(call, -1);
        }
    }
    for (i = 0; i < store.count; i++) {
        macro_call_message(call, 0, store.line[i]);
    }
    lines_free(&store);

    return macro_return_int(call, status);
}


/* inq_environment (name): the value of the variable of the environment, or ""
 * when it is not set. */
static int
prim_inq_environment(struct macro_call *call)
{
    const char *value = getenv(macro_arg_string(call, 0));

    return macro_return_string(call, value != NULL ? value : "");
}


/* inq_cmd_line (): the arguments with which the program was started, without
 * its name, with a blank between two; "" when there are none. */
static int
prim_inq_cmd_line(struct macro_call *call)
{
    const struct macro_editor *ed = macro_call_user(call);
    char *line;
    size_t size = 1;
    size_t used = 0;
    size_t i;
    int rc;

    for (i = 0; i < ed->program_arg_count; i++) {
        size += strlen(ed->program_args[i]) + 1;
    }
    line = malloc(size);
    if (line == NULL) {
        return macro_fail(call, "out of memory");
    }
    line[0] = '\0';
    for (i = 0; i < ed->program_arg_count; i++) {
        size_t length = strlen(ed->program_args[i]);

        if (i > 0) {
            line[used] = ' ';
            used++;
        }
        memcpy(line + used, ed->program_args[i], length);
        used += length;
        line[used] = '\0';
    }
    rc = macro_return_string(call, line);
    free(line);

    return rc;
}


static const struct macro_primitive primitives[] = {
    { "run_command", "sL", prim_run_command },
    { "dos", "*", prim_dos },
    { "inq_environment", "s", prim_inq_environment },
    { "inq_cmd_line", "", prim_inq_cmd_line }
};


int
macro_build_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
