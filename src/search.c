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
 * Searching and translating in a buffer; see search.h.
 */

#include "search.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIMIT_TEXT "The pattern needs too many steps."


void
search_options_default(struct search_options *options)
{
    memset(options, 0, sizeof *options);
    options->syntax = RE_BRIEF;
    options->wrap = 0;
}


/* ---- Positions ---- */

static int
pos_less(struct re_pos a, struct re_pos b)
{
    return a.line < b.line || (a.line == b.line && a.offset < b.offset);
}


int
search_step(const struct buffer *buffer, struct re_pos *pos, int backward)
{
    size_t length;
    const char *text;

    if (pos->line >= buffer_line_count(buffer)) {
        return 0;
    }
    text = buffer_line_text(buffer, pos->line, &length);
    if (backward == 0) {
        if (pos->offset < length) {
            pos->offset += buffer_char_length(text, length, pos->offset);

            return 1;
        }
        if (pos->line + 1 < buffer_line_count(buffer) &&
            buffer_line_end(buffer, pos->line) != LINE_END_NONE) {
            pos->line++;
            pos->offset = 0;

            return 1;
        }

        return 0;
    }
    if (pos->offset > length) {
        pos->offset = length;
    }
    if (pos->offset > 0) {
        size_t k = pos->offset - 1;

        while (k > 0 && pos->offset - k < 4 && (text[k] & 0xC0) == 0x80) {
            k--;
        }
        if (k + buffer_char_length(text, length, k) != pos->offset) {
            k = pos->offset - 1;
        }
        pos->offset = k;

        return 1;
    }
    if (pos->line > 0) {
        buffer_line_text(buffer, pos->line - 1, &length);
        pos->line--;
        pos->offset = length;

        return 1;
    }

    return 0;
}


struct re_pos
search_position(const struct buffer *buffer, size_t line, size_t column)
{
    struct re_pos pos;
    struct column_info info;

    pos.line = line;
    pos.offset = 0;
    if (line < buffer_line_count(buffer)) {
        buffer_find_column(buffer, line, column, &info);
        pos.offset = info.offset;
    }

    return pos;
}


/* ---- The text of a buffer ---- */

struct source {
    const struct buffer *buffer;
    const struct mark_block *block;
};


static const char *
source_line(void *context, size_t index, size_t *length)
{
    const struct source *s = context;

    return buffer_line_text(s->buffer, index, length);
}


static int
source_end(void *context, size_t index)
{
    const struct source *s = context;

    return buffer_line_end(s->buffer, index) != LINE_END_NONE;
}


static void
source_bounds(void *context, size_t index, size_t *low, size_t *high)
{
    const struct source *s = context;

    buffer_columns_to_offsets(s->buffer, index, s->block->first_column,
                              s->block->last_column + 1, low, high);
}


/* The text and the region of a search: the whole buffer, or the block. */
static enum search_status
make_view(struct source *source, const struct buffer *buffer,
          const struct mark_block *block, struct re_text *view,
          struct re_region *region)
{
    size_t lines = buffer_line_count(buffer);

    source->buffer = buffer;
    source->block = block;
    view->context = source;
    view->lines = lines;
    view->line = source_line;
    view->has_end = source_end;
    view->bounds = NULL;
    region->first.line = 0;
    region->first.offset = 0;
    region->last.line = lines;
    region->last.offset = 0;
    if (block == NULL) {
        return SEARCH_FOUND;
    }
    if (block->empty != 0 || block->kind == MARK_NONE) {
        return SEARCH_NO_BLOCK;
    }
    switch (block->kind) {
    case MARK_INCLUSIVE:
    case MARK_NONINCLUSIVE:
        region->first.line = block->line;
        region->first.offset = block->offset;
        region->last.line = block->end_line;
        region->last.offset = block->end_offset;
        break;
    case MARK_LINE:
        region->first.line = block->line;
        region->last.line = block->end_line + 1;
        break;
    case MARK_COLUMN:
        region->first.line = block->line;
        region->last.line = block->end_line + 1;
        view->bounds = source_bounds;
        break;
    case MARK_NONE:
        break;
    default:
        break;
    }

