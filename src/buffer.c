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

#include "buffer.h"
#include "charwidth.h"
#include "conv.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MINIMUM_TEXT 16
#define DEFAULT_TAB_INTERVAL 8

struct line {
    char *text;
    size_t length;
    size_t capacity;
    enum line_end end;
};

struct buffer {
    struct line *array;
    size_t capacity;
    size_t gap_start;
    size_t gap_end;
    size_t count;
    enum line_end default_end;
    size_t tab_interval;
    size_t *tab_stops;
    size_t tab_count;
    int tab_blanks;
    unsigned long changes;
    unsigned long saved_at;
    /* The old line numbers (buffer_old_line): origin[i] is the number which
     * line i had when the text was loaded or last saved, or zero for a line
     * which is new.  origin_total is how many lines there were then.  When
     * origin_base differs from saved_at the text was saved since, and the
     * numbers start again. */
    size_t *origin;
    size_t origin_count;
    size_t origin_capacity;
    size_t origin_total;
    unsigned long origin_base;
    int origin_off;
    int read_only;
    buffer_observer observer;
    void *observer_context;
    struct {
        buffer_observer observer;
        void *context;
    } extra[BUFFER_EXTRA_OBSERVERS];
};

/* A piece of inserted text: the text of one line and the end that follows. */
struct piece {
    const char *text;
    size_t length;
    enum line_end end;
};


struct buffer *
buffer_new(void)
{
    struct buffer *buffer = calloc(1, sizeof *buffer);

    if (buffer == NULL) {
        return NULL;
    }
    buffer->default_end = LINE_END_LF;
    buffer->tab_interval = DEFAULT_TAB_INTERVAL;

    return buffer;
}


static void
free_lines(struct line *lines, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(lines[i].text);
    }
}


static void
free_all_lines(struct buffer *buffer)
{
    if (buffer->array != NULL) {
        free_lines(buffer->array, buffer->gap_start);
        free_lines(buffer->array + buffer->gap_end,
                   buffer->capacity - buffer->gap_end);
    }
}


void
buffer_free(struct buffer *buffer)
{
    if (buffer == NULL) {
        return;
    }
    free_all_lines(buffer);
    free(buffer->array);
    free(buffer->origin);
    free(buffer->tab_stops);
    free(buffer);
}


void
buffer_set_observer(struct buffer *buffer, buffer_observer observer,
                    void *context)
{
    buffer->observer = observer;
    buffer->observer_context = context;
}


int
buffer_add_observer(struct buffer *buffer, buffer_observer observer,
                    void *context)
{
    size_t i;

    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        if (buffer->extra[i].observer == observer &&
            buffer->extra[i].context == context) {
            return 0;
        }
    }
    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        if (buffer->extra[i].observer == NULL) {
            buffer->extra[i].observer = observer;
            buffer->extra[i].context = context;

            return 0;
        }
    }

    return 1;
}


void
buffer_remove_observer(struct buffer *buffer, buffer_observer observer,
                       void *context)
{
    size_t i;

    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        if (buffer->extra[i].observer == observer &&
            buffer->extra[i].context == context) {
            buffer->extra[i].observer = NULL;
            buffer->extra[i].context = NULL;
        }
    }
}


/* Whether any observer, the first or an added one, wants the changes. */
static int
observed(const struct buffer *buffer)
{
    size_t i;

    if (buffer->observer != NULL) {
        return 1;
    }
    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        if (buffer->extra[i].observer != NULL) {
            return 1;
        }
    }

    return 0;
}


/* ---- The array of lines with a gap ---- */

static struct line *
line_at(const struct buffer *buffer, size_t index)
{
    if (index < buffer->gap_start) {
        return &buffer->array[index];
    }

    return &buffer->array[index + (buffer->gap_end - buffer->gap_start)];
}


static void
move_gap(struct buffer *buffer, size_t position)
{
    size_t gap = buffer->gap_end - buffer->gap_start;

    if (position < buffer->gap_start) {
        memmove(&buffer->array[position + gap], &buffer->array[position],
                (buffer->gap_start - position) * sizeof *buffer->array);
    } else if (position > buffer->gap_start) {
        memmove(&buffer->array[buffer->gap_start],
                &buffer->array[buffer->gap_end],
                (position - buffer->gap_start) * sizeof *buffer->array);
    }
    buffer->gap_start = position;
    buffer->gap_end = position + gap;
}


/* Make the gap at least "needed" entries wide.  Returns nonzero on failure. */
static int
ensure_gap(struct buffer *buffer, size_t needed)
{
    size_t gap = buffer->gap_end - buffer->gap_start;
    size_t capacity;
    size_t after;
    struct line *array;

    if (gap >= needed) {
        return 0;
    }
    capacity = buffer->capacity * 2;
    if (capacity < buffer->count + needed) {
        capacity = buffer->count + needed;
    }
    if (capacity < 16) {
        capacity = 16;
    }
    array = realloc(buffer->array, capacity * sizeof *array);
    if (array == NULL) {
        return -1;
    }
    after = buffer->capacity - buffer->gap_end;
    memmove(&array[capacity - after], &array[buffer->gap_end],
            after * sizeof *array);
    buffer->array = array;
    buffer->gap_end = capacity - after;
    buffer->capacity = capacity;

    return 0;
}


/* ---- Reading ---- */

size_t
buffer_line_count(const struct buffer *buffer)
{
    return buffer->count;
}


const char *
buffer_line_text(const struct buffer *buffer, size_t line, size_t *length)
{
    const struct line *l;

    if (line >= buffer->count) {
        return NULL;
    }
    l = line_at(buffer, line);
    if (length != NULL) {
        *length = l->length;
    }

    return l->text;
}


