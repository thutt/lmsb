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
 * Helpers of the tests which run programs: a directory which mkdtemp makes
 * inside TMPDIR (of any length), files written into it, and its removal at
 * the end.  Used by test_jobs.c, test_errors.c and test_macro_build.c.
 */

#ifndef TEST_TMP_H
#define TEST_TMP_H

#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char root[PATH_MAX];


/* Make every run of slashes in a path one slash. */
static inline void
collapse_slashes(char *path)
{
    size_t to = 0;
    size_t from;

    for (from = 0; path[from] != '\0'; from++) {
        if (path[from] != '/' || from == 0 || path[from - 1] != '/') {
            path[to] = path[from];
            to++;
        }
    }
    path[to] = '\0';
}


/* Make the directory of the test.  Returns nonzero if it failed. */
static inline int
tmp_make_root(const char *prefix)
{
    const char *base = getenv("TMPDIR");
    char template[PATH_MAX];

    snprintf(template, sizeof template, "%s/%sXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp", prefix);
    collapse_slashes(template);
    if (mkdtemp(template) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    snprintf(root, sizeof root, "%s", template);

    return 0;
}


static inline void
tmp_remove_tree(const char *path)
{
    DIR *dir;
    struct dirent *entry;
    struct stat info;

    if (lstat(path, &info) != 0) {
        return;
    }
    if (S_ISDIR(info.st_mode) == 0) {
        unlink(path);

        return;
    }
    chmod(path, 0700);
    dir = opendir(path);
    if (dir != NULL) {
        while ((entry = readdir(dir)) != NULL) {
            char child[PATH_MAX * 2];
            size_t path_length = strlen(path);
            size_t name_length = strlen(entry->d_name);

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0 ||
                path_length + name_length + 2 > sizeof child) {
                continue;
            }
            memcpy(child, path, path_length);
            child[path_length] = '/';
            memcpy(child + path_length + 1, entry->d_name, name_length + 1);
            tmp_remove_tree(child);
        }
        closedir(dir);
    }
    rmdir(path);
}


/* The path of a name inside a directory of the test ("" is the root). */
static inline void
tmp_path(char *path, size_t size, const char *directory, const char *name)
{
    if (directory[0] == '\0') {
        snprintf(path, size, "%s/%s", root, name);
    } else {
        snprintf(path, size, "%s/%s/%s", root, directory, name);
    }
}


/* Remove the files of a directory inside the root (and the directory). */
static inline void
tmp_remove_tree_contents(const char *directory)
{
    char path[PATH_MAX * 2];

    tmp_path(path, sizeof path, "", directory);
    tmp_remove_tree(path);
}


/* Make a directory inside the root. */
static inline void
tmp_mkdir(const char *directory)
{
    char path[PATH_MAX * 2];

    tmp_path(path, sizeof path, "", directory);
    mkdir(path, 0755);
}


/* Write a file (the bytes of "text") into a directory of the test.  An
 * executable file gets the mode 0755. */
static inline void
tmp_write(const char *directory, const char *name, const char *text,
          int executable)
{
    char path[PATH_MAX * 2];
    FILE *stream;

    tmp_path(path, sizeof path, directory, name);
    stream = fopen(path, "wb");
    if (stream == NULL) {
        printf("FAILED: cannot write %s: %s\n", path, strerror(errno));

        return;
    }
    fputs(text, stream);
    fclose(stream);
    chmod(path, executable != 0 ? 0755 : 0644);
}

#endif
