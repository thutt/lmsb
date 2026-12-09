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
 * Unit test of the background jobs (src/jobs.c) and of the store of lines.
 * The jobs are shell lines and small scripts which the test makes: known
 * output, given exit statuses, long output, no output, output split across
 * reads (the child waits for the test through a fifo, so nothing depends on
 * the clock), a job which never ends and is stopped by its process id, many
 * jobs, a partial line at the end, UTF-8 and bytes which are not UTF-8, the
 * limit of the captured bytes, the environment, the directory, the process
 * group, the signals and the descriptors.  A watchdog alarm ends the program
 * if a job hangs; no check waits a fixed time.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "jobs.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#define WATCHDOG_SECONDS 120

/* What a job delivered. */
struct collect {
    char *data;
    size_t length;
    size_t capacity;
    size_t pieces;
    int done;
    int done_count;
    size_t length_at_done;
    struct job_result result;
    struct linestore lines;
    struct jobs *restart;       /* If set, the done callback starts a job. */
    struct collect *restarted;
};


static void
collect_init(struct collect *c)
{
    memset(c, 0, sizeof *c);
    lines_init(&c->lines);
}


static void
collect_free(struct collect *c)
{
    free(c->data);
    lines_free(&c->lines);
}


static void
on_output(void *context, int id, const char *data, size_t length)
{
    struct collect *c = context;

    LMSB_UNUSED(id);
    if (c->length + length + 1 > c->capacity) {
        size_t capacity = c->capacity != 0 ? c->capacity : 1024;
        char *grown;

        while (capacity < c->length + length + 1) {
            capacity *= 2;
        }
        grown = realloc(c->data, capacity);
        if (grown == NULL) {
            return;
        }
        c->data = grown;
        c->capacity = capacity;
    }
    memcpy(c->data + c->length, data, length);
    c->length += length;
    c->data[c->length] = '\0';
    c->pieces++;
    lines_feed(&c->lines, data, length);
}


static void
on_done(void *context, int id, const struct job_result *result)
{
    struct collect *c = context;

    LMSB_UNUSED(id);
    c->done++;
    c->done_count++;
    c->length_at_done = c->length;
    c->result = *result;
    lines_finish(&c->lines);
    if (c->restart != NULL) {
        struct job_spec spec;
        char error[200];

        memset(&spec, 0, sizeof spec);
        spec.shell = "echo second";
        spec.output = on_output;
        spec.done = on_done;
        spec.context = c->restarted;
        CHECK(jobs_start(c->restart, &spec, error, sizeof error) != 0);
    }
}


static void
spec_init(struct job_spec *spec, const char *shell, struct collect *c)
{
    memset(spec, 0, sizeof *spec);
    spec->shell = shell;
    spec->output = on_output;
    spec->done = on_done;
    spec->context = c;
}


/* Start a shell line and collect it. */
static int
start(struct jobs *jobs, const char *shell, struct collect *c)
{
    struct job_spec spec;
    char error[300];
    int id;

    spec_init(&spec, shell, c);
    id = jobs_start(jobs, &spec, error, sizeof error);
    if (id == 0) {
        printf("FAILED: cannot start %s: %s\n", shell, error);
        failures++;
    }

    return id;
}


static void
wait_done(struct jobs *jobs, struct collect *c)
{
    while (c->done == 0) {
        jobs_poll(jobs, -1);
    }
}


/* Poll until the text is in the data (or the job ended). */
static void
wait_for_text(struct jobs *jobs, struct collect *c, const char *text)
{
    while (c->done == 0 &&
           (c->data == NULL || strstr(c->data, text) == NULL)) {
        jobs_poll(jobs, -1);
    }
}


static int
data_is(const struct collect *c, const char *text)
{
    return c->length == strlen(text) &&
        (c->length == 0 || memcmp(c->data, text, c->length) == 0);
}


/* The collector of the error output of the job which asks for it. */
static struct collect *error_sink;


static void
on_output_error(void *context, int id, const char *data, size_t length)
{
    LMSB_UNUSED(context);
    on_output(error_sink, id, data, length);
}


/* Run a shell line to its end and check output and status. */
static void
run_line(const char *shell, const char *output, int status)
{
    struct jobs jobs;
    struct collect c;

    jobs_init(&jobs);
    collect_init(&c);
    CHECK(start(&jobs, shell, &c) > 0);
    wait_done(&jobs, &c);
    if (data_is(&c, output) == 0) {
        printf("FAILED: %s: got \"%s\"\n", shell,
               c.data != NULL ? c.data : "");
        failures++;
    }
    CHECK(c.result.signaled == 0);
    CHECK(c.result.status == status);
    CHECK(c.result.truncated == 0);
    CHECK(c.result.bytes == strlen(output));
    CHECK(c.length_at_done == c.length);
    CHECK(c.done_count == 1);
    CHECK(jobs_active(&jobs) == 0);
    collect_free(&c);
}


