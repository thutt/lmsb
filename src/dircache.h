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
 * The directories which macros have read for the code of the editor which
 * cannot wait (the lists of dired, the facts about a name, the completion of
 * a name at a prompt).  A macro module which serves the names of another
 * computer reads a directory with a job and gives the text of the listing to
 * dircache_put (the macro primitive dircache_put); the C code then finds the
 * entries here.  Nothing in this file knows how a directory was read.
 *
 * A listing is text, one entry on each line, the fields separated by tabs:
 * the type letter of the entry (a letter of "find -printf %y", f for a file),
 * the mode in octal, the owner, the size, the time of the change in seconds,
 * the target of a link, the type letter of what a link leads to ("?" for a
 * link which leads nowhere), and the name.  The entries named "." and ".."
 * give the facts of the directory and of its parent.  A text which starts
 * with "!" and a sentence (and nothing else) says that the directory could
 * not be read; the sentence is then what a read of it fails with.  The
 * directory itself is named as a whole name, with its prefix (for example
 * /ssh:HOST:/DIRECTORY).
 */

#ifndef DIRCACHE_H
#define DIRCACHE_H

#include "complete.h"

#include <limits.h>
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

#define DIRCACHE_TARGET 256
#define DIRCACHE_OWNER 48
#define DIRCACHE_DIRS 8

/* One entry of a directory. */
struct dircache_entry {
    char name[NAME_MAX + 1];
    char type;                      /* The kind letter of a long listing. */
    mode_t mode;                    /* With the type bits. */
    char owner[DIRCACHE_OWNER];
    long long size;
    time_t modified;
    char target[DIRCACHE_TARGET];   /* Where a link points, or empty. */
    char followed;                  /* The type of what a link leads to. */
    int known;                      /* The mode, owner, size and time are. */
};

#define DIRCACHE_ERROR 512

struct dircache_dir {
    char *path;
    struct dircache_entry *entry;
    size_t count;
    char error[DIRCACHE_ERROR];     /* Why it cannot be read, or empty. */
    unsigned long used;             /* For the choice of the one to drop. */
};


/* Make the name of a directory the way the cache keeps it: without a slash
 * at the end, except the root of a host.  Returns nonzero if it is too
 * long. */
int
dircache_key(const char *path, char *key, size_t size);


/* Keep the directory of a listing (see above), replacing an older one of
 * the same name.  Returns zero, or nonzero with a sentence in "message". */
int
dircache_put(const char *path, const char *text, char *message, size_t size);


/* The directory, or NULL when it was not given (or was forgotten). */
const struct dircache_dir *
dircache_get(const char *path);


/* Forget a directory (nothing happens if it is not there), and forget all. */
void
dircache_forget(const char *path);


void
dircache_forget_all(void);


/* Forget the directory which holds the name (after a change of the name). */
void
dircache_forget_parent(const char *path);


/*
 * The facts about one name, as a link itself.  The directory of the name, or
 * the name as a directory, must be there.  Returns zero; or one when no
 * directory is known which could tell (entry is then an unknown file, type
 * "-"); or two with a sentence in "message" when the name is not there.
 */
int
dircache_stat(const char *path, struct dircache_entry *entry, char *message,
              size_t size);


/*
 * The command which is asked to read a directory when a call finds it
 * missing (the completion of a name): the macro is queued with the whole
 * name of the directory as its argument.  See dircache_set_want.
 */
typedef void (*dircache_want_fn)(void *context, const char *directory);

void
dircache_set_want(dircache_want_fn function, void *context);


/* Tell the want function that a call needed the directory and did not find
 * it, and remember that a person waits for it: dircache_take_ready then says
 * so when a directory has been given.  Without a want function nothing
 * happens. */
void
dircache_miss(const char *directory);


/* A person who waits at a prompt for the completion of a name which asked for
 * a directory (dircache_complete found it missing) is told when a directory
 * has been given since: this returns nonzero once for each such change and
 * clears it. */
int
dircache_take_ready(void);


/* Completion of a name as complete_path does it for a local one: the
 * entries of the directory of the text which start with its last part.  The
 * hook for complete_set_remote.  When the directory is not there, the want
 * function is called and the answer is empty. */
int
dircache_complete(void *context, const char *text, int dirs_only,
                  int ignore_case, struct completion *completion);

#endif
