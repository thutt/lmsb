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
 * The scrap of lmsb: the text which copy and cut take out of a block and paste
 * puts back.
 *
 * The scrap holds bytes and the kind of block which they came from.  It is
 * independent of every buffer, so it survives any change of a buffer and
 * can be pasted into another one; a caller which wants the scrap as text (the
 * X selections, the state file) reads it with scrap_get.  The numbering is
 * that of buffer.h: lines and columns count from ZERO.
 *
 * Kinds, and how the bytes are kept.
 *
 *   SCRAP_CHAR    the text of a character block, with the line ends it
 *                 holds, as the buffer has them.  Paste inserts it at the
 *                 cursor, as typed text would be, and the cursor goes to the
 *                 end of the inserted text.
 *   SCRAP_LINE    whole lines, each with its end (the last one may have
 *                 none).  Paste inserts them as new lines before the line of
 *                 the cursor, whatever the column; the cursor stays on the
 *                 text it was on (so its line number grows by the number of
 *                 lines inserted).
 *   SCRAP_COLUMN  the rows of a rectangle, each ended by a line feed (the last
 *                 too), and the width of the rectangle in columns.  Paste
 *                 puts row i into line L + i at the column of the cursor,
 *                 pushing the text of the line to the right; where a line is
 *                 shorter than that column it is padded as typing in virtual
 *                 space pads; a row which is shorter than the width is
 *                 filled with spaces to the width when there is text after
 *                 the place where it went, so that the text stays in a
 *                 straight line; lines which do not exist are made.  The
 *                 cursor does not move.
 *
 * Append.  Copying with "append" adds to the scrap instead of replacing it,
 * when the scrap is empty or holds the same kind; a line block appended to a
 * last line which has no end gets a line end first.  A different kind is
 * refused (the scrap does not change).
 */

#ifndef SCRAP_H
#define SCRAP_H

#include "buffer.h"
#include "marks.h"

/* The numbers are those of the mark kinds, so that the macro language has one
 * set of numbers for blocks and scrap. */
enum scrap_kind {
    SCRAP_NONE = 0,
    SCRAP_CHAR = 1,
    SCRAP_COLUMN = 2,
    SCRAP_LINE = 3
};

struct scrap {
    enum scrap_kind kind;
    char *bytes;
    size_t length;
    size_t width;
};

/* The results of scrap_copy. */
#define SCRAP_OK 0
#define SCRAP_EMPTY 1
#define SCRAP_REFUSED 2
#define SCRAP_MEMORY (-1)


void
scrap_init(struct scrap *scrap);


void
scrap_free(struct scrap *scrap);


/* Empty the scrap. */
void
scrap_clear(struct scrap *scrap);


/*
 * Put bytes of a kind into the scrap, replacing what it holds or, with
 * "append", adding to it.  "width" is the width of a column block (ignored
 * for the other kinds).  Returns SCRAP_OK, SCRAP_REFUSED (append of another
 * kind) or SCRAP_MEMORY (the scrap is then as it was).
 */
int
scrap_set(struct scrap *scrap, enum scrap_kind kind, const char *bytes,
          size_t length, size_t width, int append);


/* The kind of the scrap and its bytes (not ended by NUL; valid until the next
 * change of the scrap). */
enum scrap_kind
scrap_get(const struct scrap *scrap, const char **bytes, size_t *length);


/* The lines of the scrap: the line ends plus a last line without an end; the
 * rows of a column block. */
size_t
scrap_lines(const struct scrap *scrap);


/*
 * The bytes of a marked block (a block from marks_block): a block of the
 * kinds inclusive and non-inclusive as text, a line block as lines, a column
 * block as rows each ended by a line feed, and the width in columns of the
 * last.  "bytes" is a block from malloc, free it.  Returns zero, or nonzero if
 * memory is short.
 */
int
scrap_extract(const struct buffer *buffer, const struct mark_block *block,
              char **bytes, size_t *length, size_t *width);


/* Copy a block into the scrap.  Returns SCRAP_OK, SCRAP_EMPTY (the block holds
 * nothing; the scrap is as it was), SCRAP_REFUSED or SCRAP_MEMORY. */
int
scrap_copy(struct scrap *scrap, const struct buffer *buffer,
           const struct mark_block *block, int append);


/*
 * Delete a block from the buffer.  "line" and "column" are the place of the
 * cursor and are set to the place where the cursor goes: the start of a
 * character block, the first line of a line block with the column kept, the
 * first line and column of a column block.  Returns zero, or the result of
 * the buffer when it refuses (a negative number when memory is short).
 */
int
scrap_delete(struct buffer *buffer, const struct mark_block *block,
             size_t *line, size_t *column);


/*
 * Insert the scrap at a line and column with the rules of its kind.  "line"
 * and "column" are set to where the cursor goes, which is always the end of
 * the pasted text (the owner's decision): after the last character for
 * characters; for lines, the start of the line which follows the pasted
 * lines; for a column block, the column after the last row of the rectangle,
 * on the line of the last row.  Returns zero, or nonzero
 * if the scrap is empty or the buffer refused (negative when memory is
 * short).
 */
int
scrap_paste(const struct scrap *scrap, struct buffer *buffer, size_t *line,
            size_t *column);

#endif