/* Whether a process exists and is not a zombie. */
static int
alive(pid_t pid)
{
    char path[64];
    char text[512];
    FILE *stream;
    char *state;

    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    stream = fopen(path, "r");
    if (stream == NULL) {
        return 0;
    }
    text[0] = '\0';
    if (fgets(text, sizeof text, stream) == NULL) {
        text[0] = '\0';
    }
    fclose(stream);
    state = strrchr(text, ')');

    return state != NULL && state[1] == ' ' && state[2] != 'Z';
}


/* Wait until a process which is not our child has gone: the signal which
 * ends it is delivered when it next runs.  A process which stays is given up
 * after many tries, and the check which follows fails. */
static void
wait_dead(pid_t pid)
{
    int tries;

    for (tries = 0; tries < 10000 && alive(pid) != 0; tries++) {
        poll(NULL, 0, 1);
    }
}


/* The number of open descriptors of this process. */
static int
open_descriptors(void)
{
    DIR *dir = opendir("/proc/self/fd");
    int count = 0;

    if (dir == NULL) {
        return -1;
    }
    while (readdir(dir) != NULL) {
        count++;
    }
    closedir(dir);

    return count;
}


/* The pid which a line "child NUMBER" of the output names. */
static pid_t
child_pid(const struct collect *c)
{
    const char *at = c->data != NULL ? strstr(c->data, "child ") : NULL;

    return at != NULL ? atoi(at + 6) : 0;
}


static void
test_status_and_output(void)
{
    run_line("echo hello", "hello\n", 0);
    run_line("exit 3", "", 3);
    run_line("echo out; exit 7", "out\n", 7);
    run_line("exit 0", "", 0);
    run_line("printf 'no newline'", "no newline", 0);
    run_line("echo out; echo err >&2; echo out2", "out\nerr\nout2\n", 0);
    run_line("echo a >&2; echo b; echo c >&2", "a\nb\nc\n", 0);
    run_line("exit 255", "", 255);
    run_line("false", "", 1);
    run_line("exit 127", "", 127);
    run_line("cat; echo end", "end\n", 0);
}


/* A job which was started with "input" reads what the test writes to it, and
 * sees the end of its input when the test closes the pipe. */
static void
test_input_pipe(void)
{
    struct jobs jobs;
    struct job_spec spec;
    struct collect c;
    char error[300];
    const char text[] = "to the job\n";
    int id;
    int fd;
    ssize_t put;

    jobs_init(&jobs);
    collect_init(&c);
    signal(SIGPIPE, SIG_IGN);
    spec_init(&spec, "cat", &c);
    spec.input = 1;
    id = jobs_start(&jobs, &spec, error, sizeof error);
    CHECK(id != 0);
    fd = jobs_input_fd(&jobs, id);
    CHECK(fd >= 0);
    CHECK(jobs_input_fd(&jobs, id + 100) == -1);
    put = write(fd, text, sizeof text - 1);
    CHECK(put > 0 && conv_size(put) == sizeof text - 1);
    wait_for_text(&jobs, &c, "to the job");
    CHECK(c.done == 0);
    jobs_close_input(&jobs, id);
    CHECK(jobs_input_fd(&jobs, id) == -1);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "to the job\n"));
    CHECK(c.result.status == 0);
    collect_free(&c);

    /* Without "input" the standard input is empty, and there is no pipe. */
    collect_init(&c);
    id = start(&jobs, "cat; echo end", &c);
    CHECK(jobs_input_fd(&jobs, id) == -1);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "end\n"));
    collect_free(&c);
    jobs_free(&jobs);
}


static void
test_no_output(void)
{
    struct jobs jobs;
    struct collect c;
    size_t events = 0;

    jobs_init(&jobs);
    collect_init(&c);
    CHECK(start(&jobs, "exit 0", &c) > 0);
    while (c.done == 0) {
        events += jobs_poll(&jobs, -1);
    }
    CHECK(c.pieces == 0);
    CHECK(c.length == 0);
    CHECK(c.lines.count == 0);
    CHECK(events == 1);
    CHECK(jobs_poll(&jobs, 0) == 0);
    collect_free(&c);
}


