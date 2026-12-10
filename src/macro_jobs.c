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
 * The jobs of the macros: processes which a macro starts with job_start, with
 * input which it writes and output which reaches its commands as events.  See
 * docs/MACRO-REDESIGN.txt section 4.  The processes are those of jobs.c; at
 * most MJOB_RUNNING run at a time, the others wait here in the order of the
 * start.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"
#include "macro_edit.h"
#include "unused.h"

#include <errno.h>
#include <inttypes.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>


static char *
copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }

    return copy;
}


/* The jobs. */

static struct core_job *
find_job(struct macro_core *core, int64_t id)
{
    size_t i;

    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        if (core->job[i].id != 0 && core->job[i].id == id) {
            return &core->job[i];
        }
    }

    return NULL;
}


static void
free_vector(char **vector, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(vector[i]);
    }
    free(vector);
}


/* Free what a job holds, and leave the slot free. */
static void
job_release(struct core_job *job)
{
    size_t i;

    free(job->module);
    for (i = 0; i < 3; i++) {
        free(job->handler[i]);
    }
    free_vector(job->argv, job->argc);
    free_vector(job->env, job->envc);
    free(job->directory);
    macro_value_clear(&job->tag);
    free(job->input);
    free(job->input_file);
    if (job->file_fd >= 0) {
        close(job->file_fd);
    }
    free(job->partial[0]);
    free(job->partial[1]);
    memset(job, 0, sizeof *job);
    job->file_fd = -1;
}


/* Forget what an ended job holds but keep its id and state for job_state. */
static void
job_finish(struct core_job *job)
{
    int id = job->id;
    struct macro_core *core = job->core;

    job_release(job);
    job->id = id;
    job->core = core;
    job->state = MJOB_ENDED;
}


/* A slot for a new job, or NULL when MJOB_TOTAL jobs are active. */
static struct core_job *
job_slot(struct macro_core *core)
{
    size_t total = sizeof core->job / sizeof core->job[0];
    size_t active = 0;
    struct core_job *oldest = NULL;
    size_t i;

    for (i = 0; i < total; i++) {
        struct core_job *job = &core->job[i];

        if (job->id == 0) {
            job->file_fd = -1;

            return job;
        }
        if (job->state == MJOB_ENDED) {
            if (oldest == NULL || job->id < oldest->id) {
                oldest = job;
            }
        } else {
            active++;
        }
    }
    if (active >= MJOB_TOTAL || oldest == NULL) {
        return NULL;
    }
    job_release(oldest);
    oldest->file_fd = -1;

    return oldest;
}


static size_t
running_count(const struct macro_core *core)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        if (core->job[i].id != 0 && core->job[i].state == MJOB_RUNNING_NOW) {
            count++;
        }
    }

    return count;
}


/* Queue the event of a handler (index 0 output, 1 error, 2 end). */
static void
job_event(struct core_job *job, size_t which, const struct macro_value *args,
          size_t count)
{
    struct macro_value all[CORE_EVENT_ARGS];
    size_t i;

    if (job->handler[which] == NULL || count >= CORE_EVENT_ARGS) {
        return;
    }
    memset(all, 0, sizeof all);
    for (i = 0; i < count; i++) {
        if (macro_value_copy(&all[i], &args[i]) != 0) {
            count = i;
            goto done;
        }
    }
    if (job->has_tag != 0) {
        if (macro_value_copy(&all[count], &job->tag) != 0) {
            goto done;
        }
        count++;
    }
    macro_core_queue(job->core, job->module, job->handler[which], all,
                     count);
done:
    for (i = 0; i < CORE_EVENT_ARGS; i++) {
        macro_value_clear(&all[i]);
    }
}


