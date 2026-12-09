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
 * Background jobs: a process whose output is captured through a pipe while
 * the editor goes on.  A job is started with jobs_start, and jobs_poll
 * (called from the idle loop of main.c) reads what the jobs wrote, hands it
 * in pieces to a callback, reaps the jobs which ended and reports their exit
 * status.  There are no threads and no signal handlers: jobs_poll uses
 * poll(2) and waitpid(2) with WNOHANG, so nothing runs behind the back of the
 * editor.  The design is in docs/BUILD-DESIGN.txt.
 *
 * Every job runs in a process group of its own, so that a job and everything
 * it started can be stopped together.  A job is stopped by its process id
 * only (jobs_stop), and never by name.  The standard input of a job is
 * /dev/null, and its standard output and standard error are the same pipe,
 * unless the job asks for its error output apart (error_output below).
 *
 * Also here: a small text store (struct linestore), a plain struct of lines
 * which collects the pieces of output and which a buffer can show later.
 */

#ifndef JOBS_H
#define JOBS_H

#include <stddef.h>
#include <sys/types.h>

/* The most jobs at a time. */
#define JOBS_MAX 16

/* The default limit of the captured bytes of one job. */
#define JOBS_DEFAULT_LIMIT 16777216

/* The longest wait of one call of jobs_poll, in milliseconds. */
#define JOBS_SLICE_MS 25

/* What is known when a job has ended. */
struct job_result {
    int signaled;       /* Not zero if a signal ended the job. */
    int status;         /* The exit status, or the number of the signal. */
    int truncated;      /* Not zero if output beyond the limit was dropped. */
    size_t bytes;       /* The bytes which were delivered. */
};

/* New output of a job: a piece of bytes, which may end anywhere. */
typedef void (*jobs_output_fn)(void *context, int id, const char *data,
                               size_t length);

/* A job has ended (called once, after the last piece of output). */
typedef void (*jobs_done_fn)(void *context, int id,
                             const struct job_result *result);

/*
 * What to start.  Either "argv" (a list of strings ended by NULL; the
 * program is looked for in PATH) or "shell" (a line for /bin/sh -c) is
 * given.  "directory" is the working directory (NULL keeps the current one).
 * "env" is a list of "NAME=value" strings ended by NULL, which are added to
 * the environment of the editor and replace a variable of the same name (NULL
 * adds nothing).  "limit" is the most bytes of output which are delivered
 * (zero means JOBS_DEFAULT_LIMIT); the rest is read and dropped, so that the
 * job is never blocked by a full pipe.  The callbacks may be NULL.  When
 * "error_output" is not NULL, the standard error of the job is a pipe of its
 * own and its pieces go to that callback, so that they are not mixed into the
 * text which "output" receives; the bytes of the error output do not count
 * for the limit, and at most "limit" of them are delivered.
 */
struct job_spec {
    const char *const *argv;
    const char *shell;
    const char *directory;
    const char *const *env;
    size_t limit;
    jobs_output_fn output;
    jobs_output_fn error_output;
    jobs_done_fn done;
    void *context;
    int input;      /* Not zero: standard input is a pipe (jobs_input_fd). */
};

struct job {
    int id;             /* Zero for a free slot. */
    pid_t pid;
    int fd;             /* The read end of the pipe, or -1 after the end. */
    int error_fd;       /* The read end of the error pipe, or -1. */
    int input_fd;       /* The write end of the input pipe, or -1. */
    size_t bytes;
    size_t error_bytes;
    size_t limit;
    int truncated;
    jobs_output_fn output;
    jobs_output_fn error_output;
    jobs_done_fn done;
    void *context;
};

struct jobs {
    struct job table[JOBS_MAX];
    int next_id;
};


/* Prepare the table.  A SIGCHLD which is ignored is set back to the default,
 * because an ignored one makes waitpid unable to report the status. */
void
jobs_init(struct jobs *jobs);


/*
 * Start a job.  Returns its id (a positive number), or zero with a sentence
 * in "error" if it could not start: no room, no pipe, a directory which does
 * not exist, a program which is not there.
 */
int
jobs_start(struct jobs *jobs, const struct job_spec *spec, char *error,
           size_t size);


/*
 * Read the output of the jobs which has come in, reap the jobs which ended
 * and call the callbacks.  Waits at most "timeout_ms" milliseconds (at most
 * JOBS_SLICE_MS, whatever is given, and not at all for zero or when no job
 * is running) for output.  Returns how many callbacks were called.
 */
size_t
jobs_poll(struct jobs *jobs, int timeout_ms);


/*
 * The write end of the standard input of a job which was started with
 * "input" set (non blocking), or -1 if there is none or it was closed.  The
 * caller writes to it itself; jobs_close_input closes it.  Writing to a job
 * which has ended raises SIGPIPE unless the caller ignores that signal.
 */
int
jobs_input_fd(const struct jobs *jobs, int id);


/* Close the standard input of a job (the job sees the end of its input). */
void
jobs_close_input(struct jobs *jobs, int id);


/* The number of jobs which have not ended. */
size_t
jobs_active(const struct jobs *jobs);


/* The process id of a job, or zero if there is no such job. */
pid_t
jobs_pid(const struct jobs *jobs, int id);


/*
 * Ask a job to end: SIGTERM, or SIGKILL when "force" is not zero, sent to
 * the process group of the job by the id of its process.  The job ends (and
 * its done callback runs) in a later jobs_poll.  Returns zero, or nonzero if
 * there is no such job.
 */
int
jobs_stop(struct jobs *jobs, int id, int force);


/* End every job (SIGKILL), wait for each process, and close the pipes.  No
 * callback is called.  Safe to call twice. */
void
jobs_free(struct jobs *jobs);


/*
 * A store of lines: the text of the output, split at line ends.  The bytes
 * are kept as they come (UTF-8 or not), except that a zero byte becomes a
 * question mark, so that every line is a C string, and that a carriage
 * return in front of a line feed is dropped.  The text after the last line
 * feed is kept apart as a partial line until more text or lines_finish
 * completes it.
 */
struct linestore {
    char **line;
    size_t count;
    size_t capacity;
    char *partial;
    size_t partial_length;
    size_t partial_capacity;
};


void
lines_init(struct linestore *store);


void
lines_free(struct linestore *store);


/* Remove every line and the partial line. */
void
lines_clear(struct linestore *store);


/* Add bytes.  Returns the number of lines which were completed by them, or
 * -1 if memory is short. */
long
lines_feed(struct linestore *store, const char *data, size_t length);


/* Make the partial line, if there is one, a line.  Returns the number of
 * lines added (0 or 1), or -1 if memory is short. */
long
lines_finish(struct linestore *store);


/* Line "index" from zero, or NULL when there is no such line. */
const char *
lines_get(const struct linestore *store, size_t index);

#endif