enum line_end
buffer_line_end(const struct buffer *buffer, size_t line)
{
    if (line >= buffer->count) {
        return LINE_END_NONE;
    }

    return line_at(buffer, line)->end;
}


void
buffer_end_position(const struct buffer *buffer, size_t *line, size_t *offset)
{
    size_t n = buffer->count;

    if (n == 0) {
        *line = 0;
        *offset = 0;
    } else if (line_at(buffer, n - 1)->end == LINE_END_NONE) {
        *line = n - 1;
        *offset = line_at(buffer, n - 1)->length;
    } else {
        *line = n;
        *offset = 0;
    }
}


size_t
buffer_cursor_lines(const struct buffer *buffer)
{
    size_t n = buffer->count;

    if (n == 0 || line_at(buffer, n - 1)->end != LINE_END_NONE) {
        return n + 1;
    }

    return n;
}


static size_t
end_size(enum line_end end)
{
    switch (end) {
    case LINE_END_LF:
    case LINE_END_CR:
        return 1;
    case LINE_END_CRLF:
        return 2;
    case LINE_END_NONE:
        return 0;
    default:
        break;
    }

    return 0;
}


static const char *
end_bytes(enum line_end end)
{
    switch (end) {
    case LINE_END_LF:
        return "\n";
    case LINE_END_CRLF:
        return "\r\n";
    case LINE_END_CR:
        return "\r";
    case LINE_END_NONE:
        return "";
    default:
        break;
    }

    return "";
}


size_t
buffer_size(const struct buffer *buffer)
{
    size_t total = 0;
    size_t i;

    for (i = 0; i < buffer->count; i++) {
        const struct line *l = line_at(buffer, i);

        total += l->length + end_size(l->end);
    }

    return total;
}


unsigned long
buffer_change_count(const struct buffer *buffer)
{
    return buffer->changes;
}


int
buffer_modified(const struct buffer *buffer)
{
    return buffer->changes != buffer->saved_at;
}


void
buffer_mark_saved(struct buffer *buffer)
{
    buffer->saved_at = buffer->changes;
}


int
buffer_set_modified(struct buffer *buffer, int flag)
{
    int old = buffer_modified(buffer);

    if (flag == 0) {
        buffer->saved_at = buffer->changes;
    } else if (old == 0) {
        buffer->saved_at = buffer->changes - 1;
    }

    return old;
}


/* How many changes have been refused for a read only buffer, in all. */
static unsigned long refusals = 0;


int
buffer_set_read_only(struct buffer *buffer, int flag)
{
    int old = buffer->read_only;

    buffer->read_only = flag != 0;

    return old;
}


int
buffer_read_only(const struct buffer *buffer)
{
    return buffer->read_only;
}


unsigned long
buffer_refusals(void)
{
    return refusals;
}


int
buffer_refuse(const struct buffer *buffer)
{
    if (buffer->read_only == 0) {
        return 0;
    }
    refusals++;

    return BUFFER_READ_ONLY;
}


void
buffer_set_default_end(struct buffer *buffer, enum line_end end)
{
    buffer->default_end = end == LINE_END_NONE ? LINE_END_LF : end;
}


enum line_end
buffer_default_end(const struct buffer *buffer)
{
    return buffer->default_end;
}


/* ---- Loading and saving ---- */

/*
 * Split text at its line ends.  With "pieces" NULL the lines are only counted.
 * Returns the number of lines.
 */
static size_t
scan_lines(const char *bytes, size_t length, struct piece *pieces)
{
    size_t count = 0;
    size_t start = 0;
    size_t i = 0;

    while (i < length) {
        enum line_end end = LINE_END_NONE;
        size_t step = 0;

        if (bytes[i] == '\n') {
            end = LINE_END_LF;
            step = 1;
        } else if (bytes[i] == '\r') {
            if (i + 1 < length && bytes[i + 1] == '\n') {
                end = LINE_END_CRLF;
                step = 2;
            } else {
                end = LINE_END_CR;
                step = 1;
            }
        }
        if (step == 0) {
            i++;
            continue;
        }
        if (pieces != NULL) {
            pieces[count].text = bytes + start;
            pieces[count].length = i - start;
            pieces[count].end = end;
        }
        count++;
        i += step;
        start = i;
    }
    if (start < length) {
        if (pieces != NULL) {
            pieces[count].text = bytes + start;
            pieces[count].length = length - start;
            pieces[count].end = LINE_END_NONE;
        }
        count++;
    }

    return count;
}


/* Make a line record holding a copy of the text.  Nonzero means failure. */
static int
make_line(struct line *line, const char *text, size_t length,
          enum line_end end)
{
    size_t capacity = length < MINIMUM_TEXT ? MINIMUM_TEXT : length;

    line->text = malloc(capacity);
    if (line->text == NULL) {
        return -1;
    }
    memcpy(line->text, text, length);
    line->length = length;
    line->capacity = capacity;
    line->end = end;

    return 0;
}


/* Old line numbers.  Tracking stops (and buffer_old_line says so) for a
 * buffer of more than OLD_LINES_MAX lines, so that its cost stays small:
 * one number for each line, and a move of the numbers after a line which is
 * added or taken away. */
#define OLD_LINES_MAX 4000000u