    return SEARCH_FOUND;
}


/* Where a search starts: the position if it is in the region, else the top of
 * the region (forward) or its end (backward).  The end of the region is not
 * in it for a forward search, as no match can start there but an empty one.
 * "outside" tells if the position was moved. */
static struct re_pos
start_in(const struct re_region *region, struct re_pos from, int backward,
         int in_block, int *outside)
{
    *outside = 0;
    if (in_block == 0) {
        return from;
    }
    if (backward != 0 ? (pos_less(from, region->first) != 0 ||
                    pos_less(region->last, from)) :
        (pos_less(from, region->first) != 0 ||
         pos_less(from, region->last) == 0)) {
        *outside = 1;

        return backward ? region->last : region->first;
    }

    return from;
}


static struct re_options
engine_options(const struct search_options *options)
{
    struct re_options o;

    memset(&o, 0, sizeof o);
    o.syntax = options->syntax;
    o.fold = options->fold;
    o.maximal = options->maximal;
    o.whole_word = options->whole_word;
    o.step_limit = options->step_limit;

    return o;
}


static void
set_error(struct search_result *result, const struct re_error *error)
{
    result->status = SEARCH_BAD_PATTERN;
    snprintf(result->message, sizeof result->message, "%s", error->message);
    result->error_position = error->position;
}


static void
fill_result(struct search_result *result, const struct re_match *match)
{
    result->status = SEARCH_FOUND;
    result->match = *match;
    result->start = match->start;
    result->end = match->end;
    result->length = match->length;
    result->cursor = match->has_cursor != 0 ? match->cursor : match->start;
}


enum search_status
search_find(const struct buffer *buffer, const struct search_options *options,
            const char *pattern, struct re_pos from, int backward,
            const struct mark_block *block, struct search_result *result)
{
    struct re_options eo = engine_options(options);
    struct re_error error;
    struct re_pattern *p;
    struct source source;
    struct re_text view;
    struct re_region region;
    struct re_match match;
    enum re_status status;
    enum search_status checked;
    int outside;

    memset(result, 0, sizeof *result);
    p = re_compile(pattern, strlen(pattern), &eo, &error);
    if (p == NULL) {
        set_error(result, &error);

        return result->status;
    }
    checked = make_view(&source, buffer, block, &view, &region);
    if (checked != SEARCH_FOUND) {
        re_free(p);
        result->status = checked;

        return checked;
    }
    from = start_in(&region, from, backward, block != NULL, &outside);
    if (outside != 0 && options->stay != 0) {
        re_free(p);
        result->status = SEARCH_NOT_FOUND;

        return result->status;
    }
    status = re_exec(p, &view, &region, from, backward, &match);
    if (status == RE_NOMATCH && options->wrap) {
        struct re_pos again = backward != 0 ? region.last : region.first;

        status = re_exec(p, &view, &region, again, backward, &match);
        result->wrapped = 1;
    }
    re_free(p);
    if (status == RE_FOUND) {
        fill_result(result, &match);
    } else if (status == RE_LIMIT) {
        result->status = SEARCH_LIMIT;
        snprintf(result->message, sizeof result->message, "%s", LIMIT_TEXT);
    } else {
        result->status = SEARCH_NOT_FOUND;
    }

    return result->status;
}


/* ---- A string as text ---- */

struct string_text {
    const char *text;
    size_t *starts;
    size_t *lengths;
    size_t count;
    size_t total;
};


static const char *
string_line(void *context, size_t index, size_t *length)
{
    const struct string_text *s = context;

    *length = s->lengths[index];

    return s->text + s->starts[index];
}


static int
string_end(void *context, size_t index)
{
    const struct string_text *s = context;

    return s->starts[index] + s->lengths[index] < s->total;
}


