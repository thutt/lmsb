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
 * The primitives of the macro language for the build and the error list:
 * compile, compile_status, compile_output, compile_command, stop_job,
 * next_error, previous_error, first_error, error_count, error_current,
 * error_clear, error_parse and run_command.  They act on the struct build
 * (build.h) which struct macro_editor (macro_edit.h) points to.  The list,
 * the arguments and what each returns are in docs/MACRO-PRIMITIVES.txt, and
 * the design is in docs/BUILD-DESIGN.txt.
 *
 * A failure of a build is never an error of the macro: the primitive writes
 * a message (marked as an error) into the messages of the engine, returns
 * zero, and the macro goes on.
 */

#ifndef MACRO_BUILD_H
#define MACRO_BUILD_H

#include "macro.h"

/*
 * The line for the local shell which runs "command" on a computer, in a
 * directory there, asked of the macro module remote (remote::command_line).
 * With "terminal" not zero the line makes a terminal on the other end.  The
 * line is from malloc.  Returns zero, or nonzero with a sentence in
 * "message" (the module is not loaded, or the connection is not up yet).
 */
int
macro_remote_line(struct macro_call *call, const char *host,
                  const char *directory, const char *command, int terminal,
                  char **line, char *message, size_t size);


/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor (macro_edit_register sets it) whose "build" is set.  Returns
 * nonzero on an error (a name already registered). */
int
macro_build_register(struct macro_engine *engine);

#endif