static void
job_text_event(struct core_job *job, size_t which, const char *data,
               size_t length)
{
    struct macro_value args[2];

    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], job->id);
    if ((job->flags & JOB_HEX) != 0 && which == 0) {
        char *hex = core_hex_encode(data, length);

        if (hex == NULL || macro_value_set_string(&args[1], hex) != 0) {
            free(hex);

            return;
        }
        free(hex);
    } else if (core_text_value(&args[1], data, length) != 0) {
        return;
    }
    job_event(job, which, args, 2);
    macro_value_clear(&args[1]);
}


/* Give a piece of output: whole, or by lines with the last one kept. */
static void
job_output(struct core_job *job, size_t which, const char *data,
           size_t length)
{
    size_t start = 0;
    size_t i;

    if ((job->flags & JOB_LINES) == 0 ||
        ((job->flags & JOB_HEX) != 0 && which == 0)) {
        job_text_event(job, which, data, length);

        return;
    }
    for (i = 0; i < length; i++) {
        if (data[i] == '\n') {
            size_t line = i - start;

            if (job->partial_length[which] != 0) {
                size_t have = job->partial_length[which];
                char *whole = malloc(have + line + 1);

                if (whole != NULL) {
                    memcpy(whole, job->partial[which], have);
                    memcpy(whole + have, data + start, line);
                    if (have + line > 0 && whole[have + line - 1] == '\r') {
                        line--;
                    }
                    job_text_event(job, which, whole, have + line);
                    free(whole);
                }
                job->partial_length[which] = 0;
            } else {
                if (line > 0 && data[start + line - 1] == '\r') {
                    line--;
                }
                job_text_event(job, which, data + start, line);
            }
            start = i + 1;
        }
    }
    if (start < length) {
        size_t rest = length - start;
        size_t need = job->partial_length[which] + rest;

        if (need > job->partial_capacity[which]) {
            char *bigger = realloc(job->partial[which], need + 256);

            if (bigger == NULL) {
                return;
            }
            job->partial[which] = bigger;
            job->partial_capacity[which] = need + 256;
        }
        memcpy(job->partial[which] + job->partial_length[which],
               data + start, rest);
        job->partial_length[which] = need;
    }
}


static void
on_output(void *context, int id, const char *data, size_t length)
{
    struct core_job *job = context;

    LMSB_UNUSED(id);
    job_output(job, 0, data, length);
}


static void
on_error(void *context, int id, const char *data, size_t length)
{
    struct core_job *job = context;

    LMSB_UNUSED(id);
    job_output(job, 1, data, length);
}


static void
on_done(void *context, int id, const struct job_result *result)
{
    struct core_job *job = context;
    struct macro_value args[4];
    size_t which;

    LMSB_UNUSED(id);
    for (which = 0; which < 2; which++) {
        if (job->partial_length[which] != 0) {
            job_text_event(job, which, job->partial[which],
                           job->partial_length[which]);
            job->partial_length[which] = 0;
        }
    }
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], job->id);
    macro_value_set_int(&args[1], result->status);
    macro_value_set_int(&args[2], result->signaled != 0);
    macro_value_set_int(&args[3], result->truncated != 0);
    job_event(job, 2, args, 4);
    job_finish(job);
}


/* Queue the end of a job which could not start. */
static void
job_failed(struct core_job *job, const char *message, int status)
{
    struct macro_value args[4];

    if (job->quiet != 0) {
        macro_core_set_error(job->core, "%s", message != NULL ? message :
                             "The job could not start.");
        job_release(job);

        return;
    }

    if (message != NULL) {
        struct macro_value text[2];

        memset(text, 0, sizeof text);
        macro_value_set_int(&text[0], job->id);
        if (macro_value_set_string(&text[1], message) == 0) {
            job_event(job, job->handler[1] != NULL ? 1 : 0, text, 2);
        }
        macro_value_clear(&text[1]);
    }
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], job->id);
    macro_value_set_int(&args[1], status);
    macro_value_set_int(&args[2], 0);
    macro_value_set_int(&args[3], 0);
    job_event(job, 2, args, 4);
    job_finish(job);
}


