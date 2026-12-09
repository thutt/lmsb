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
 * The primitives which reach buffers and windows by their numbers, and the
 * watches of buffers (macro_bufnum.c).
 */

#ifndef MACRO_BUFNUM_H
#define MACRO_BUFNUM_H

#include "macro.h"
#include "macro_edit.h"


/* Register the primitives.  Returns nonzero on an error. */
int
macro_bufnum_register(struct macro_engine *engine);


/* A buffer goes away: end the watch of it, if there is one. */
void
macro_bufnum_forget(struct macro_editor *ed, int id);


/* End every watch and free what the primitives keep. */
void
macro_bufnum_free(struct macro_editor *ed);

#endif
