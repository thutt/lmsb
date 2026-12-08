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
 * The primitives of the macro language for the help system: loading the
 * help files, finding and filtering topics, the page of a topic, links in a
 * text, the history of the topics, and the command which ran before the
 * help key.  The list, the arguments and the results are in docs/MACRO-
 * PRIMITIVES.txt and docs/MACRO-REFERENCE.txt, the design in docs/HELP-
 * DESIGN.txt, the data itself in help.h.
 *
 * Numbering.  The macro language counts topics from ONE (the order of the
 * names); help.h counts from zero.  A column counts from one.
 *
 * The topics and the history are held in one table of the program, which
 * is made again by help_load; macro_help_register empties it.
 */

#ifndef MACRO_HELP_H
#define MACRO_HELP_H

#include "macro.h"


/* Register the primitives and empty the table of topics.  Returns nonzero
 * on an error (a name already registered). */
int
macro_help_register(struct macro_engine *engine);


/* Set the command which ran before the one which runs now (the editor
 * calls it when a key starts another command than the key before); it is
 * what inq_prior_command gives. */
void
macro_help_set_prior(const char *command);

#endif