/* Write the queued input of a running job as far as the pipe takes it. */
static void
job_flush(struct macro_core *core, struct core_job *job)
{
    int fd;

    if (job->state != MJOB_RUNNING_NOW || job->input_closed != 0) {
        return;
    }
    fd = jobs_input_fd(&core->jobs, job->run_id);
    if (fd < 0) {
        return;
    }
    for (;;) {
        if (job->input_off >= job->input_length) {
            job->input_off = 0;
            job->input_length = 0;
            if (job->file_fd >= 0) {
                char block[MJOB_CHUNK];
                ssize_t got = read(job->file_fd, block, sizeof block);

                if (got > 0) {
                    if (job->input_capacity < conv_size(got)) {
                        char *bigger = realloc(job->input, conv_size(got));

                        if (bigger == NULL) {
                            return;
                        }
                        job->input = bigger;
                        job->input_capacity = conv_size(got);
                    }
                    memcpy(job->input, block, conv_size(got));
                    job->input_length = conv_size(got);
                    continue;
                }
                close(job->file_fd);
                job->file_fd = -1;
            }
            if (job->close_input != 0) {
                jobs_close_input(&core->jobs, job->run_id);
                job->input_closed = 1;
            }

            return;
        }
        {
            ssize_t put = write(fd, job->input + job->input_off,
                                job->input_length - job->input_off);

            if (put > 0) {
                job->input_off += conv_size(put);
            } else if (put < 0 && errno == EINTR) {
                continue;
            } else if (put < 0 && errno == EPIPE) {
                jobs_close_input(&core->jobs, job->run_id);
                job->input_closed = 1;
                job->input_length = 0;
                job->input_off = 0;

                return;
            } else {
                return;
            }
        }
    }
}


/* Start a job which waits.  Returns nonzero if it could not start (its end
 * has been queued and the slot is finished). */
static int
job_launch(struct macro_core *core, struct core_job *job)
{
    struct job_spec spec;
    char message[256];
    const char **argv;
    const char **env;
    const char *shell = NULL;
    size_t i;
    int id;

    if ((job->flags & JOB_INPUT_FILE) != 0 && job->input_file != NULL) {
        job->file_fd = open(job->input_file, O_RDONLY);
        if (job->file_fd < 0) {
            snprintf(message, sizeof message, "Cannot read %s: %s.",
                     job->input_file, strerror(errno));
            job_failed(job, message, 126);

            return 1;
        }
    }
    argv = calloc(job->argc + 1, sizeof *argv);
    env = calloc(job->envc + 1, sizeof *env);
    if (argv == NULL || env == NULL) {
        free(argv);
        free(env);
        job_failed(job, "Out of memory.", 127);

        return 1;
    }
    for (i = 0; i < job->argc; i++) {
        argv[i] = job->argv[i];
    }
    for (i = 0; i < job->envc; i++) {
        env[i] = job->env[i];
    }
    memset(&spec, 0, sizeof spec);
    if ((job->flags & JOB_SHELL) != 0) {
        shell = job->argv[0];
    } else {
        spec.argv = argv;
    }
    spec.shell = shell;
    spec.directory = job->directory != NULL && job->directory[0] != '\0' ?
        job->directory : NULL;
    spec.env = env;
    spec.limit = job->limit;
    spec.output = on_output;
    spec.error_output = job->handler[1] != NULL ? on_error : NULL;
    spec.done = on_done;
    spec.context = job;
    spec.input = (job->flags & JOB_NO_INPUT_PIPE) == 0;
    id = jobs_start(&core->jobs, &spec, message, sizeof message);
    free(argv);
    free(env);
    if (id == 0) {
        job_failed(job, message, 127);

        return 1;
    }
    job->run_id = id;
    job->state = MJOB_RUNNING_NOW;
    job_flush(core, job);

    return 0;
}


