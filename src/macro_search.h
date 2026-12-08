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
 * The primitives of the macro language for searching: search_fwd,
 * search_back, search_string, translate, search_again, translate_again,
 * isearch, and the ones which set and ask the options and the last pattern.
 * The list, the arguments and the results are in docs/MACRO-PRIMITIVES.txt,
 * the design in docs/SEARCH-DESIGN.txt.
 *
 * Numbering.  The macro language counts lines and columns from ONE; the
 * modules search.[ch] and pattern.[ch] count from zero.
 *
 * The state of the primitives (the options, the last patterns, the last
 * match) lives in a struct macro_search which the first call makes and hangs
 * on the struct macro_editor; macro_search_release frees it.
 */

#ifndef MACRO_SEARCH_H
#define MACRO_SEARCH_H

#include "layer.h"
#include "macro.h"
#include "macro_edit.h"

#include <stddef.h>


int
macro_search_register(struct macro_engine *engine);


void
macro_search_release(struct macro_editor *editor);


/* The match of the last search, counted from zero, for the drawing of it
 * (colordraw.c).  Returns zero when there is none. */
int
macro_search_match(const struct macro_editor *editor, size_t *line,
                   size_t *offset, size_t *end_line, size_t *end_offset);


/* The layer of an incremental search on the last row of a screen of
 * "columns" by "rows" cells; it moves the cursor of the editor as keys come.
 * When the layer is finished, macro_search_isearch_accepted tells if the
 * person kept the place (Enter) or not.  The prompt primitive isearch makes
 * and runs it; the test uses it without a display.  Free it with
 * layer_free. */
struct layer *
macro_search_isearch_layer(struct macro_editor *editor, int backward,
                           int columns, int rows);


int
macro_search_isearch_accepted(const struct layer *layer);

#endif