static void
test_long_output(void)
{
    struct jobs jobs;
    struct collect c;
    char *expected;
    size_t used = 0;
    size_t i;

    jobs_init(&jobs);
    collect_init(&c);
    CHECK(start(&jobs, "seq 1 200000", &c) > 0);
    wait_done(&jobs, &c);
    expected = malloc(2000000);
    CHECK(expected != NULL);
    for (i = 1; expected != NULL && i <= 200000; i++) {
        used += conv_size(snprintf(expected + used, 20, "%zu\n", i));
    }
    CHECK(expected != NULL && c.length == used);
    CHECK(expected != NULL && memcmp(c.data, expected, used) == 0);
    CHECK(c.pieces > 1);
    CHECK(c.lines.count == 200000);
    CHECK_TEXT(lines_get(&c.lines, 199999), "200000");
    CHECK(lines_get(&c.lines, 200000) == NULL);
    free(expected);
    collect_free(&c);

    /* Megabytes of one byte: nothing is lost and nothing blocks. */
    collect_init(&c);
    CHECK(start(&jobs, "head -c 5000000 /dev/zero | tr '\\000' x", &c) > 0);
    wait_done(&jobs, &c);
    CHECK(c.length == 5000000);
    CHECK(c.length == 0 || c.data[0] == 'x');
    CHECK(c.length == 0 || c.data[c.length - 1] == 'x');
    CHECK(c.result.status == 0);
    collect_free(&c);

    /* A line of 300000 bytes. */
    collect_init(&c);
    CHECK(start(&jobs, "head -c 300000 /dev/zero | tr '\\000' y; echo", &c) >
          0);
    wait_done(&jobs, &c);
    CHECK(c.lines.count == 1);
    CHECK(c.lines.count == 1 && strlen(lines_get(&c.lines, 0)) == 300000);
    collect_free(&c);
}


static void
test_split_reads(void)
{
    struct jobs jobs;
    struct collect c;
    struct job_spec spec;
    char fifo[PATH_MAX * 2];
    char variable[PATH_MAX * 2 + 8];
    const char *env[2];
    char error[300];
    int fd;

    tmp_path(fifo, sizeof fifo, "", "fifo1");
    CHECK(mkfifo(fifo, 0600) == 0);
    snprintf(variable, sizeof variable, "FIFO=%s", fifo);
    env[0] = variable;
    env[1] = NULL;
    jobs_init(&jobs);
    collect_init(&c);
    spec_init(&spec, "printf par; read x < \"${FIFO}\"; printf 'tial\\n'", &c);
    spec.env = env;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_for_text(&jobs, &c, "par");
    CHECK(c.done == 0);
    CHECK(data_is(&c, "par"));

    /* The first piece is only a partial line: no line is complete yet. */
    CHECK(c.lines.count == 0);
    CHECK(c.lines.partial_length == 3);
    fd = open(fifo, O_WRONLY);
    CHECK(fd >= 0);
    CHECK(write(fd, "go\n", 3) == 3);
    close(fd);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "partial\n"));
    CHECK(c.pieces == 2);
    CHECK(c.lines.count == 1);
    CHECK(c.lines.count == 1 && strcmp(lines_get(&c.lines, 0), "partial") == 0);
    collect_free(&c);
    unlink(fifo);
}


static void
test_partial_line_at_end(void)
{
    struct jobs jobs;
    struct collect c;
    struct linestore store;

    jobs_init(&jobs);
    collect_init(&c);
    CHECK(start(&jobs, "printf 'a\\nb'", &c) > 0);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "a\nb"));

    /* The done callback finished the store: the partial line is a line. */
    CHECK(c.lines.count == 2);
    CHECK_TEXT(lines_get(&c.lines, 0), "a");
    CHECK_TEXT(lines_get(&c.lines, 1), "b");
    collect_free(&c);

    /* Before the finish, the last line is apart. */
    lines_init(&store);
    CHECK(lines_feed(&store, "a\nb", 3) == 1);
    CHECK(store.count == 1);
    CHECK(store.partial_length == 1);
    CHECK(lines_finish(&store) == 1);
    CHECK(store.count == 2);
    CHECK(lines_finish(&store) == 0);
    CHECK(store.count == 2);
    lines_free(&store);
}


