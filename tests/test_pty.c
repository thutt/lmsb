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
 * Unit test of the pseudo terminals (src/pty.c).  The programs are shell
 * scripts which the test writes: output and exit status, the environment,
 * the directory, the size and its change, input, a program which wants the
 * hangup, one which never ends, many terminals at once, and the descriptors.
 * Nothing depends on the clock: the test waits for the descriptor with
 * poll(2) and counts rounds.  A watchdog alarm ends the program if a
 * terminal hangs.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "pty.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

#define WATCHDOG_SECONDS 120
#define ROUNDS 600
#define OUTPUT_MAX 8192


/* Write a script into the directory of the test; returns its path. */
static void
make_script(const char *name, const char *body, char *path, size_t size)
{
    FILE *stream;

    snprintf(path, size, "%s/%s", root, name);
    stream = fopen(path, "w");
    if (stream == NULL) {
        printf("FAILED: cannot write %s\n", path);
        failures++;

        return;
    }
    fputs("#!/bin/sh\n", stream);
    fputs(body, stream);
    fclose(stream);
    chmod(path, 0700);
}


/* Wait until the descriptor has something, or the rounds are used up. */
static int
wait_readable(struct pty *pty)
{
    struct pollfd wait_for;
    int round;

    wait_for.fd = pty_fd(pty);
    wait_for.events = POLLIN;
    for (round = 0; round < ROUNDS; round++) {
        if (poll(&wait_for, 1, 100) > 0) {
            return 1;
        }
    }

    return 0;
}


/* Read until the program closes the terminal, or until the output holds
 * "until" (when it is not NULL).  Returns the length. */
static size_t
drain(struct pty *pty, char *out, size_t size, const char *until)
{
    size_t length = 0;

    out[0] = '\0';
    for (;;) {
        long got;

        if (until != NULL && strstr(out, until) != NULL) {
            break;
        }
        got = pty_read(pty, out + length, size - length - 1);
        if (got < 0) {
            break;
        }
        if (got == 0) {
            if (wait_readable(pty) == 0) {
                break;
            }
            continue;
        }
        length += conv_size(got);
        out[length] = '\0';
    }

    return length;
}


/* Wait for the end of the process. */
static int
wait_exit(struct pty *pty)
{
    int round;

    for (round = 0; round < ROUNDS; round++) {
        if (pty_poll_exit(pty) != 0) {
            return 1;
        }
        poll(NULL, 0, 10);
    }

    return 0;
}


static void
write_all(struct pty *pty, const char *text)
{
    size_t done = 0;
    size_t length = strlen(text);

    while (done < length) {
        long put = pty_write(pty, text + done, length - done);

        if (put < 0) {
            CHECK(put >= 0);

            return;
        }
        done += conv_size(put);
        if (put == 0) {
            poll(NULL, 0, 10);
        }
    }
}


static int
start(struct pty *pty, const char *program, const char *directory,
      const char *const *env, int columns, int rows)
{
    const char *argv[2];
    char error[200];
    int result;

    argv[0] = program;
    argv[1] = NULL;
    result = pty_open(pty, argv, directory, env, columns, rows, error,
                      sizeof error);
    if (result != 0) {
        printf("FAILED: pty_open: %s\n", error);
        failures++;
    }

    return result;
}


