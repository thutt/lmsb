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
 * The primitives of the macro language which the original has for the file
 * system (cd, del, exist, file_pattern, find_file, getwd) and for small
 * things of the system (beep, date, time, version).  The list, the arguments
 * and what each returns are in docs/MACRO-PRIMITIVES.txt.
 *
 * A failure of the file system is never an error of the macro: the primitive
 * writes the message (marked as an error), returns zero, and the macro goes
 * on.
 */

#ifndef MACRO_SYSTEM_H
#define MACRO_SYSTEM_H

#include "macro.h"
#include "macro_edit.h"

/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor (macro_edit_register sets it).  Returns nonzero on an error
 * (a name already registered). */
int
macro_system_register(struct macro_engine *engine);


/* Free what the primitives keep in the editor. */
void
macro_system_release(struct macro_editor *editor);

#endif
