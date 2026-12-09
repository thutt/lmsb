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
 * Background jobs and the store of lines.  See jobs.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "jobs.h"
#include "conv.h"
#include "oserr.h"
#include "unused.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* The size of one read from a pipe. */
#define READ_SIZE 65536

/* The most reads from one job in one call of jobs_poll, so that a job which
 * writes without end cannot keep the editor from handling its keys. */
#define PUMP_READS 16

/* The most reads which collect what is left in the pipe of a job which
 * ended. */
#define DRAIN_READS 256

extern char **environ;

/* What the child tells the parent when it cannot start the program. */
enum start_stage {
    STAGE_DIRECTORY = 1,
    STAGE_PROGRAM
};

struct start_report {
    int stage;
    int error;
};

/* The things which jobs_start makes, so that one function can free them. */
struct launch {
    int out[2];
    int err[2];
    int in[2];
    int report[2];
    char **argv;
    char **env;
};


static void
free_vector(char **vector)
{
    size_t i;

    if (vector == NULL) {
        return;
    }
    for (i = 0; vector[i] != NULL; i++) {
        free(vector[i]);
    }
    free(vector);
}


/* A copy of a list of strings ended by NULL, or NULL if memory is short. */
static char **
copy_vector(const char *const *list, size_t extra)
{
    size_t count = 0;
    size_t i;
    char **copy;

    while (list != NULL && list[count] != NULL) {
        count++;
    }
    copy = calloc(count + extra + 1, sizeof *copy);
    if (copy == NULL) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        copy[i] = strdup(list[i]);
        if (copy[i] == NULL) {
            free_vector(copy);

            return NULL;
        }
    }

    return copy;
}


/* Whether the environment string "entry" sets the variable of "assignment",
 * which is NAME=value. */
static int
sets_same_variable(const char *entry, const char *assignment)
{
    size_t length = strcspn(assignment, "=");

    return strncmp(entry, assignment, length) == 0 && entry[length] == '=';
}


/* The environment of the editor, with the assignments added or replaced. */
static char **
make_environment(const char *const *extra)
{
    size_t have = 0;
    size_t add = 0;
    size_t used = 0;
    size_t i;
    size_t j;
    char **result;

    while (environ != NULL && environ[have] != NULL) {
        have++;
    }
    while (extra != NULL && extra[add] != NULL) {
        add++;
    }
    result = calloc(have + add + 1, sizeof *result);
    if (result == NULL) {
        return NULL;
    }
    for (i = 0; i < have; i++) {
        int replaced = 0;

        for (j = 0; j < add; j++) {
            if (sets_same_variable(environ[i], extra[j]) != 0) {
                replaced = 1;
            }
        }
        if (replaced == 0) {
            result[used] = strdup(environ[i]);
            if (result[used] == NULL) {
                free_vector(result);

                return NULL;
            }
            used++;
        }
    }
    for (j = 0; j < add; j++) {
        result[used] = strdup(extra[j]);
        if (result[used] == NULL) {
            free_vector(result);

            return NULL;
        }
        used++;
    }

    return result;
}


/* Make a descriptor at least 3, so that it is never one of the standard
 * ones; the copy does not stay open in a program which is started. */
static int
raise_descriptor(int fd)
{
    int moved;

    if (fd >= 3) {
        return fd;
    }
    moved = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    close(fd);

    return moved;
}


static void
close_descriptor(int *fd)
{
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}


static void
launch_init(struct launch *launch)
{
    launch->out[0] = -1;
    launch->out[1] = -1;
    launch->err[0] = -1;
    launch->err[1] = -1;
    launch->in[0] = -1;
    launch->in[1] = -1;
    launch->report[0] = -1;
    launch->report[1] = -1;
    launch->argv = NULL;
    launch->env = NULL;
}


static void
launch_release(struct launch *launch)
{
    close_descriptor(&launch->out[0]);
    close_descriptor(&launch->out[1]);
    close_descriptor(&launch->err[0]);
    close_descriptor(&launch->err[1]);
    close_descriptor(&launch->in[0]);
    close_descriptor(&launch->in[1]);
    close_descriptor(&launch->report[0]);
    close_descriptor(&launch->report[1]);
    free_vector(launch->argv);
    free_vector(launch->env);
    launch->argv = NULL;
    launch->env = NULL;
}


