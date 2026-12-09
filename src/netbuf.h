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
 * Buffers for files and for network text.  Two things live here: the opening
 * of a file into a buffer of its own (used by the control server and by
 * edit_file for a remote name), and the hooks which let the network jobs of
 * remote.h put what they read into the table of buffers.
 */

#ifndef NETBUF_H
#define NETBUF_H

#include "bufferlist.h"
#include "files.h"
#include "remote.h"
#include "window.h"

struct editor;


/*
 * Open a file into a buffer of its own.  If a buffer holds that path already
 * it is the result and "existing" is set.  Otherwise a new buffer is made and
 * the file is read into it (a remote name starts a job and gives
 * FILES_PENDING, and the buffer is filled when the text arrives).  With
 * "show" the buffer is shown in the current window; without it the current
 * window keeps its buffer.  An error leaves no buffer.  The message of the
 * file layer is in "text".
 */
enum files_status
netbuf_open(struct bufferlist *list, struct windows *windows,
            struct net *net, const char *path, int show,
            struct bufent **result, int *existing, char *text, size_t size);


/* Connect the network jobs of the editor to its table of buffers. */
void
netbuf_attach(struct editor *editor);

#endif
