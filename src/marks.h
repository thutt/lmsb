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
 * The mark (the "block") of lmsb.
 *
 * As in BRIEF there is one mark at a time.  It has a kind and an anchor; the
 * other end of the marked area is the cursor, which the caller gives to the
 * functions which need it, so that nothing here knows of the view.  The
 * numbering is that of buffer.h: lines, columns and byte offsets count from
 * ZERO.  A column is a screen column.
 *
 * Kinds.  The numbers are those of the original, which the macro language
 * keeps.
 *
 *   MARK_INCLUSIVE     characters from the first end to the last end, the
 *                      character under the last end included.  When the last
 *                      end is at the end of its line (or beyond it, in
 *                      virtual space) the line end is the character under it,
 *                      so it is included: the block then reaches the start of
 *                      the next line.
 *   MARK_NONINCLUSIVE  the same, but the character under the last end is not
 *                      part of the block.
 *   MARK_LINE          whole lines, with their ends, from the line of one end
 *                      to the line of the other.
 *   MARK_COLUMN        a rectangle: the lines of the two ends, and the screen
 *                      columns from the lesser column to the greater one, both
 *                      included.  A character which the columns touch is taken
 *                      whole, so a block which ends inside a tab takes the
 *                      whole tab (buffer_columns_to_offsets).
 *
 * Order.  The ends of the block are in any order; the first end is the one
 * which comes first in the text (by line, then by column).  A mark may stand
 * in virtual space, beyond the end of a line, and inside a tab.
 *
 * The anchor follows the changes of the buffer.  It is kept as a line, a byte
 * offset and a number of columns "extra" which it lies past the start of the
 * character at that offset (inside a tab, or beyond the end of the line).
 * marks_observe is the observer of the buffer (buffer_observer): text inserted
 * before the anchor pushes it on, text inserted exactly at the anchor goes
 * after it (the anchor stays before the new text), text deleted before it
 * pulls it back, a deletion which covers it puts it at the start of the
 * deletion, and a reset of the buffer (loading) removes the mark.
 */

#ifndef MARKS_H
#define MARKS_H

#include "buffer.h"

enum mark_kind {
    MARK_NONE = 0,
    MARK_INCLUSIVE = 1,
    MARK_COLUMN = 2,
    MARK_LINE = 3,
    MARK_NONINCLUSIVE = 4
};

/* The kind which has the number, or MARK_NONE for a number which is not
 * one of them. */
enum mark_kind
marks_kind_of(int value);


struct marks {
    const struct buffer *buffer;
    enum mark_kind kind;
    size_t line;
    size_t offset;
    size_t extra;
};

/*
 * The ends of the marked area as lines and screen columns, for the macro
 * primitive inq_marked.  For every kind except the column the first end is
 * the one which comes first in the text.  For a column mark the first line
 * and the last line are the lesser and the greater line, and the first column
 * and the last column the lesser and the greater column, whichever end they
 * come from.  No adjustment is made for the kind: the last end of an
 * inclusive mark is the place of its last character, and the last end of a
 * non-inclusive mark is the place of the first character which is not marked.
 */
struct mark_range {
    enum mark_kind kind;
    size_t first_line;
    size_t first_column;
    size_t last_line;
    size_t last_column;
};

/*
 * The marked area in terms of the buffer, ready for the editing functions.
 * "empty" is nonzero when nothing is marked in the buffer (a non-inclusive
 * mark with both ends at the same place, a line or column mark which lies
 * wholly beyond the last line).
 *
 * Inclusive and non-inclusive: the text from (line, offset) up to but not
 * including (end_line, end_offset); both are valid positions of the buffer.
 * Line: the lines "line" to "end_line", both included, which exist.  Column:
 * the same lines, and the screen columns "first_column" to "last_column",
 * both included.
 */
struct mark_block {
    enum mark_kind kind;
    int empty;
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    size_t first_column;
    size_t last_column;
};


void
marks_init(struct marks *marks, const struct buffer *buffer);


/* The observer of the buffer; the context is the struct marks. */
void
marks_observe(void *context, const struct change *change);


/* Whether the kind is one of the four kinds of a mark. */
int
marks_kind_valid(int kind);


/* Put the anchor at a line and column, with the given kind.  A mark which
 * exists is replaced.  Returns nonzero if the kind is not valid. */
int
marks_drop(struct marks *marks, enum mark_kind kind, size_t line,
           size_t column);


/* Remove the mark. */
void
marks_raise(struct marks *marks);


/* Change the kind of the mark and keep its anchor.  Returns nonzero if there
 * is no mark or the kind is not valid. */
int
marks_set_kind(struct marks *marks, enum mark_kind kind);


/* MARK_NONE if there is no mark. */
enum mark_kind
marks_kind(const struct marks *marks);


/* The line and the screen column of the anchor.  Returns nonzero if there is
 * no mark. */
int
marks_anchor(const struct marks *marks, size_t *line, size_t *column);


/* Exchange the anchor and the cursor: the anchor goes to the given place and
 * the place where the anchor was is given back.  Returns nonzero if there is
 * no mark (nothing changes). */
int
marks_swap(struct marks *marks, size_t *line, size_t *column);


/* The ends of the marked area, given the cursor.  Returns nonzero if there is
 * no mark. */
int
marks_range(const struct marks *marks, size_t cursor_line,
            size_t cursor_column, struct mark_range *range);


/* The marked area in terms of the buffer, given the cursor.  Returns nonzero
 * if there is no mark. */
int
marks_block(const struct marks *marks, size_t cursor_line,
            size_t cursor_column, struct mark_block *block);

#endif
