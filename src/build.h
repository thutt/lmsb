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
 * The build: the command for a file type, the job which runs it, the output
 * kept as lines, and the error list which is read out of the output while
 * the job runs.  jobs.h runs the process, errors.h reads the lines; this file
 * ties them together and writes the message when the build ends.  The
 * primitives which macros use are in macro_build.c, the design is in
 * docs/BUILD-DESIGN.txt.
 *
 * The data files.  The command for each type of file is in
 * tools/compile.txt, and the form of the output of each tool is in
 * tools/NAME.fmt, found in the directories of the macro path (the first
 * directory which has tools/compile.txt wins; every NAME.fmt is used, and
 * the first directory which has a NAME wins).
 */

#ifndef BUILD_H
#define BUILD_H

#include "errors.h"
#include "jobs.h"
#include "remname.h"

#include <limits.h>
#include <stddef.h>

#define BUILD_DIRS 16
#define BUILD_RULES 64
#define BUILD_OVERRIDES 16
#define BUILD_EXTENSION 16
#define BUILD_ARGUMENT 128
#define BUILD_COMMAND 1024
#define BUILD_LINE (PATH_MAX * 5)
#define BUILD_MESSAGE (PATH_MAX * 2 + 512)

/* The modes of a build. */
#define BUILD_BACKGROUND 1
#define BUILD_WARNINGS_ONLY 2
#define BUILD_MODES 3

/* The state of the last build; the numbers are those of compile_status. */
enum build_state {
    BUILD_NONE = 0,
    BUILD_RUNNING = 1,
    BUILD_SUCCEEDED = 2,
    BUILD_FAILED = 3,
    BUILD_STOPPED = 4
};

enum build_condition {
    BUILD_ALWAYS,
    BUILD_FILE,
    BUILD_PROGRAM
};

/* One line of tools/compile.txt. */
struct build_rule {
    char extension[BUILD_EXTENSION];
    enum build_condition condition;
    char argument[BUILD_ARGUMENT];
    char command[BUILD_COMMAND];
};

/* The command to run and the directory to run it in. */
struct build_plan {
    char command[BUILD_LINE];
    char directory[PATH_MAX];
    char host[HOST_MAX];        /* Not empty: it runs on this computer. */
    char prefix[HOST_MAX + 8];  /* "/ssh:HOST:" before a remote name. */
};

/* Where the messages of the build go (is_error is not zero for an error). */
typedef void (*build_notify_fn)(void *context, int is_error, const char *text);

/* Called about every BUILD_IDLE_MS while build_wait waits for a foreground
 * build: it may draw and read keys.  A result which is not zero asks to stop
 * the build (the first request ends it, a second one kills it). */
typedef int (*build_idle_fn)(void *context);

#define BUILD_IDLE_MS 20

struct build {
    struct jobs jobs;
    struct linestore output;
    struct error_list errors;
    struct error_parser parser;
    struct build_rule rule[BUILD_RULES];
    size_t rule_count;
    struct build_rule override[BUILD_OVERRIDES];
    size_t override_count;
    char dirs[BUILD_DIRS][PATH_MAX];
    size_t dir_count;
    int loaded;
    int job;                    /* The id of the running job, or zero. */
    enum build_state state;
    int exit_status;            /* The status, or the signal when stopped. */
    int truncated;
    size_t parsed;              /* The lines of the output the parser saw. */
    size_t limit;               /* Bytes of output kept; 0 for the default. */
    char command[BUILD_LINE];
    char directory[PATH_MAX];
    build_notify_fn notify;
    void *context;
    build_idle_fn idle;
    void *idle_context;
    int user_stopped;           /* The idle function asked to stop it. */
    char answer_path[PATH_MAX * 2];     /* The remote file it is for. */
    int answer_valid;           /* The macros told which rule holds. */
    long answer_rule;           /* The number of that rule, or minus one. */
    char answer_directory[PATH_MAX];    /* Where the rule runs. */
};


/* Prepare a build.  "notify" may be NULL. */
void
build_init(struct build *build, build_notify_fn notify, void *context);