static void
test_output_and_status(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];

    make_script("status.sh", "echo hello\necho second\nexit 3\n", script,
                sizeof script);
    if (start(&pty, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    drain(&pty, out, sizeof out, NULL);
    CHECK(strstr(out, "hello\r\nsecond\r\n") != NULL);
    CHECK(wait_exit(&pty) != 0);
    CHECK(pty.exited == 1);
    CHECK(pty.signaled == 0);
    CHECK(pty.status == 3);
    pty_close(&pty);
    CHECK(pty_fd(&pty) == -1);
    pty_close(&pty);
}


static void
test_signal_status(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];

    make_script("killed.sh", "kill -TERM $$\nsleep 5\n", script,
                sizeof script);
    if (start(&pty, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    drain(&pty, out, sizeof out, NULL);
    CHECK(wait_exit(&pty) != 0);
    CHECK(pty.signaled == 1);
    CHECK(pty.status == SIGTERM);
    pty_close(&pty);
}


static void
test_environment(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];
    const char *env[] = { "LMSB_TERM_TEST=value one", "BADENTRY", NULL };
    char directory[PATH_MAX];

    make_script("env.sh",
                "echo \"T=$TERM C=$COLORTERM V=$LMSB_TERM_TEST\"\n"
                "echo \"D=$(pwd)\"\nif [ -t 0 ] && [ -t 1 ] && [ -t 2 ]; "
                "then echo ISATTY; fi\ntty\nexit 0\n", script,
                sizeof script);
    snprintf(directory, sizeof directory, "%s", root);
    if (start(&pty, script, directory, env, 80, 24) != 0) {
        return;
    }
    drain(&pty, out, sizeof out, NULL);
    CHECK(strstr(out, "T=xterm-256color C=truecolor V=value one") != NULL);
    CHECK(strstr(out, "D=") != NULL);
    CHECK(strstr(out, root) != NULL);
    CHECK(strstr(out, "ISATTY") != NULL);
    CHECK(strstr(out, "/dev/pts/") != NULL);
    wait_exit(&pty);
    pty_close(&pty);
}


static void
test_session(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];
    char expected[64];

    make_script("session.sh",
                "ps -o sid=,pgid=,tpgid= -p $$ | tr -s ' ' | "
                "sed 's/^ //;s/ /,/g;s/^/SESS=/'\n"
                "echo PID=$$\n", script, sizeof script);
    if (start(&pty, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    drain(&pty, out, sizeof out, NULL);
    snprintf(expected, sizeof expected, "PID=%ld", conv_long(pty.pid));
    CHECK(strstr(out, expected) != NULL);
    /* The process is the leader of its session and of its group, and the
     * group is the foreground group of the terminal. */
    snprintf(expected, sizeof expected, "SESS=%ld,%ld,%ld", conv_long(pty.pid),
             conv_long(pty.pid), conv_long(pty.pid));
    CHECK(strstr(out, expected) != NULL);
    wait_exit(&pty);
    pty_close(&pty);
}


static void
test_input(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];

    make_script("input.sh", "read line\necho \"got:$line\"\nexit 0\n",
                script, sizeof script);
    if (start(&pty, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    write_all(&pty, "abc def\n");
    drain(&pty, out, sizeof out, NULL);
    CHECK(strstr(out, "got:abc def\r\n") != NULL);
    wait_exit(&pty);
    pty_close(&pty);
}


static void
test_resize(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];
    char marker[PATH_MAX + 64];

    snprintf(marker, sizeof marker, "%s/winch.txt", root);
    {
        char body[PATH_MAX * 2];

        snprintf(body, sizeof body,
                 "stty size\ntrap 'echo WINCH >> %s' WINCH\n"
                 "echo READY\nread line\nstty size\nexit 0\n", marker);
        make_script("size.sh", body, script, sizeof script);
    }
    if (start(&pty, script, NULL, NULL, 100, 30) != 0) {
        return;
    }
    drain(&pty, out, sizeof out, "READY");
    CHECK(strstr(out, "30 100\r\n") != NULL);
    CHECK(pty.columns == 100);
    CHECK(pty.rows == 30);
    CHECK(pty_resize(&pty, 40, 12) == 0);
    CHECK(pty.columns == 40);
    CHECK(pty.rows == 12);
    CHECK(pty_resize(&pty, 0, 12) != 0);
    write_all(&pty, "\n");
    drain(&pty, out, sizeof out, NULL);
    CHECK(strstr(out, "12 40\r\n") != NULL);
    wait_exit(&pty);
    pty_close(&pty);
    {
        FILE *stream = fopen(marker, "r");
        char line[32] = "";

        CHECK(stream != NULL);
        if (stream != NULL) {
            CHECK(fgets(line, sizeof line, stream) != NULL);
            fclose(stream);
        }
        CHECK(strcmp(line, "WINCH\n") == 0);
    }
}


static void
test_hangup(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];
    char marker[PATH_MAX + 64];
    pid_t pid;
    char body[PATH_MAX * 2];

    snprintf(marker, sizeof marker, "%s/hup.txt", root);
    snprintf(body, sizeof body,
             "trap 'echo got-hup > %s; exit 0' HUP\necho ready\n"
             "while :; do sleep 0.05; done\n", marker);
    make_script("hup.sh", body, script, sizeof script);
    if (start(&pty, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    pid = pty.pid;
    drain(&pty, out, sizeof out, "ready");
    CHECK(strstr(out, "ready") != NULL);
    pty_close(&pty);
    CHECK(pty.exited == 1);
    CHECK(pty.signaled == 0);
    CHECK(pty.status == 0);
    CHECK(kill(pid, 0) != 0 && errno == ESRCH);
    {
        FILE *stream = fopen(marker, "r");
        char line[32] = "";

        CHECK(stream != NULL);
        if (stream != NULL) {
            CHECK(fgets(line, sizeof line, stream) != NULL);
            fclose(stream);
        }
        CHECK(strcmp(line, "got-hup\n") == 0);
    }
}


static void
test_never_exits(void)
{
    struct pty pty;
    char script[PATH_MAX];
    char out[OUTPUT_MAX];
    pid_t pid;

    make_script("stubborn.sh",
                "trap '' HUP\necho ready\nwhile :; do sleep 1; done\n",
                script, sizeof script);
    if (start(&pty, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    pid = pty.pid;
    drain(&pty, out, sizeof out, "ready");
    CHECK(pty_poll_exit(&pty) == 0);
    pty_close(&pty);
    CHECK(pty.exited == 1);
    CHECK(pty.signaled == 1);
    CHECK(pty.status == SIGKILL);
    CHECK(kill(pid, 0) != 0 && errno == ESRCH);
    CHECK(pty_read(&pty, out, sizeof out) == -1);
    CHECK(pty_write(&pty, "x", 1) == -1);
}


static void
test_many(void)
{
    enum { COUNT = 24 };
    struct pty ptys[COUNT];
    char script[PATH_MAX];
    char out[OUTPUT_MAX];
    int i;

    make_script("many.sh", "echo \"number $1\"\nread line\nexit $1\n",
                script, sizeof script);
    for (i = 0; i < COUNT; i++) {
        const char *argv[3];
        char number[16];
        char error[200];

        snprintf(number, sizeof number, "%d", i);
        argv[0] = script;
        argv[1] = number;
        argv[2] = NULL;
        CHECK(pty_open(&ptys[i], argv, NULL, NULL, 80, 24, error,
                       sizeof error) == 0);
    }
    for (i = 0; i < COUNT; i++) {
        char expected[32];

        snprintf(expected, sizeof expected, "number %d\r\n", i);
        drain(&ptys[i], out, sizeof out, expected);
        CHECK(strstr(out, expected) != NULL);
    }
    for (i = COUNT - 1; i >= 0; i--) {
        write_all(&ptys[i], "\n");
        CHECK(wait_exit(&ptys[i]) != 0);
        CHECK(ptys[i].status == i);
        pty_close(&ptys[i]);
    }
}


static void
test_no_leaked_descriptors(void)
{
    struct pty first;
    struct pty second;
    char script[PATH_MAX + 64];
    char listing[PATH_MAX + 64];
    char body[PATH_MAX * 4];
    char out[OUTPUT_MAX];
    int leak[2];

    /* A pipe which the test has open, without close on exec, is not passed
     * to the program, and the master of another terminal is not either. */
    CHECK(pipe(leak) == 0);
    snprintf(listing, sizeof listing, "%s/fds.txt", root);
    snprintf(body, sizeof body, "echo ready\nread line\n"
             "ls -l /proc/$$/fd > %s\ngrep -c ptmx %s\n"
             "grep -c pipe %s\nexit 0\n", listing, listing, listing);
    make_script("fds.sh", body, script, sizeof script);
    if (start(&first, script, NULL, NULL, 80, 24) != 0) {
        return;
    }
    drain(&first, out, sizeof out, "ready");
    if (start(&second, script, NULL, NULL, 80, 24) != 0) {
        pty_close(&first);

        return;
    }
    drain(&second, out, sizeof out, "ready");
    write_all(&second, "\n");
    drain(&second, out, sizeof out, NULL);
    CHECK(strstr(out, "\r\n0\r\n0\r\n") != NULL);
    wait_exit(&second);
    pty_close(&second);
    pty_close(&first);
    close(leak[0]);
    close(leak[1]);
}


static void
test_errors(void)
{
    struct pty pty;
    const char *argv[2];
    char error[200];
    char script[PATH_MAX];
    char path[PATH_MAX + 64];

    argv[0] = "lmsb-no-such-program";
    argv[1] = NULL;
    CHECK(pty_open(&pty, argv, NULL, NULL, 80, 24, error,
                   sizeof error) != 0);
    CHECK_TEXT(error, "lmsb-no-such-program: command not found");
    CHECK(pty_fd(&pty) == -1);
    CHECK(pty.pid == 0);

    make_script("plain.sh", "exit 0\n", script, sizeof script);
    argv[0] = script;
    CHECK(pty_open(&pty, argv, "/lmsb-no-such-directory", NULL, 80, 24,
                   error, sizeof error) != 0);
    CHECK(strstr(error, "not a directory") != NULL);

    snprintf(path, sizeof path, "%s/not-executable", root);
    {
        FILE *stream = fopen(path, "w");

        if (stream != NULL) {
            fputs("data\n", stream);
            fclose(stream);
        }
    }
    argv[0] = path;
    CHECK(pty_open(&pty, argv, NULL, NULL, 80, 24, error,
                   sizeof error) != 0);
    CHECK(strstr(error, "command not found") != NULL);

    argv[0] = "";
    CHECK(pty_open(&pty, argv, NULL, NULL, 80, 24, error,
                   sizeof error) != 0);
}


static void
test_find_program(void)
{
    char path[PATH_MAX];
    char script[PATH_MAX];

    CHECK(pty_find_program("sh", path, sizeof path) == 0);
    CHECK(path[0] == '/');
    CHECK(pty_find_program("/bin/sh", path, sizeof path) == 0);
    CHECK_TEXT(path, "/bin/sh");
    CHECK(pty_find_program("/", path, sizeof path) != 0);
    CHECK(pty_find_program("", path, sizeof path) != 0);
    CHECK(pty_find_program("sh", path, 3) != 0);
    make_script("found.sh", "exit 0\n", script, sizeof script);
    CHECK(pty_find_program(script, path, sizeof path) == 0);
    CHECK_TEXT(path, script);
}


static void
test_shell_default(void)
{
    struct pty pty;
    char error[200];
    char out[OUTPUT_MAX];
    char script[PATH_MAX];

    make_script("myshell.sh", "echo \"my shell $0\"\nexit 5\n", script,
                sizeof script);
    setenv("SHELL", script, 1);
    CHECK(pty_open(&pty, NULL, NULL, NULL, 80, 24, error, sizeof error) ==
          0);
    drain(&pty, out, sizeof out, NULL);
    CHECK(strstr(out, "my shell") != NULL);
    CHECK(wait_exit(&pty) != 0);
    CHECK(pty.status == 5);
    pty_close(&pty);

    setenv("SHELL", "/lmsb/no/such/shell", 1);
    CHECK(pty_open(&pty, NULL, NULL, NULL, 80, 24, error, sizeof error) ==
          0);
    CHECK(pty_write(&pty, "exit 7\n", 7) >= 0);
    CHECK(wait_exit(&pty) != 0);
    CHECK(pty.status == 7);
    pty_close(&pty);
}


static void
on_alarm(int sig)
{
    static const char text[] = "FAILED: watchdog: a terminal hung\n";

    LMSB_UNUSED(sig);
    if (write(1, text, sizeof text - 1) < 0) {
        _exit(2);
    }
    _exit(2);
}


int
main(void)
{
    struct sigaction action;

    memset(&action, 0, sizeof action);
    action.sa_handler = on_alarm;
    sigaction(SIGALRM, &action, NULL);
    alarm(WATCHDOG_SECONDS);
    if (tmp_make_root("lmsb-pty-") != 0) {
        return 1;
    }
    test_find_program();
    test_errors();
    test_output_and_status();
    test_signal_status();
    test_environment();
    test_session();
    test_input();
    test_resize();
    test_hangup();
    test_never_exits();
    test_many();
    test_no_leaked_descriptors();
    test_shell_default();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_pty: all checks passed\n");

    return 0;
}
