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
 * The scrap.  See scrap.h.
 */

#include "scrap.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>

/* A block of bytes which grows. */
struct bytes {
    char *data;
    size_t length;
    size_t capacity;
};


void
scrap_init(struct scrap *scrap)
{
    memset(scrap, 0, sizeof *scrap);
}


void
scrap_clear(struct scrap *scrap)
{
    free(scrap->bytes);
    scrap_init(scrap);
}


void
scrap_free(struct scrap *scrap)
{
    scrap_clear(scrap);
}


/* Add bytes at the end; returns nonzero if memory is short. */
static int
put(struct bytes *out, const char *data, size_t length)
{
    if (out->length + length > out->capacity) {
        size_t capacity = out->capacity == 0 ? 256 : out->capacity;
        char *grown;

        while (capacity < out->length + length) {
            capacity *= 2;
        }
        grown = realloc(out->data, capacity);
        if (grown == NULL) {
            return 1;
        }
        out->data = grown;
        out->capacity = capacity;
    }
    if (length > 0) {
        memcpy(out->data + out->length, data, length);
        out->length += length;
    }

    return 0;
}


/* The bytes of the end of a line. */
static const char *
end_bytes(enum line_end end, size_t *length)
{
    switch (end) {
    case LINE_END_LF:
        *length = 1;

        return "\n";
    case LINE_END_CRLF:
        *length = 2;

        return "\r\n";
    case LINE_END_CR:
        *length = 1;

        return "\r";
    case LINE_END_NONE:
        break;
    default:
        break;
    }
    *length = 0;

    return "";
}


/* Add the text of a line from one offset to another, and the end of the line
 * if "with_end" is not zero. */
static int
put_line(struct bytes *out, const struct buffer *buffer, size_t line,
         size_t from, size_t to, int with_end)
{
    size_t length = 0;
    const char *text = buffer_line_text(buffer, line, &length);
    size_t end_length;
    const char *end;

    if (text == NULL) {
        return 0;
    }
    if (to > length) {
        to = length;
    }
    if (from < to && put(out, text + from, to - from) != 0) {
        return 1;
    }
    if (with_end == 0) {
        return 0;
    }
    end = end_bytes(buffer_line_end(buffer, line), &end_length);

    return put(out, end, end_length);
}


static int
extract_text(struct bytes *out, const struct buffer *buffer,
             const struct mark_block *block)
{
    size_t line;

    for (line = block->line; line <= block->end_line; line++) {
        size_t from = line == block->line ? block->offset : 0;
        size_t to = line == block->end_line ? block->end_offset : SIZE_MAX;

        if (put_line(out, buffer, line, from, to,
                     line < block->end_line) != 0) {
            return 1;
        }
    }

    return 0;
}


static int
extract_lines(struct bytes *out, const struct buffer *buffer,
              const struct mark_block *block)
{
    size_t line;

    for (line = block->line; line <= block->end_line; line++) {
        if (put_line(out, buffer, line, 0, SIZE_MAX, 1) != 0) {
            return 1;
        }
    }

    return 0;
}


static int
extract_columns(struct bytes *out, const struct buffer *buffer,
                const struct mark_block *block)
{
    size_t line;

    for (line = block->line; line <= block->end_line; line++) {
        size_t start;
        size_t end;

        buffer_columns_to_offsets(buffer, line, block->first_column,
                                  block->last_column + 1, &start, &end);
        if (put_line(out, buffer, line, start, end, 0) != 0 ||
            put(out, "\n", 1) != 0) {
            return 1;
        }
    }

    return 0;
}


int
scrap_extract(const struct buffer *buffer, const struct mark_block *block,
              char **bytes, size_t *length, size_t *width)
{
    struct bytes out = {NULL, 0, 0};
    int failed = 0;

    *width = 0;
    if (block->empty == 0) {
        switch (block->kind) {
        case MARK_INCLUSIVE:
        case MARK_NONINCLUSIVE:
            failed = extract_text(&out, buffer, block);
            break;
        case MARK_LINE:
            failed = extract_lines(&out, buffer, block);
            break;
        case MARK_COLUMN:
            failed = extract_columns(&out, buffer, block);
            *width = block->last_column - block->first_column + 1;
            break;
        case MARK_NONE:
            break;
        default:
            break;
        }
    }
    if (failed != 0) {
        free(out.data);

        return 1;
    }
    if (out.data == NULL) {
        out.data = malloc(1);
        if (out.data == NULL) {
            return 1;
        }
    }
    *bytes = out.data;
    *length = out.length;

    return 0;
}


