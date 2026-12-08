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
 * Text formatting for word processing; see wrap.h and docs/WP-DESIGN.txt.
 */

#include "wrap.h"

#include <stdlib.h>
#include <string.h>

#define TAB_INTERVAL_DEFAULT 8u

/* A growing block of bytes.  Once memory is short, "failed" is set and
 * nothing more is added. */
struct sbuf {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};

/* A word of a paragraph: where it is, its length in bytes and its width in
 * columns. */
struct word {
    const char *text;
    size_t length;
    size_t width;
};

/* A line of the new text: where it starts in the block and its length,
 * without the line end. */
struct span {
    size_t start;
    size_t length;
};

struct words {
    struct word *items;
    size_t count;
    size_t capacity;
};

struct spans {
    struct span *items;
    size_t count;
    size_t capacity;
};


static int
is_blank(char c)
{
    return c == ' ' || c == '\t';
}


static void
sbuf_add(struct sbuf *sbuf, const char *bytes, size_t length)
{
    if (sbuf->failed != 0 || length == 0) {
        return;
    }
    if (sbuf->length + length + 1 > sbuf->capacity) {
        size_t capacity = sbuf->capacity == 0 ? 256 : sbuf->capacity;
        char *grown;

        while (sbuf->length + length + 1 > capacity) {
            capacity *= 2;
        }
        grown = realloc(sbuf->data, capacity);
        if (grown == NULL) {
            sbuf->failed = 1;

            return;
        }
        sbuf->data = grown;
        sbuf->capacity = capacity;
    }
    memcpy(sbuf->data + sbuf->length, bytes, length);
    sbuf->length += length;
}


static void
sbuf_fill(struct sbuf *sbuf, char c, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        sbuf_add(sbuf, &c, 1);
    }
}


static int
words_add(struct words *words, const char *text, size_t length, size_t width)
{
    if (words->count == words->capacity) {
        size_t capacity = words->capacity == 0 ? 64 : words->capacity * 2;
        struct word *grown = realloc(words->items,
                                     capacity * sizeof *words->items);

        if (grown == NULL) {
            return 1;
        }
        words->items = grown;
        words->capacity = capacity;
    }
    words->items[words->count].text = text;
    words->items[words->count].length = length;
    words->items[words->count].width = width;
    words->count++;

    return 0;
}


static int
spans_add(struct spans *spans, size_t start, size_t length)
{
    if (spans->count == spans->capacity) {
        size_t capacity = spans->capacity == 0 ? 64 : spans->capacity * 2;
        struct span *grown = realloc(spans->items,
                                     capacity * sizeof *spans->items);

        if (grown == NULL) {
            return 1;
        }
        spans->items = grown;
        spans->capacity = capacity;
    }
    spans->items[spans->count].start = start;
    spans->items[spans->count].length = length;
    spans->count++;

    return 0;
}


/* The offset of the first character of a line which is not a blank. */
static size_t
indent_offset(const char *text, size_t length)
{
    size_t offset = 0;

    while (offset < length && is_blank(text[offset])) {
        offset++;
    }

    return offset;
}


int
wrap_line_empty(const struct buffer *buffer, size_t line)
{
    size_t length = 0;
    const char *text = buffer_line_text(buffer, line, &length);

    if (text == NULL) {
        return 1;
    }

    return indent_offset(text, length) == length;
}


/* The width of the indent of a (not empty) line, in columns. */
static size_t
indent_columns(const struct buffer *buffer, size_t line)
{
    size_t length = 0;
    const char *text = buffer_line_text(buffer, line, &length);

    if (text == NULL) {
        return 0;
    }

    return buffer_column_of_offset(buffer, line,
                                   indent_offset(text, length));
}


/* The last line of the paragraph which starts at "start" (which is not
 * empty), not beyond "limit". */
static size_t
paragraph_end(const struct buffer *buffer, size_t start, size_t limit)
{
    size_t end = start;
    size_t hanging;

    if (start >= limit || wrap_line_empty(buffer, start + 1) != 0) {
        return start;
    }
    hanging = indent_columns(buffer, start + 1);
    end = start + 1;
    while (end < limit && wrap_line_empty(buffer, end + 1) == 0 &&
           indent_columns(buffer, end + 1) == hanging) {
        end++;
    }

    return end;
}


