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
 * Pseudo terminals.  See pty.h.
 */

#define _XOPEN_SOURCE 700

#include "pty.h"
#include "oserr.h"
#include "conv.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define PTY_ARGS_MAX 64
#define PTY_CLOSE_LIMIT 4096
#define PTY_POLL_STEP_MS 10
#define PTY_SIGNALS 64


/* Is the path an executable file which is not a directory? */
static int
executable_file(const char *path)
{
    struct stat info;

    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return 0;
    }

    return access(path, X_OK) == 0;
}


int
pty_find_program(const char *name, char *path, size_t size)
{
    const char *search;
    const char *start;

    if (name[0] == '\0') {
        return 1;
    }
    if (strchr(name, '/') != NULL) {
        if (executable_file(name) == 0 || strlen(name) >= size) {
            return 1;
        }
        snprintf(path, size, "%s", name);

        return 0;
    }
    search = getenv("PATH");
    if (search == NULL || search[0] == '\0') {
        search = "/usr/bin:/bin";
    }
    start = search;
    for (;;) {
        const char *end = strchr(start, ':');
        size_t length = end != NULL ? conv_size(end - start) : strlen(start);
        char candidate[PATH_MAX];
        int count;

        if (length == 0) {
            count = snprintf(candidate, sizeof candidate, "./%s", name);
        } else {
            count = snprintf(candidate, sizeof candidate, "%.*s/%s",
                             conv_uint_to_int(length), start, name);
        }
        if (count > 0 && conv_size(count) < sizeof candidate &&
            conv_size(count) < size && executable_file(candidate) != 0) {
            snprintf(path, size, "%s", candidate);

            return 0;
        }
        if (end == NULL) {
            break;
        }
        start = end + 1;
    }

    return 1;
}


static void
set_error(char *error, size_t size, const char *before, const char *text)
{
    if (size > 0) {
        snprintf(error, size, "%s%s", before, text);
    }
}


/* Set the size of the terminal of a master descriptor. */
static int
set_window_size(int master, int columns, int rows)
{
    struct winsize size;

    memset(&size, 0, sizeof size);
    size.ws_col = columns > 0 && columns < 30000 ? conv_ushort(columns) : 80;
    size.ws_row = rows > 0 && rows < 30000 ? conv_ushort(rows) : 24;

    return ioctl(master, TIOCSWINSZ, &size);
}


/* Free a list of copied strings. */
static void
free_list(char **list, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(list[i]);
    }
}


/* What the child does between fork and exec; it never returns. */
static void
child_run(const char *slave_name, const char *directory,
          const char *const *env, const char *program, char *const *args,
          int columns, int rows)
{
    int slave;
    int fd;
    int limit;
    int sig;
    sigset_t none;
    size_t i;

    setsid();
    slave = open(slave_name, O_RDWR);
    if (slave < 0) {
        _exit(127);
    }
    ioctl(slave, TIOCSCTTY, 0);
    set_window_size(slave, columns, rows);
    dup2(slave, 0);
    dup2(slave, 1);
    dup2(slave, 2);
    limit = conv_int(sysconf(_SC_OPEN_MAX));
    if (limit < 0 || limit > PTY_CLOSE_LIMIT) {
        limit = PTY_CLOSE_LIMIT;
    }
    for (fd = 3; fd < limit; fd++) {
        close(fd);
    }
    for (sig = 1; sig <= PTY_SIGNALS; sig++) {
        if (sig != SIGKILL && sig != SIGSTOP) {
            signal(sig, SIG_DFL);
        }
    }
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    if (directory != NULL && chdir(directory) != 0) {
        _exit(126);
    }
    setenv("TERM", PTY_TERM_NAME, 1);
    setenv("COLORTERM", "truecolor", 1);
    for (i = 0; env != NULL && env[i] != NULL; i++) {
        char name[256];
        const char *equals = strchr(env[i], '=');

        if (equals == NULL || conv_size(equals - env[i]) >= sizeof name) {
            continue;
        }
        memcpy(name, env[i], conv_size(equals - env[i]));
        name[equals - env[i]] = '\0';
        setenv(name, equals + 1, 1);
    }
    execv(program, args);
    _exit(127);
}