/* Start the jobs which wait while there is room. */
static void
start_waiting(struct macro_core *core)
{
    size_t total = sizeof core->job / sizeof core->job[0];

    while (running_count(core) < MJOB_RUNNING) {
        struct core_job *next = NULL;
        size_t i;

        for (i = 0; i < total; i++) {
            struct core_job *job = &core->job[i];

            if (job->id != 0 && job->state == MJOB_WAITING &&
                (next == NULL || job->id < next->id)) {
                next = job;
            }
        }
        if (next == NULL) {
            return;
        }
        job_launch(core, next);
    }
}


size_t
macro_jobs_poll(struct macro_core *core)
{
    size_t before = core->queue_count;
    size_t i;

    if (core->jobs_started == 0) {
        return 0;
    }
    start_waiting(core);
    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        if (core->job[i].id != 0 &&
            core->job[i].state == MJOB_RUNNING_NOW) {
            job_flush(core, &core->job[i]);
        }
    }
    if (macro_core_has_room(core) != 0) {
        jobs_poll(&core->jobs, 0);
    }
    start_waiting(core);

    return core->queue_count > before ? core->queue_count - before : 0;
}


/* A daemon is read, but not as often as a job which somebody waits for. */
#define DAEMON_POLL_MS 100


int
macro_jobs_wait_ms(const struct macro_core *core)
{
    size_t i;
    int wait = -1;

    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        if (core->job[i].id != 0 && core->job[i].state != MJOB_ENDED) {
            if ((core->job[i].flags & JOB_DAEMON) == 0) {
                return 20;
            }
            wait = DAEMON_POLL_MS;
        }
    }

    return wait;
}


int
macro_jobs_busy(const struct macro_core *core)
{
    size_t i;
    int busy = 0;

    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        if (core->job[i].id != 0 && core->job[i].state != MJOB_ENDED &&
            (core->job[i].flags & JOB_DAEMON) == 0) {
            busy++;
        }
    }

    return busy;
}


void
macro_jobs_free(struct macro_core *core)
{
    size_t i;

    if (core->jobs_started != 0) {
        jobs_free(&core->jobs);
        core->jobs_started = 0;
    }
    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        if (core->job[i].id != 0 || core->job[i].argv != NULL) {
            job_release(&core->job[i]);
        }
    }
}


/* The primitives. */

/* A vector of the strings of a list, or an error. */
static int
list_vector(struct macro_call *call, const struct macro_list *list,
            char ***vector, size_t *count, const char *what)
{
    size_t i;
    char **out = calloc(list->count + 1, sizeof *out);

    *vector = NULL;
    *count = 0;
    if (out == NULL) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < list->count; i++) {
        if (list->items[i].type != MACRO_STRING) {
            free_vector(out, i);

            return macro_fail(call, "the items of %s must be strings", what);
        }
        out[i] = copy_text(list->items[i].s);
        if (out[i] == NULL) {
            free_vector(out, i);

            return macro_fail(call, "out of memory");
        }
    }
    *vector = out;
    *count = list->count;

    return 0;
}


