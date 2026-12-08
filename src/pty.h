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
 * Pseudo terminals: a program which runs on a terminal of its own.  A
 * struct pty holds the master side of a pseudo terminal and the process which
 * runs on the slave side.  The process is a session leader, the pseudo
 * terminal is its controlling terminal, and its environment says TERM=
 * xterm-256color and COLORTERM=truecolor.  The size of the terminal is set
 * with pty_resize, which also sends SIGWINCH to the foreground process group.
 *
 * Nothing blocks.  The master descriptor is nonblocking: pty_read returns
 * what is there, and pty_write writes what the kernel takes.  The caller
 * waits for the descriptor (pty_fd) with poll(2) together with its other
 * descriptors.  No system() and no popen() are used, and no signal handler
 * is installed.
 *
 * Ending.  pty_close sends SIGHUP to the process group of the program,
 * waits up to PTY_GRACE_MS for it to end, then sends SIGKILL to the process
 * by its process id and to its group, and reaps it with waitpid, so that no
 * zombie stays.  A process which ended by itself is reaped by pty_poll_exit,
 * which gives the exit status.  The design is in docs/TERMINAL-DESIGN.txt.
 */

#ifndef PTY_H
#define PTY_H

#include <stddef.h>
#include <sys/types.h>

/* The time which pty_close waits for the program after SIGHUP, in
 * milliseconds. */
#define PTY_GRACE_MS 1000

/* The value of the environment variable TERM of the program. */
#define PTY_TERM_NAME "xterm-256color"

struct pty {
    int master;         /* The master descriptor, or -1 once closed. */
    pid_t pid;          /* The process, or zero when it has been reaped. */
    int exited;         /* Not zero once the process was reaped. */
    int signaled;       /* Not zero if a signal ended the process. */
    int status;         /* The exit status, or the number of the signal. */
    int columns;
    int rows;
};

/*
 * Look for a program the way a shell does: a name with a slash is used as it
 * is, any other name is looked for in the directories of PATH.  Returns zero
 * and the path of an executable regular file in "path", or nonzero.
 */
int
pty_find_program(const char *name, char *path, size_t size);


/*
 * Start a program on a new pseudo terminal.  "argv" is the program and its
 * arguments (a list ended by NULL; the program is looked for in PATH); with
 * NULL the shell of the person is run: $SHELL if it names a program, else
 * /bin/sh.  "directory" is the working directory (NULL keeps the current
 * one).  "env" is a list of "NAME=value" strings ended by NULL which are set
 * in the environment of the program (NULL adds nothing).  The size is
 * columns by rows.  Returns zero, or nonzero with a sentence in "error": a
 * program which is not there ("NAME: command not found"), a directory which
 * does not exist, no pseudo terminal, no process.
 */
int
pty_open(struct pty *pty, const char *const *argv, const char *directory,
         const char *const *env, int columns, int rows, char *error,
         size_t size);


/* The master descriptor, for poll(2); -1 when the pty is closed. */
int
pty_fd(const struct pty *pty);


/*
 * Read what the program wrote.  Returns the number of bytes (more than
 * zero), zero when there is nothing to read now, and -1 when the program has
 * closed its side of the terminal and everything was read.
 */
long
pty_read(struct pty *pty, char *data, size_t size);


/* Write to the program.  Returns the number of bytes written, which may be
 * less than "length" or zero when the terminal does not take more now, and -1
 * on an error. */
long
pty_write(struct pty *pty, const char *data, size_t length);


/* Change the size of the terminal; the program gets SIGWINCH.  Returns zero,
 * or nonzero if it failed. */
int
pty_resize(struct pty *pty, int columns, int rows);


/* Has the process ended?  Reaps it and sets exited, status and signaled.
 * Returns nonzero once it has ended. */
int
pty_poll_exit(struct pty *pty);


/* The process group is told SIGHUP, then SIGKILL after PTY_GRACE_MS; the
 * process is reaped, the descriptor closed.  Safe to call twice. */
void
pty_close(struct pty *pty);

#endif
