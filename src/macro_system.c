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
 * The primitives for the file system and the small things of the system.  See
 * macro_system.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_system.h"

#include "bufferlist.h"
#include "complete.h"
#include "config.h"
#include "conv.h"
#include "files.h"
#include "macro_core.h"
#include "macro_vm.h"
#include "statedir.h"
#include "version.h"

#include <errno.h>
#include <glob.h>
#include <signal.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The time which process_step gives to the events of the core. */
#define STEP_BUDGET_MS 50

#define VERSION_NOTICE "lmsb version " LMSB_VERSION \
    ", Copyright (c) 2026 Logic Magicians Software."

/* The files which file_pattern found, and the next one for find_file. */
struct macro_system {
    glob_t matches;
    int found;          /* "matches" holds a result which must be freed. */
    size_t next;
};


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


static void
say_failure(struct macro_call *call, const char *path, const char *reason)
{
    char message[PATH_MAX + 128];

    snprintf(message, sizeof message, "%s: %s", path, reason);
    macro_call_message(call, 1, message);
}


/* A name with the tilde and the variables expanded, as a prompt does it.
 * Returns nonzero, with a message, for an empty or a too long name. */
static int
expand_name(struct macro_call *call, const char *name, char *path,
            size_t size)
{
    if (name[0] == '\0') {
        macro_call_message(call, 1, "There is no file name.");

        return 1;
    }
    if (complete_expand(name, path, size) != 0) {
        say_failure(call, name, strerror(ENAMETOOLONG));

        return 1;
    }

    return 0;
}


/*
 * cd (directory): make the directory the current one.  With no argument, or
 * an empty one, it shows the current directory.  Returns true, or false with a
 * message.
 */