int
pty_open(struct pty *pty, const char *const *argv, const char *directory,
         const char *const *env, int columns, int rows, char *error,
         size_t size)
{
    const char *shell_argv[2];
    char program[PATH_MAX];
    char slave_name[PATH_MAX];
    char *args[PTY_ARGS_MAX + 1];
    size_t count = 0;
    const char *name;
    const char *slave;
    struct stat info;
    int master;
    pid_t pid;

    memset(pty, 0, sizeof *pty);
    pty->master = -1;
    if (argv == NULL) {
        shell_argv[0] = getenv("SHELL");
        if (shell_argv[0] == NULL || shell_argv[0][0] == '\0' ||
            pty_find_program(shell_argv[0], program, sizeof program) != 0) {
            shell_argv[0] = "/bin/sh";
        }
        shell_argv[1] = NULL;
        argv = shell_argv;
    }
    name = argv[0];
    if (name == NULL || name[0] == '\0') {
        set_error(error, size, "", "No program to run.");

        return 1;
    }
    if (pty_find_program(name, program, sizeof program) != 0) {
        set_error(error, size, name, ": command not found");

        return 1;
    }
    if (directory != NULL &&
        (stat(directory, &info) != 0 || !S_ISDIR(info.st_mode))) {
        set_error(error, size, directory, ": not a directory");

        return 1;
    }
    while (argv[count] != NULL && count < PTY_ARGS_MAX) {
        args[count] = strdup(argv[count]);
        if (args[count] == NULL) {
            free_list(args, count);
            set_error(error, size, "", "Out of memory.");

            return 1;
        }
        count++;
    }
    args[count] = NULL;

    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0) {
        free_list(args, count);
        set_error(error, size, "Cannot open a pseudo terminal: ",
                  strerror(errno));

        return 1;
    }
    slave = NULL;
    if (grantpt(master) == 0 && unlockpt(master) == 0) {
        slave = ptsname(master);
    }
    if (slave == NULL || strlen(slave) >= sizeof slave_name) {
        close(master);
        free_list(args, count);
        set_error(error, size, "", "Cannot set up a pseudo terminal.");

        return 1;
    }
    snprintf(slave_name, sizeof slave_name, "%s", slave);
    set_window_size(master, columns, rows);
    fcntl(master, F_SETFD, FD_CLOEXEC);
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);

    pid = fork();
    if (pid < 0) {
        close(master);
        free_list(args, count);
        set_error(error, size, "Cannot start a process: ",
                  strerror(errno));

        return 1;
    }
    if (pid == 0) {
        child_run(slave_name, directory, env, program, args, columns, rows);
    }
    free_list(args, count);
    pty->master = master;
    pty->pid = pid;
    pty->columns = columns;
    pty->rows = rows;

    return 0;
}


int
pty_fd(const struct pty *pty)
{
    return pty->master;
}


long
pty_read(struct pty *pty, char *data, size_t size)
{
    ssize_t got;

    if (pty->master < 0) {
        return -1;
    }
    got = read(pty->master, data, size);
    if (got > 0) {
        return got;
    }
    if (got == 0) {
        return -1;
    }
    if (oserr_would_block(errno) != 0 || errno == EINTR) {
        return 0;
    }

    return -1;
}


long
pty_write(struct pty *pty, const char *data, size_t length)
{
    ssize_t put;

    if (pty->master < 0) {
        return -1;
    }
    if (length == 0) {
        return 0;
    }
    put = write(pty->master, data, length);
    if (put >= 0) {
        return put;
    }
    if (oserr_would_block(errno) != 0 || errno == EINTR) {
        return 0;
    }

    return -1;
}


int
pty_resize(struct pty *pty, int columns, int rows)
{
    if (pty->master < 0 || columns <= 0 || rows <= 0) {
        return 1;
    }
    if (set_window_size(pty->master, columns, rows) != 0) {
        return 1;
    }
    pty->columns = columns;
    pty->rows = rows;
    if (pty->exited == 0 && pty->pid > 0) {
        kill(-pty->pid, SIGWINCH);
    }

    return 0;
}


/* Record the end of the process from the status of waitpid. */
static void
record_status(struct pty *pty, int status)
{
    pty->exited = 1;
    pty->pid = 0;
    if (WIFSIGNALED(status)) {
        pty->signaled = 1;
        pty->status = WTERMSIG(status);
    } else {
        pty->signaled = 0;
        pty->status = WEXITSTATUS(status);
    }
}


int
pty_poll_exit(struct pty *pty)
{
    int status = 0;
    pid_t result;

    if (pty->exited != 0) {
        return 1;
    }
    if (pty->pid <= 0) {
        return 0;
    }
    result = waitpid(pty->pid, &status, WNOHANG);
    if (result == pty->pid) {
        record_status(pty, status);
    } else if (result < 0 && errno == ECHILD) {
        pty->exited = 1;
        pty->pid = 0;
        pty->status = 0;
    }

    return pty->exited;
}


void
pty_close(struct pty *pty)
{
    int steps;

    if (pty->exited == 0 && pty->pid > 0) {
        pid_t pid = pty->pid;

        kill(-pid, SIGHUP);
        kill(-pid, SIGCONT);
        if (pty->master >= 0) {
            close(pty->master);
            pty->master = -1;
        }
        for (steps = 0; steps < PTY_GRACE_MS / PTY_POLL_STEP_MS; steps++) {
            if (pty_poll_exit(pty) != 0) {
                break;
            }
            poll(NULL, 0, PTY_POLL_STEP_MS);
        }
        if (pty->exited == 0) {
            int status = 0;

            kill(pid, SIGKILL);
            kill(-pid, SIGKILL);
            if (waitpid(pid, &status, 0) == pid) {
                record_status(pty, status);
            } else {
                pty->exited = 1;
                pty->pid = 0;
            }
        }
    }
    if (pty->master >= 0) {
        close(pty->master);
        pty->master = -1;
    }
}
