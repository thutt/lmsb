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
 * The names of files on other systems: /ssh:HOST:/PATH or
 * /ssh:USER@HOST:/PATH.  The module remote (macros/remote.cb) serves them;
 * the code of the editor only needs to tell such a name from another and to
 * cut it in its parts.
 */

#ifndef REMNAME_H
#define REMNAME_H

#include <stddef.h>

#define HOST_MAX 256

/* The most bytes of the owner and of the link target of an entry of a remote
 * directory. */
#define REMDIR_TARGET 256
#define REMDIR_OWNER 48

/* Whether a name is a remote name: it starts with "/ssh:" and has a second
 * colon. */
int
remote_is_name(const char *name);


/*
 * Cut a remote name into the host (USER@HOST or HOST) and the path.  The host
 * is made of letters, digits and . _ - @ + and does not begin with a dash.
 * Returns zero, or nonzero with a sentence in "message".
 */
int
remote_parse(const char *name, char *host, size_t host_size, char *path,
             size_t path_size, char *message, size_t message_size);


/* The part of a remote name before its path, "/ssh:HOST:" (the length), or
 * zero if the name is not a remote name. */
size_t
remote_prefix(const char *name);


/* Whether a file of the session can be opened again: a remote name is taken
 * as there (it is looked at when it is read), any other name must exist. */
int
remote_present(const char *path);

#endif