static int
prim_cd(struct macro_call *call)
{
    char path[PATH_MAX];
    const char *name = "";

    if (macro_call_count(call) > 1) {
        return macro_fail(call, "cd takes one argument");
    }
    if (macro_call_count(call) == 1) {
        if (macro_arg_value(call, 0)->type != MACRO_STRING) {
            return macro_fail(call, "cd: the directory is a string");
        }
        name = macro_arg_string(call, 0);
    }
    if (name[0] == '\0') {
        if (getcwd(path, sizeof path) == NULL) {
            say_failure(call, ".", strerror(errno));

            return macro_return_bool(call, false);
        }
        macro_call_message(call, 0, path);

        return macro_return_bool(call, true);
    }
    if (expand_name(call, name, path, sizeof path) != 0) {
        return macro_return_bool(call, false);
    }
    if (chdir(path) != 0) {
        say_failure(call, path, strerror(errno));

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* getwd (out directory): the current directory.  Returns 1, or 0 with a
 * message when it cannot be found; the variable is then not changed. */
static int
prim_getwd(struct macro_call *call)
{
    char directory[PATH_MAX];

    if (getcwd(directory, sizeof directory) == NULL) {
        say_failure(call, ".", strerror(errno));

        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 0, directory) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* exist (name): 1 if there is a file or a directory of the name, else 0. */
static int
prim_exist(struct macro_call *call)
{
    const char *name = macro_arg_string(call, 0);
    char path[PATH_MAX];
    struct stat info;

    if (name[0] == '\0' || complete_expand(name, path, sizeof path) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, stat(path, &info) == 0);
}


/*
 * file_mtime (name, seconds, nanoseconds): the time of the last change of a
 * file, in the two out variables (the seconds since the epoch and the
 * nanoseconds of the second), to tell which of two files is older.  Returns 1,
 * or 0 when there is no such file.
 */
static int
prim_file_mtime(struct macro_call *call)
{
    const char *name = macro_arg_string(call, 0);
    char path[PATH_MAX];
    struct stat info;

    if (name[0] == '\0' || complete_expand(name, path, sizeof path) != 0 ||
        stat(path, &info) != 0) {
        return macro_return_bool(call, false);
    }
    if (macro_out_int(call, 1, info.st_mtim.tv_sec) != 0 ||
        macro_out_int(call, 2, info.st_mtim.tv_nsec) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* Whether the file is the one on the disk which "info" describes. */
static int
same_file(const struct file *file, const struct stat *info)
{
    struct stat have;

    return file->path != NULL && stat(file->path, &have) == 0 &&
        have.st_dev == info->st_dev && have.st_ino == info->st_ino;
}


/* Whether a buffer edits the file at the path. */
static int
edited(const struct macro_editor *ed, const char *path)
{
    struct stat info;
    size_t i;

    if (stat(path, &info) != 0) {
        return 0;
    }
    if (ed->buffers == NULL) {
        return ed->file != NULL && same_file(ed->file, &info) != 0;
    }
    for (i = 0; i < bufferlist_count(ed->buffers); i++) {
        struct bufent *entry = bufferlist_at(ed->buffers, i);

        if (same_file(bufferlist_file(ed->buffers, entry), &info) != 0) {
            return 1;
        }
    }

    return 0;
}


/*
 * del (name): delete one file from the disk; it cannot be undone.  A file
 * which a buffer edits is not deleted, and a directory is not.  Returns true,
 * or false with a message.
 */
static int
prim_del(struct macro_call *call)
{
    char path[PATH_MAX];

    if (expand_name(call, macro_arg_string(call, 0), path, sizeof path) !=
        0) {
        return macro_return_bool(call, false);
    }
    if (edited(editor_of(call), path) != 0) {
        say_failure(call, path, "You can't delete an edited file.");

        return macro_return_bool(call, false);
    }
    if (unlink(path) != 0) {
        say_failure(call, path, strerror(errno));

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* Forget the files of the last file_pattern. */
static void
forget_matches(struct macro_system *system)
{
    if (system->found != 0) {
        globfree(&system->matches);
        system->found = 0;
    }
    system->next = 0;
}


/*
 * file_pattern (pattern): note the files which match the pattern of the
 * shell, for find_file.  A name which starts with a dot is only matched by a
 * pattern which does.  Returns the number of the files.
 */
static int
prim_file_pattern(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char pattern[PATH_MAX];
    int rc;

    if (ed->system == NULL) {
        ed->system = calloc(1, sizeof *ed->system);
        if (ed->system == NULL) {
            return macro_fail(call, "out of memory");
        }
    }
    forget_matches(ed->system);
    if (expand_name(call, macro_arg_string(call, 0), pattern,
                    sizeof pattern) != 0) {
        return macro_return_int(call, 0);
    }
    memset(&ed->system->matches, 0, sizeof ed->system->matches);
    rc = glob(pattern, 0, NULL, &ed->system->matches);
    if (rc == GLOB_NOMATCH) {
        globfree(&ed->system->matches);

        return macro_return_int(call, 0);
    }
    if (rc != 0) {
        globfree(&ed->system->matches);
        say_failure(call, pattern, "cannot read the directory");

        return macro_return_int(call, 0);
    }
    ed->system->found = 1;

    return macro_return_int(call, conv_i64(ed->system->matches.gl_pathc));
}


/*
 * find_file (name, size, date, time, mode): the next file of file_pattern.
 * Each argument is a variable, and arguments at the end may be left out.  The
 * name has no directory, the date is the number YYYYMMDD and the time HHMMSS
 * of the last change (local time), and the mode is the type and the
 * permissions of the file.  Returns true, or false when there is no further
 * file.
 */
static int
prim_find_file(struct macro_call *call)
{
    struct macro_system *system = editor_of(call)->system;

    if (macro_call_count(call) > 5) {
        return macro_fail(call, "find_file takes at most five variables");
    }
    while (system != NULL && system->found != 0 &&
           system->next < system->matches.gl_pathc) {
        const char *path = system->matches.gl_pathv[system->next];
        const char *slash = strrchr(path, '/');
        struct stat info;
        struct tm when;

        system->next++;
        if (stat(path, &info) != 0 && lstat(path, &info) != 0) {
            continue;
        }
        if (localtime_r(&info.st_mtime, &when) == NULL) {
            memset(&when, 0, sizeof when);
        }
        if (macro_out_string(call, 0, slash != NULL ? slash + 1 : path) != 0 ||
            macro_out_int(call, 1, info.st_size) != 0 ||
            macro_out_int(call, 2, (when.tm_year + INT64_C(1900)) * 10000 +
                          (when.tm_mon + 1) * 100 + when.tm_mday) != 0 ||
            macro_out_int(call, 3, when.tm_hour * 10000 +
                          when.tm_min * 100 + when.tm_sec) != 0 ||
            macro_out_int(call, 4, info.st_mode) != 0) {
            return 1;
        }

        return macro_return_bool(call, true);
    }

    return macro_return_bool(call, false);
}


/* beep (): ring the bell of the window.  Returns 1. */
static int
prim_beep(struct macro_call *call)
{
    const struct macro_editor *ed = editor_of(call);

    if (ed->bell != NULL) {
        ed->bell(ed->bell_context);
    }

    return macro_return_int(call, 1);
}


/* The local time now (or the fixed time of the editor), and the hundredths of
 * the second. */
static void
now(const struct macro_editor *ed, struct tm *when, int *hundredths)
{
    struct timespec clock = { 0, 0 };

    if (ed->clock != NULL) {
        clock.tv_sec = *ed->clock;
    } else if (clock_gettime(CLOCK_REALTIME, &clock) != 0) {
        clock.tv_sec = 0;
        clock.tv_nsec = 0;
    }
    if (localtime_r(&clock.tv_sec, when) == NULL) {
        memset(when, 0, sizeof *when);
    }
    *hundredths = 0;
    while (*hundredths < 99 &&
           (*hundredths + 1) * 10000000L <= clock.tv_nsec) {
        (*hundredths)++;
    }
}


/*
 * date (year, month, day, month_name): the date as the text YYYY-MM-DD.  The
 * arguments are variables which get the parts, and arguments at the end may
 * be left out.
 */
static int
prim_date(struct macro_call *call)
{
    static const char *const months[] = {
        "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December"
    };
    struct tm when;
    int hundredths;
    char text[48];
    const char *month = "";

    if (macro_call_count(call) > 4) {
        return macro_fail(call, "date takes at most four variables");
    }
    now(editor_of(call), &when, &hundredths);
    if (when.tm_mon >= 0 && when.tm_mon < 12) {
        month = months[when.tm_mon];
    }
    snprintf(text, sizeof text, "%04d-%02d-%02d", when.tm_year + 1900,
             when.tm_mon + 1, when.tm_mday);
    if (macro_out_int(call, 0, when.tm_year + INT64_C(1900)) != 0 ||
        macro_out_int(call, 1, when.tm_mon + 1) != 0 ||
        macro_out_int(call, 2, when.tm_mday) != 0 ||
        macro_out_string(call, 3, month) != 0) {
        return 1;
    }

    return macro_return_string(call, text);
}


/*
 * time (hours, minutes, seconds, hundredths): the time as the text HH:MM:SS.
 * The arguments are variables which get the parts, and arguments at the end
 * may be left out.
 */
static int
prim_time(struct macro_call *call)
{
    struct tm when;
    int hundredths;
    char text[40];

    if (macro_call_count(call) > 4) {
        return macro_fail(call, "time takes at most four variables");
    }
    now(editor_of(call), &when, &hundredths);
    snprintf(text, sizeof text, "%02d:%02d:%02d", when.tm_hour, when.tm_min,
             when.tm_sec);
    if (macro_out_int(call, 0, when.tm_hour) != 0 ||
        macro_out_int(call, 1, when.tm_min) != 0 ||
        macro_out_int(call, 2, when.tm_sec) != 0 ||
        macro_out_int(call, 3, hundredths) != 0) {
        return 1;
    }

    return macro_return_string(call, text);
}


/*
 * version (number): show the version and the copyright notice in the status
 * row, and give the number of the program as text; the argument, which may be
 * left out, is a variable which gets it too.
 */
static int
prim_version(struct macro_call *call)
{
    if (macro_call_count(call) > 1) {
        return macro_fail(call, "version takes at most one variable");
    }
    macro_call_message(call, 0, VERSION_NOTICE);
    if (macro_out_string(call, 0, LMSB_VERSION) != 0) {
        return 1;
    }

    return macro_return_string(call, LMSB_VERSION);
}


/*
 * Handle one event for process.  The commands which it runs are commands of
 * their own, as if no macro was running: no macro called them, each has the
 * steps which were left when process started, and an error or a refused
 * change in one does not reach the macro which called process.  The depth of
 * the calls stays, so that the nesting stays limited.  Returns what the
 * event hook returns.
 */
static int
process_event(struct macro_engine *engine, struct macro_editor *ed)
{
    struct macro_frame *frame = engine->frame;
    struct macro_error error = engine->error;
    unsigned long steps = engine->steps;
    int failed = engine->failed;
    int refused = engine->refused_in_run;
    int more;

    engine->frame = NULL;
    engine->failed = 0;
    engine->refused_in_run = 0;
    engine->refusal_last = 0;
    more = ed->process(ed->process_context);
    if (engine->refused_in_run != 0 && engine->refusal_last == 0) {
        macro_engine_message(engine, 1, engine->refusal_text);
    }
    engine->frame = frame;
    engine->error = error;
    engine->steps = steps;
    engine->failed = failed;
    engine->refused_in_run = refused;

    return more;
}


/*
 * process (): read and run keys, as the editor does when no macro runs, until
 * a key runs exit (or the window is closed).  Returns 1 when exit ended it,
 * else 0.
 */
static int
prim_process(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int leave = ed->leave_process;
    int left;

    if (ed->process == NULL) {
        return macro_return_int(call, 0);
    }
    ed->process_depth++;
    ed->leave_process = 0;
    while (ed->leave_process == 0 && process_event(call->engine, ed) != 0) {
    }
    left = ed->leave_process;
    ed->leave_process = leave;
    ed->process_depth--;

    return macro_return_int(call, left);
}


/*
 * Deliver the queued events of the core (the output and the end of the jobs
 * among them) for process_step: the loop of the editor does not deliver them
 * while a macro waits in process.  Without a window loop (rest is not zero)
 * the pipes of the jobs are read here too, and a little rest is taken when
 * there was nothing to deliver.  The state of the engine is kept as
 * process_event keeps it.
 */
static void
process_deliver(struct macro_engine *engine, struct macro_editor *ed,
                int rest)
{
    struct macro_frame *frame = engine->frame;
    struct macro_error error = engine->error;
    unsigned long steps = engine->steps;
    int failed = engine->failed;
    int refused = engine->refused_in_run;
    struct timespec pause = { 0, 2000000 };
    size_t done;

    engine->frame = NULL;
    engine->failed = 0;
    engine->refused_in_run = 0;
    engine->refusal_last = 0;
    ed->core->modal = 1;
    if (rest != 0) {
        macro_core_poll(ed->core);
    }
    done = macro_core_deliver(ed->core, STEP_BUDGET_MS);
    ed->core->modal = 0;
    engine->frame = frame;
    engine->error = error;
    engine->steps = steps;
    engine->failed = failed;
    engine->refused_in_run = refused;
    if (done == 0 && rest != 0) {
        nanosleep(&pause, NULL);
    }
}


/*
 * process_step (): do one turn of what process does, then return.  With a
 * window loop it waits for one event, handles it (a key goes through the
 * event key_filter first) and delivers the events of the core and the jobs.
 * Without one, only the jobs and the events of the core go on.  Returns true
 * when the editor goes on and false when it is about to end (the window was
 * closed).
 */
static int
prim_process_step(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int more = 1;

    if (ed->process != NULL) {
        ed->process_depth++;
        more = process_event(call->engine, ed);
        if (ed->core != NULL) {
            process_deliver(call->engine, ed, 0);
        }
        ed->process_depth--;
    } else if (ed->core != NULL) {
        ed->process_depth++;
        process_deliver(call->engine, ed, 1);
        ed->process_depth--;
    }

    return macro_return_bool(call, more != 0);
}


/*
 * clock_ms (): the milliseconds of a clock which never goes back, from an
 * unspecified start, to measure a time which passed.  An editor which has a
 * fixed time (the tests) gives that time in seconds, in milliseconds.
 */
static int
prim_clock_ms(struct macro_call *call)
{
    const struct macro_editor *ed = editor_of(call);
    struct timespec clock = { 0, 0 };

    if (ed->clock != NULL) {
        return macro_return_int(call, *ed->clock * 1000);
    }
    if (clock_gettime(CLOCK_MONOTONIC, &clock) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call,
                            clock.tv_sec * 1000 + clock.tv_nsec / 1000000);
}


/* inq_pid (): the number of the process of the editor. */
static int
prim_inq_pid(struct macro_call *call)
{
    return macro_return_int(call, conv_long(getpid()));
}


/* inq_uid (): the number of the user who runs the editor. */
static int
prim_inq_uid(struct macro_call *call)
{
    return macro_return_int(call, conv_long(getuid()));
}


/* pid_alive (pid): 1 if a process with the number exists (also one of
 * another user, which cannot be signalled), else 0. */
static int
prim_pid_alive(struct macro_call *call)
{
    int64_t number = macro_arg_int(call, 0);
    pid_t pid = conv_int(number);
    int alive;

    if (number <= 0 || number > INT_MAX) {
        return macro_return_bool(call, false);
    }
    alive = kill(pid, 0) == 0 || errno == EPERM;

    return macro_return_bool(call, alive);
}


/* string_hash (text): the 64 bit FNV-1a hash of the text as 16 lower case
 * hexadecimal digits.  It is the hash which names the files of the state
 * directory. */
static int
prim_string_hash(struct macro_call *call)
{
    char text[32];

    snprintf(text, sizeof text, "%016llx",
             statedir_hash(macro_arg_string(call, 0)));

    return macro_return_string(call, text);
}


/* file_realpath (path, whole): the name of the file with the links resolved.
 * A file which does not exist yet gets the resolved name of its directory.
 * Returns 1. */
static int
prim_file_realpath(struct macro_call *call)
{
    char whole[PATH_MAX];

    statedir_canonical(macro_arg_string(call, 0), whole, sizeof whole);
    if (macro_out_string(call, 1, whole) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* string_quote (text): the text in double quotes with the escapes of the
 * configuration files (\\ \" \n \r \t and \xHH for the other control bytes
 * and the bytes above 127), so that it is one line of ASCII. */
static int
prim_string_quote(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 0);
    size_t length = strlen(text);
    size_t size = length * 4 + 3;
    char *quoted = malloc(size);
    int rc;

    if (quoted == NULL) {
        return macro_fail(call, "out of memory");
    }
    config_quote(text, length, 1, quoted, size);
    rc = macro_return_string(call, quoted);
    free(quoted);

    return rc;
}


/* string_unquote (text, value): the reverse of string_quote.  Returns 1, or
 * 0 for a text which is not one quoted string, or which has a zero byte. */
static int
prim_string_unquote(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 0);
    const char *end = NULL;
    char *value = NULL;
    size_t length = 0;
    int rc;

    if (text[0] != '"' || config_unquote(text, &value, &length, &end) != 0) {
        macro_out_string(call, 1, "");

        return macro_return_bool(call, false);
    }
    if (end[0] != '\0' || strlen(value) != length) {
        free(value);
        macro_out_string(call, 1, "");

        return macro_return_bool(call, false);
    }
    rc = macro_out_string(call, 1, value);
    free(value);
    if (rc != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "cd", "*", prim_cd },
    { "getwd", "S", prim_getwd },
    { "exist", "s", prim_exist },
    { "file_mtime", "sII", prim_file_mtime },
    { "del", "s", prim_del },
    { "file_pattern", "s", prim_file_pattern },
    { "find_file", "*", prim_find_file },
    { "beep", "", prim_beep },
    { "date", "*", prim_date },
    { "time", "*", prim_time },
    { "clock_ms", "", prim_clock_ms },
    { "version", "*", prim_version },
    { "process", "", prim_process },
    { "process_step", "", prim_process_step },
    { "inq_pid", "", prim_inq_pid },
    { "inq_uid", "", prim_inq_uid },
    { "pid_alive", "i", prim_pid_alive },
    { "string_hash", "s", prim_string_hash },
    { "file_realpath", "sS", prim_file_realpath },
    { "string_quote", "s", prim_string_quote },
    { "string_unquote", "sS", prim_string_unquote }
};


int
macro_system_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}


void
macro_system_release(struct macro_editor *editor)
{
    if (editor->system != NULL) {
        forget_matches(editor->system);
        free(editor->system);
        editor->system = NULL;
    }
}
