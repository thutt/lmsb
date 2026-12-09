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
 * The primitive inq_prior_command of the help system: the command which ran
 * before the command which runs now.  The help itself (the topics, the
 * search, the pages, the links and the history) is the macro module helpdata
 * of macros/helpdata.cb; see docs/HELP-DESIGN.txt.
 */

#ifndef MACRO_HELP_H
#define MACRO_HELP_H

#include "macro.h"


/* Register the primitive and forget the prior command.  Returns nonzero on
 * an error (a name already registered). */
int
macro_help_register(struct macro_engine *engine);


/* Set the command which ran before the one which runs now (the editor
 * calls it when a key starts another command than the key before); it is
 * what inq_prior_command gives. */
void
macro_help_set_prior(const char *command);

#endif