enum search_status
search_in_string(const char *pattern, const char *text, size_t length,
                 const struct search_options *options, size_t *start,
                 size_t *match_length, struct search_result *result)
{
    struct re_options eo = engine_options(options);
    struct re_error error;
    struct re_pattern *p;
    struct string_text s;
    struct re_text view;
    struct re_region region;
    struct re_match match;
    struct re_pos from;
    enum re_status status;
    size_t i;
    size_t line_start = 0;
    size_t max = 1;

    memset(result, 0, sizeof *result);
    *start = 0;
    *match_length = 0;
    p = re_compile(pattern, strlen(pattern), &eo, &error);
    if (p == NULL) {
        set_error(result, &error);

        return result->status;
    }
    for (i = 0; i < length; i++) {
        if (text[i] == '\n') {
            max++;
        }
    }
    s.text = text;
    s.total = length;
    s.starts = malloc(max * sizeof *s.starts);
    s.lengths = malloc(max * sizeof *s.lengths);
    if (s.starts == NULL || s.lengths == NULL) {
        free(s.starts);
        free(s.lengths);
        re_free(p);
        result->status = SEARCH_LIMIT;
        snprintf(result->message, sizeof result->message, "Out of memory.");

        return result->status;
    }
    s.count = 0;
    for (i = 0; i <= length; i++) {
        if (i == length && line_start == length && length > 0) {
            break;
        }
        if (i == length || text[i] == '\n') {
            s.starts[s.count] = line_start;
            s.lengths[s.count] = i - line_start;
            s.count++;
            line_start = i + 1;
        }
    }
    view.context = &s;
    view.lines = s.count;
    view.line = string_line;
    view.has_end = string_end;
    view.bounds = NULL;
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = s.count;
    region.last.offset = 0;
    from = region.first;
    status = s.count == 0 ? RE_NOMATCH :
        re_exec(p, &view, &region, from, 0, &match);
    if (status == RE_FOUND) {
        fill_result(result, &match);
        *start = s.starts[match.start.line] + match.start.offset;
        *match_length = (match.end.line < s.count ?
                         s.starts[match.end.line] + match.end.offset :
                         length) - *start;
    } else if (status == RE_LIMIT) {
        result->status = SEARCH_LIMIT;
        snprintf(result->message, sizeof result->message, "%s", LIMIT_TEXT);
    } else {
        result->status = SEARCH_NOT_FOUND;
    }
    free(s.starts);
    free(s.lengths);
    re_free(p);

    return result->status;
}


/* ---- Translate ---- */

struct sbuf {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};


static void
sbuf_add(struct sbuf *b, const void *bytes, size_t length)
{
    if (b->failed != 0) {
        return;
    }
    if (b->length + length + 1 > b->capacity) {
        size_t capacity = b->capacity == 0 ? 64 : b->capacity;
        char *grown;

        while (capacity < b->length + length + 1) {
            capacity *= 2;
        }
        grown = realloc(b->data, capacity);
        if (grown == NULL) {
            b->failed = 1;

            return;
        }
        b->data = grown;
        b->capacity = capacity;
    }
    memcpy(b->data + b->length, bytes, length);
    b->length += length;
}


/* Add text with a case rule: 0 as it is, 'U' upper case, 'L' lower case. */
static void
sbuf_add_cased(struct sbuf *b, const char *bytes, size_t length, int rule)
{
    size_t offset = 0;

    if (rule == 0) {
        sbuf_add(b, bytes, length);

        return;
    }
    while (offset < length) {
        uint32_t code;
        size_t n = re_decode(bytes, length, offset, &code);
        unsigned char encoded[4];
        uint32_t changed = rule == 'U' ? re_upper(code) : re_lower(code);

        if (changed != code && re_encode(changed, encoded) == n) {
            sbuf_add(b, encoded, n);
        } else {
            sbuf_add(b, bytes + offset, n);
        }
        offset += n;
    }
}


/* Add the text between two positions; a line end is a line feed. */
static void
sbuf_add_range(struct sbuf *b, const struct buffer *buffer, struct re_pos from,
               struct re_pos to, int rule)
{
    size_t line;

    for (line = from.line; line <= to.line &&
             line < buffer_line_count(buffer); line++) {
        size_t length;
        const char *text = buffer_line_text(buffer, line, &length);
        size_t first = line == from.line ? from.offset : 0;
        size_t last = line == to.line ? to.offset : length;

        if (last > length) {
            last = length;
        }
        if (first < last) {
            sbuf_add_cased(b, text + first, last - first, rule);
        }
        if (line < to.line) {
            sbuf_add(b, "\n", 1);
        }
    }
}


