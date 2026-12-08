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
 * The primitives of the macro language for terminals: term_open, term_send,
 * term_paste, term_close, term_list, term_title, term_id, term_live,
 * term_scrollback, term_state, term_copy, term_text and term_set_prefix.
 * What each takes and returns is in docs/MACRO-PRIMITIVES.txt and in part 9
 * of docs/MACRO-REFERENCE.txt.  They act on the terminals of the editor
 * (termwin.h), which struct macro_editor points to; with none every
 * primitive fails in the usual way (returns 0).
 */

#ifndef MACRO_TERM_H
#define MACRO_TERM_H

#include "macro.h"


/* Register the primitives.  Returns nonzero on an error (a name already
 * registered). */
int
macro_term_register(struct macro_engine *engine);

#endif
