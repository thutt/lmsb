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
 * Buffers for the files which macro handlers serve (the remote files of the
 * module remote, for one).  Two things live here: the opening of a file into
 * a buffer of its own (used by the control server and by edit_file for a
 * remote name), and the hooks which let the file handlers of the core put
 * what they read into the table of buffers.
 */

#ifndef FILEBUF_H
#define FILEBUF_H

#include "bufferlist.h"
#include "files.h"
#include "macro_edit.h"
#include "window.h"

struct editor;


/*
 * Open a file into a buffer of its own.  If a buffer holds that path already
 * it is the result and "existing" is set.  Otherwise a new buffer is made and
 * the file is read into it (a file of a handler starts a job and gives
 * FILES_PENDING, and the buffer is filled when the text arrives).  With
 * "show" the buffer is shown in the current window; without it the current
 * window keeps its buffer.  An error leaves no buffer.  The message of the
 * file layer is in "text".
 */
enum files_status
filebuf_open(struct bufferlist *list, struct windows *windows,
             struct macro_editor *macros, const char *path, int show,
             struct bufent **result, int *existing, char *text, size_t size);


/* Connect the file handlers of the core to the table of buffers. */
void
filebuf_attach(struct editor *editor);

#endif
