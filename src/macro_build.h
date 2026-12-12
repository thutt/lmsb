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
 * The primitives of the macro language which run a line of the shell:
 * run_command and dos, and the two of the environment, inq_environment and
 * inq_cmd_line.  The build and the error list are the macro module build
 * (macros/build.cb).  The list, the arguments and what each returns are in
 * docs/MACRO-PRIMITIVES.txt.
 *
 * A failure of a command is never an error of the macro: the primitive
 * writes a message (marked as an error) into the messages of the engine,
 * returns -1, and the macro goes on.
 */

#ifndef MACRO_BUILD_H
#define MACRO_BUILD_H

#include "macro.h"

/*
 * The line for the local shell which makes a terminal on a computer, in the
 * directory which "name" gives (a whole name, /ssh:HOST:/PATH), asked of the
 * macro module remote (remote::directory_line).  "command" runs there.  The
 * line is from malloc.  Returns zero, or nonzero with a sentence in
 * "message" (the module is not loaded, the name cannot be used, or the
 * connection is not up yet).
 */
int
macro_remote_directory_line(struct macro_call *call, const char *name,
                            const char *command, char **line, char *message,
                            size_t size);


/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor (macro_edit_register sets it).  Returns nonzero on an error
 * (a name already registered). */
int
macro_build_register(struct macro_engine *engine);

#endif