static void
test_never_ending_job(void)
{
    struct jobs jobs;
    struct collect c;
    int id;
    pid_t pid;
    pid_t grandchild;

    jobs_init(&jobs);
    collect_init(&c);

    /* The job ignores nothing, but starts a child of its own: both must
     * end when the job is stopped. */
    id = start(&jobs, "sleep 100000 & echo child $!; wait", &c);
    CHECK(id > 0);
    wait_for_text(&jobs, &c, "child ");
    wait_for_text(&jobs, &c, "\n");
    pid = jobs_pid(&jobs, id);
    grandchild = child_pid(&c);
    CHECK(pid > 1);
    CHECK(grandchild > 1);
    CHECK(alive(pid) != 0);
    CHECK(alive(grandchild) != 0);
    CHECK(jobs_active(&jobs) == 1);
    CHECK(c.done == 0);
    CHECK(jobs_stop(&jobs, id, 0) == 0);
    wait_done(&jobs, &c);
    CHECK(c.result.signaled == 1);
    CHECK(c.result.status == SIGTERM);
    CHECK(alive(pid) == 0);
    wait_dead(grandchild);
    CHECK(alive(grandchild) == 0);
    CHECK(jobs_active(&jobs) == 0);
    CHECK(jobs_pid(&jobs, id) == 0);

    /* The process was reaped: there is nothing to wait for. */
    CHECK(waitpid(pid, NULL, WNOHANG) == -1);
    CHECK(errno == ECHILD);
    CHECK(jobs_stop(&jobs, id, 0) != 0);
    collect_free(&c);
}


static void
test_job_which_ignores_term(void)
{
    struct jobs jobs;
    struct collect c;
    int id;
    pid_t pid;

    jobs_init(&jobs);
    collect_init(&c);
    id = start(&jobs, "trap 'echo caught' TERM; echo ready; "
               "while :; do sleep 100000 & wait $!; done", &c);
    CHECK(id > 0);
    wait_for_text(&jobs, &c, "ready\n");
    pid = jobs_pid(&jobs, id);

    /* The group is asked to end; the shell catches it and goes on. */
    CHECK(jobs_stop(&jobs, id, 0) == 0);
    wait_for_text(&jobs, &c, "caught\n");
    CHECK(c.done == 0);
    CHECK(jobs_active(&jobs) == 1);
    CHECK(alive(pid) != 0);

    /* Forced, it ends. */
    CHECK(jobs_stop(&jobs, id, 1) == 0);
    wait_done(&jobs, &c);
    CHECK(c.result.signaled == 1);
    CHECK(c.result.status == SIGKILL);
    CHECK(alive(pid) == 0);
    collect_free(&c);
}


static void
test_grandchild_holds_the_pipe(void)
{
    struct jobs jobs;
    struct collect c;
    pid_t grandchild;

    /* The job ends but leaves a process which holds the pipe open: the end
     * of the job is not made to wait for the end of the output. */
    char fifo[PATH_MAX * 2];
    char variable[PATH_MAX * 2 + 8];
    const char *env[2];
    struct job_spec spec;
    char error[300];
    int fd;

    tmp_path(fifo, sizeof fifo, "", "fifo3");
    CHECK(mkfifo(fifo, 0600) == 0);
    snprintf(variable, sizeof variable, "FIFO=%s", fifo);
    env[0] = variable;
    env[1] = NULL;
    jobs_init(&jobs);
    collect_init(&c);
    spec_init(&spec, "sleep 100000 & echo child $!; read x < \"${FIFO}\"; "
              "exit 3", &c);
    spec.env = env;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_for_text(&jobs, &c, "child ");
    wait_for_text(&jobs, &c, "\n");

    /* From now on the job writes nothing, and the pipe stays open. */
    fd = open(fifo, O_WRONLY);
    CHECK(fd >= 0);
    CHECK(write(fd, "go\n", 3) == 3);
    close(fd);
    wait_done(&jobs, &c);
    unlink(fifo);
    CHECK(c.result.status == 3);
    CHECK(c.result.signaled == 0);
    grandchild = child_pid(&c);
    CHECK(grandchild > 1);
    CHECK(alive(grandchild) != 0);
    if (grandchild > 1) {
        kill(grandchild, SIGKILL);
    }
    wait_dead(grandchild);
    CHECK(jobs_active(&jobs) == 0);
    collect_free(&c);
}


static void
test_stop_unknown_job(void)
{
    struct jobs jobs;

    jobs_init(&jobs);
    CHECK(jobs_stop(&jobs, 0, 0) != 0);
    CHECK(jobs_stop(&jobs, -1, 1) != 0);
    CHECK(jobs_stop(&jobs, 1, 1) != 0);
    CHECK(jobs_stop(&jobs, 9999, 0) != 0);
    CHECK(jobs_pid(&jobs, 0) == 0);
    CHECK(jobs_pid(&jobs, -5) == 0);
    CHECK(jobs_pid(&jobs, 1) == 0);
    CHECK(jobs_active(&jobs) == 0);
    CHECK(jobs_poll(&jobs, 0) == 0);
    CHECK(jobs_poll(&jobs, -1) == 0);
    jobs_free(&jobs);
}