/* The numbers start again as 1, 2, 3 and so on for "count" lines. */
static void
origin_identity(struct buffer *buffer, size_t count)
{
    size_t i;

    buffer->origin_off = 0;
    buffer->origin_count = 0;
    buffer->origin_total = count;
    buffer->origin_base = buffer->saved_at;
    if (count > OLD_LINES_MAX) {
        buffer->origin_off = 1;

        return;
    }
    if (count > buffer->origin_capacity) {
        size_t *bigger = realloc(buffer->origin, count * sizeof *bigger);

        if (bigger == NULL) {
            buffer->origin_off = 1;

            return;
        }
        buffer->origin = bigger;
        buffer->origin_capacity = count;
    }
    for (i = 0; i < count; i++) {
        buffer->origin[i] = i + 1;
    }
    buffer->origin_count = count;
}


/* Put "count" entries of the value at the index (not past the end). */
static void
origin_add(struct buffer *buffer, size_t at, size_t count)
{
    size_t i;

    if (at > buffer->origin_count) {
        at = buffer->origin_count;
    }
    if (buffer->origin_count + count > buffer->origin_capacity) {
        size_t wanted = buffer->origin_count + count;
        size_t *bigger;

        if (wanted > OLD_LINES_MAX) {
            buffer->origin_off = 1;

            return;
        }
        bigger = realloc(buffer->origin, wanted * sizeof *bigger);
        if (bigger == NULL) {
            buffer->origin_off = 1;

            return;
        }
        buffer->origin = bigger;
        buffer->origin_capacity = wanted;
    }
    memmove(buffer->origin + at + count, buffer->origin + at,
            (buffer->origin_count - at) * sizeof *buffer->origin);
    for (i = 0; i < count; i++) {
        buffer->origin[at + i] = 0;
    }
    buffer->origin_count += count;
}


/* Take "count" entries away from the index (not past the end). */
static void
origin_remove(struct buffer *buffer, size_t at, size_t count)
{
    if (at >= buffer->origin_count) {
        return;
    }
    if (count > buffer->origin_count - at) {
        count = buffer->origin_count - at;
    }
    memmove(buffer->origin + at, buffer->origin + at + count,
            (buffer->origin_count - at - count) * sizeof *buffer->origin);
    buffer->origin_count -= count;
}


/*
 * Follow a change.  Text which holds line ends is put in at a place: when
 * the place is the start of a line the lines which it makes are before that
 * line, and it keeps its number; else the part of the line before the place
 * keeps the number and the lines which follow are new.  A deletion which
 * joins lines keeps the number of the first line when it starts inside that
 * line, and else the number of the line where it ends.  This is what the
 * original does with a line which is split, joined, cut or pasted
 * (the probe notes, probe 53).
 */
static void
origin_follow(struct buffer *buffer, const struct change *change)
{
    size_t breaks;

    if (change->kind == CHANGE_RESET) {
        origin_identity(buffer, buffer->count);

        return;
    }
    if (buffer->origin_off != 0) {
        return;
    }
    if (buffer->origin_base != buffer->saved_at) {
        origin_identity(buffer, buffer->origin_count);
        if (buffer->origin_off != 0) {
            return;
        }
    }
    if (change->end_line <= change->line) {
        return;
    }
    breaks = change->end_line - change->line;
    if (change->kind == CHANGE_INSERT) {
        origin_add(buffer, change->offset == 0 ? change->line :
                   change->line + 1, breaks);
    } else if (change->offset == 0) {
        origin_remove(buffer, change->line, breaks);
    } else {
        origin_remove(buffer, change->line + 1, breaks);
    }
}


int
buffer_old_line(struct buffer *buffer, size_t number, size_t *line)
{
    size_t i;

    if (number == 0) {
        return BUFFER_OLD_UNKNOWN;
    }
    if (buffer->origin_off == 0 && buffer->origin_base != buffer->saved_at) {
        origin_identity(buffer, buffer->count);
    }
    if (buffer->origin_off == 0 && buffer->origin_count < buffer->count) {
        /* Lines which a change made at the end of the text (on the empty
         * line after the last one) are new. */
        origin_add(buffer, buffer->origin_count,
                   buffer->count - buffer->origin_count);
    } else if (buffer->origin_off == 0 &&
               buffer->origin_count > buffer->count) {
        buffer->origin_count = buffer->count;
    }
    if (buffer->origin_off != 0) {
        return BUFFER_OLD_UNKNOWN;
    }
    if (number > buffer->origin_total) {
        *line = buffer_cursor_lines(buffer) - 1;

        return BUFFER_OLD_BEYOND;
    }
    for (i = 0; i < buffer->origin_count; i++) {
        if (buffer->origin[i] == number) {
            *line = i;

            return BUFFER_OLD_FOUND;
        }
    }

    return BUFFER_OLD_GONE;
}


static void
notify(struct buffer *buffer, const struct change *change)
{
    size_t i;

    origin_follow(buffer, change);
    if (buffer->observer != NULL) {
        buffer->observer(buffer->observer_context, change);
    }
    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        if (buffer->extra[i].observer != NULL) {
            buffer->extra[i].observer(buffer->extra[i].context, change);
        }
    }
}


