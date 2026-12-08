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
 * The primitives of the macro language for syntax highlighting (item C27):
 * highlight_set, highlight_inq, highlight_role, highlight_set_limit and
 * highlight_inq_limit.  They act on the current buffer, the one the table of
 * buffers has active.  The list, the arguments and the results are in
 * docs/MACRO-PRIMITIVES.txt and docs/MACRO-REFERENCE.txt; the cache and the
 * roles are in highlight.h.
 *
 * Numbering.  The macro language counts lines and columns from ONE; the
 * column is a screen column, as everywhere in the macro language.
 */

#ifndef MACRO_HIGHLIGHT_H
#define MACRO_HIGHLIGHT_H

#include "macro.h"

/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor.  Returns nonzero on an error (a name already registered). */
int
macro_highlight_register(struct macro_engine *engine);

#endif
