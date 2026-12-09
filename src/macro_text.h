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
 * The primitives string_columns and raise_error of the macro language; see
 * macro_text.c.
 */

#ifndef MACRO_TEXT_H
#define MACRO_TEXT_H

#include "macro.h"


/* Register the primitives.  Returns nonzero on an error (a name already
 * registered). */
int
macro_text_register(struct macro_engine *engine);

#endif