static void
test_many_jobs(void)
{
    struct jobs jobs;
    struct collect c[JOBS_MAX];
    struct collect extra;
    struct job_spec spec;
    char error[300];
    char line[64];
    int ids[JOBS_MAX];
    int i;
    int j;
    int pending;

    jobs_init(&jobs);
    for (i = 0; i < JOBS_MAX; i++) {
        collect_init(&c[i]);
        snprintf(line, sizeof line, "echo job %d; exit %d", i, i);
        ids[i] = start(&jobs, line, &c[i]);
        CHECK(ids[i] > 0);
        for (j = 0; j < i; j++) {
            CHECK(ids[i] != ids[j]);
        }
    }
    CHECK(jobs_active(&jobs) == JOBS_MAX);

    /* No room for one more. */
    collect_init(&extra);
    spec_init(&spec, "echo extra", &extra);
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    CHECK(strstr(error, "Too many") != NULL);
    do {
        pending = 0;
        jobs_poll(&jobs, -1);
        for (i = 0; i < JOBS_MAX; i++) {
            if (c[i].done == 0) {
                pending = 1;
            }
        }
    } while (pending != 0);
    for (i = 0; i < JOBS_MAX; i++) {
        snprintf(line, sizeof line, "job %d\n", i);
        CHECK(data_is(&c[i], line));
        CHECK(c[i].result.status == i);
        collect_free(&c[i]);
    }
    CHECK(jobs_active(&jobs) == 0);

    /* The room is free again. */
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &extra);
    CHECK(data_is(&extra, "extra\n"));
    collect_free(&extra);
}


static void
test_start_failures(void)
{
    struct jobs jobs;
    struct job_spec spec;
    const char *argv_missing[2];
    char error[PATH_MAX * 2 + 300];
    char missing[PATH_MAX * 2];

    jobs_init(&jobs);
    memset(&spec, 0, sizeof spec);
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    CHECK(strstr(error, "no command") != NULL);
    spec.shell = "";
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    argv_missing[0] = NULL;
    argv_missing[1] = NULL;
    spec.shell = NULL;
    spec.argv = argv_missing;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);

    argv_missing[0] = "/nonexistent-program-of-the-test";
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    CHECK(strstr(error, "Cannot run /nonexistent-program-of-the-test") !=
          NULL);
    CHECK(strstr(error, "No such file") != NULL);
    argv_missing[0] = "nonexistent-program-of-the-test";
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    CHECK(strstr(error, "Cannot run nonexistent-program-of-the-test") != NULL);

    tmp_path(missing, sizeof missing, "", "no-such-directory");
    memset(&spec, 0, sizeof spec);
    spec.shell = "echo hi";
    spec.directory = missing;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    CHECK(strstr(error, "Cannot change to the directory") != NULL);
    CHECK(strstr(error, "No such file") != NULL);
    CHECK(jobs_active(&jobs) == 0);
}


static void
test_environment_and_directory(void)
{
    struct jobs jobs;
    struct collect c;
    struct job_spec spec;
    const char *env[3];
    char error[300];
    char work[PATH_MAX * 2];

    setenv("JOBS_TEST_VAR", "old", 1);
    setenv("JOBS_TEST_VARIANT", "variant", 1);
    setenv("JOBS_TEST_VA", "short", 1);
    setenv("JOBS_TEST_KEEP", "kept", 1);
    env[0] = "JOBS_TEST_VAR=new";
    env[1] = "JOBS_TEST_OTHER=x y";
    env[2] = NULL;
    jobs_init(&jobs);
    collect_init(&c);
    spec_init(&spec, "echo \"${JOBS_TEST_VAR}|${JOBS_TEST_OTHER}|"
              "${JOBS_TEST_KEEP}|${JOBS_TEST_VARIANT}|${JOBS_TEST_VA}\"", &c);
    spec.env = env;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "new|x y|kept|variant|short\n"));
    CHECK_TEXT(getenv("JOBS_TEST_VAR"), "old");
    collect_free(&c);

    /* The directory. */
    tmp_mkdir("work");
    tmp_write("work", "marker-file", "x", 0);
    tmp_path(work, sizeof work, "", "work");
    collect_init(&c);
    spec_init(&spec, "ls", &c);
    spec.directory = work;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "marker-file\n"));
    collect_free(&c);
}


/* The standard error is its own pipe when the job asks for it: the output
 * holds the standard output only, and the error callback the rest. */