int
buffer_load_bytes(struct buffer *buffer, const char *bytes, size_t length)
{
    size_t count = scan_lines(bytes, length, NULL);
    struct piece *pieces = NULL;
    struct line *array = NULL;
    struct change change;
    size_t i;

    if (count > 0) {
        pieces = malloc(count * sizeof *pieces);
        array = malloc(count * sizeof *array);
        if (pieces == NULL || array == NULL) {
            free(pieces);
            free(array);

            return -1;
        }
        scan_lines(bytes, length, pieces);
        for (i = 0; i < count; i++) {
            if (make_line(&array[i], pieces[i].text, pieces[i].length,
                          pieces[i].end) != 0) {
                free_lines(array, i);
                free(pieces);
                free(array);

                return -1;
            }
        }
        free(pieces);
    }

    free_all_lines(buffer);
    free(buffer->array);
    buffer->array = array;
    buffer->capacity = count;
    buffer->gap_start = count;
    buffer->gap_end = count;
    buffer->count = count;
    buffer->changes++;
    buffer->saved_at = buffer->changes;

    memset(&change, 0, sizeof change);
    change.kind = CHANGE_RESET;
    notify(buffer, &change);

    return 0;
}


int
buffer_load_fd(struct buffer *buffer, int fd)
{
    struct stat info;
    size_t capacity = 4096;
    size_t length = 0;
    char *bytes;
    int result;

    if (fstat(fd, &info) == 0 && info.st_size > 0 &&
        conv_size(info.st_size) < SIZE_MAX / 2) {
        capacity = conv_size(info.st_size) + 1;
    }
    bytes = malloc(capacity);
    if (bytes == NULL) {
        return -1;
    }

    for (;;) {
        ssize_t got;

        if (length == capacity) {
            char *larger = realloc(bytes, capacity * 2);

            if (larger == NULL) {
                free(bytes);

                return -1;
            }
            bytes = larger;
            capacity *= 2;
        }
        got = read(fd, bytes + length, capacity - length);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            free(bytes);

            return -1;
        }
        if (got == 0) {
            break;
        }
        length += conv_size(got);
    }
    result = buffer_load_bytes(buffer, bytes, length);
    free(bytes);

    return result;
}


int
buffer_save(const struct buffer *buffer, buffer_sink sink, void *context)
{
    size_t i;

    for (i = 0; i < buffer->count; i++) {
        const struct line *l = line_at(buffer, i);

        if (l->length > 0 && sink(context, l->text, l->length) != 0) {
            return -1;
        }
        if (l->end != LINE_END_NONE &&
            sink(context, end_bytes(l->end), end_size(l->end)) != 0) {
            return -1;
        }
    }

    return 0;
}


static int
write_to_fd(void *context, const char *bytes, size_t length)
{
    const int *fd = context;

    while (length > 0) {
        ssize_t put = write(*fd, bytes, length);

        if (put < 0 && errno == EINTR) {
            continue;
        }
        if (put <= 0) {
            return -1;
        }
        bytes += put;
        length -= conv_size(put);
    }

    return 0;
}


int
buffer_save_fd(const struct buffer *buffer, int fd)
{
    return buffer_save(buffer, write_to_fd, &fd);
}


struct collector {
    char *bytes;
    size_t length;
    size_t capacity;
};


static int
collect(void *context, const char *bytes, size_t length)
{
    struct collector *c = context;

    if (c->length + length > c->capacity) {
        size_t capacity = c->capacity * 2;
        char *larger;

        if (capacity < c->length + length) {
            capacity = c->length + length;
        }
        larger = realloc(c->bytes, capacity);
        if (larger == NULL) {
            return -1;
        }
        c->bytes = larger;
        c->capacity = capacity;
    }
    memcpy(c->bytes + c->length, bytes, length);
    c->length += length;

    return 0;
}


char *
buffer_to_bytes(const struct buffer *buffer, size_t *length)
{
    struct collector c;

    c.capacity = buffer_size(buffer) + 1;
    c.bytes = malloc(c.capacity);
    c.length = 0;
    if (c.bytes == NULL) {
        return NULL;
    }
    if (buffer_save(buffer, collect, &c) != 0) {
        free(c.bytes);

        return NULL;
    }
    *length = c.length;

    return c.bytes;
}


/* ---- Tabs and columns ---- */

void
buffer_set_tab_interval(struct buffer *buffer, size_t interval)
{
    free(buffer->tab_stops);
    buffer->tab_stops = NULL;
    buffer->tab_count = 0;
    buffer->tab_interval = interval < 1 ? 1 : interval;
}


int
buffer_set_tab_stops(struct buffer *buffer, const size_t *columns,
                     size_t count)
{
    size_t *copy = NULL;
    size_t i;

    if (count == 0) {
        buffer_set_tab_interval(buffer, buffer->tab_interval);

        return 0;
    }
    for (i = 0; i < count; i++) {
        if (i > 0 && columns[i] <= columns[i - 1]) {
            return -1;
        }
    }
    copy = malloc(count * sizeof *copy);
    if (copy == NULL) {
        return -1;
    }
    memcpy(copy, columns, count * sizeof *copy);
    free(buffer->tab_stops);
    buffer->tab_stops = copy;
    buffer->tab_count = count;

    return 0;
}


void
buffer_set_tab_blanks(struct buffer *buffer, int blanks)
{
    buffer->tab_blanks = blanks != 0;
}


int
buffer_tab_blanks(const struct buffer *buffer)
{
    return buffer->tab_blanks;
}


size_t
buffer_next_tab_stop(const struct buffer *buffer, size_t column)
{
    size_t spacing;
    size_t last;
    size_t i;

    if (buffer->tab_count == 0) {
        return (column / buffer->tab_interval + 1) * buffer->tab_interval;
    }
    for (i = 0; i < buffer->tab_count; i++) {
        if (buffer->tab_stops[i] > column) {
            return buffer->tab_stops[i];
        }
    }
    last = buffer->tab_stops[buffer->tab_count - 1];
    spacing = buffer->tab_interval;
    if (buffer->tab_count >= 2) {
        spacing = last - buffer->tab_stops[buffer->tab_count - 2];
    }

    return last + ((column - last) / spacing + 1) * spacing;
}