int
wrap_paragraph_bounds(const struct buffer *buffer, size_t line,
                      size_t *first, size_t *last)
{
    size_t count = buffer_line_count(buffer);
    size_t start = line;

    if (line >= count || wrap_line_empty(buffer, line) != 0) {
        return 1;
    }
    while (start > 0 && wrap_line_empty(buffer, start - 1) == 0) {
        start--;
    }
    for (;;) {
        size_t end = paragraph_end(buffer, start, count - 1);

        if (line <= end) {
            *first = start;
            *last = end;

            return 0;
        }
        start = end + 1;
    }
}


/* The bytes of the line end which the paragraph starting at "line" uses for
 * the lines it makes. */
static const char *
end_bytes(const struct buffer *buffer, size_t line, size_t *length)
{
    enum line_end end = buffer_line_end(buffer, line);

    if (end == LINE_END_NONE) {
        end = buffer_default_end(buffer);
    }
    switch (end) {
    case LINE_END_CRLF:
        *length = 2;

        return "\r\n";

    case LINE_END_CR:
        *length = 1;

        return "\r";

    case LINE_END_NONE:
    case LINE_END_LF:
    default:
        *length = 1;

        return "\n";
    }
}


/* Collect the words of the lines first to last.  Returns nonzero if memory
 * is short. */
static int
collect_words(const struct buffer *buffer, size_t first, size_t last,
              struct words *words)
{
    size_t line;

    for (line = first; line <= last; line++) {
        size_t length = 0;
        const char *text = buffer_line_text(buffer, line, &length);
        size_t offset = indent_offset(text, length);

        while (offset < length) {
            size_t start = offset;

            while (offset < length && is_blank(text[offset]) == 0) {
                offset++;
            }
            size_t width = buffer_text_columns(text + start, offset - start);

            if (words_add(words, text + start, offset - start, width) != 0) {
                return 1;
            }
            while (offset < length && is_blank(text[offset]) != 0) {
                offset++;
            }
        }
    }

    return 0;
}


/* Put the words into lines of the width of the margin.  The text of the lines
 * goes to "out" (with the line ends between them) and where each line is to
 * "spans". */
static int
fill_lines(const struct buffer *buffer, size_t first, size_t last,
           const struct words *words, size_t margin, int justify,
           struct sbuf *out, struct spans *spans)
{
    size_t first_length = 0;
    const char *first_text = buffer_line_text(buffer, first, &first_length);
    size_t second_line = last > first ? first + 1 : first;
    size_t second_length = 0;
    const char *second_text = buffer_line_text(buffer, second_line,
                                               &second_length);
    size_t first_indent = indent_offset(first_text, first_length);
    size_t second_indent = indent_offset(second_text, second_length);
    size_t first_columns = indent_columns(buffer, first);
    size_t second_columns = indent_columns(buffer, second_line);
    size_t end_length = 0;
    const char *end = end_bytes(buffer, first, &end_length);
    size_t at = 0;
    size_t row = 0;

    while (at < words->count) {
        size_t used = row == 0 ? first_columns : second_columns;
        size_t next = at + 1;
        size_t start;
        size_t gaps;
        size_t extra = 0;
        size_t spread = 0;
        size_t more = 0;
        size_t k;

        used += words->items[at].width;
        while (next < words->count &&
               used + 1 + words->items[next].width <= margin) {
            used += 1 + words->items[next].width;
            next++;
        }
        if (row > 0) {
            sbuf_add(out, end, end_length);
        }
        start = out->length;
        if (row == 0) {
            sbuf_add(out, first_text, first_indent);
        } else {
            sbuf_add(out, second_text, second_indent);
        }
        gaps = next - at - 1;
        if (justify != 0 && next < words->count && gaps > 0 && used < margin) {
            extra = margin - used;
            spread = extra / gaps;
            more = extra % gaps;
        }
        for (k = at; k < next; k++) {
            if (k > at) {
                size_t gap = k - at - 1;

                sbuf_fill(out, ' ',
                          1 + spread + (gap >= gaps - more ? 1 : 0));
            }
            sbuf_add(out, words->items[k].text, words->items[k].length);
        }
        if (out->failed != 0 ||
            spans_add(spans, start, out->length - start) != 0) {
            return 1;
        }
        at = next;
        row++;
    }