static void
test_separate_error_output(void)
{
    struct jobs jobs;
    struct collect out;
    struct collect err;
    struct job_spec spec;
    char error[300];

    jobs_init(&jobs);
    collect_init(&out);
    collect_init(&err);
    spec_init(&spec, "echo warning >&2; echo data; echo more >&2; exit 3",
              &out);
    spec.error_output = on_output_error;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    error_sink = &err;
    wait_done(&jobs, &out);
    error_sink = NULL;
    CHECK(data_is(&out, "data\n"));
    CHECK(data_is(&err, "warning\nmore\n"));
    CHECK(out.result.status == 3);
    CHECK(jobs_active(&jobs) == 0);
    collect_free(&out);
    collect_free(&err);
}


static void
test_argv_form(void)
{
    struct jobs jobs;
    struct collect c;
    struct job_spec spec;
    const char *argv[4];
    char error[300];

    argv[0] = "printf";
    argv[1] = "[%s]\n";
    argv[2] = "a b; echo $HOME `date` *";
    argv[3] = NULL;
    jobs_init(&jobs);
    collect_init(&c);
    spec_init(&spec, NULL, &c);
    spec.argv = argv;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "[a b; echo $HOME `date` *]\n"));
    CHECK(c.result.status == 0);
    collect_free(&c);
}


static void
test_limit(void)
{
    struct jobs jobs;
    struct collect c;
    struct job_spec spec;
    char error[300];

    jobs_init(&jobs);
    collect_init(&c);
    spec_init(&spec, "head -c 5000 /dev/zero | tr '\\000' a", &c);
    spec.limit = 1000;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    CHECK(c.length == 1000);
    CHECK(c.result.bytes == 1000);
    CHECK(c.result.truncated == 1);
    CHECK(c.result.status == 0);
    collect_free(&c);

    /* Output beyond the limit is read and dropped: the job is not blocked by
     * a full pipe, however much it writes. */
    collect_init(&c);
    spec_init(&spec, "head -c 5000000 /dev/zero | tr '\\000' b; exit 4", &c);
    spec.limit = 10;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    CHECK(c.length == 10);
    CHECK(c.result.truncated == 1);
    CHECK(c.result.status == 4);
    collect_free(&c);

    /* Exactly the limit is not truncation. */
    collect_init(&c);
    spec_init(&spec, "head -c 100 /dev/zero | tr '\\000' c", &c);
    spec.limit = 100;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    CHECK(c.length == 100);
    CHECK(c.result.truncated == 0);
    collect_free(&c);
}


static void
test_bytes(void)
{
    struct jobs jobs;
    struct collect c;

    jobs_init(&jobs);
    collect_init(&c);
    CHECK(start(&jobs, "printf 'caf\\303\\251 \\377\\376 end\\n'", &c) > 0);
    wait_done(&jobs, &c);
    CHECK(data_is(&c, "caf\303\251 \377\376 end\n"));
    CHECK(c.lines.count == 1);
    CHECK(c.lines.count == 1 &&
          strcmp(lines_get(&c.lines, 0), "caf\303\251 \377\376 end") == 0);
    collect_free(&c);

    /* A zero byte becomes a question mark in the lines. */
    collect_init(&c);
    CHECK(start(&jobs, "printf 'a\\000b\\n'", &c) > 0);
    wait_done(&jobs, &c);
    CHECK(c.length == 4);
    CHECK(memcmp(c.data, "a\0b\n", 4) == 0);
    CHECK(c.lines.count == 1);
    CHECK(c.lines.count == 1 && strcmp(lines_get(&c.lines, 0), "a?b") == 0);
    collect_free(&c);

    /* Line ends: CR LF is one, a lone CR stays. */
    collect_init(&c);
    CHECK(start(&jobs, "printf 'one\\r\\ntwo\\r\\n\\r\\nthree\\rx\\n\\n'", &c) >
          0);
    wait_done(&jobs, &c);
    CHECK(c.lines.count == 5);
    CHECK(c.lines.count == 5 && strcmp(lines_get(&c.lines, 0), "one") == 0);
    CHECK(c.lines.count == 5 && strcmp(lines_get(&c.lines, 1), "two") == 0);
    CHECK(c.lines.count == 5 && strcmp(lines_get(&c.lines, 2), "") == 0);
    CHECK(c.lines.count == 5 &&
          strcmp(lines_get(&c.lines, 3), "three\rx") == 0);
    CHECK(c.lines.count == 5 && strcmp(lines_get(&c.lines, 4), "") == 0);
    collect_free(&c);
}


