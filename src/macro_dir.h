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
 * The primitives of the directory editor (macros/dired.cb): dir_list,
 * file_stat, dir_absolute, dir_match, rename_file, copy_file, make_directory,
 * delete_file, chmod_file and inq_dir_error, and the key map of a buffer
 * (set_buffer_keyboard and inq_buffer_keyboard).  The list, the arguments
 * and what each returns are in docs/MACRO-PRIMITIVES.txt and in part 9.21 of
 * docs/MACRO-REFERENCE.txt.
 *
 * A failure is never an error of the macro: the primitive returns 0 (or -1
 * for dir_list) and keeps the text of the reason, which inq_dir_error gives.
 *
 * All access to the file system goes through the table struct dir_ops, so
 * that a test can make any one call fail and can give the owners of the
 * files fixed names.  The default table holds the real system calls.
 */

#ifndef MACRO_DIR_H
#define MACRO_DIR_H

#include "macro.h"
#include "macro_edit.h"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

struct dir_ops {
    DIR *(*opendir)(const char *path);
    struct dirent *(*readdir)(DIR *dir);
    int (*closedir)(DIR *dir);
    int (*lstat)(const char *path, struct stat *info);
    int (*stat)(const char *path, struct stat *info);
    int (*rename)(const char *from, const char *to);
    int (*mkdir)(const char *path, mode_t mode);
    int (*unlink)(const char *path);
    int (*rmdir)(const char *path);
    int (*chmod)(const char *path, mode_t mode);
    ssize_t (*readlink)(const char *path, char *text, size_t size);
    int (*symlink)(const char *target, const char *path);
    int (*open)(const char *path, int flags, mode_t mode);
    ssize_t (*read)(int fd, void *bytes, size_t length);
    ssize_t (*write)(int fd, const void *bytes, size_t length);
    int (*close)(int fd);

    /* Writes the name of the owner of a user number; returns nonzero when
     * there is none (the number is then written as text). */
    int (*owner)(uid_t user, char *name, size_t size);
};


/* Use other system calls (a table which must stay valid), or the real ones
 * with NULL.  For tests. */
void
macro_dir_set_ops(const struct dir_ops *ops);


/* The real system calls, to copy into a table of a test. */
const struct dir_ops *
macro_dir_real_ops(void);


/* The call of dircache_set_want: the context is the core of the macros.  It
 * queues the command which dircache_want gave.  macro_dir_unwant forgets the
 * command. */
void
macro_dir_want(void *context, const char *directory);


void
macro_dir_unwant(void);


/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor (macro_edit_register sets it).  Returns nonzero on an error
 * (a name already registered). */
int
macro_dir_register(struct macro_engine *engine);


/* Forget the reason of the last failure, and keep a new one (the path, a
 * colon and the text of the error number) for inq_dir_error.  For the
 * primitives of macro_path.c. */
void
macro_dir_clear_error(void);


void
macro_dir_set_error(const char *path, int number);


/* The key map of the current buffer (set_buffer_keyboard), or 0 for none.
 * The editor looks keys up in it as in the local map. */
int
macro_dir_buffer_map(const struct macro_editor *editor);

#endif