char *
search_text(const struct buffer *buffer, struct re_pos from, struct re_pos to,
            size_t *length)
{
    struct sbuf text;

    memset(&text, 0, sizeof text);
    sbuf_add_range(&text, buffer, from, to, 0);
    sbuf_add(&text, "", 1);
    if (text.failed != 0) {
        free(text.data);

        return NULL;
    }
    *length = text.length - 1;

    return text.data;
}


static uint32_t
hex_digit(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return conv_uint(ch - '0');
    }
    if (ch >= 'a' && ch <= 'f') {
        return conv_uint(ch - 'a' + 10);
    }
    if (ch >= 'A' && ch <= 'F') {
        return conv_uint(ch - 'A' + 10);
    }

    return 16;
}


/* Check the tags which a replacement names against the pattern. */
static int
check_replacement(const char *rep, size_t tags, struct translate_result *out)
{
    size_t i;

    for (i = 0; rep[i] != '\0'; i++) {
        if (rep[i] == '\\' && rep[i + 1] >= '0' && rep[i + 1] <= '9') {
            size_t tag = conv_size(rep[i + 1] - '0');

            if (tag >= tags) {
                out->status = SEARCH_BAD_PATTERN;
                snprintf(out->message, sizeof out->message, "%s",
                         "No such group in pattern.");
                out->error_position = i;

                return -1;
            }
        }
        if (rep[i] == '\\' && rep[i + 1] != '\0') {
            i++;
        }
    }

    return 0;
}


/* Make the replacement text of a match.  "cursor" gets the offset of \c in
 * the text, or the length of the text. */
static void
expand(const struct buffer *buffer, const struct re_match *match,
       const char *rep, enum re_syntax syntax, struct sbuf *out,
       size_t *cursor)
{
    size_t i = 0;
    int rule = 0;

    *cursor = SIZE_MAX;
    if (syntax == RE_LITERAL) {
        sbuf_add(out, rep, strlen(rep));
        *cursor = out->length;

        return;
    }
    while (rep[i] != '\0') {
        if (rep[i] != '\\' || rep[i + 1] == '\0') {
            size_t n = 1;

            while (rep[i + n] != '\0' && rep[i + n] != '\\') {
                n++;
            }
            sbuf_add_cased(out, rep + i, n, rule);
            i += n;
            continue;
        }
        i++;
        if (rep[i] >= '0' && rep[i] <= '9') {
            size_t tag = conv_size(rep[i] - '0');

            if (tag < RE_TAGS && match->tags[tag].set) {
                sbuf_add_range(out, buffer, match->tags[tag].start,
                               match->tags[tag].end, rule);
            }
            i++;
        } else if (rep[i] == 'c') {
            *cursor = out->length;
            i++;
        } else if (rep[i] == 'n') {
            sbuf_add(out, "\n", 1);
            i++;
        } else if (rep[i] == 't') {
            sbuf_add(out, "\t", 1);
            i++;
        } else if (rep[i] == 'U' || rep[i] == 'L') {
            rule = rep[i];
            i++;
        } else if (rep[i] == 'E') {
            rule = 0;
            i++;
        } else if (rep[i] == 'x' && hex_digit(rep[i + 1]) < 16) {
            uint32_t value = hex_digit(rep[i + 1]);
            unsigned char byte;

            i += 2;
            if (hex_digit(rep[i]) < 16) {
                value = value * 16 + hex_digit(rep[i]);
                i++;
            }
            byte = value & 0xFF;
            sbuf_add(out, &byte, 1);
        } else {
            sbuf_add_cased(out, rep + i, 1, rule);
            i++;
        }
    }
    if (*cursor == SIZE_MAX) {
        *cursor = out->length;
    }
}


/* The case of a text: 'U' all letters are capitals (and there are two or
 * more), 'C' the first letter is a capital and the others are not, or 0. */