/* The kind of scrap which a kind of block makes. */
static enum scrap_kind
scrap_kind_of(enum mark_kind kind)
{
    switch (kind) {
    case MARK_LINE:
        return SCRAP_LINE;
    case MARK_COLUMN:
        return SCRAP_COLUMN;
    case MARK_INCLUSIVE:
    case MARK_NONINCLUSIVE:
        return SCRAP_CHAR;
    case MARK_NONE:
        break;
    default:
        break;
    }

    return SCRAP_NONE;
}


int
scrap_set(struct scrap *scrap, enum scrap_kind kind, const char *bytes,
          size_t length, size_t width, int append)
{
    char *data;
    size_t used = 0;
    size_t separate = 0;

    if (append != 0 && scrap->kind != SCRAP_NONE && scrap->kind != kind) {
        return SCRAP_REFUSED;
    }
    if (append == 0 || scrap->kind == SCRAP_NONE) {
        data = malloc(length + 1);
        if (data == NULL) {
            return SCRAP_MEMORY;
        }
        memcpy(data, bytes, length);
        free(scrap->bytes);
        scrap->bytes = data;
        scrap->length = length;
        scrap->kind = kind;
        scrap->width = kind == SCRAP_COLUMN ? width : 0;

        return SCRAP_OK;
    }

    /* A line block goes after a last line which has an end. */
    if (kind == SCRAP_LINE && scrap->length > 0 &&
        scrap->bytes[scrap->length - 1] != '\n' &&
        scrap->bytes[scrap->length - 1] != '\r') {
        separate = 1;
    }
    data = realloc(scrap->bytes, scrap->length + separate + length + 1);
    if (data == NULL) {
        return SCRAP_MEMORY;
    }
    used = scrap->length;
    if (separate != 0) {
        data[used] = '\n';
        used++;
    }
    memcpy(data + used, bytes, length);
    scrap->bytes = data;
    scrap->length = used + length;
    if (kind == SCRAP_COLUMN && width > scrap->width) {
        scrap->width = width;
    }

    return SCRAP_OK;
}


enum scrap_kind
scrap_get(const struct scrap *scrap, const char **bytes, size_t *length)
{
    *bytes = scrap->bytes != NULL ? scrap->bytes : "";
    *length = scrap->length;

    return scrap->kind;
}


/* The line ends in the bytes (CR LF counts once), and whether text follows the
 * last one. */
static size_t
count_ends(const char *bytes, size_t length, int *trailing)
{
    size_t ends = 0;
    size_t i = 0;

    *trailing = 0;
    while (i < length) {
        if (bytes[i] == '\r' && i + 1 < length && bytes[i + 1] == '\n') {
            i += 2;
            ends++;
            *trailing = 0;
        } else if (bytes[i] == '\r' || bytes[i] == '\n') {
            i++;
            ends++;
            *trailing = 0;
        } else {
            i++;
            *trailing = 1;
        }
    }

    return ends;
}


size_t
scrap_lines(const struct scrap *scrap)
{
    int trailing;
    size_t ends;

    if (scrap->length == 0) {
        return 0;
    }
    ends = count_ends(scrap->bytes, scrap->length, &trailing);
    if (scrap->kind == SCRAP_CHAR) {
        return ends + 1;
    }

    return ends + (trailing != 0 ? 1 : 0);
}


int
scrap_copy(struct scrap *scrap, const struct buffer *buffer,
           const struct mark_block *block, int append)
{
    char *bytes;
    size_t length;
    size_t width;
    int result;

    if (block->empty != 0) {
        return SCRAP_EMPTY;
    }
    if (scrap_extract(buffer, block, &bytes, &length, &width) != 0) {
        return SCRAP_MEMORY;
    }
    result = scrap_set(scrap, scrap_kind_of(block->kind), bytes, length,
                       width, append);
    free(bytes);

    return result;
}


static int
delete_columns(struct buffer *buffer, const struct mark_block *block)
{
    size_t line;

    for (line = block->end_line + 1; line > block->line; line--) {
        size_t start;
        size_t end;
        int result;

        buffer_columns_to_offsets(buffer, line - 1, block->first_column,
                                  block->last_column + 1, &start, &end);
        if (start < end) {
            result = buffer_delete(buffer, line - 1, start, line - 1, end);
            if (result != 0) {
                return result;
            }
        }
    }

    return 0;
}