/* Make a pipe whose two descriptors are close-on-exec and above 2.  There
 * are no threads, so nothing can start a program between the two calls. */
static int
make_pipe(int fds[2])
{
    if (pipe(fds) != 0) {
        fds[0] = -1;
        fds[1] = -1;

        return 1;
    }
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    fds[0] = raise_descriptor(fds[0]);
    fds[1] = raise_descriptor(fds[1]);
    if (fds[0] < 0 || fds[1] < 0) {
        close_descriptor(&fds[0]);
        close_descriptor(&fds[1]);

        return 1;
    }

    return 0;
}


/* Tell the parent what failed, and end (this runs in the child). */
static void
child_fail(int report_fd, enum start_stage stage)
{
    struct start_report report;
    ssize_t written;

    report.stage = conv_int(stage);
    report.error = errno;
    written = write(report_fd, &report, sizeof report);
    LMSB_UNUSED(written);
    _exit(127);
}


/* The child, between fork and exec.  It never returns. */
static void
child_run(const struct job_spec *spec, struct launch *launch)
{
    sigset_t none;
    int null_fd;

    setpgid(0, 0);
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    signal(SIGPIPE, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);
    if (launch->in[0] >= 0) {
        dup2(launch->in[0], 0);
    } else {
        null_fd = open("/dev/null", O_RDONLY);
        if (null_fd >= 0) {
            dup2(null_fd, 0);
        }
    }
    dup2(launch->out[1], 1);
    if (launch->err[1] >= 0) {
        dup2(launch->err[1], 2);
    } else {
        dup2(launch->out[1], 2);
    }
    if (spec->directory != NULL && chdir(spec->directory) != 0) {
        child_fail(launch->report[1], STAGE_DIRECTORY);
    }
    environ = launch->env;
    if (spec->argv != NULL) {
        execvp(launch->argv[0], launch->argv);
    } else {
        execv("/bin/sh", launch->argv);
    }
    child_fail(launch->report[1], STAGE_PROGRAM);
}


static struct job *
free_slot(struct jobs *jobs)
{
    size_t i;

    for (i = 0; i < JOBS_MAX; i++) {
        if (jobs->table[i].id == 0) {
            return &jobs->table[i];
        }
    }

    return NULL;
}


/* The wait for the child which told us that it could not start. */
static void
wait_for(pid_t pid)
{
    int status;

    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}


/* Write the sentence for a start which failed. */
static void
describe_failure(const struct job_spec *spec, const struct start_report *report,
                 char *error, size_t size)
{
    const char *program = spec->argv != NULL ? spec->argv[0] : "/bin/sh";

    if (report->stage == STAGE_DIRECTORY) {
        snprintf(error, size, "Cannot change to the directory %s: %s.",
                 spec->directory, strerror(report->error));
    } else {
        snprintf(error, size, "Cannot run %s: %s.", program,
                 strerror(report->error));
    }
}


void
jobs_init(struct jobs *jobs)
{
    struct sigaction action;
    size_t i;

    memset(jobs, 0, sizeof *jobs);
    for (i = 0; i < JOBS_MAX; i++) {
        jobs->table[i].fd = -1;
        jobs->table[i].error_fd = -1;
        jobs->table[i].input_fd = -1;
    }
    jobs->next_id = 1;
    if (sigaction(SIGCHLD, NULL, &action) == 0 &&
        action.sa_handler == SIG_IGN) {
        action.sa_handler = SIG_DFL;
        sigaction(SIGCHLD, &action, NULL);
    }
}