static int
case_class(const struct buffer *buffer, struct re_pos from, struct re_pos to)
{
    struct sbuf text;
    size_t i = 0;
    size_t letters = 0;
    size_t upper = 0;
    int first_upper = 0;
    int others_lower = 1;
    int result = 0;

    memset(&text, 0, sizeof text);
    sbuf_add_range(&text, buffer, from, to, 0);
    while (text.failed == 0 && i < text.length) {
        uint32_t code;
        size_t n = re_decode(text.data, text.length, i, &code);

        if (re_lower(code) != re_upper(code)) {
            int is_upper = re_lower(code) != code;

            if (letters == 0) {
                first_upper = is_upper;
            } else if (is_upper != 0) {
                others_lower = 0;
            }
            letters++;
            upper += is_upper != 0 ? 1 : 0;
        }
        i += n;
    }
    if (letters >= 2 && upper == letters) {
        result = 'U';
    } else if (letters >= 1 && first_upper != 0 && others_lower != 0) {
        result = 'C';
    }
    free(text.data);

    return result;
}


/* Apply the case of the replaced text to the replacement. */
static void
keep_case(struct sbuf *text, int class)
{
    struct sbuf changed;

    if (class == 0 || text->failed || text->length == 0) {
        return;
    }
    memset(&changed, 0, sizeof changed);
    if (class == 'U') {
        sbuf_add_cased(&changed, text->data, text->length, 'U');
    } else {
        size_t i = 0;
        uint32_t code;
        size_t n = 0;

        while (i < text->length) {
            n = re_decode(text->data, text->length, i, &code);
            if (re_lower(code) != re_upper(code)) {
                break;
            }
            i += n;
        }
        sbuf_add(&changed, text->data, i);
        if (i < text->length) {
            sbuf_add_cased(&changed, text->data + i, n, 'U');
            sbuf_add(&changed, text->data + i + n, text->length - i - n);
        }
    }
    if (changed.failed == 0 && changed.length == text->length) {
        memcpy(text->data, changed.data, changed.length);
    }
    free(changed.data);
}


/* How far inserted bytes reach: the lines they add and the length of their
 * last line.  A CR LF is one line end. */
static void
measure(const char *bytes, size_t length, size_t *lines, size_t *last)
{
    size_t i;

    *lines = 0;
    *last = 0;
    for (i = 0; i < length; i++) {
        if (bytes[i] == '\n' || bytes[i] == '\r') {
            if (bytes[i] == '\r' && i + 1 < length && bytes[i + 1] == '\n') {
                i++;
            }
            (*lines)++;
            *last = 0;
        } else {
            (*last)++;
        }
    }
}


/* The position after the replaced text, for the place where text of
 * "lines" lines and a last line of "last" bytes went in at "start". */
static struct re_pos
after_text(struct re_pos start, size_t lines, size_t last)
{
    struct re_pos pos;

    pos.line = start.line + lines;
    pos.offset = lines == 0 ? start.offset + last : last;

    return pos;
}


/* Move a position which comes after a replaced range [start, end) so that it
 * keeps its place in the text. */
static struct re_pos
shift_after(struct re_pos pos, struct re_pos start, struct re_pos end,
            size_t lines, size_t last)
{
    struct re_pos moved;

    if (pos_less(pos, end) != 0) {
        return pos;
    }
    if (pos.line == end.line) {
        moved = after_text(start, lines, last);
        moved.offset += pos.offset - end.offset;

        return moved;
    }
    moved.line = pos.line + lines - (end.line - start.line);
    moved.offset = pos.offset;

    return moved;
}


struct tr {
    struct buffer *buffer;
    struct re_pos region_end;
    struct re_pos original;
    struct re_pos cursor;
    int moved;
};


/* Replace one match; returns -1 if memory is short.  The positions of the
 * state are kept right, and "after" is the end of the new text. */
