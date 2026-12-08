/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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
 * Helpers shared by the tests of the configuration, the session state, the
 * colors and the autosave: a private directory made inside TMPDIR (any
 * length), small file functions, a table of system calls of the file layer
 * which fails on demand, and a clock which the test controls.  Nothing here
 * reads the real clock and nothing waits.  A test which includes this file
 * defines _POSIX_C_SOURCE 200809L first, as the other tests do.
 */

#ifndef SESSION_HELPERS_H
#define SESSION_HELPERS_H

#include "files.h"
#include "conv.h"
#include "unused.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Make a directory inside TMPDIR (or /tmp); returns nonzero on failure. */
static inline int
helper_make_root(char *root, size_t size, const char *label)
{
    const char *base = getenv("TMPDIR");
    int length = snprintf(root, size, "%s/%sXXXXXX",
                          base != NULL && base[0] != '\0' ? base : "/tmp",
                          label);

    if (length < 0 || conv_size(length) >= size) {
        return 1;
    }

    return mkdtemp(root) == NULL;
}


static inline void
helper_path(const char *root, const char *name, char *path, size_t size)
{
    int length = snprintf(path, size, "%s/%s", root, name);

    /* A path which does not fit is an empty one, which no test uses. */
    if (length < 0 || conv_size(length) >= size) {
        path[0] = '\0';
    }
}


static inline int
helper_put(const char *path, const char *bytes, size_t length)
{
    FILE *stream = fopen(path, "wb");
    size_t done;

    if (stream == NULL) {
        return 1;
    }
    done = fwrite(bytes, 1, length, stream);

    return fclose(stream) != 0 || done != length;
}


/* Read a whole file (NUL terminated block from malloc, or NULL). */
static inline char *
helper_get(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *bytes = NULL;
    size_t used = 0;
    size_t capacity = 0;

    if (stream == NULL) {
        return NULL;
    }
    for (;;) {
        char *bigger;
        size_t got;

        if (capacity - used < 4096) {
            capacity = capacity * 2 + 8192;
            bigger = realloc(bytes, capacity);
            if (bigger == NULL) {
                free(bytes);
                fclose(stream);

                return NULL;
            }
            bytes = bigger;
        }
        got = fread(bytes + used, 1, capacity - used - 1, stream);
        if (got == 0) {
            break;
        }
        used += got;
    }
    fclose(stream);
    bytes[used] = '\0';
    *length = used;

    return bytes;
}


/* The file has exactly these bytes. */
static inline int
helper_file_is(const char *path, const char *bytes, size_t length)
{
    size_t got_length = 0;
    char *got = helper_get(path, &got_length);
    int same = got != NULL && got_length == length &&
        memcmp(got, bytes, length) == 0;

    free(got);

    return same;
}


static inline int
helper_exists(const char *path)
{
    struct stat info;

    return lstat(path, &info) == 0;
}


/* The number of entries of a directory, not counting . and .. */
static inline int
helper_count_entries(const char *path)
{
    DIR *directory = opendir(path);
    struct dirent *entry;
    int count = 0;

    if (directory == NULL) {
        return -1;
    }
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 &&
            strcmp(entry->d_name, "..") != 0) {
            count++;
        }
    }
    closedir(directory);

    return count;
}


/* Remove a directory tree which the test made. */
static inline void
helper_remove_tree(const char *path)
{
    struct stat info;
    DIR *directory;
    struct dirent *entry;

    if (lstat(path, &info) != 0) {
        return;
    }
    if (S_ISDIR(info.st_mode) == 0) {
        unlink(path);

        return;
    }
    directory = opendir(path);
    if (directory != NULL) {
        while ((entry = readdir(directory)) != NULL) {
            char child[PATH_MAX * 2];
            int length;

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            length = snprintf(child, sizeof child, "%s/%s", path,
                              entry->d_name);
            if (length > 0 && conv_size(length) < sizeof child) {
                helper_remove_tree(child);
            }
        }
        closedir(directory);
    }
    rmdir(path);
}


/*
 * A table of system calls of the file layer which fails on demand: the call
 * of the kind with the number "helper_fail_at[kind]" (from one) and every
 * later one of that kind fail with EIO.  Zero means never.  The counters
 * count the calls.
 */
enum helper_call {
    HELPER_WRITE,
    HELPER_FSYNC,
    HELPER_CLOSE,
    HELPER_RENAME,
    HELPER_CALLS
};

static int helper_calls[HELPER_CALLS];
static int helper_fail_at[HELPER_CALLS];


static inline int
helper_fails(enum helper_call kind)
{
    helper_calls[kind]++;

    return helper_fail_at[kind] != 0 &&
        helper_calls[kind] >= helper_fail_at[kind];
}


static inline ssize_t
helper_write(int fd, const void *bytes, size_t length)
{
    if (helper_fails(HELPER_WRITE) != 0) {
        errno = EIO;

        return -1;
    }

    return file_real_ops()->write(fd, bytes, length);
}


static inline int
helper_fsync(int fd)
{
    if (helper_fails(HELPER_FSYNC) != 0) {
        errno = EIO;

        return -1;
    }

    return file_real_ops()->fsync(fd);
}


static inline int
helper_close(int fd)
{
    if (helper_fails(HELPER_CLOSE) != 0) {
        file_real_ops()->close(fd);
        errno = EIO;

        return -1;
    }

    return file_real_ops()->close(fd);
}


static inline int
helper_rename(const char *from, const char *to)
{
    if (helper_fails(HELPER_RENAME) != 0) {
        errno = EIO;

        return -1;
    }

    return file_real_ops()->rename(from, to);
}


static const struct file_ops helper_ops = {
    helper_write, helper_fsync, helper_close, helper_rename, NULL
};


/* Install the failing table, with nothing failing and the counters at zero. */
static inline void
helper_ops_start(void)
{
    int i;

    for (i = 0; i < HELPER_CALLS; i++) {
        helper_calls[i] = 0;
        helper_fail_at[i] = 0;
    }
    file_set_ops(&helper_ops);
}


/* Put the real system calls back. */
static inline void
helper_ops_stop(void)
{
    file_set_ops(NULL);
}


/* A clock which only moves when the test says so. */
static long long helper_now;


static inline long long
helper_clock(void *context)
{
    LMSB_UNUSED(context);

    return helper_now;
}

#endif