/* True if the byte is a continuation byte of UTF-8. */
static int
is_continuation(const char *text, size_t index)
{
    return (text[index] & 0xc0) == 0x80;
}


size_t
buffer_char_length(const char *text, size_t length, size_t offset)
{
    unsigned int lead;
    size_t need;

    if (offset >= length) {
        return 0;
    }
    lead = conv_byte(text[offset]);
    if (lead < 0xc2) {
        return 1;
    }
    if (lead < 0xe0) {
        need = 2;
    } else if (lead < 0xf0) {
        need = 3;
    } else if (lead < 0xf5) {
        need = 4;
    } else {
        return 1;
    }
    if (offset + need > length) {
        return 1;
    }
    if (is_continuation(text, offset + 1) == 0 ||
        (need > 2 && is_continuation(text, offset + 2) == 0) ||
        (need > 3 && is_continuation(text, offset + 3) == 0)) {
        return 1;
    }
    if (lead == 0xe0 && conv_byte(text[offset + 1]) < 0xa0) {
        return 1;
    }
    if (lead == 0xed && conv_byte(text[offset + 1]) >= 0xa0) {
        return 1;
    }
    if (lead == 0xf0 && conv_byte(text[offset + 1]) < 0x90) {
        return 1;
    }
    if (lead == 0xf4 && conv_byte(text[offset + 1]) >= 0x90) {
        return 1;
    }

    return need;
}


size_t
buffer_decode(const char *text, size_t length, size_t offset,
              uint32_t *code)
{
    size_t size = buffer_char_length(text, length, offset);
    uint32_t value;
    size_t i;

    if (size == 0) {
        return 0;
    }
    value = conv_byte(text[offset]);
    if (size > 1) {
        value &= size == 2 ? 0x1fu : size == 3 ? 0x0fu : 0x07u;
        for (i = 1; i < size; i++) {
            value = (value << 6) | (conv_byte(text[offset + i]) & 0x3fu);
        }
    }
    *code = value;

    return size;
}


size_t
buffer_char_columns(const char *text, size_t length, size_t offset)
{
    uint32_t code = 0;
    size_t size = buffer_decode(text, length, offset, &code);
    int width;

    if (size == 0) {
        return 0;
    }
    if (size == 1) {
        return 1;
    }
    width = char_width(code);
    if (width == 0 &&
        (offset == 0 || text[offset - 1] == '\t' ||
         text[offset - 1] == '\n')) {
        return 1;
    }

    return conv_size(width);
}


size_t
buffer_cluster_length(const char *text, size_t length, size_t offset)
{
    size_t at = offset + buffer_char_length(text, length, offset);

    if (offset >= length) {
        return 0;
    }
    if (text[offset] != '\t') {
        while (at < length && buffer_char_columns(text, length, at) == 0) {
            at += buffer_char_length(text, length, at);
        }
    }

    return at - offset;
}


size_t
buffer_text_columns(const char *text, size_t length)
{
    size_t offset = 0;
    size_t columns = 0;

    while (offset < length) {
        columns += buffer_char_columns(text, length, offset);
        offset += buffer_char_length(text, length, offset);
    }

    return columns;
}


size_t
buffer_fit_columns(const char *text, size_t length, size_t columns,
                   size_t *used)
{
    size_t offset = 0;
    size_t taken = 0;

    while (offset < length) {
        size_t width = buffer_char_columns(text, length, offset);

        if (taken + width > columns) {
            break;
        }
        taken += width;
        offset += buffer_char_length(text, length, offset);
    }
    if (used != NULL) {
        *used = taken;
    }

    return offset;
}


/* The column at which the next character starts after the one at the offset,
 * which starts at the column. */
static size_t
advance_column(const struct buffer *buffer, const char *text, size_t length,
               size_t offset, size_t column)
{
    if (text[offset] == '\t') {
        return buffer_next_tab_stop(buffer, column);
    }

    return column + buffer_char_columns(text, length, offset);
}


size_t
buffer_column_of_offset(const struct buffer *buffer, size_t line,
                        size_t offset)
{
    const char *text;
    size_t length;
    size_t position = 0;
    size_t column = 0;

    text = buffer_line_text(buffer, line, &length);
    if (text == NULL) {
        return 0;
    }
    while (position < offset && position < length) {
        column = advance_column(buffer, text, length, position,
                                column);
        position += buffer_char_length(text, length, position);
    }

    return column;
}


size_t
buffer_end_column(const struct buffer *buffer, size_t line)
{
    size_t length = 0;

    if (buffer_line_text(buffer, line, &length) == NULL) {
        return 0;
    }

    return buffer_column_of_offset(buffer, line, length);
}


void
buffer_find_column(const struct buffer *buffer, size_t line, size_t column,
                   struct column_info *info)
{
    const char *text;
    size_t length = 0;
    size_t position = 0;
    size_t current = 0;

    text = buffer_line_text(buffer, line, &length);
    while (text != NULL && position < length) {
        size_t next = advance_column(buffer, text, length, position,
                                     current);

        if (column < next) {
            info->offset = position;
            info->start = current;
            info->end = next;
            info->beyond = 0;

            return;
        }
        current = next;
        position += buffer_char_length(text, length, position);
    }
    info->offset = length;
    info->start = current;
    info->end = current;
    info->beyond = column - current;
}