    return 0;
}


/* Whether the lines of the new text are those of the buffer. */
static int
same_lines(const struct buffer *buffer, size_t first, size_t last,
           const struct sbuf *out, const struct spans *spans)
{
    size_t k;

    if (spans->count != last - first + 1) {
        return 0;
    }
    for (k = 0; k < spans->count; k++) {
        size_t length = 0;
        const char *text = buffer_line_text(buffer, first + k, &length);

        if (length != spans->items[k].length ||
            memcmp(text, out->data + spans->items[k].start, length) != 0) {
            return 0;
        }
    }

    return 1;
}


/* Reformat the paragraph of the lines first to last.  "*count" is the number
 * of lines it has after.  Returns nonzero if memory is short. */
static int
format_paragraph(struct buffer *buffer, size_t first, size_t last,
                 size_t margin, int justify, size_t *count)
{
    struct words words = { NULL, 0, 0 };
    struct spans spans = { NULL, 0, 0 };
    struct sbuf out = { NULL, 0, 0, 0 };
    size_t length = 0;
    int failed;

    failed = collect_words(buffer, first, last, &words) != 0 ||
        fill_lines(buffer, first, last, &words, margin, justify, &out,
                   &spans) != 0;
    *count = last - first + 1;
    if (failed == 0 && same_lines(buffer, first, last, &out, &spans) == 0) {
        buffer_line_text(buffer, last, &length);
        failed = buffer_replace(buffer, first, 0, last, length, out.data,
                                out.length) != 0;
        *count = spans.count;
    }
    free(words.items);
    free(spans.items);
    free(out.data);

    return failed;
}


int
wrap_reformat(struct buffer *buffer, size_t first, size_t last,
              size_t margin, int justify, size_t *new_last)
{
    size_t count = buffer_line_count(buffer);
    size_t line = first;

    if (margin < WRAP_MARGIN_MIN || margin > WRAP_MARGIN_MAX ||
        first > last || first >= count) {
        return 1;
    }
    if (last >= count) {
        last = count - 1;
    }
    while (line <= last) {
        size_t end;
        size_t lines;

        if (wrap_line_empty(buffer, line) != 0) {
            line++;
            continue;
        }
        end = paragraph_end(buffer, line, last);
        if (format_paragraph(buffer, line, end, margin, justify,
                             &lines) != 0) {
            return 1;
        }
        last += lines - (end - line + 1);
        line += lines;
    }
    if (new_last != NULL) {
        *new_last = last;
    }

    return 0;
}


int
wrap_reformat_paragraph(struct buffer *buffer, size_t line, size_t margin,
                        int justify, size_t *new_last)
{
    size_t first;
    size_t last;

    if (wrap_paragraph_bounds(buffer, line, &first, &last) != 0) {
        return 1;
    }

    return wrap_reformat(buffer, first, last, margin, justify, new_last);
}


int
wrap_center(struct buffer *buffer, size_t line, size_t margin)
{
    return wrap_center_between(buffer, line, 0, margin);
}


int
wrap_center_between(struct buffer *buffer, size_t line, size_t left,
                    size_t margin)
{
    size_t length = 0;
    const char *text = buffer_line_text(buffer, line, &length);
    size_t start;
    size_t end;
    size_t width;
    size_t indent;
    char *block;
    int result;

    if (text == NULL || margin < WRAP_MARGIN_MIN || margin > WRAP_MARGIN_MAX) {
        return 1;
    }
    start = indent_offset(text, length);
    end = length;
    while (end > start && is_blank(text[end - 1]) != 0) {
        end--;
    }
    width = buffer_text_columns(text + start, end - start);
    indent = 0;
    if (left == 0 && width < margin) {
        indent = (margin - width) / 2;
    } else if (left > 0 && left < margin && width < margin - left) {
        indent = left + (margin - left - width) / 2;
    }
    if (start == end) {
        indent = 0;
    }
    block = malloc(indent + (end - start) + 1);
    if (block == NULL) {
        return 1;
    }
    memset(block, ' ', indent);
    memcpy(block + indent, text + start, end - start);
    result = 0;
    if (length != indent + (end - start) || memcmp(text, block, length) != 0) {
        result = buffer_replace_line(buffer, line, block,
                                     indent + (end - start));
    }
    free(block);

    return result != 0;
}


