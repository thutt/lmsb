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
 * Directories on the other end of an ssh connection (item C167).  The list of
 * a directory, the facts about one name and the completion of a name are made
 * by a small script which runs on the other end through the shared connection
 * of src/remote.c (remote_exec); the call waits for the answer, with the loop
 * of the editor running meanwhile when the connection has to be made (a
 * question of ssh is answered in its dialog).  The script uses "find
 * -printf" when the find of the other end has it (GNU find) and "ls -A1p"
 * when not (the names and the kind, but no mode, owner, size or time).
 * docs/manual/program/network.src says what the other end needs.
 */

#ifndef REMDIR_H
#define REMDIR_H

#include "complete.h"
#include "remote.h"

#include <limits.h>
#include <sys/types.h>
#include <time.h>

#define REMDIR_TARGET 256
#define REMDIR_OWNER 48

/* One entry of a directory on the other end. */
struct remdir_entry {
    char name[NAME_MAX + 1];
    char type;                      /* The kind letter of a long listing. */
    mode_t mode;                    /* With the type bits. */
    char owner[REMDIR_OWNER];
    long long size;
    time_t modified;
    char target[REMDIR_TARGET];     /* Where a link points, or empty. */
    int known;                      /* The mode, owner, size and time are. */
};

struct remdir {
    struct remdir_entry *entry;
    size_t count;
};


/* Whether a file of the session can be opened again: a remote name is taken
 * as there (it is looked at when it is read), any other name must exist. */
int
remdir_present(const char *path);


/* The network jobs which the calls below use (the editor sets its own). */
void
remdir_set_net(struct net *net);


/* Whether the calls can be made: a network was set. */
int
remdir_ready(void);


void
remdir_free(struct remdir *list);


/*
 * The entries of a remote directory (not "." and ".."), in the order of the
 * other end.  Returns zero, or nonzero with a sentence in "message".
 */
int
remdir_list(const char *name, struct remdir *list, char *message,
            size_t size);


/*
 * The facts about one remote name, as a link itself (lstat).  "followed" gets
 * the type of what the name leads to, as the type letters of an entry ("?" for
 * a link which leads nowhere).  Returns zero, or nonzero with a sentence.
 */
int
remdir_stat(const char *name, struct remdir_entry *entry, char *followed,
            char *message, size_t size);


/*
 * The part of a remote name before its path, "/ssh:HOST:" (the length), or
 * zero if the name is not a remote name.
 */
size_t
remdir_prefix(const char *name);


/* The remote name with a tilde expanded on the other end (see
 * remote_expand).  A name which is not remote, or has no tilde, is copied.
 * Returns nonzero with a sentence in "message" when it cannot be expanded. */
int
remdir_expand(const char *name, char *out, size_t size, char *message,
              size_t message_size);


/* Run a change on the other end: the kinds are "rename", "delete" (a file or
 * an empty directory), "delete-tree", "mkdir" (with the directories on the
 * way), "chmod" (an octal text) and "copy" (a tree, keeping the modes).  The
 * names "from" and "to" are the remote names of one host.  Returns zero, or
 * nonzero with a sentence. */
int
remdir_change(const char *kind, const char *from, const char *to,
              char *message, size_t size);


/*
 * Completion of a remote name as complete_path does it for a local one: the
 * entries of the directory of the text which start with its last part.  The
 * hook for complete_set_remote.
 */
int
remdir_complete(void *context, const char *text, int dirs_only,
                int ignore_case, struct completion *completion);

#endif