static int
prim_job_start(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const struct macro_list *handlers = macro_arg_list(call, 3);
    struct core_job *job;
    const char *module = macro_core_module(call);
    int64_t flags = macro_arg_int(call, 5);
    int64_t limit = macro_arg_int(call, 6);
    const struct macro_value *tag = macro_arg_value(call, 7);
    const char *input = macro_arg_string(call, 4);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (macro_arg_list(call, 0)->count == 0) {
        return macro_fail(call, "job_start needs a program");
    }
    if (flags < 0 || flags > 127) {
        return macro_fail(call, "job_start: bad flags %" PRId64, flags);
    }
    if (limit < 0) {
        return macro_fail(call, "job_start: negative limit");
    }
    if (handlers->count > 3) {
        return macro_fail(call, "job_start: at most three handlers");
    }
    if ((flags & JOB_NO_INPUT_PIPE) != 0 && (input[0] != '\0' ||
                                             (flags & JOB_KEEP_INPUT) != 0)) {
        return macro_fail(call, "job_start: no input pipe but input given");
    }
    if (core->jobs_started == 0) {
        jobs_init(&core->jobs);
        signal(SIGPIPE, SIG_IGN);
        core->jobs_started = 1;
    }
    job = job_slot(core);
    if (job == NULL) {
        macro_core_set_error(core, "Too many jobs.");

        return macro_return_int(call, 0);
    }
    memset(job, 0, sizeof *job);
    job->file_fd = -1;
    job->core = core;
    job->flags = conv_uint(flags);
    job->limit = conv_size(limit);
    job->module = module != NULL ? copy_text(module) : NULL;
    for (i = 0; i < handlers->count; i++) {
        if (handlers->items[i].type != MACRO_STRING) {
            job_release(job);

            return macro_fail(call, "the handlers must be strings");
        }
        if (handlers->items[i].s[0] != '\0') {
            job->handler[i] = copy_text(handlers->items[i].s);
        }
    }
    if (list_vector(call, macro_arg_list(call, 0), &job->argv, &job->argc,
                    "the program") != 0 ||
        list_vector(call, macro_arg_list(call, 1), &job->env, &job->envc,
                    "the environment") != 0) {
        job_release(job);

        return 1;
    }
    job->directory = copy_text(macro_arg_string(call, 2));
    if (tag->type == MACRO_INT || (tag->type == MACRO_STRING &&
                                   tag->s[0] != '\0')) {
        if (macro_value_copy(&job->tag, tag) != 0) {
            job_release(job);

            return macro_fail(call, "out of memory");
        }
        job->has_tag = 1;
    } else if (tag->type != MACRO_STRING) {
        job_release(job);

        return macro_fail(call, "the tag of a job is an int or a string");
    }
    if ((flags & JOB_INPUT_FILE) != 0) {
        job->input_file = copy_text(input);
    } else if (input[0] != '\0') {
        job->input_length = strlen(input);
        job->input = copy_text(input);
        job->input_capacity = job->input_length;
    }
    job->close_input = (flags & JOB_KEEP_INPUT) == 0;
    job->id = core->next_job;
    core->next_job++;
    job->state = MJOB_WAITING;
    if (running_count(core) < MJOB_RUNNING) {
        int id = job->id;

        job->quiet = 1;
        if (job_launch(core, job) != 0) {
            return macro_return_int(call, 0);
        }
        job->quiet = 0;

        return macro_return_int(call, id);
    }

    return macro_return_int(call, job->id);
}


/* Queue text or bytes for the input of a job. */
static int
queue_input(struct macro_call *call, const char *data, size_t length)
{
    struct macro_core *core = macro_core_of(call);
    struct core_job *job;

    if (core == NULL) {
        return 1;
    }
    job = find_job(core, macro_arg_int(call, 0));
    if (job == NULL || job->state == MJOB_ENDED || job->close_input != 0 ||
        job->input_closed != 0) {
        return macro_return_int(call, 0);
    }
    if (job->input_length - job->input_off + length > MJOB_INPUT_MAX) {
        macro_core_set_error(core, "The input queue of the job is full.");

        return macro_return_int(call, 0);
    }
    if (job->input_off > 0 && job->input_off == job->input_length) {
        job->input_off = 0;
        job->input_length = 0;
    }
    if (job->input_length + length > job->input_capacity) {
        size_t capacity = (job->input_length + length) * 2;
        char *bigger = realloc(job->input, capacity);

        if (bigger == NULL) {
            return macro_return_int(call, 0);
        }
        job->input = bigger;
        job->input_capacity = capacity;
    }
    memcpy(job->input + job->input_length, data, length);
    job->input_length += length;
    job_flush(core, job);

    return macro_return_int(call, 1);
}


static int
prim_job_write(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 1);

    return queue_input(call, text, strlen(text));
}


static int
prim_job_write_hex(struct macro_call *call)
{
    char *bytes;
    size_t length;
    int rc = core_hex_decode(macro_arg_string(call, 1), &bytes, &length);

    if (rc != 0) {
        return macro_fail(call, "job_write_hex: not hexadecimal text");
    }
    rc = queue_input(call, bytes, length);
    free(bytes);

    return rc;
}


