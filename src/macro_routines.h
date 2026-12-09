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
 * The scan of the lines of a buffer by the rules of a language.  The rules of
 * a language are data (lang/NAME.routines); the macro module routines reads
 * them, hands them to routine_rules_set, and calls routine_scan_lines for a
 * few lines at a time, so that the work fits in the slices of the idle time.
 * What stays in C is the match of a regular expression against each line, the
 * masks of comments and strings (which need the analysis of the language of
 * the buffer) and the count of the braces.  The list, the arguments and what
 * each returns are in docs/MACRO-PRIMITIVES.txt.
 */

#ifndef MACRO_ROUTINES_H
#define MACRO_ROUTINES_H

#include "macro.h"

/* Register the primitives.  Returns nonzero on an error. */
int
macro_routines_register(struct macro_engine *engine);


/* Forget the rules which were set (the editor ends). */
void
macro_routines_free(void);

#endif