static int
replace_match(struct tr *t, const struct search_options *options,
              enum re_syntax syntax, const struct re_match *match,
              const char *rep, struct re_pos *after)
{
    struct sbuf text;
    size_t cursor;
    size_t lines;
    size_t last;
    int class = 0;
    int rc;

    memset(&text, 0, sizeof text);
    expand(t->buffer, match, rep, syntax, &text, &cursor);
    if (options->keep_case != 0 && options->fold != 0) {
        class = case_class(t->buffer, match->start, match->end);
        keep_case(&text, class);
    }
    if (text.failed != 0) {
        free(text.data);

        return -1;
    }
    measure(text.data == NULL ? "" : text.data, text.length, &lines, &last);
    rc = buffer_replace(t->buffer, match->start.line, match->start.offset,
                        match->end.line, match->end.offset,
                        text.data == NULL ? "" : text.data, text.length);
    if (rc == 0) {
        size_t cursor_lines;
        size_t cursor_last;

        *after = after_text(match->start, lines, last);
        t->region_end = shift_after(t->region_end, match->start, match->end,
                                    lines, last);
        t->original = shift_after(t->original, match->start, match->end,
                                  lines, last);
        measure(text.data == NULL ? "" : text.data, cursor, &cursor_lines,
                &cursor_last);
        t->cursor = after_text(match->start, cursor_lines, cursor_last);
        t->moved = 1;
    }
    free(text.data);

    return rc == 0 ? 0 : -1;
}


enum search_status
search_translate(struct buffer *buffer, const struct search_options *options,
                 const char *pattern, const char *replacement,
                 struct re_pos from, int backward,
                 const struct mark_block *block, enum translate_mode mode,
                 translate_choice choice, void *context,
                 struct translate_result *result)
{
    struct re_options eo = engine_options(options);
    struct re_error error;
    struct re_pattern *p;
    struct source source;
    struct re_text view;
    struct re_region region;
    struct re_pos pos;
    struct tr t;
    int global = mode == TRANSLATE_ALL;
    int stop_at_cursor = 0;
    int outside;
    enum search_status checked;

    memset(result, 0, sizeof *result);
    p = re_compile(pattern, strlen(pattern), &eo, &error);
    if (p == NULL) {
        result->status = SEARCH_BAD_PATTERN;
        snprintf(result->message, sizeof result->message, "%s",
                 error.message);
        result->error_position = error.position;

        return result->status;
    }
    if (options->syntax != RE_LITERAL &&
        check_replacement(replacement, re_tag_count(p), result) != 0) {
        re_free(p);

        return result->status;
    }
    checked = make_view(&source, buffer, block, &view, &region);
    if (checked != SEARCH_FOUND) {
        re_free(p);
        result->status = checked;

        return checked;
    }
    pos = start_in(&region, from, backward, block != NULL, &outside);
    t.buffer = buffer;
    t.region_end = region.last;
    t.original = from;
    t.moved = 0;
    result->status = SEARCH_NOT_FOUND;
    for (;;) {
        struct re_match match;
        struct re_pos after;
        enum re_status status;
        int answer = 'y';
        int empty;

        region.last = t.region_end;
        view.lines = buffer_line_count(buffer);
        status = re_exec(p, &view, &region, pos, backward, &match);
        if (status == RE_LIMIT) {
            result->status = SEARCH_LIMIT;
            snprintf(result->message, sizeof result->message, "%s",
                     LIMIT_TEXT);
            break;
        }
        if (status != RE_FOUND) {
            break;
        }
        empty = match.start.line == match.end.line &&
            match.start.offset == match.end.offset;
        if (mode == TRANSLATE_CONFIRM && !global) {
            answer = choice == NULL ? 0 : choice(context, match.start,
                                                 match.end);
            if (answer == 'g') {
                global = 1;
                answer = 'y';
            }
            if (answer == 'o') {
                stop_at_cursor = 1;
                answer = 'y';
            }
            if (answer == 0) {
                result->status = SEARCH_CANCELLED;
                break;
            }
        }
        if (answer == 'n') {
            pos = match.start;
            if (search_step(buffer, &pos, backward) == 0) {
                break;
            }
            continue;
        }
        if (replace_match(&t, options, options->syntax, &match, replacement,
                          &after) != 0) {
            result->status = SEARCH_LIMIT;
            snprintf(result->message, sizeof result->message, "%s",
                     "Out of memory.");
            break;
        }
        result->count++;
        result->status = SEARCH_FOUND;
        if (mode == TRANSLATE_FIRST || stop_at_cursor) {
            break;
        }
        if (backward != 0) {
            pos = match.start;
            if (search_step(buffer, &pos, 1) == 0) {
                break;
            }
        } else {
            pos = after;
            if (empty != 0 && search_step(buffer, &pos, 0) == 0) {
                break;
            }
        }
    }
    re_free(p);
    if (result->status == SEARCH_FOUND || result->count > 0) {
        result->moved = t.moved;
        result->cursor = stop_at_cursor != 0 ? t.original : t.cursor;
        if (result->status != SEARCH_LIMIT &&
            result->status != SEARCH_CANCELLED) {
            result->status = SEARCH_FOUND;
        }
    }

