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
 * The primitives of the macro language for the mouse (the list is in
 * docs/MACRO-PRIMITIVES.txt).  They tell a macro which has been assigned to a
 * mouse key (<Mouse-1>, <Double-1>, <Drag-1>, <Wheel-up> and so on) what the
 * event was, and do the parts of the default actions: place the cursor, mark
 * the word or the line, extend, drag, paste a selection.  They work on the
 * struct mouse which struct macro_editor points to.  Numbers of lines and
 * columns count from ONE, as everywhere in the macro language.
 */

#ifndef MACRO_MOUSE_H
#define MACRO_MOUSE_H

#include "macro.h"


/* Register the primitives.  Returns nonzero on an error. */
int
macro_mouse_register(struct macro_engine *engine);

#endif