static void
test_process_group_and_stdin(void)
{
    struct jobs jobs;
    struct collect c;
    int id;
    pid_t pid;
    char fifo[PATH_MAX * 2];
    char variable[PATH_MAX * 2 + 8];
    const char *env[2];
    struct job_spec spec;
    char error[300];
    int fd;

    tmp_path(fifo, sizeof fifo, "", "fifo2");
    CHECK(mkfifo(fifo, 0600) == 0);
    snprintf(variable, sizeof variable, "FIFO=%s", fifo);
    env[0] = variable;
    env[1] = NULL;
    jobs_init(&jobs);
    collect_init(&c);
    spec_init(&spec, "echo ready; read x < \"${FIFO}\"", &c);
    spec.env = env;
    id = jobs_start(&jobs, &spec, error, sizeof error);
    CHECK(id > 0);
    wait_for_text(&jobs, &c, "ready\n");
    pid = jobs_pid(&jobs, id);
    CHECK(pid > 1);

    /* A group of its own, led by the job. */
    CHECK(getpgid(pid) == pid);
    CHECK(getpgid(pid) != getpgrp());
    fd = open(fifo, O_WRONLY);
    CHECK(fd >= 0);
    CHECK(write(fd, "x\n", 2) == 2);
    close(fd);
    wait_done(&jobs, &c);
    CHECK(c.result.status == 0);
    collect_free(&c);
    unlink(fifo);
}


/* The value of a field of /proc/PID/status in the output ("SigBlk:" ...). */
static unsigned long long
status_field(const struct collect *c, const char *name)
{
    const char *at = c->data != NULL ? strstr(c->data, name) : NULL;

    if (at == NULL) {
        return 1;
    }

    return strtoull(at + strlen(name), NULL, 16);
}


static void
test_signals(void)
{
    struct jobs jobs;
    struct collect c;
    struct sigaction action;
    struct sigaction saved_child;
    struct sigaction saved_pipe;
    sigset_t block;
    sigset_t saved_mask;
    struct job_spec spec;
    const char *argv[5];
    char error[300];

    /* An ignored SIGCHLD is made the default, because waitpid needs it. */
    memset(&action, 0, sizeof action);
    action.sa_handler = SIG_IGN;
    sigemptyset(&action.sa_mask);
    sigaction(SIGCHLD, &action, &saved_child);
    sigaction(SIGPIPE, &action, &saved_pipe);
    jobs_init(&jobs);
    CHECK(sigaction(SIGCHLD, NULL, &action) == 0);
    CHECK(action.sa_handler == SIG_DFL);

    /* The job gets the default for SIGPIPE and no blocked signal, even if
     * the editor ignores one and blocks another. */
    sigemptyset(&block);
    sigaddset(&block, SIGUSR1);
    sigprocmask(SIG_BLOCK, &block, &saved_mask);
    collect_init(&c);

    /* A program which is started directly shows its own state (a shell may
     * change its mask and dispositions before it shows them). */
    argv[0] = "grep";
    argv[1] = "-E";
    argv[2] = "Sig(Blk|Ign):";
    argv[3] = "/proc/self/status";
    argv[4] = NULL;
    spec_init(&spec, NULL, &c);
    spec.argv = argv;
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    wait_done(&jobs, &c);
    sigprocmask(SIG_SETMASK, &saved_mask, NULL);
    CHECK(c.result.status == 0);
    CHECK(c.result.signaled == 0);
    CHECK(status_field(&c, "SigBlk:") == 0);
    CHECK((status_field(&c, "SigIgn:") & (1ULL << (SIGPIPE - 1))) == 0);
    CHECK((status_field(&c, "SigIgn:") & (1ULL << (SIGCHLD - 1))) == 0);
    collect_free(&c);
    sigaction(SIGCHLD, &saved_child, NULL);
    sigaction(SIGPIPE, &saved_pipe, NULL);
}


static void
test_callbacks_optional_and_restart(void)
{
    struct jobs jobs;
    struct job_spec spec;
    struct collect first;
    struct collect second;
    char error[300];

    /* No callbacks at all. */
    jobs_init(&jobs);
    memset(&spec, 0, sizeof spec);
    spec.shell = "echo nobody listens; exit 2";
    CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    while (jobs_active(&jobs) != 0) {
        jobs_poll(&jobs, -1);
    }

    /* The done callback starts another job in the same table. */
    collect_init(&first);
    collect_init(&second);
    first.restart = &jobs;
    first.restarted = &second;
    CHECK(start(&jobs, "echo first", &first) > 0);
    wait_done(&jobs, &first);
    CHECK(data_is(&first, "first\n"));
    wait_done(&jobs, &second);
    CHECK(data_is(&second, "second\n"));
    CHECK(jobs_active(&jobs) == 0);
    collect_free(&first);
    collect_free(&second);
}


