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
 * Changes of the directories on the other end of an ssh connection (item
 * C167): rename, delete, copy, make a directory, change the mode, and the
 * expansion of a tilde.  A small script runs on the other end through the
 * shared connection of src/remote.c (remote_exec); the call waits for the
 * answer, with the loop of the editor running meanwhile when the connection
 * has to be made.  The lists of directories and the facts about a name are
 * read by the macro module remote and kept in src/dircache.c.
 */

#ifndef REMDIR_H
#define REMDIR_H

#include "remote.h"

#include <limits.h>
#include <sys/types.h>
#include <time.h>

#define REMDIR_TARGET 256
#define REMDIR_OWNER 48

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


#endif