int
jobs_start(struct jobs *jobs, const struct job_spec *spec, char *error,
           size_t size)
{
    struct launch launch;
    struct job *slot;
    struct start_report report;
    ssize_t got;
    pid_t pid;
    const char *shell_vector[4];

    error[0] = '\0';
    if ((spec->argv == NULL || spec->argv[0] == NULL) &&
        (spec->shell == NULL || spec->shell[0] == '\0')) {
        snprintf(error, size, "There is no command to run.");

        return 0;
    }
    slot = free_slot(jobs);
    if (slot == NULL) {
        snprintf(error, size, "Too many jobs are running.");

        return 0;
    }
    launch_init(&launch);
    if (spec->argv != NULL) {
        launch.argv = copy_vector(spec->argv, 0);
    } else {
        shell_vector[0] = "sh";
        shell_vector[1] = "-c";
        shell_vector[2] = spec->shell;
        shell_vector[3] = NULL;
        launch.argv = copy_vector(shell_vector, 0);
    }
    launch.env = make_environment(spec->env);
    errno = 0;
    if (launch.argv == NULL || launch.env == NULL ||
        make_pipe(launch.out) != 0 || make_pipe(launch.report) != 0 ||
        (spec->error_output != NULL && make_pipe(launch.err) != 0) ||
        (spec->input != 0 && make_pipe(launch.in) != 0)) {
        snprintf(error, size, "Cannot start a job: %s.",
                 errno != 0 ? strerror(errno) : "out of memory");
        launch_release(&launch);

        return 0;
    }
    fflush(NULL);
    pid = fork();
    if (pid < 0) {
        snprintf(error, size, "Cannot start a job: %s.", strerror(errno));
        launch_release(&launch);

        return 0;
    }
    if (pid == 0) {
        child_run(spec, &launch);
        _exit(127);
    }
    setpgid(pid, pid);
    close_descriptor(&launch.out[1]);
    close_descriptor(&launch.err[1]);
    close_descriptor(&launch.in[0]);
    close_descriptor(&launch.report[1]);
    do {
        got = read(launch.report[0], &report, sizeof report);
    } while (got < 0 && errno == EINTR);
    if (got != 0) {
        if (got == sizeof report) {
            describe_failure(spec, &report, error, size);
        } else {
            snprintf(error, size, "Cannot start a job.");
        }
        wait_for(pid);
        launch_release(&launch);

        return 0;
    }
    fcntl(launch.out[0], F_SETFL, O_NONBLOCK);
    if (launch.err[0] >= 0) {
        fcntl(launch.err[0], F_SETFL, O_NONBLOCK);
    }
    if (launch.in[1] >= 0) {
        fcntl(launch.in[1], F_SETFL, O_NONBLOCK);
    }
    slot->id = jobs->next_id;
    jobs->next_id++;
    slot->pid = pid;
    slot->fd = launch.out[0];
    launch.out[0] = -1;
    slot->error_fd = launch.err[0];
    launch.err[0] = -1;
    slot->input_fd = launch.in[1];
    launch.in[1] = -1;
    slot->bytes = 0;
    slot->error_bytes = 0;
    slot->limit = spec->limit != 0 ? spec->limit : JOBS_DEFAULT_LIMIT;
    slot->truncated = 0;
    slot->output = spec->output;
    slot->error_output = spec->error_output;
    slot->done = spec->done;
    slot->context = spec->context;
    launch_release(&launch);

    return slot->id;
}


/* Give a piece of output to the callback, within the limit.  Returns 1 if
 * the callback was called. */
static size_t
deliver(struct job *job, const char *data, size_t length)
{
    size_t room = job->bytes < job->limit ? job->limit - job->bytes : 0;
    size_t take = length < room ? length : room;

    if (take < length) {
        job->truncated = 1;
    }
    if (take == 0) {
        return 0;
    }
    job->bytes += take;
    if (job->output == NULL) {
        return 0;
    }
    job->output(job->context, job->id, data, take);

    return 1;
}


/* Give a piece of the error output to its callback, within the limit.
 * Returns 1 if the callback was called. */
static size_t
deliver_error(struct job *job, const char *data, size_t length)
{
    size_t room = job->error_bytes < job->limit ?
        job->limit - job->error_bytes : 0;
    size_t take = length < room ? length : room;

    if (take == 0) {
        return 0;
    }
    job->error_bytes += take;
    job->error_output(job->context, job->id, data, take);

    return 1;
}


/* Read what is in a pipe of the job (the output, or with "is_error" the
 * error output), in at most "reads" reads.  Returns the number of pieces
 * which were delivered. */
