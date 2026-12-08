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
 * The mark of lmsb.  See marks.h.
 */

#include "marks.h"
#include "conv.h"

#include <stdint.h>
#include <string.h>


void
marks_init(struct marks *marks, const struct buffer *buffer)
{
    memset(marks, 0, sizeof *marks);
    marks->buffer = buffer;
}


int
marks_kind_valid(int kind)
{
    return kind == MARK_INCLUSIVE || kind == MARK_COLUMN ||
        kind == MARK_LINE || kind == MARK_NONINCLUSIVE;
}


/*
 * The anchor as the buffer has it now: a line which does not exist is the
 * last line on which a cursor can stand, the offset is inside the text, and
 * the extra columns fit what is at the offset (the width of a tab less one,
 * nothing in front of another character, anything at the end of a line).  The
 * anchor is only followed with numbers, because the buffer tells of a replace
 * after it has done the whole of it (a deletion and then an insertion), so
 * the text does not match the first of the two changes.  After a change the
 * numbers are right for the text; this only guards against a mistake.
 */
static void
effective(const struct marks *marks, size_t *line, size_t *offset,
          size_t *extra)
{
    const struct buffer *buffer = marks->buffer;
    size_t lines = buffer_cursor_lines(buffer);
    size_t length = 0;
    const char *text;

    *line = marks->line;
    *offset = marks->offset;
    *extra = marks->extra;
    if (*line >= lines) {
        *line = lines - 1;
        *offset = SIZE_MAX;
        *extra = 0;
    }
    text = buffer_line_text(buffer, *line, &length);
    if (text == NULL) {
        *offset = 0;

        return;
    }
    if (*offset > length) {
        *offset = length;
        *extra = 0;
    }
    if (*offset < length) {
        if (text[*offset] == '\t') {
            size_t start = buffer_column_of_offset(buffer, *line, *offset);
            size_t width = buffer_next_tab_stop(buffer, start) - start;

            if (*extra >= width) {
                *extra = width - 1;
            }
        } else {
            /* A wide character has a second column for the anchor. */
            size_t width = buffer_char_columns(text, length, *offset);

            if (*extra >= width) {
                *extra = width > 0 ? width - 1 : 0;
            }
        }
    }
}


/* Whether the position (line, offset) comes before the position (other_line,
 * other_offset). */
static int
before(size_t line, size_t offset, size_t other_line, size_t other_offset)
{
    return line < other_line || (line == other_line && offset < other_offset);
}


/* A text inserted from (change->line, change->offset) up to the end. */
static void
shift_for_insert(struct marks *marks, const struct change *change)
{
    if (before(marks->line, marks->offset, change->line, change->offset) !=
        0) {
        return;
    }
    if (marks->line == change->line && marks->offset == change->offset) {
        /* The text goes after the anchor; the extra columns have no place to
         * be in any more. */
        marks->extra = 0;

        return;
    }
    if (marks->line == change->line) {
        marks->offset = change->end_offset +
            (marks->offset - change->offset);
    }
    marks->line += change->end_line - change->line;
}


/* A text deleted from (change->line, change->offset) to the end position. */
static void
shift_for_delete(struct marks *marks, const struct change *change)
{
    if (before(change->line, change->offset, marks->line, marks->offset) ==
        0) {
        return;
    }
    if (before(change->end_line, change->end_offset, marks->line,
               marks->offset)) {
        if (marks->line == change->end_line) {
            marks->offset = change->offset +
                (marks->offset - change->end_offset);
        }
        marks->line -= change->end_line - change->line;

        return;
    }
    marks->line = change->line;
    marks->offset = change->offset;
    marks->extra = 0;
}


void
marks_observe(void *context, const struct change *change)
{
    struct marks *marks = context;

    if (marks->kind == MARK_NONE) {
        return;
    }
    switch (change->kind) {
    case CHANGE_INSERT:
        shift_for_insert(marks, change);
        break;
    case CHANGE_DELETE:
        shift_for_delete(marks, change);
        break;
    case CHANGE_RESET:
        marks->kind = MARK_NONE;
        break;
    default:
        break;
    }
}


/* The screen column of the anchor. */
static size_t
column_of(const struct marks *marks, size_t *line)
{
    size_t offset;
    size_t extra;

    effective(marks, line, &offset, &extra);

    return buffer_column_of_offset(marks->buffer, *line, offset) + extra;
}


/* Set the anchor from a line and a screen column. */
static void
set_anchor(struct marks *marks, size_t line, size_t column)
{
    const struct buffer *buffer = marks->buffer;
    size_t lines = buffer_cursor_lines(buffer);
    struct column_info info;

    if (line >= lines) {
        line = lines - 1;
    }
    buffer_find_column(buffer, line, column, &info);
    marks->line = line;
    marks->offset = info.offset;
    marks->extra = column - info.start;
}


int
marks_drop(struct marks *marks, enum mark_kind kind, size_t line,
           size_t column)
{
    if (marks_kind_valid(conv_int(kind)) == 0) {
        return 1;
    }
    marks->kind = kind;
    set_anchor(marks, line, column);

    return 0;
}


void
marks_raise(struct marks *marks)
{
    marks->kind = MARK_NONE;
}


int
marks_set_kind(struct marks *marks, enum mark_kind kind)
{
    if (marks->kind == MARK_NONE || marks_kind_valid(conv_int(kind)) == 0) {
        return 1;
    }
    marks->kind = kind;

    return 0;
}