static void
test_done_callback_with_a_full_table(void)
{
    struct jobs jobs;
    struct job_spec spec;
    struct collect first;
    struct collect second;
    struct collect waiting[JOBS_MAX - 1];
    char error[300];
    int i;

    /* Every slot is used, so the job which ends must be out of its slot
     * before its callback runs, or the job which the callback starts has no
     * place. */
    jobs_init(&jobs);
    collect_init(&first);
    collect_init(&second);
    first.restart = &jobs;
    first.restarted = &second;
    for (i = 0; i < JOBS_MAX - 1; i++) {
        collect_init(&waiting[i]);
        memset(&spec, 0, sizeof spec);
        spec.shell = "sleep 100000";
        CHECK(jobs_start(&jobs, &spec, error, sizeof error) > 0);
    }
    CHECK(start(&jobs, "echo first", &first) > 0);
    CHECK(jobs_active(&jobs) == JOBS_MAX);
    wait_done(&jobs, &first);
    wait_done(&jobs, &second);
    CHECK(data_is(&second, "second\n"));
    jobs_free(&jobs);
    collect_free(&first);
    collect_free(&second);
    for (i = 0; i < JOBS_MAX - 1; i++) {
        collect_free(&waiting[i]);
    }
}


static void
test_free_ends_jobs(void)
{
    struct jobs jobs;
    struct collect c;
    int id;
    pid_t pid;
    pid_t grandchild;

    jobs_init(&jobs);
    collect_init(&c);
    id = start(&jobs, "sleep 100000 & echo child $!; wait", &c);
    CHECK(id > 0);
    wait_for_text(&jobs, &c, "child ");
    wait_for_text(&jobs, &c, "\n");
    pid = jobs_pid(&jobs, id);
    grandchild = child_pid(&c);
    CHECK(alive(pid) != 0);
    CHECK(alive(grandchild) != 0);
    jobs_free(&jobs);
    CHECK(alive(pid) == 0);
    wait_dead(grandchild);
    CHECK(alive(grandchild) == 0);

    /* The process of the job was waited for: no zombie is left. */
    CHECK(waitpid(pid, NULL, WNOHANG) == -1);
    CHECK(errno == ECHILD);
    CHECK(c.done == 0);
    CHECK(jobs_active(&jobs) == 0);
    jobs_free(&jobs);
    collect_free(&c);
}


static void
test_descriptors(void)
{
    struct jobs jobs;
    struct collect c;
    struct job_spec spec;
    char error[300];
    int before;
    int i;

    jobs_init(&jobs);

    /* One run first, so that anything which is opened once is counted. */
    collect_init(&c);
    CHECK(start(&jobs, "echo warm", &c) > 0);
    wait_done(&jobs, &c);
    collect_free(&c);
    before = open_descriptors();
    CHECK(before > 0);
    for (i = 0; i < 20; i++) {
        collect_init(&c);
        CHECK(start(&jobs, "echo x; exit 1", &c) > 0);
        wait_done(&jobs, &c);
        collect_free(&c);
    }
    memset(&spec, 0, sizeof spec);
    spec.shell = "echo hi";
    spec.directory = "/nonexistent-directory-of-the-test";
    for (i = 0; i < 20; i++) {
        CHECK(jobs_start(&jobs, &spec, error, sizeof error) == 0);
    }
    collect_init(&c);
    CHECK(start(&jobs, "sleep 100000", &c) > 0);
    jobs_free(&jobs);
    collect_free(&c);
    CHECK(open_descriptors() == before);
}


int
main(void)
{
    int held[2];

    alarm(WATCHDOG_SECONDS);

    /* A standard input which never ends: a job which would read it hangs. */
    if (pipe(held) != 0 || dup2(held[0], 0) < 0) {
        printf("FAILED: cannot make a standard input\n");

        return 1;
    }
    if (tmp_make_root("bjobs") != 0) {
        return 1;
    }

    test_status_and_output();
    test_input_pipe();
    test_no_output();
    test_long_output();
    test_split_reads();
    test_partial_line_at_end();
    test_never_ending_job();
    test_job_which_ignores_term();
    test_grandchild_holds_the_pipe();
    test_stop_unknown_job();
    test_many_jobs();
    test_start_failures();
    test_environment_and_directory();
    test_argv_form();
    test_separate_error_output();
    test_limit();
    test_bytes();
    test_process_group_and_stdin();
    test_signals();
    test_callbacks_optional_and_restart();
    test_done_callback_with_a_full_table();
    test_free_ends_jobs();
    test_descriptors();

    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_jobs: %d checks failed\n", failures);

        return 1;
    }
    printf("test_jobs: all checks passed\n");

    return 0;
}