/* End the running job (if there is one) and free everything. */
void
build_free(struct build *build);


/* Set the directories where the data files are looked for (a copy); the
 * files are read again at the next use. */
void
build_set_dirs(struct build *build, char dirs[][PATH_MAX], size_t count);


/*
 * Read the data files if that has not been done.  Returns nonzero, with a
 * sentence in "message", if the table of commands is missing or a file has a
 * mistake (the rules which were good stay).
 */
int
build_load(struct build *build, char *message, size_t size);


/* Use this command for files with this extension (no dot), before the table.
 * An empty command takes the override away.  Returns nonzero if the
 * overrides are full. */
int
build_set_command(struct build *build, const char *extension,
                  const char *command);


/*
 * Find the command for a file ("path" may be NULL, then the working
 * directory is used) and the directory to run it in: the rules of the
 * extension are tried in order, and the first whose condition holds wins.
 * A "file" condition looks for the file in the directory of the file and in
 * the directories above it, and the command runs where it is found.  Returns
 * nonzero, with a sentence in "message", if there is no command.
 */
int
build_plan_for(struct build *build, const char *path, struct build_plan *plan,
               char *message, size_t size);


/*
 * The rules of the table which apply to the extension of a remote file, for
 * the macros which test their conditions on the other computer: the first
 * line is the directory of the file, then one line for each rule in the
 * order build_plan_for tries them, with the number of the rule, the kind of
 * the condition (always, file or program) and its argument, separated by
 * tabs.  Returns nonzero, with a sentence in "message", for a name which is
 * not remote.
 */
int
build_remote_rules(struct build *build, const char *path, char *text,
                   size_t size, char *message, size_t message_size);


/*
 * Keep the answer of the macros for a remote file: the number of the first
 * rule whose condition holds (minus one when none does) and the directory
 * it runs in.  build_plan_for uses it for that file, in place of a call to
 * the other computer.
 */
void
build_remote_answer(struct build *build, const char *path, long rule,
                    const char *directory);


/* The directory of a file ("path" may be NULL or empty for the working
 * directory), whole and plain.  Returns nonzero if it cannot be found. */
int
build_file_directory(const char *path, char *directory, size_t size);


/*
 * Start a build: run "command" (a line for the shell) in "directory" (NULL
 * for the working directory).  The old output and errors are dropped.  The
 * errors are read as the output comes in.  Returns nonzero, with a sentence
 * in "message", if it did not start (also when a build is running).
 */
int
build_start_remote(struct build *build, const char *line, const char *command,
                   const char *directory, const char *prefix, int modes,
                   char *message, size_t size);


int
build_start(struct build *build, const char *command, const char *directory,
            int modes, char *message, size_t size);


/* Read the output which has come in; call this from the idle loop. */
void
build_poll(struct build *build);


/* The time to wait for an event in the main loop: a few milliseconds while
 * a job runs, and -1 (for ever) when none does. */
int
build_wait_ms(const struct build *build);


/* Set the function which build_wait calls while it waits (NULL for none). */
void
build_set_idle(struct build *build, build_idle_fn idle, void *context);


/*
 * Wait until the build has ended.  With an idle function the wait is in
 * slices of BUILD_IDLE_MS; when the function asks to stop, the job is
 * stopped by its process id (a second request kills it) and the message is
 * "Build stopped.".  Without one it waits without a limit.
 */
void
build_wait(struct build *build);


/* Ask the running job to end.  Returns 1 if there was one, else 0. */
int
build_stop(struct build *build, int force);


/*
 * Run a command to its end and keep its output as lines: no build state is
 * changed and no message is given.  "limit" is the most bytes kept (0 for
 * the default).  Returns zero if the command ran, with its exit status in
 * "status" (the number of the signal plus 256 if a signal ended it), or
 * nonzero with a sentence in "message".
 */
int
build_run(const char *command, const char *directory, size_t limit,
          struct linestore *lines, int *status, char *message, size_t size);

#endif