enum mark_kind
marks_kind(const struct marks *marks)
{
    return marks->kind;
}


int
marks_anchor(const struct marks *marks, size_t *line, size_t *column)
{
    if (marks->kind == MARK_NONE) {
        return 1;
    }
    *column = column_of(marks, line);

    return 0;
}


int
marks_swap(struct marks *marks, size_t *line, size_t *column)
{
    size_t old_line;
    size_t old_column;

    if (marks_anchor(marks, &old_line, &old_column) != 0) {
        return 1;
    }
    set_anchor(marks, *line, *column);
    *line = old_line;
    *column = old_column;

    return 0;
}


int
marks_range(const struct marks *marks, size_t cursor_line,
            size_t cursor_column, struct mark_range *range)
{
    size_t anchor_line;
    size_t anchor_column;

    if (marks_anchor(marks, &anchor_line, &anchor_column) != 0) {
        return 1;
    }
    range->kind = marks->kind;
    if (marks->kind == MARK_COLUMN) {
        range->first_line = anchor_line < cursor_line ? anchor_line :
            cursor_line;
        range->last_line = anchor_line < cursor_line ? cursor_line :
            anchor_line;
        range->first_column = anchor_column < cursor_column ? anchor_column :
            cursor_column;
        range->last_column = anchor_column < cursor_column ? cursor_column :
            anchor_column;

        return 0;
    }
    if (before(cursor_line, cursor_column, anchor_line, anchor_column) !=
        0) {
        range->first_line = cursor_line;
        range->first_column = cursor_column;
        range->last_line = anchor_line;
        range->last_column = anchor_column;
    } else {
        range->first_line = anchor_line;
        range->first_column = anchor_column;
        range->last_line = cursor_line;
        range->last_column = cursor_column;
    }

    return 0;
}


/* The end of the block of an inclusive mark whose last end is the given
 * place: after the character there, or after the line end when the place is at
 * the end of the line or beyond it.  On the empty line after the last one
 * (which has no text and no end) the block ends where the text ends. */
static void
inclusive_end(const struct buffer *buffer, size_t line, size_t column,
              struct mark_block *block)
{
    struct column_info info;
    size_t length = 0;
    const char *text;

    text = buffer_line_text(buffer, line, &length);
    buffer_find_column(buffer, line, column, &info);
    if (info.beyond > 0 || info.offset >= length) {
        if (buffer_line_end(buffer, line) != LINE_END_NONE) {
            block->end_line = line + 1;
            block->end_offset = 0;
        } else {
            block->end_line = line;
            block->end_offset = length;
        }

        return;
    }
    block->end_line = line;
    block->end_offset = info.offset + buffer_cluster_length(text, length,
                                                            info.offset);
}


/* The offset of a place in a line: a place beyond the text, or on the line
 * after the last, is the end of the text; a place inside a tab is the start
 * of the tab. */
static size_t
offset_of(const struct buffer *buffer, size_t line, size_t column)
{
    struct column_info info;

    buffer_find_column(buffer, line, column, &info);

    return info.offset;
}


int
marks_block(const struct marks *marks, size_t cursor_line,
            size_t cursor_column, struct mark_block *block)
{
    const struct buffer *buffer = marks->buffer;
    size_t cursor_lines = buffer_cursor_lines(buffer);
    size_t lines = buffer_line_count(buffer);
    struct mark_range range;

    if (cursor_line >= cursor_lines) {
        cursor_line = cursor_lines - 1;
    }
    if (marks_range(marks, cursor_line, cursor_column, &range) != 0) {
        return 1;
    }
    memset(block, 0, sizeof *block);
    block->kind = marks->kind;
    switch (marks->kind) {
    case MARK_LINE:
    case MARK_COLUMN:
        block->line = range.first_line;
        block->end_line = range.last_line;
        block->first_column = range.first_column;
        block->last_column = range.last_column;
        if (block->line >= lines) {
            block->empty = 1;
        } else if (block->end_line >= lines) {
            block->end_line = lines - 1;
        }
        break;
    case MARK_INCLUSIVE:
    case MARK_NONINCLUSIVE:
        block->line = range.first_line;
        block->offset = offset_of(buffer, range.first_line,
                                  range.first_column);
        if (marks->kind == MARK_INCLUSIVE) {
            inclusive_end(buffer, range.last_line, range.last_column, block);
        } else {
            block->end_line = range.last_line;
            block->end_offset = offset_of(buffer, range.last_line,
                                          range.last_column);
        }
        if (before(block->end_line, block->end_offset, block->line,
                   block->offset) ||
            (block->end_line == block->line &&
             block->end_offset == block->offset)) {
            block->end_line = block->line;
            block->end_offset = block->offset;
            block->empty = 1;
        }
        break;
    case MARK_NONE:
        return 1;
    default:
        break;
    }

    return 0;
}


enum mark_kind
marks_kind_of(int value)
{
    switch (value) {
    case MARK_INCLUSIVE:
        return MARK_INCLUSIVE;
    case MARK_COLUMN:
        return MARK_COLUMN;
    case MARK_LINE:
        return MARK_LINE;
    case MARK_NONINCLUSIVE:
        return MARK_NONINCLUSIVE;
    case MARK_NONE:
    default:
        return MARK_NONE;
    }
}
