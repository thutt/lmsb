/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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
 * The primitives for the current directory: inq_cwd (out text) gives the
 * current directory of the editor, which is the working directory of the
 * process, and set_cwd (path) changes it.  Every relative name which a
 * primitive or a prompt takes is relative to it; the terminal window and the
 * build start in it.  A failure is never an error of the macro: the primitive
 * returns 0 and keeps the reason, which inq_dir_error (macro_dir.h) gives.
 * What each takes and returns is in docs/MACRO-PRIMITIVES.txt.
 */

#ifndef MACRO_PATH_H
#define MACRO_PATH_H

#include "macro.h"


/* Register the primitives.  Returns nonzero on an error (a name already
 * registered). */
int
macro_path_register(struct macro_engine *engine);

#endif
