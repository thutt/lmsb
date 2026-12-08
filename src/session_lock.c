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
 * The file lock note.  See session_lock.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "session_lock.h"

#include "config.h"
#include "statedir.h"
#include "conv.h"

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>


int
slock_note_path(const char *state_dir, const char *path, char *name,
                size_t size)
{
    int written = snprintf(name, size, "%s/locks/%016llx", state_dir,
                           statedir_hash(path));

    return written < 0 || conv_size(written) >= size;
}


/* Whether a process is alive.  A process of another user which we may not
 * signal is alive too. */
static int
alive(pid_t pid)
{
    if (pid <= 0) {
        return 0;
    }

    return kill(pid, 0) == 0 || errno == EPERM;
}


/* The process number and the path in the note; zero when it is good. */
static int
read_note(const char *name, pid_t *pid, char *path, size_t size)
{
    char *bytes = NULL;
    size_t length = 0;
    long number;
    char *end;
    char *line_end;

    if (config_read_file(name, &bytes, &length) != 0) {
        return 1;
    }
    number = strtol(bytes, &end, 10);
    if (end == bytes || *end != '\n' || number <= 0) {
        free(bytes);

        return 1;
    }
    line_end = strchr(end + 1, '\n');
    if (line_end != NULL) {
        *line_end = '\0';
    }
    snprintf(path, size, "%s", end + 1);
    *pid = conv_int(number);
    free(bytes);

    return 0;
}


enum slock_result
slock_take(const char *state_dir, const char *path, pid_t self, pid_t *other,
           char *message, size_t size)
{
    char name[PATH_MAX + 64];
    char directory[PATH_MAX + 64];
    char held[PATH_MAX];
    char text[PATH_MAX + 64];
    pid_t pid = 0;
    int written;
    mode_t old;

    message[0] = '\0';
    *other = 0;
    if (slock_note_path(state_dir, path, name, sizeof name) != 0) {
        snprintf(message, size, "The lock note name is too long.");

        return SLOCK_ERROR;
    }
    if (read_note(name, &pid, held, sizeof held) == 0 && pid != self &&
        strcmp(held, path) == 0 && alive(pid) != 0) {
        *other = pid;

        return SLOCK_HELD;
    }
    snprintf(directory, sizeof directory, "%s/locks", state_dir);

    /* The directory has mode 0700 and the note 0600, as everything in the
     * state directory (docs/STATE-FORMAT.txt, section 1). */
    old = umask(077);
    if (config_make_path(directory) != 0) {
        umask(old);
        snprintf(message, size, "%s: cannot make the directory.", directory);

        return SLOCK_ERROR;
    }
    written = snprintf(text, sizeof text, "%ld\n%s\n", conv_long(self), path);
    if (written < 0 || conv_size(written) >= sizeof text ||
        config_write_atomic(name, text, conv_size(written), message,
                            size) != 0) {
        umask(old);

        return SLOCK_ERROR;
    }
    umask(old);

    return SLOCK_FREE;
}


void
slock_release(const char *state_dir, const char *path, pid_t self)
{
    char name[PATH_MAX + 64];
    char held[PATH_MAX];
    pid_t pid = 0;

    if (slock_note_path(state_dir, path, name, sizeof name) != 0) {
        return;
    }
    if (read_note(name, &pid, held, sizeof held) == 0 && pid == self) {
        unlink(name);
    }
}
