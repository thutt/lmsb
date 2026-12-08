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
 * The primitives of the macro language for the table of buffers, the windows
 * and the bookmarks (docs/MACRO-PRIMITIVES.txt, docs/WINDOW-DESIGN.txt), and
 * the three functions which the other primitives call: the question at the
 * exit, and the saving and the restoring of the layout and the bookmarks in
 * the session state.
 *
 * They find the table and the windows through the pointers "buffers" and
 * "windows" of struct macro_editor.  Numbers of buffers and windows are the
 * ids of bufferlist.h and window.h.  Lines and columns count from one, as in
 * all primitives of the macro language.
 */

#ifndef MACRO_WINDOWS_H
#define MACRO_WINDOWS_H

#include "macro.h"
#include "macro_edit.h"
#include "state.h"

/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor.  Returns nonzero on an error (a name already registered). */
int
macro_windows_register(struct macro_engine *engine);


/*
 * Leaving the editor: ask about every buffer which is modified and is not the
 * current one (the current one is the business of the caller), one question
 * for each: "y" writes it, "n" leaves it, Esc cancels.  Returns 1 if the
 * editor may go on leaving, and 0 if not.  A scratch buffer is never asked
 * about.
 */
int
macro_windows_may_exit(struct macro_call *call, struct macro_editor *ed);


/* How many buffers other than the current one, and not scratch buffers, have
 * changes which are not saved. */
size_t
macro_windows_modified_others(const struct macro_editor *ed);


/* Write every such buffer.  Stops at the first which cannot be written
 * (the message says why) and returns 0; returns 1 if all were written. */
int
macro_windows_save_others(struct macro_call *call, struct macro_editor *ed);


/* The name of the current buffer (never NULL). */
const char *
macro_windows_buffer_name(const struct macro_editor *ed);


/* Put into the state what this module keeps: the files of the buffers which
 * are not current (so the current file, which the caller notes last, stays
 * first), the bookmarks, and the section "windows". */
void
macro_windows_state_save(struct macro_editor *ed,
                         struct session_state *state);


/* After the first file of the state is open: open the other files, take the
 * bookmarks, and restore the layout of the windows.  A file which is gone is
 * left out.  Returns how many files were opened. */
size_t
macro_windows_state_restore(struct macro_editor *ed,
                            const struct session_state *state);

#endif
