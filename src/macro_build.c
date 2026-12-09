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

/* The primitives of the build and the error list.  See macro_build.h. */

#define _POSIX_C_SOURCE 200809L

#include "macro_build.h"

#include "build.h"
#include "files.h"
#include "macro_edit.h"
#include "macro_vm.h"
#include "conv.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The most lines which a list gets, and the most bytes of a line in it. */
#define LIST_LINES_MAX 100000
#define LIST_LINE_BYTES 8192

/* The numbers of the kinds, as error_count and error_current give them. */
#define KIND_ALL 0
#define KIND_ERROR 1
#define KIND_WARNING 2
#define KIND_NOTE 3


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


/* The build of the editor, or NULL after a complaint. */
static struct build *
build_of(struct macro_call *call)
{
    struct build *build = editor_of(call)->build;

    if (build == NULL) {
        complain(call, "There is no build.");
    }

    return build;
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


int
macro_remote_line(struct macro_call *call, const char *host,
                  const char *directory, const char *command, int terminal,
                  char **line, char *message, size_t size)
{
    struct macro_arg extra[4];
    struct macro_value result;
    size_t i;
    int rc;

    *line = NULL;
    memset(extra, 0, sizeof extra);
    memset(&result, 0, sizeof result);
    macro_value_set_string(&extra[0].value, host);
    macro_value_set_string(&extra[1].value, directory);
    macro_value_set_string(&extra[2].value, command);
    macro_value_set_int(&extra[3].value, terminal);
    for (i = 0; i < 4; i++) {
        extra[i].present = 1;
    }
    rc = macro_run_command(call->engine, call->node, NULL,
                           "remote::command_line", extra, 4, &result);
    for (i = 0; i < 4; i++) {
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
    char host[HOST_MAX];
    char path[PATH_MAX];
    char *slash;

    *line = NULL;
    if (name == NULL || remote_is_name(name) == 0) {
        return 0;
    }
    if (remote_parse(name, host, sizeof host, path, sizeof path, message,
                     size) != 0) {
        return 1;
    }
    slash = strrchr(path, '/');
    if (slash == NULL) {
        snprintf(path, sizeof path, ".");
    } else if (slash == path) {
        slash[1] = '\0';
    } else {
        *slash = '\0';
    }

    return macro_remote_line(call, host, path, command, 0, line, message,
                             size);
}


/* Read the data files again; a complaint is given, and the work goes on. */
static void
load_tools(struct macro_call *call, struct build *build)
{
    char message[BUILD_MESSAGE];

    if (build_load(build, message, sizeof message) != 0) {
        complain(call, message);
    }
}


/*
 * The primitive build_remote_rules (name) gives the rules of the build table
 * which apply to a remote file: the directory of the file on the first
 * line, then the number, the kind of the condition and its argument of each
 * rule on a line, separated by tabs.  The macros test the conditions on the
 * other computer and tell the answer with build_remote_answer.  Returns ""
 * with a message when the name is not good.
 */
static int
prim_build_remote_rules(struct macro_call *call)
{
    struct build *build = build_of(call);
    char text[PATH_MAX * 8];
    char message[BUILD_MESSAGE];

    if (build == NULL) {
        return macro_return_string(call, "");
    }
    load_tools(call, build);
    if (build_remote_rules(build, macro_arg_string(call, 0), text,
                           sizeof text, message, sizeof message) != 0) {
        complain(call, message);

        return macro_return_string(call, "");
    }

    return macro_return_string(call, text);
}


/*
 * The primitive build_remote_answer (name, rule, directory) tells which rule
 * of the table holds for a remote file (minus one: none) and the directory
 * it runs in.  The next compile of that file uses it.  Returns 1, or 0 when
 * there is no build.
 */
static int
prim_build_remote_answer(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    build_remote_answer(build, macro_arg_string(call, 0),
                        macro_arg_int(call, 1), macro_arg_string(call, 2));

    return macro_return_int(call, 1);
}


/*
 * The primitive compile (command, modes) starts a build.  An empty command
 * is the command of the table for the file of the buffer.  The modes are the
 * sum of 1 (background: return at once) and 2 (warnings only: the list keeps
 * only the warnings).  Returns 0 with a message if the build did not start,
 * 1 for a background build which was started, and for any other the state in
 * which it ended, as compile_status gives it (2 succeeded, 3 failed, 4
 * stopped).
 */
static int
prim_compile(struct macro_call *call)
{
    struct build *build = build_of(call);
    const char *command = macro_arg_string(call, 0);
    int64_t flags = macro_arg_int(call, 1);
    struct build_plan plan;
    char message[BUILD_MESSAGE];
    int modes = 0;

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    if (flags < 0 || flags > BUILD_MODES) {
        return macro_fail(call, "compile: the modes are 0 to %d.",
                          BUILD_MODES);
    }
    if ((flags & 1) != 0) {
        modes |= BUILD_BACKGROUND;
    }
    if ((flags & 2) != 0) {
        modes |= BUILD_WARNINGS_ONLY;
    }
    if (build->state == BUILD_RUNNING) {
        complain(call, "A build is running; stop it first.");

        return macro_return_int(call, 0);
    }
    load_tools(call, build);
    if (command[0] == '\0') {
        if (build_plan_for(build, file_name(call), &plan, message,
                           sizeof message) != 0) {
            complain(call, message);

            return macro_return_int(call, 0);
        }
    } else {
        const char *name = file_name(call);

        snprintf(plan.command, sizeof plan.command, "%s", command);
        plan.host[0] = '\0';
        plan.prefix[0] = '\0';
        if (name != NULL && remote_is_name(name) != 0) {
            char path[PATH_MAX];
            char *slash;

            if (remote_parse(name, plan.host, sizeof plan.host, path,
                             sizeof path, message, sizeof message) != 0) {
                complain(call, message);

                return macro_return_int(call, 0);
            }
            snprintf(plan.prefix, sizeof plan.prefix, "/ssh:%s:", plan.host);
            slash = strrchr(path, '/');
            if (slash == NULL) {
                snprintf(plan.directory, sizeof plan.directory, ".");
            } else if (slash == path) {
                snprintf(plan.directory, sizeof plan.directory, "/");
            } else {
                *slash = '\0';
                snprintf(plan.directory, sizeof plan.directory, "%s", path);
            }
        } else if (build_file_directory(name, plan.directory,
                                        sizeof plan.directory) != 0) {
            complain(call, "Cannot find the directory of the file.");

            return macro_return_int(call, 0);
        }
    }
    if (plan.host[0] != '\0') {
        char *line = NULL;
        int failed;

        if (macro_remote_line(call, plan.host, plan.directory, plan.command,
                              0, &line, message, sizeof message) != 0) {
            complain(call, message);

            return macro_return_int(call, 0);
        }
        failed = build_start_remote(build, line, plan.command, plan.directory,
                                    plan.prefix, modes, message,
                                    sizeof message);
        free(line);
        if (failed != 0) {
            complain(call, message);

            return macro_return_int(call, 0);
        }
    } else if (build_start(build, plan.command, plan.directory, modes,
                           message, sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    if ((modes & BUILD_BACKGROUND) == 0) {
        build_wait(build);
    }

    return macro_return_int(call, build->state);
}


/*
 * The primitive compile_status (status, errors, warnings) gives the exit
 * status of the last build (the number of the signal if it was stopped; zero
 * while it runs), and the numbers of errors and of warnings which the tool
 * printed (all of them, also those which the list does not keep).  Returns
 * the state: 0 no build yet, 1 running, 2 ended with status 0, 3 ended with
 * another status, 4 stopped by a signal.
 */
static int
prim_compile_status(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 0, build->exit_status) != 0 ||
        macro_out_int(call, 1,
                      conv_i64(build->errors.found[ERROR_KIND_ERROR])) != 0 ||
        macro_out_int(call, 2,
                      conv_i64(build->errors.found[ERROR_KIND_WARNING])) !=
        0) {
        return 1;
    }

    return macro_return_int(call, build->state);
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
 * The primitive compile_output (lines) gives the output of the last build,
 * as a list of lines (a line longer than 8192 bytes is cut in the list).
 * Returns the number of lines of the output.
 */
static int
prim_compile_output(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    if (out_lines(call, 0, &build->output) != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(build->output.count));
}


/*
 * The primitive compile_command (extension, command) uses this command for
 * the files with the extension (no dot), before the table.  An empty command
 * takes the choice back.  Returns 1 if it was set, 0 if there is no room or
 * the text is too long.
 */
static int
prim_compile_command(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    if (build_set_command(build, macro_arg_string(call, 0),
                          macro_arg_string(call, 1)) != 0) {
        complain(call, "The command cannot be kept: too many or too long.");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/*
 * The primitive stop_job (force) asks the running build to end (SIGTERM, or
 * SIGKILL when force is not zero), by the process id of its job.  Returns 1
 * if a build was running, else 0.
 */
static int
prim_stop_job(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, build_stop(build,
                                             macro_arg_int(call, 0) != 0));
}


/*
 * The primitive next_error makes the next error current.  Returns 1 if there
 * was one.
 */
static int
prim_next_error(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, error_list_next(&build->errors));
}


/*
 * The primitive previous_error makes the previous error current.  Returns 1
 * if there was one.
 */
static int
prim_previous_error(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, error_list_previous(&build->errors));
}


/*
 * The primitive first_error makes the first error current.  Returns 1 if
 * there is one.
 */
static int
prim_first_error(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, error_list_first(&build->errors));
}


/*
 * The primitive error_count (kind) says how many errors are in the list:
 * kind 0 all, 1 errors, 2 warnings, 3 notes.
 */
static int
prim_error_count(struct macro_call *call)
{
    struct build *build = build_of(call);
    int64_t kind = macro_arg_int(call, 0);
    int64_t count = 0;
    size_t i;

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    if (kind < KIND_ALL || kind > KIND_NOTE) {
        return macro_fail(call, "error_count: the kind is 0 to %d.",
                          KIND_NOTE);
    }
    for (i = 0; i < build->errors.count; i++) {
        enum error_kind found = build->errors.entry[i].kind;

        if (kind == KIND_ALL ||
            (kind == KIND_ERROR && found == ERROR_KIND_ERROR) ||
            (kind == KIND_WARNING && found == ERROR_KIND_WARNING) ||
            (kind == KIND_NOTE && found == ERROR_KIND_NOTE)) {
            count++;
        }
    }

    return macro_return_int(call, count);
}


/*
 * The primitive error_current (file, line, column, kind, text) gives the
 * current error, in five variables (the kind is 1, 2 or 3 as for
 * error_count).  Returns its number in the list from 1, or 0 if there is
 * none (the variables are then empty and zero).
 */
static int
prim_error_current(struct macro_call *call)
{
    struct build *build = build_of(call);
    const struct error_entry *entry;
    int64_t kind = 0;

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    entry = error_list_current(&build->errors);
    if (entry != NULL) {
        kind = entry->kind == ERROR_KIND_ERROR ? KIND_ERROR :
            entry->kind == ERROR_KIND_WARNING ? KIND_WARNING : KIND_NOTE;
    }
    if (macro_out_string(call, 0, entry != NULL ? entry->file : "") != 0 ||
        macro_out_int(call, 1,
                      conv_i64(entry != NULL ? entry->line : 0)) != 0 ||
        macro_out_int(call, 2,
                      conv_i64(entry != NULL ? entry->column : 0)) != 0 ||
        macro_out_int(call, 3, kind) != 0 ||
        macro_out_string(call, 4, entry != NULL ? entry->text : "") != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(build->errors.position));
}


/*
 * The primitive error_clear empties the error list.  The output is kept.
 * Returns 1.
 */
static int
prim_error_clear(struct macro_call *call)
{
    struct build *build = build_of(call);

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    error_list_clear(&build->errors);

    return macro_return_int(call, 1);
}


/*
 * The primitive error_parse (lines, directory) makes the error list from the
 * lines of the output of a tool, which a list holds (for example from
 * run_command).  The directory (empty for none) is what relative names are
 * resolved against.  Returns the number of errors in the list, or 0 with a
 * message if a build is running.
 */
static int
prim_error_parse(struct macro_call *call)
{
    struct build *build = build_of(call);
    const struct macro_list *lines = macro_arg_list(call, 0);
    const char *directory = macro_arg_string(call, 1);
    size_t i;

    if (build == NULL) {
        return macro_return_int(call, 0);
    }
    if (build->state == BUILD_RUNNING) {
        complain(call, "A build is running; stop it first.");

        return macro_return_int(call, 0);
    }
    load_tools(call, build);
    error_list_clear(&build->errors);
    if (error_parser_start(&build->parser, directory, 0) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    for (i = 0; i < lines->count; i++) {
        if (lines->items[i].type == MACRO_STRING &&
            error_parser_line(&build->parser, &build->errors,
                              lines->items[i].s, i) != 0) {
            return macro_fail(call, "Out of memory.");
        }
    }

    return macro_return_int(call, conv_i64(build->errors.count));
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
    char message[BUILD_MESSAGE];
    char *line = NULL;
    int status = 0;
    int rc;

    if (remote_line(call, macro_arg_string(call, 0), &line, message,
                    sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, -1);
    }
    lines_init(&store);
    rc = build_run(line != NULL ? line : macro_arg_string(call, 0), NULL, 0,
                   &store, &status, message, sizeof message);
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
    char message[BUILD_MESSAGE];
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
        failed = build_run(line != NULL ? line : command, NULL, 0, &store,
                           &status, message, sizeof message);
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
    { "compile", "si", prim_compile },
    { "build_remote_rules", "s", prim_build_remote_rules },
    { "build_remote_answer", "sis", prim_build_remote_answer },
    { "compile_status", "III", prim_compile_status },
    { "compile_output", "L", prim_compile_output },
    { "compile_command", "ss", prim_compile_command },
    { "stop_job", "i", prim_stop_job },
    { "next_error", "", prim_next_error },
    { "previous_error", "", prim_previous_error },
    { "first_error", "", prim_first_error },
    { "error_count", "i", prim_error_count },
    { "error_current", "SIIIS", prim_error_current },
    { "error_clear", "", prim_error_clear },
    { "error_parse", "ls", prim_error_parse },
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