static size_t
pump_pipe(struct job *job, int *fd, int is_error, size_t reads)
{
    char data[READ_SIZE];
    size_t pieces = 0;

    while (reads > 0 && *fd >= 0) {
        ssize_t got = read(*fd, data, sizeof data);

        reads--;
        if (got > 0 && is_error != 0) {
            pieces += deliver_error(job, data, conv_size(got));
        } else if (got > 0) {
            pieces += deliver(job, data, conv_size(got));
        } else if (got == 0) {
            close_descriptor(fd);
        } else if (oserr_would_block(errno) != 0) {
            break;
        } else if (errno != EINTR) {
            close_descriptor(fd);
        }
    }

    return pieces;
}


/* Read what is in the pipes of the job, in at most "reads" reads of each.
 * Returns the number of pieces which were delivered. */
static size_t
pump(struct job *job, size_t reads)
{
    size_t pieces = pump_pipe(job, &job->fd, 0, reads);

    pieces += pump_pipe(job, &job->error_fd, 1, reads);

    return pieces;
}


/*
 * Look at one job: read what is in its pipe, and if its process has ended,
 * collect the rest of the output, free the slot and call the done callback.
 * The process is looked at first: once it has ended nothing more can be
 * written, so what is read afterwards is all there is.  Returns the number of
 * callbacks which were called.
 */
static size_t
service(struct job *job)
{
    struct job_result result;
    jobs_done_fn done;
    void *context;
    size_t events;
    int id;
    int status = 0;
    pid_t got;

    got = waitpid(job->pid, &status, WNOHANG);
    if (got == 0 || (got < 0 && errno == EINTR)) {
        return pump(job, PUMP_READS);
    }
    events = pump(job, DRAIN_READS);
    memset(&result, 0, sizeof result);
    if (got < 0) {
        result.status = 255;
    } else if (WIFSIGNALED(status)) {
        result.signaled = 1;
        result.status = WTERMSIG(status);
    } else {
        result.status = WEXITSTATUS(status);
    }
    result.truncated = job->truncated;
    result.bytes = job->bytes;
    done = job->done;
    context = job->context;
    id = job->id;
    close_descriptor(&job->fd);
    close_descriptor(&job->error_fd);
    close_descriptor(&job->input_fd);
    job->id = 0;
    job->pid = 0;
    if (done != NULL) {
        done(context, id, &result);
        events++;
    }

    return events;
}


size_t
jobs_poll(struct jobs *jobs, int timeout_ms)
{
    struct pollfd fds[JOBS_MAX * 2];
    size_t count = 0;
    size_t events = 0;
    size_t i;
    int slice = timeout_ms;

    if (jobs_active(jobs) == 0) {
        return 0;
    }
    for (i = 0; i < JOBS_MAX; i++) {
        if (jobs->table[i].id != 0 && jobs->table[i].fd >= 0) {
            fds[count].fd = jobs->table[i].fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            count++;
        }
        if (jobs->table[i].id != 0 && jobs->table[i].error_fd >= 0) {
            fds[count].fd = jobs->table[i].error_fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            count++;
        }
    }
    if (slice < 0 || slice > JOBS_SLICE_MS) {
        slice = JOBS_SLICE_MS;
    }
    if (slice > 0) {
        poll(fds, count, slice);
    }
    for (i = 0; i < JOBS_MAX; i++) {
        struct job *job = &jobs->table[i];

        if (job->id != 0) {
            events += service(job);
        }
    }

    return events;
}


size_t
jobs_active(const struct jobs *jobs)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < JOBS_MAX; i++) {
        if (jobs->table[i].id != 0) {
            count++;
        }
    }

    return count;
}


static const struct job *
find_job(const struct jobs *jobs, int id)
{
    size_t i;

    for (i = 0; i < JOBS_MAX; i++) {
        if (id > 0 && jobs->table[i].id == id) {
            return &jobs->table[i];
        }
    }

    return NULL;
}


pid_t
jobs_pid(const struct jobs *jobs, int id)
{
    const struct job *job = find_job(jobs, id);

    return job != NULL ? job->pid : 0;
}


int
jobs_input_fd(const struct jobs *jobs, int id)
{
    const struct job *job = find_job(jobs, id);

    return job != NULL ? job->input_fd : -1;
}


void
jobs_close_input(struct jobs *jobs, int id)
{
    size_t i;

    for (i = 0; i < JOBS_MAX; i++) {
        if (id > 0 && jobs->table[i].id == id) {
            close_descriptor(&jobs->table[i].input_fd);
        }
    }
}