static int
prim_job_close_input(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_job *job;

    if (core == NULL) {
        return 1;
    }
    job = find_job(core, macro_arg_int(call, 0));
    if (job == NULL || job->state == MJOB_ENDED) {
        return macro_return_bool(call, false);
    }
    job->close_input = 1;
    job_flush(core, job);

    return macro_return_bool(call, true);
}


static int
prim_job_kill(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_job *job;

    if (core == NULL) {
        return 1;
    }
    job = find_job(core, macro_arg_int(call, 0));
    if (job == NULL || job->state == MJOB_ENDED) {
        return macro_return_bool(call, false);
    }
    if (job->state == MJOB_WAITING) {
        struct macro_value args[4];

        memset(args, 0, sizeof args);
        macro_value_set_int(&args[0], job->id);
        macro_value_set_int(&args[1], -1);
        macro_value_set_int(&args[2], 1);
        macro_value_set_int(&args[3], 0);
        job_event(job, 2, args, 4);
        job_finish(job);

        return macro_return_bool(call, true);
    }
    jobs_stop(&core->jobs, job->run_id, macro_arg_int(call, 1) != 0);

    return macro_return_bool(call, true);
}


static int
prim_job_state(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_job *job;

    if (core == NULL) {
        return 1;
    }
    job = find_job(core, macro_arg_int(call, 0));

    return macro_return_int(call, job == NULL ? MJOB_NONE : job->state);
}


static int
prim_job_pid(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_job *job;

    if (core == NULL) {
        return 1;
    }
    job = find_job(core, macro_arg_int(call, 0));
    if (job == NULL || job->state != MJOB_RUNNING_NOW) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, jobs_pid(&core->jobs, job->run_id));
}


static int
prim_job_list(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct macro_value list;
    size_t i;
    int rc = 0;

    if (core == NULL) {
        return 1;
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < sizeof core->job / sizeof core->job[0]; i++) {
        struct macro_value item;

        if (core->job[i].id == 0 || core->job[i].state == MJOB_ENDED) {
            continue;
        }
        memset(&item, 0, sizeof item);
        macro_value_set_int(&item, core->job[i].id);
        if (macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    }
    macro_value_clear(&list);

    return rc;
}


/* job_busy (): how many jobs which are not daemons have not ended. */
static int
prim_job_busy(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);

    if (core == NULL) {
        return 1;
    }

    return macro_return_int(call, macro_jobs_busy(core));
}


/* Wait at most "ms" for the end of a job; the pipes are read and the
 * events are not delivered. */
static int
prim_job_wait(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_job *job;
    int64_t ms = macro_arg_int(call, 1);
    int waited = 0;
    struct timespec pause = { 0, 2000000 };

    if (core == NULL) {
        return 1;
    }
    if (ms < 0 || ms > 5000) {
        return macro_fail(call, "job_wait: wait from 0 to 5000 ms");
    }
    job = find_job(core, macro_arg_int(call, 0));
    while (job != NULL && job->state != MJOB_ENDED && waited <= ms) {
        macro_jobs_poll(core);
        if (job->state == MJOB_ENDED) {
            break;
        }
        nanosleep(&pause, NULL);
        waited += 2;
    }

    return macro_return_bool(call, job == NULL || job->state == MJOB_ENDED);
}


static const struct macro_primitive primitives[] = {
    { "job_start", "llslsiiv", prim_job_start },
    { "job_write", "is", prim_job_write },
    { "job_write_hex", "is", prim_job_write_hex },
    { "job_close_input", "i", prim_job_close_input },
    { "job_kill", "ii", prim_job_kill },
    { "job_state", "i", prim_job_state },
    { "job_pid", "i", prim_job_pid },
    { "job_list", "", prim_job_list },
    { "job_busy", "", prim_job_busy },
    { "job_wait", "ii", prim_job_wait }
};


int
macro_jobs_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