int
scrap_delete(struct buffer *buffer, const struct mark_block *block,
             size_t *line, size_t *column)
{
    int result = 0;

    if (block->empty != 0) {
        return 0;
    }
    switch (block->kind) {
    case MARK_INCLUSIVE:
    case MARK_NONINCLUSIVE:
        result = buffer_delete(buffer, block->line, block->offset,
                               block->end_line, block->end_offset);
        *line = block->line;
        *column = buffer_column_of_offset(buffer, block->line, block->offset);
        break;
    case MARK_LINE:
        result = buffer_delete_lines(buffer, block->line,
                                     block->end_line - block->line + 1);
        *line = block->line;
        break;
    case MARK_COLUMN:
        result = delete_columns(buffer, block);
        *line = block->line;
        *column = block->first_column;
        break;
    case MARK_NONE:
        break;
    default:
        break;
    }

    return result;
}


/* Make the line after the last one a place where text can go. */
static int
open_last_line(struct buffer *buffer)
{
    size_t count = buffer_line_count(buffer);
    size_t length = 0;

    if (count == 0 || buffer_line_end(buffer, count - 1) != LINE_END_NONE) {
        return 0;
    }
    buffer_line_text(buffer, count - 1, &length);

    return buffer_split_line(buffer, count - 1, length);
}


/* Make the buffer hold the line, so that text can go into it: lines which are
 * missing are made empty (with the end which edits give), after a last line
 * which gets an end if it has none. */
static int
ensure_line(struct buffer *buffer, size_t line)
{
    while (buffer_line_count(buffer) <= line) {
        if (open_last_line(buffer) != 0 ||
            buffer_insert_lines(buffer, buffer_line_count(buffer), "", 0) !=
            0) {
            return -1;
        }
    }

    return 0;
}


/* Put one row of a column block into a line. */
static int
paste_row(struct buffer *buffer, size_t line, size_t column, const char *row,
          size_t length, size_t width)
{
    struct column_info info;
    size_t text_length = 0;
    size_t end_line;
    size_t end_offset;
    size_t start;
    size_t reached;
    int result;

    buffer_line_text(buffer, line, &text_length);
    buffer_find_column(buffer, line, column, &info);
    if (info.offset >= text_length && length == 0) {
        return 0;
    }
    start = info.beyond > 0 ? column : info.start;
    result = buffer_insert_at_column(buffer, line, column, row, length,
                                     &end_line, &end_offset);
    if (result != 0 || info.offset >= text_length) {
        return result;
    }

    /* There is text after the row: fill the row up to the width. */
    reached = buffer_column_of_offset(buffer, end_line, end_offset);
    if (reached < start + width) {
        char fill[64];
        size_t missing = start + width - reached;

        while (missing > 0 && result == 0) {
            size_t part = missing < sizeof fill ? missing : sizeof fill;

            memset(fill, ' ', part);
            result = buffer_insert(buffer, end_line, end_offset, fill, part);
            end_offset += part;
            missing -= part;
        }
    }

    return result;
}


static int
paste_columns(const struct scrap *scrap, struct buffer *buffer, size_t line,
              size_t column, size_t *rows)
{
    size_t at = 0;
    size_t row = 0;

    while (at < scrap->length) {
        size_t stop = at;
        int result;

        while (stop < scrap->length && scrap->bytes[stop] != '\n') {
            stop++;
        }
        if (ensure_line(buffer, line + row) != 0) {
            return -1;
        }
        result = paste_row(buffer, line + row, column, scrap->bytes + at,
                           stop - at, scrap->width);
        if (result != 0) {
            return result;
        }
        at = stop + 1;
        row++;
    }
    *rows = row;

    return 0;
}


int
scrap_paste(const struct scrap *scrap, struct buffer *buffer, size_t *line,
            size_t *column)
{
    size_t lines = buffer_cursor_lines(buffer);
    size_t end_line;
    size_t end_offset;
    size_t rows = 0;
    int result = 0;

    if (scrap->kind == SCRAP_NONE || scrap->length == 0) {
        return 1;
    }
    if (*line >= lines) {
        *line = lines - 1;
    }
    switch (scrap->kind) {
    case SCRAP_CHAR:
        result = buffer_insert_at_column(buffer, *line, *column,
                                         scrap->bytes, scrap->length,
                                         &end_line, &end_offset);
        if (result == 0) {
            *line = end_line;
            *column = buffer_column_of_offset(buffer, end_line, end_offset);
        }
        break;
    case SCRAP_LINE:
        result = buffer_insert_lines(buffer, *line, scrap->bytes,
                                     scrap->length);
        if (result == 0) {
            *line += scrap_lines(scrap);
            *column = 0;
        }
        break;
    case SCRAP_COLUMN:
        result = paste_columns(scrap, buffer, *line, *column, &rows);
        if (result == 0 && rows > 0) {
            *line += rows - 1;
            *column += scrap->width;
        }
        break;
    case SCRAP_NONE:
        break;
    default:
        break;
    }

    return result;
}
