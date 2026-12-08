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
 * The primitives of the macro language for word processing: the settings of
 * the buffer (the right margin, word wrap, justification), the reformatting
 * of a paragraph or of a marked block, the centering of a line, the wrap of a
 * line while typing, and the reformatting of a string.  The list, the
 * arguments and the results are in docs/MACRO-PRIMITIVES.txt, the design in
 * docs/WP-DESIGN.txt, the formatting itself in wrap.h.
 *
 * Numbering.  The macro language counts lines and columns from ONE; wrap.h
 * and buffer.h count from zero.  The margin is a column, counted from one.
 *
 * The settings are kept for each buffer (found by the address of the buffer,
 * so that the primitives act on the current buffer of the editor, the one
 * which struct macro_editor.view shows).  The table is made on the first use
 * and hangs on struct macro_editor; macro_wrap_release frees it.  A buffer
 * which is freed leaves its entry in the table: a buffer made later at the
 * same address starts with those settings.
 */

#ifndef MACRO_WRAP_H
#define MACRO_WRAP_H

#include "macro.h"
#include "macro_edit.h"


/* Register the primitives.  Returns nonzero on an error (a name already
 * registered). */
int
macro_wrap_register(struct macro_engine *engine);


/* Free the settings. */
void
macro_wrap_release(struct macro_editor *editor);

#endif