void
buffer_columns_to_offsets(const struct buffer *buffer, size_t line,
                          size_t first, size_t last, size_t *start_offset,
                          size_t *end_offset)
{
    struct column_info info;
    const char *text;
    size_t length = 0;

    text = buffer_line_text(buffer, line, &length);
    buffer_find_column(buffer, line, first, &info);
    *start_offset = info.offset;
    *end_offset = info.offset;
    if (info.beyond > 0 || last <= first) {
        return;
    }
    buffer_find_column(buffer, line, last - 1, &info);
    if (info.beyond > 0) {
        *end_offset = length;
    } else {
        *end_offset = info.offset + buffer_cluster_length(text, length,
                                                       info.offset);
    }
}


/* ---- Editing ---- */

/* True if the position can hold the start or the end of a change. */
static int
valid_position(const struct buffer *buffer, size_t line, size_t offset)
{
    size_t n = buffer->count;

    if (line < n) {
        return offset <= line_at(buffer, line)->length;
    }
    if (line == n && offset == 0) {
        return n == 0 || line_at(buffer, n - 1)->end != LINE_END_NONE;
    }

    return 0;
}


/* The number of line ends in the bytes, and the length of what follows the
 * last of them. */
static size_t
count_ends_hint(const char *bytes, size_t length, const enum line_end *hints,
                size_t hint_count, size_t *last_length)
{
    size_t count = 0;
    size_t start = 0;
    size_t i = 0;

    while (i < length) {
        if (bytes[i] == '\n') {
            count++;
            i++;
            start = i;
        } else if (bytes[i] == '\r') {
            int alone = count < hint_count && hints[count] == LINE_END_CR;

            count++;
            i += (alone == 0 && i + 1 < length && bytes[i + 1] == '\n') ?
                2 : 1;
            start = i;
        } else {
            i++;
        }
    }
    if (last_length != NULL) {
        *last_length = length - start;
    }

    return count;
}


static size_t
count_ends(const char *bytes, size_t length, size_t *last_length)
{
    return count_ends_hint(bytes, length, NULL, 0, last_length);
}


/* Fill pieces (one more than there are line ends) from the bytes. */
static void
split_pieces_hint(const char *bytes, size_t length, const enum line_end *hints,
                  size_t hint_count, struct piece *pieces)
{
    size_t count = 0;
    size_t start = 0;
    size_t i = 0;

    while (i < length) {
        enum line_end end = LINE_END_NONE;
        size_t step = 0;

        if (bytes[i] == '\n') {
            end = LINE_END_LF;
            step = 1;
        } else if (bytes[i] == '\r') {
            int alone = count < hint_count && hints[count] == LINE_END_CR;

            end = (alone == 0 && i + 1 < length && bytes[i + 1] == '\n') ?
                LINE_END_CRLF : LINE_END_CR;
            step = end == LINE_END_CRLF ? 2 : 1;
        }
        if (step == 0) {
            i++;
            continue;
        }
        pieces[count].text = bytes + start;
        pieces[count].length = i - start;
        pieces[count].end = end;
        count++;
        i += step;
        start = i;
    }
    pieces[count].text = bytes + start;
    pieces[count].length = length - start;
    pieces[count].end = LINE_END_NONE;
}


/* Copy the bytes of a range of the text, with the line ends, into a new block.
 * The positions are valid and in order.  Returns NULL when memory is short. */
static char *
copy_range(const struct buffer *buffer, size_t line, size_t offset,
           size_t end_line, size_t end_offset, size_t *length,
           enum line_end **ends)
{
    size_t total = 0;
    size_t i;
    char *bytes;
    size_t used = 0;

    for (i = line; i <= end_line && i < buffer->count; i++) {
        const struct line *l = line_at(buffer, i);
        size_t from = i == line ? offset : 0;
        size_t to = i == end_line ? end_offset : l->length;

        total += to - from;
        if (i < end_line) {
            total += end_size(l->end);
        }
    }
    bytes = malloc(total > 0 ? total : 1);
    if (bytes == NULL) {
        return NULL;
    }
    *ends = malloc((end_line - line + 1) * sizeof **ends);
    if (*ends == NULL) {
        free(bytes);

        return NULL;
    }
    for (i = line; i <= end_line && i < buffer->count; i++) {
        const struct line *l = line_at(buffer, i);
        size_t from = i == line ? offset : 0;
        size_t to = i == end_line ? end_offset : l->length;

        memcpy(bytes + used, l->text + from, to - from);
        used += to - from;
        if (i < end_line) {
            memcpy(bytes + used, end_bytes(l->end), end_size(l->end));
            used += end_size(l->end);
            (*ends)[i - line] = l->end;
        }
    }
    *length = total;

    return bytes;
}


/* Make room for "need" bytes of text in the line.  Nonzero means failure. */
static int
reserve_text(struct line *line, size_t need)
{
    size_t capacity;
    char *text;

    if (need <= line->capacity) {
        return 0;
    }
    capacity = line->capacity * 2;
    if (capacity < need) {
        capacity = need;
    }
    text = realloc(line->text, capacity);
    if (text == NULL) {
        return -1;
    }
    line->text = text;
    line->capacity = capacity;

    return 0;
}


/* The change of one line without a line end in the new bytes: done in place.
 * Returns nonzero if the general way is needed or memory is short. */
static int
replace_in_line(struct buffer *buffer, size_t line_number, size_t offset,
                size_t end_offset, const char *bytes, size_t length)
{
    struct line *l = line_at(buffer, line_number);
    size_t new_length = l->length - (end_offset - offset) + length;

    if (reserve_text(l, new_length) != 0) {
        return -1;
    }
    memmove(l->text + offset + length, l->text + end_offset,
            l->length - end_offset);
    memcpy(l->text + offset, bytes, length);
    l->length = new_length;

    return 0;
}