/* Break the line once.  Returns one if it did, zero if there is no place to
 * break, and a negative number if memory is short. */
static int
break_once(struct buffer *buffer, size_t line, size_t margin)
{
    size_t length = 0;
    const char *text = buffer_line_text(buffer, line, &length);
    size_t indent = indent_offset(text, length);
    size_t offset = indent;
    size_t column = buffer_column_of_offset(buffer, line, indent);
    size_t first_start = 0;
    size_t first_end = 0;
    size_t best_start = 0;
    size_t best_end = 0;
    int have_first = 0;
    int have_best = 0;
    size_t end_length = 0;
    const char *end = end_bytes(buffer, line, &end_length);
    struct sbuf out = { NULL, 0, 0, 0 };
    int result;

    while (offset < length) {
        if (is_blank(text[offset]) != 0) {
            size_t start = offset;
            size_t before = column;

            while (offset < length && is_blank(text[offset]) != 0) {
                if (text[offset] == '\t') {
                    column = buffer_next_tab_stop(buffer, column);
                } else {
                    column++;
                }
                offset++;
            }
            if (offset < length && start > indent) {
                if (have_first == 0) {
                    first_start = start;
                    first_end = offset;
                    have_first = 1;
                }
                if (before <= margin) {
                    best_start = start;
                    best_end = offset;
                    have_best = 1;
                }
            }
        } else {
            column += buffer_char_columns(text, length, offset);
            offset += buffer_char_length(text, length, offset);
        }
    }
    if (have_best == 0 && have_first == 0) {
        return 0;
    }
    if (have_best == 0) {
        best_start = first_start;
        best_end = first_end;
    }
    sbuf_add(&out, end, end_length);
    sbuf_add(&out, text, indent);
    sbuf_add(&out, text + best_end, length - best_end);
    if (out.failed != 0) {
        free(out.data);

        return -1;
    }
    result = buffer_replace(buffer, line, best_start, line, length, out.data,
                            out.length);
    free(out.data);

    return result == 0 ? 1 : -1;
}


/* The column after the last character of the line which is not a blank. */
static size_t
text_end_column(const struct buffer *buffer, size_t line)
{
    size_t length = 0;
    const char *text = buffer_line_text(buffer, line, &length);

    while (length > 0 && is_blank(text[length - 1]) != 0) {
        length--;
    }

    return buffer_column_of_offset(buffer, line, length);
}


int
wrap_break_line(struct buffer *buffer, size_t line, size_t margin,
                size_t *end_line)
{
    int breaks = 0;

    if (margin < WRAP_MARGIN_MIN || margin > WRAP_MARGIN_MAX) {
        return 0;
    }
    while (line < buffer_line_count(buffer) &&
           text_end_column(buffer, line) > margin) {
        int result = break_once(buffer, line, margin);

        if (result < 0) {
            return result;
        }
        if (result == 0) {
            break;
        }
        breaks++;
        line++;
    }
    if (end_line != NULL) {
        *end_line = line;
    }

    return breaks;
}


int
wrap_text(const char *text, size_t length, size_t margin, int justify,
          char **out, size_t *out_length)
{
    struct buffer *buffer = buffer_new();
    char *bytes;
    size_t size = 0;

    if (buffer == NULL) {
        return 1;
    }
    buffer_set_tab_interval(buffer, TAB_INTERVAL_DEFAULT);
    if (buffer_load_bytes(buffer, text, length) != 0) {
        buffer_free(buffer);

        return 1;
    }
    if (buffer_line_count(buffer) > 0 &&
        wrap_reformat(buffer, 0, buffer_line_count(buffer) - 1, margin,
                      justify, NULL) != 0) {
        buffer_free(buffer);

        return 1;
    }
    bytes = buffer_to_bytes(buffer, &size);
    buffer_free(buffer);
    if (bytes == NULL) {
        bytes = malloc(1);
        if (bytes == NULL) {
            return 1;
        }
        size = 0;
    } else {
        char *grown = realloc(bytes, size + 1);

        if (grown == NULL) {
            free(bytes);

            return 1;
        }
        bytes = grown;
    }
    bytes[size] = '\0';
    *out = bytes;
    if (out_length != NULL) {
        *out_length = size;
    }

    return 0;
}
