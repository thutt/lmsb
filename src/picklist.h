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
 * A list of lines with an incremental filter, as a layer (layer.h): the
 * person types letters and the list narrows to the lines which contain them,
 * without regard to the case of the letters; Backspace widens it again.  The
 * chosen line stays the first of the matches while typing; Up, Down, PgUp,
 * PgDn, Home and End move it, Enter takes it, and Esc gives up.  A click on a
 * line takes it, and the wheel moves it.  If the caller allows it, Del and
 * Ctrl-minus end the list with the request to delete the chosen line.  It is
 * used for the list of the buffers (buffers::list_key through the primitive
 * choice_filter_delete).  The layer needs no display for its tests: the keys
 * go to layer->ops->key.
 */

#ifndef PICKLIST_H
#define PICKLIST_H

#include "layer.h"

#include <stddef.h>

#define PICKLIST_FILTER 128

struct picklist;


/*
 * Make the list with the title over the lines (which are copied) for a
 * screen of the given size.  The layer is centered, as wide as the longest
 * line needs and as high as the number of lines needs, within the screen,
 * and keeps that size while the filter changes.  Returns NULL if memory is
 * short.  "first" is the line which starts chosen (from 1, or 0 for the
 * first).
 */
struct picklist *
picklist_new(const char *title, char *const *lines, size_t count, size_t first,
             int columns, int rows);


void
picklist_free(struct picklist *list);


/* Let Del and Ctrl-minus end the list with the request to delete the chosen
 * line (see picklist_deleting). */
void
picklist_allow_delete(struct picklist *list);


/* Whether the list ended with the request to delete the line of
 * picklist_result. */
int
picklist_deleting(const struct picklist *list);


/* Start with this filter, and with the match chosen which is the line "first"
 * (from 1) or the next one after it, else the last match.  A filter which is
 * too long is not taken. */
void
picklist_restore(struct picklist *list, const char *filter, size_t first);


struct layer *
picklist_layer(const struct picklist *list);


/* The line chosen, counting from 1 in the lines given to picklist_new, or
 * zero for none (Esc, or Enter with no match).  Valid when the layer is
 * finished. */
size_t
picklist_result(const struct picklist *list);


/* The text of the filter. */
const char *
picklist_filter(const struct picklist *list);


/* How many lines match the filter now, and the number (from 1, in the lines
 * given) of the match with the index (from zero in the narrowed list). */
size_t
picklist_matches(const struct picklist *list);


size_t
picklist_match_at(const struct picklist *list, size_t index);


/* The index (from zero in the narrowed list) of the chosen line. */
size_t
picklist_selected(const struct picklist *list);

#endif