    return result->status;
}


/* ---- Incremental search ---- */

void
isearch_start(struct isearch *is, struct re_pos origin, int backward, int fold)
{
    memset(is, 0, sizeof *is);
    is->origin = origin;
    is->at = origin;
    is->end = origin;
    is->backward = backward;
    is->fold = fold;
    is->found = 1;
}


/* Keep the state before an action, for Backspace. */
static void
isearch_push(struct isearch *is)
{
    struct isearch_state *state;

    if (is->trail_count >= ISEARCH_HISTORY) {
        return;
    }
    state = &is->trail[is->trail_count++];
    state->length = is->length;
    state->at = is->at;
    state->end = is->end;
    state->backward = is->backward;
    state->found = is->found;
    state->failing = is->failing;
}


/* Search for the pattern so far from a position; sets what is shown. */
static void
isearch_find(struct isearch *is, const struct buffer *buffer,
             struct re_pos from, int wrap)
{
    struct search_options options;
    struct search_result result;

    if (is->length == 0) {
        is->at = from;
        is->end = from;
        is->found = 1;
        is->failing = 0;

        return;
    }
    search_options_default(&options);
    options.syntax = RE_LITERAL;
    options.fold = is->fold;
    options.wrap = wrap;
    if (search_find(buffer, &options, is->pattern, from, is->backward, NULL,
                    &result) == SEARCH_FOUND) {
        is->at = result.start;
        is->end = result.end;
        is->found = 1;
        is->failing = 0;
        is->wrapped = result.wrapped;
    } else {
        is->found = 0;
        is->failing = 1;
    }
}


enum isearch_event
isearch_key(struct isearch *is, const struct buffer *buffer, const char *name,
            const char *text)
{
    int again = strcmp(name, "Ctrl-s") == 0 || strcmp(name, "Ctrl-S") == 0;
    int back = strcmp(name, "Ctrl-r") == 0 || strcmp(name, "Ctrl-R") == 0;
    unsigned char first = text != NULL ? conv_byte(text[0]) : 0;

    if (strcmp(name, "Esc") == 0) {
        return ISEARCH_CANCEL;
    }
    if (strcmp(name, "Enter") == 0 || strcmp(name, "Keypad-Enter") == 0) {
        return ISEARCH_ACCEPT;
    }
    if (again != 0 || back != 0) {
        struct re_pos from = is->at;

        isearch_push(is);
        is->backward = back;
        if (is->failing != 0) {
            from.line = back != 0 ? buffer_line_count(buffer) : 0;
            from.offset = 0;
            isearch_find(is, buffer, from, 0);
            is->wrapped = is->found;
        } else if (search_step(buffer, &from, back) != 0) {
            isearch_find(is, buffer, from, 0);
        } else {
            is->failing = 1;
            is->found = 0;
        }

        return ISEARCH_CONTINUE;
    }
    if (strcmp(name, "Backspace") == 0) {
        if (is->trail_count > 0) {
            const struct isearch_state *state = &is->trail[--is->trail_count];

            is->length = state->length;
            is->pattern[is->length] = '\0';
            is->at = state->at;
            is->end = state->end;
            is->backward = state->backward;
            is->found = state->found;
            is->failing = state->failing;
        }

        return ISEARCH_CONTINUE;
    }
    if (first >= 32 && first != 127) {
        size_t n = strlen(text);

        if (is->length + n < sizeof is->pattern) {
            isearch_push(is);
            memcpy(is->pattern + is->length, text, n);
            is->length += n;
            is->pattern[is->length] = '\0';
            isearch_find(is, buffer, is->at, 0);
        }
    }

    return ISEARCH_CONTINUE;
}