static int
replace_hinted(struct buffer *buffer, size_t line, size_t offset,
               size_t end_line, size_t end_offset, const char *bytes,
               size_t length, const enum line_end *hints, size_t hint_count)
{
    size_t n = buffer->count;
    size_t ends;
    size_t last_length;
    char *removed = NULL;
    enum line_end *removed_ends = NULL;
    size_t removed_length = 0;
    struct change change;

    if (bytes == NULL) {
        bytes = "";
        length = 0;
    }
    if (valid_position(buffer, line, offset) == 0 ||
        valid_position(buffer, end_line, end_offset) == 0 ||
        end_line < line || (end_line == line && end_offset < offset)) {
        return 1;
    }
    if (line == end_line && offset == end_offset && length == 0) {
        return 0;
    }
    if (buffer->read_only != 0) {
        refusals++;

        return BUFFER_READ_ONLY;
    }
    ends = count_ends_hint(bytes, length, hints, hint_count, &last_length);

    /* What is removed is copied first, for the observer. */
    if (observed(buffer) != 0 &&
        (line != end_line || offset != end_offset)) {
        removed = copy_range(buffer, line, offset, end_line, end_offset,
                             &removed_length, &removed_ends);
        if (removed == NULL) {
            return -1;
        }
    }

    if (line == end_line && line < n && ends == 0 &&
        (line_at(buffer, line)->length - (end_offset - offset) + length > 0 ||
         line_at(buffer, line)->end != LINE_END_NONE)) {
        if (replace_in_line(buffer, line, offset, end_offset, bytes,
                            length) != 0) {
            free(removed);
            free(removed_ends);

            return -1;
        }
    } else {
        struct piece one;
        struct piece *pieces = &one;
        struct line *fresh;
        size_t new_count = ends + 1;
        size_t old_count;
        const struct line *first_line = line < n ? line_at(buffer, line) :
            NULL;
        const struct line *last_line = end_line < n ?
            line_at(buffer, end_line) : NULL;
        size_t head_length = first_line != NULL ? offset : 0;
        size_t tail_offset = last_line != NULL ? end_offset : 0;
        size_t tail_length = last_line != NULL ?
            last_line->length - end_offset : 0;
        enum line_end tail_end = last_line != NULL ? last_line->end :
            LINE_END_NONE;
        size_t i;

        if (ends > 0) {
            pieces = malloc(new_count * sizeof *pieces);
            if (pieces == NULL) {
                free(removed);
                free(removed_ends);

                return -1;
            }
        }
        split_pieces_hint(bytes, length, hints, hint_count, pieces);
        fresh = malloc(new_count * sizeof *fresh);
        if (fresh == NULL) {
            if (pieces != &one) {
                free(pieces);
            }
            free(removed);
            free(removed_ends);

            return -1;
        }

        for (i = 0; i < new_count; i++) {
            size_t size = pieces[i].length + (i == 0 ? head_length : 0) +
                (i == new_count - 1 ? tail_length : 0);
            size_t capacity = size < MINIMUM_TEXT ? MINIMUM_TEXT : size;
            char *text = malloc(capacity);
            size_t used = 0;

            if (text == NULL) {
                free_lines(fresh, i);
                free(fresh);
                if (pieces != &one) {
                    free(pieces);
                }
                free(removed);
                free(removed_ends);

                return -1;
            }
            if (i == 0 && head_length > 0) {
                memcpy(text, first_line->text, head_length);
                used = head_length;
            }
            memcpy(text + used, pieces[i].text, pieces[i].length);
            used += pieces[i].length;
            if (i == new_count - 1 && tail_length > 0) {
                memcpy(text + used, last_line->text + tail_offset,
                       tail_length);
                used += tail_length;
            }
            fresh[i].text = text;
            fresh[i].length = used;
            fresh[i].capacity = capacity;
            fresh[i].end = i == new_count - 1 ? tail_end : pieces[i].end;
        }
        if (pieces != &one) {
            free(pieces);
        }

        /* A last line with no text and no end stands for nothing. */
        if (fresh[new_count - 1].length == 0 &&
            fresh[new_count - 1].end == LINE_END_NONE) {
            free(fresh[new_count - 1].text);
            new_count--;
        }

        old_count = 0;
        if (line < n) {
            old_count = (end_line < n ? end_line : n - 1) - line + 1;
        }
        move_gap(buffer, line < n ? line : n);
        if (ensure_gap(buffer, new_count > old_count ?
                       new_count - old_count : 0) != 0) {
            free_lines(fresh, new_count);
            free(fresh);
            free(removed);
            free(removed_ends);

            return -1;
        }
        free_lines(buffer->array + buffer->gap_end, old_count);
        buffer->gap_end += old_count;
        memcpy(&buffer->array[buffer->gap_start], fresh,
               new_count * sizeof *fresh);
        buffer->gap_start += new_count;
        buffer->count = buffer->count - old_count + new_count;
        free(fresh);
    }
    buffer->changes++;

    if (removed != NULL) {
        memset(&change, 0, sizeof change);
        change.kind = CHANGE_DELETE;
        change.line = line;
        change.offset = offset;
        change.end_line = end_line;
        change.end_offset = end_offset;
        change.bytes = removed;
        change.length = removed_length;
        change.ends = removed_ends;
        change.ends_count = end_line - line;
        notify(buffer, &change);
        free(removed);
        free(removed_ends);
    } else if (line != end_line || offset != end_offset) {
        /* Nobody observes the text, but the old line numbers follow it. */
        memset(&change, 0, sizeof change);
        change.kind = CHANGE_DELETE;
        change.line = line;
        change.offset = offset;
        change.end_line = end_line;
        change.end_offset = end_offset;
        origin_follow(buffer, &change);
    }
    if (length > 0) {
        memset(&change, 0, sizeof change);
        change.kind = CHANGE_INSERT;
        change.line = line;
        change.offset = offset;
        change.end_line = line + ends;
        change.end_offset = ends == 0 ? offset + length : last_length;
        change.bytes = bytes;
        change.length = length;
        notify(buffer, &change);
    }

    return 0;
}