int
jobs_stop(struct jobs *jobs, int id, int force)
{
    const struct job *job = find_job(jobs, id);
    int signal_number = force != 0 ? SIGKILL : SIGTERM;

    /* The process has not been reaped, so its id is still its own.  Ids
     * below 2 are never signalled: zero and one reach far more than a job. */
    if (job == NULL || job->pid < 2) {
        return 1;
    }
    kill(-job->pid, signal_number);
    kill(job->pid, signal_number);

    return 0;
}


void
jobs_free(struct jobs *jobs)
{
    size_t i;

    for (i = 0; i < JOBS_MAX; i++) {
        struct job *job = &jobs->table[i];

        if (job->id != 0) {
            if (job->pid >= 2) {
                kill(-job->pid, SIGKILL);
                kill(job->pid, SIGKILL);
                wait_for(job->pid);
            }
            close_descriptor(&job->fd);
            close_descriptor(&job->error_fd);
            close_descriptor(&job->input_fd);
            job->id = 0;
            job->pid = 0;
        }
    }
}


/* The store of lines. */

void
lines_init(struct linestore *store)
{
    memset(store, 0, sizeof *store);
}


void
lines_clear(struct linestore *store)
{
    size_t i;

    for (i = 0; i < store->count; i++) {
        free(store->line[i]);
    }
    store->count = 0;
    store->partial_length = 0;
    if (store->partial != NULL) {
        store->partial[0] = '\0';
    }
}


void
lines_free(struct linestore *store)
{
    lines_clear(store);
    free(store->line);
    free(store->partial);
    lines_init(store);
}


/* Add the partial line to the lines.  Returns nonzero if memory is short. */
static int
push_partial(struct linestore *store)
{
    char *text;

    if (store->count == store->capacity) {
        size_t capacity = store->capacity != 0 ? store->capacity * 2 : 64;
        char **grown = realloc(store->line, capacity * sizeof *grown);

        if (grown == NULL) {
            return 1;
        }
        store->line = grown;
        store->capacity = capacity;
    }
    text = malloc(store->partial_length + 1);
    if (text == NULL) {
        return 1;
    }
    memcpy(text, store->partial, store->partial_length);
    text[store->partial_length] = '\0';
    store->line[store->count] = text;
    store->count++;
    store->partial_length = 0;

    return 0;
}


/* Append bytes to the partial line (zero bytes become question marks).
 * Returns nonzero if memory is short. */
static int
append_partial(struct linestore *store, const char *data, size_t length)
{
    size_t need = store->partial_length + length + 1;
    size_t i;

    if (need > store->partial_capacity) {
        size_t capacity = store->partial_capacity != 0 ?
            store->partial_capacity : 256;
        char *grown;

        while (capacity < need) {
            capacity *= 2;
        }
        grown = realloc(store->partial, capacity);
        if (grown == NULL) {
            return 1;
        }
        store->partial = grown;
        store->partial_capacity = capacity;
    }
    for (i = 0; i < length; i++) {
        store->partial[store->partial_length + i] =
            data[i] == '\0' ? '?' : data[i];
    }
    store->partial_length += length;
    store->partial[store->partial_length] = '\0';

    return 0;
}


long
lines_feed(struct linestore *store, const char *data, size_t length)
{
    long added = 0;

    while (length > 0) {
        size_t piece = 0;

        while (piece < length && data[piece] != '\n') {
            piece++;
        }
        if (append_partial(store, data, piece) != 0) {
            return -1;
        }
        if (piece == length) {
            break;
        }
        if (store->partial_length > 0 &&
            store->partial[store->partial_length - 1] == '\r') {
            store->partial_length--;
        }
        if (push_partial(store) != 0) {
            return -1;
        }
        added++;
        data += piece + 1;
        length -= piece + 1;
    }

    return added;
}


long
lines_finish(struct linestore *store)
{
    if (store->partial_length == 0) {
        return 0;
    }
    if (push_partial(store) != 0) {
        return -1;
    }

    return 1;
}


const char *
lines_get(const struct linestore *store, size_t index)
{
    return index < store->count ? store->line[index] : NULL;
}