int
buffer_replace(struct buffer *buffer, size_t line, size_t offset,
               size_t end_line, size_t end_offset, const char *bytes,
               size_t length)
{
    return replace_hinted(buffer, line, offset, end_line, end_offset, bytes,
                          length, NULL, 0);
}


int
buffer_insert_with_ends(struct buffer *buffer, size_t line, size_t offset,
                        const char *bytes, size_t length,
                        const enum line_end *ends, size_t ends_count)
{
    return replace_hinted(buffer, line, offset, line, offset, bytes, length,
                          ends, ends_count);
}


int
buffer_insert(struct buffer *buffer, size_t line, size_t offset,
              const char *bytes, size_t length)
{
    return buffer_replace(buffer, line, offset, line, offset, bytes, length);
}


int
buffer_delete(struct buffer *buffer, size_t line, size_t offset,
              size_t end_line, size_t end_offset)
{
    return buffer_replace(buffer, line, offset, end_line, end_offset, "", 0);
}


int
buffer_split_line(struct buffer *buffer, size_t line, size_t offset)
{
    return buffer_insert(buffer, line, offset,
                         end_bytes(buffer->default_end),
                         end_size(buffer->default_end));
}


int
buffer_join_lines(struct buffer *buffer, size_t line)
{
    size_t length = 0;

    if (buffer_line_text(buffer, line, &length) == NULL) {
        return 1;
    }

    return buffer_delete(buffer, line, length, line + 1, 0);
}


int
buffer_replace_line(struct buffer *buffer, size_t line, const char *bytes,
                    size_t length)
{
    size_t old_length = 0;

    if (buffer_line_text(buffer, line, &old_length) == NULL) {
        return 1;
    }

    return buffer_replace(buffer, line, 0, line, old_length, bytes, length);
}


int
buffer_delete_lines(struct buffer *buffer, size_t line, size_t count)
{
    size_t n = buffer->count;
    size_t end_line;
    size_t end_offset = 0;

    if (count == 0) {
        return 0;
    }
    if (line >= n) {
        return 1;
    }
    end_line = line + count;
    if (end_line >= n) {
        buffer_end_position(buffer, &end_line, &end_offset);
    }

    return buffer_delete(buffer, line, 0, end_line, end_offset);
}


int
buffer_insert_lines(struct buffer *buffer, size_t line, const char *bytes,
                    size_t length)
{
    size_t last = 0;
    char *with_end;
    int result;

    count_ends(bytes, length, &last);
    if (last == 0 && length > 0) {
        return buffer_insert(buffer, line, 0, bytes, length);
    }
    with_end = malloc(length + 2);
    if (with_end == NULL) {
        return -1;
    }
    memcpy(with_end, bytes, length);
    memcpy(with_end + length, end_bytes(buffer->default_end),
           end_size(buffer->default_end));
    result = buffer_insert(buffer, line, 0, with_end,
                           length + end_size(buffer->default_end));
    free(with_end);

    return result;
}


int
buffer_insert_at_column(struct buffer *buffer, size_t line, size_t column,
                        const char *bytes, size_t length, size_t *end_line,
                        size_t *end_offset)
{
    struct column_info info;
    size_t text_length = 0;
    size_t padding = 0;
    size_t last = 0;
    size_t ends;
    char *block;
    size_t offset;
    size_t at;
    int result;

    if (valid_position(buffer, line, 0) == 0) {
        return 1;
    }
    if (line < buffer->count) {
        buffer_line_text(buffer, line, &text_length);
    }
    buffer_find_column(buffer, line, column, &info);
    offset = info.offset;

    if (info.beyond > 0) {
        size_t reached = info.end;

        /* Tabs as far as the tab stops go, then spaces; only spaces when the
         * buffer fills with blanks. */
        while (buffer->tab_blanks == 0 &&
               buffer_next_tab_stop(buffer, reached) <= column) {
            reached = buffer_next_tab_stop(buffer, reached);
            padding++;
        }
        padding += column - reached;
    }
    block = malloc(padding + length + 1);
    if (block == NULL) {
        return -1;
    }
    if (info.beyond > 0) {
        size_t reached = info.end;
        size_t used = 0;

        while (buffer->tab_blanks == 0 &&
               buffer_next_tab_stop(buffer, reached) <= column) {
            reached = buffer_next_tab_stop(buffer, reached);
            block[used++] = '\t';
        }
        while (reached < column) {
            block[used++] = ' ';
            reached++;
        }
    }
    memcpy(block + padding, bytes, length);

    at = offset;
    result = buffer_insert(buffer, line, at, block, padding + length);
    if (result == 0) {
        ends = count_ends(block, padding + length, &last);
        if (end_line != NULL) {
            *end_line = line + ends;
        }
        if (end_offset != NULL) {
            *end_offset = ends == 0 ? at + padding + length : last;
        }
    }
    free(block);

    return result;
}
