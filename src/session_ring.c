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

/*
 * The ring of the scrap.  See session_ring.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "session_ring.h"

#include "config.h"
#include "conv.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KIND_FIRST 1
#define KIND_COLUMN 2
#define KIND_LAST 3


void
sring_init(struct sring *ring, size_t limit, size_t max_bytes)
{
    memset(ring, 0, sizeof *ring);
    sring_set_limits(ring, limit, max_bytes);
}


static void
entry_free(struct sring_entry *entry)
{
    free(entry->bytes);
    entry->bytes = NULL;
    entry->length = 0;
}


void
sring_free(struct sring *ring)
{
    sring_clear(ring);
    free(ring->items);
    ring->items = NULL;
    ring->capacity = 0;
}


void
sring_clear(struct sring *ring)
{
    size_t i;

    for (i = 0; i < ring->count; i++) {
        entry_free(&ring->items[i]);
    }
    if (ring->count != 0) {
        ring->serial++;
    }
    ring->count = 0;
}


void
sring_set_limits(struct sring *ring, size_t limit, size_t max_bytes)
{
    if (limit > SRING_LIMIT_MAX) {
        limit = SRING_LIMIT_MAX;
    }
    if (max_bytes > SRING_BYTES_MAX) {
        max_bytes = SRING_BYTES_MAX;
    }
    ring->limit = limit;
    ring->max_bytes = max_bytes;
    while (ring->count > ring->limit) {
        entry_free(&ring->items[ring->count - 1]);
        ring->count--;
        ring->serial++;
    }
}


/* Make room for one more entry. */
static int
reserve(struct sring *ring)
{
    struct sring_entry *grown;
    size_t capacity;

    if (ring->count < ring->capacity) {
        return 0;
    }
    capacity = ring->capacity == 0 ? 8 : ring->capacity * 2;
    grown = realloc(ring->items, capacity * sizeof *grown);
    if (grown == NULL) {
        return 1;
    }
    ring->items = grown;
    ring->capacity = capacity;

    return 0;
}


/* The index of an entry equal to the scrap, or ring->count for none. */
static size_t
find_equal(const struct sring *ring, int kind, const char *bytes,
           size_t length, size_t width)
{
    size_t i;

    for (i = 0; i < ring->count; i++) {
        const struct sring_entry *entry = &ring->items[i];

        if (entry->kind == kind && entry->length == length &&
            (kind != KIND_COLUMN || entry->width == width) &&
            memcmp(entry->bytes, bytes, length) == 0) {
            return i;
        }
    }

    return ring->count;
}


enum sring_result
sring_push(struct sring *ring, int kind, const char *bytes, size_t length,
           size_t width)
{
    struct sring_entry fresh;
    size_t same;

    if (ring->limit == 0 || length == 0 || length > ring->max_bytes ||
        kind < KIND_FIRST || kind > KIND_LAST) {
        return SRING_SKIPPED;
    }
    same = find_equal(ring, kind, bytes, length, width);
    if (same < ring->count) {
        struct sring_entry moved = ring->items[same];

        memmove(ring->items + 1, ring->items, same * sizeof moved);
        ring->items[0] = moved;
        if (same != 0) {
            ring->serial++;
        }

        return SRING_MOVED;
    }
    fresh.bytes = malloc(length);
    if (fresh.bytes == NULL || reserve(ring) != 0) {
        free(fresh.bytes);

        return SRING_MEMORY;
    }
    memcpy(fresh.bytes, bytes, length);
    fresh.kind = kind;
    fresh.length = length;
    fresh.width = width;
    memmove(ring->items + 1, ring->items, ring->count * sizeof fresh);
    ring->items[0] = fresh;
    ring->count++;
    ring->serial++;
    while (ring->count > ring->limit) {
        entry_free(&ring->items[ring->count - 1]);
        ring->count--;
    }

    return SRING_ADDED;
}


const struct sring_entry *
sring_get(const struct sring *ring, size_t index)
{
    if (index >= ring->count) {
        return NULL;
    }

    return &ring->items[index];
}


int
sring_remove(struct sring *ring, size_t index)
{
    if (index >= ring->count) {
        return 1;
    }
    entry_free(&ring->items[index]);
    memmove(ring->items + index, ring->items + index + 1,
            (ring->count - index - 1) * sizeof ring->items[0]);
    ring->count--;
    ring->serial++;

    return 0;
}


static const char *
kind_word(int kind)
{
    switch (kind) {
    case 1:
        return "chars";
    case 2:
        return "column";
    case 3:
        return "lines";
    default:
        break;
    }

    return "?";
}


void
sring_label(const struct sring_entry *entry, char *out, size_t size)
{
    char first[SRING_LABEL_COLUMNS + 4];
    size_t used = 0;
    size_t i;
    int cut = 0;

    for (i = 0; i < entry->length; i++) {
        unsigned char c = conv_uchar(entry->bytes[i]);

        if (c == '\n') {
            break;
        }
        if (used == SRING_LABEL_COLUMNS) {
            cut = 1;
            break;
        }
        first[used] = c < ' ' || c == 127 ? ' ' : conv_char(c);
        used++;
    }
    first[used] = '\0';
    if (cut != 0) {
        strcat(first, "...");
    }
    snprintf(out, size, "%s  [%s, %zu bytes]", first, kind_word(entry->kind),
             entry->length);
}


/* Append text to a growing block.  Returns nonzero if memory is short. */
static int
put(char **block, size_t *length, size_t *capacity, const char *text,
    size_t count)
{
    if (*length + count + 1 > *capacity) {
        size_t wanted = (*length + count + 1) * 2;
        char *grown = realloc(*block, wanted);

        if (grown == NULL) {
            return 1;
        }
        *block = grown;
        *capacity = wanted;
    }
    memcpy(*block + *length, text, count);
    *length += count;
    (*block)[*length] = '\0';

    return 0;
}


char *
sring_text(const struct sring *ring, size_t *length)
{
    char *block = NULL;
    size_t used = 0;
    size_t capacity = 0;
    size_t i;
    char line[64];
    int failed;

    snprintf(line, sizeof line, "[ring]\nversion=%d\n", SRING_FILE_VERSION);
    failed = put(&block, &used, &capacity, line, strlen(line));
    for (i = 0; i < ring->count && failed == 0; i++) {
        const struct sring_entry *entry = &ring->items[i];
        size_t done;

        snprintf(line, sizeof line, "\n[entry]\nkind=%d\nwidth=%zu\n",
                 entry->kind, entry->width);
        failed = put(&block, &used, &capacity, line, strlen(line));
        for (done = 0; done < entry->length && failed == 0;
             done += SRING_CHUNK) {
            size_t part = entry->length - done;
            char quoted[SRING_CHUNK * 4 + 16];
            size_t made;

            if (part > SRING_CHUNK) {
                part = SRING_CHUNK;
            }
            made = config_quote(entry->bytes + done, part, 1, quoted,
                                sizeof quoted);
            failed = put(&block, &used, &capacity, "text=", 5) != 0 ||
                put(&block, &used, &capacity, quoted, made) != 0 ||
                put(&block, &used, &capacity, "\n", 1) != 0;
        }
    }
    if (failed != 0) {
        free(block);

        return NULL;
    }
    *length = used;

    return block;
}


/* A number at the start of the text which fills the whole text. */
static int
whole_number(const char *text, unsigned long *value)
{
    char *end;

    if (text[0] < '0' || text[0] > '9') {
        return 1;
    }
    *value = strtoul(text, &end, 10);

    return *end != '\0';
}


struct reading {
    struct sring *ring;
    int in_entry;
    struct sring_entry entry;
    size_t have;            /* The bytes in entry.bytes. */
    size_t reserved;
    int bad_entry;
    int bad;
};


/* Put the entry which was read into the ring, if it is good. */
static void
finish_entry(struct reading *reading)
{
    struct sring *ring = reading->ring;
    struct sring_entry *entry = &reading->entry;

    if (reading->in_entry == 0) {
        return;
    }
    reading->in_entry = 0;
    if (reading->bad_entry != 0 || entry->kind < KIND_FIRST ||
        entry->kind > KIND_LAST || reading->have == 0) {
        free(entry->bytes);
        reading->bad++;
        memset(entry, 0, sizeof *entry);

        return;
    }
    entry->length = reading->have;
    if (ring->count >= ring->limit || entry->length > ring->max_bytes ||
        reserve(ring) != 0) {
        free(entry->bytes);
    } else {
        ring->items[ring->count] = *entry;
        ring->count++;
    }
    memset(entry, 0, sizeof *entry);
}


/* One text line of an entry: the quoted chunk. */
static void
read_text_line(struct reading *reading, const char *value)
{
    char *chunk = NULL;
    size_t chunk_length = 0;
    const char *end;
    char *grown;

    if (config_unquote(value, &chunk, &chunk_length, &end) != 0 ||
        end[0] != '\0') {
        free(chunk);
        reading->bad_entry = 1;

        return;
    }
    if (reading->have + chunk_length + 1 > reading->reserved) {
        size_t wanted = (reading->have + chunk_length + 1) * 2;

        grown = realloc(reading->entry.bytes, wanted);
        if (grown == NULL) {
            free(chunk);
            reading->bad_entry = 1;

            return;
        }
        reading->entry.bytes = grown;
        reading->reserved = wanted;
    }
    memcpy(reading->entry.bytes + reading->have, chunk, chunk_length);
    reading->have += chunk_length;
    free(chunk);
}


/* One line, without its end, in the body of the file. */
static int
read_line(struct reading *reading, char *line, int *seen_header,
          int *newer)
{
    if (line[0] == '\0' || line[0] == '#') {
        return 0;
    }
    if (strcmp(line, "[ring]") == 0) {
        *seen_header = 1;

        return 0;
    }
    if (*seen_header == 0) {
        return -1;
    }
    if (strcmp(line, "[entry]") == 0) {
        finish_entry(reading);
        reading->in_entry = 1;
        reading->bad_entry = 0;
        reading->have = 0;
        reading->reserved = 0;
        memset(&reading->entry, 0, sizeof reading->entry);

        return 0;
    }
    if (strncmp(line, "version=", 8) == 0) {
        unsigned long version;

        if (whole_number(line + 8, &version) != 0) {
            return 1;
        }
        if (version > SRING_FILE_VERSION) {
            *newer = 1;

            return -1;
        }

        return 0;
    }
    if (reading->in_entry != 0 && strncmp(line, "kind=", 5) == 0) {
        unsigned long kind;

        if (whole_number(line + 5, &kind) != 0) {
            reading->bad_entry = 1;

            return 1;
        }
        reading->entry.kind = kind > 1000 ? 0 : conv_uint_to_int(kind);

        return 0;
    }
    if (reading->in_entry != 0 && strncmp(line, "width=", 6) == 0) {
        unsigned long width;

        if (whole_number(line + 6, &width) != 0) {
            reading->bad_entry = 1;

            return 1;
        }
        reading->entry.width = width;

        return 0;
    }
    if (reading->in_entry != 0 && strncmp(line, "text=", 5) == 0) {
        int before = reading->bad_entry;

        read_text_line(reading, line + 5);

        return reading->bad_entry != before ? 1 : 0;
    }

    return 1;
}


int
sring_parse(struct sring *ring, const char *text, size_t length, int *newer)
{
    struct reading reading;
    char *copy;
    size_t at = 0;
    int seen_header = 0;
    int result = 0;

    *newer = 0;
    if (memchr(text, '\0', length) != NULL) {
        return -1;
    }
    copy = malloc(length + 1);
    if (copy == NULL) {
        return -1;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    memset(&reading, 0, sizeof reading);
    reading.ring = ring;
    while (at < length && result >= 0) {
        char *line = copy + at;
        char *end = strchr(line, '\n');

        if (end != NULL) {
            *end = '\0';
            at += conv_size(end - line) + 1;
        } else {
            at = length;
        }
        if (line[0] != '\0' && line[strlen(line) - 1] == '\r') {
            line[strlen(line) - 1] = '\0';
        }
        result = read_line(&reading, line, &seen_header, newer);
        if (result > 0) {
            reading.bad++;
            result = 0;
        }
    }
    if (result >= 0) {
        finish_entry(&reading);
    }
    free(reading.entry.bytes);
    free(copy);
    if (result < 0 || seen_header == 0) {
        sring_clear(ring);

        return -1;
    }

    return reading.bad;
}


/* Move a file which cannot be used out of the way: NAME.bad, or NAME.bad.1
 * and so on for the first name which is free. */
static int
move_aside(const char *path, char *name, size_t size)
{
    unsigned number;

    for (number = 0; number < 100; number++) {
        if (number == 0) {
            snprintf(name, size, "%s.bad", path);
        } else {
            snprintf(name, size, "%s.bad.%u", path, number);
        }
        if (access(name, F_OK) != 0) {
            return rename(path, name);
        }
    }

    return 1;
}


enum sring_load_status
sring_load(struct sring *ring, const char *path, char *message, size_t size)
{
    char *bytes = NULL;
    size_t length = 0;
    int read;
    int newer = 0;
    int bad;

    message[0] = '\0';
    sring_clear(ring);
    read = config_read_file(path, &bytes, &length);
    if (read == 1) {
        return SRING_LOAD_MISSING;
    }
    if (read != 0) {
        snprintf(message, size, "%s: the ring file cannot be read.", path);

        return SRING_LOAD_ERROR;
    }
    bad = sring_parse(ring, bytes, length, &newer);
    free(bytes);
    if (bad < 0) {
        char name[PATH_MAX + 16];

        if (move_aside(path, name, sizeof name) != 0) {
            snprintf(message, size, "%s: the ring file is %s and cannot be "
                     "moved aside; it is ignored.", path,
                     newer != 0 ? "of a newer version" : "not good");

            return SRING_LOAD_ERROR;
        }
        snprintf(message, size, "%s: the ring file is %s; moved to %s.", path,
                 newer != 0 ? "of a newer version" : "not good", name);

        return SRING_LOAD_ASIDE;
    }
    if (bad > 0) {
        snprintf(message, size, "%s: %d bad lines of the ring file were "
                 "skipped.", path, bad);
    }

    return SRING_LOAD_OK;
}


int
sring_save(const struct sring *ring, const char *path, char *message,
           size_t size)
{
    size_t length = 0;
    char *text = sring_text(ring, &length);
    int result;

    if (text == NULL) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    result = config_write_atomic(path, text, length, message, size);
    free(text);

    return result != 0;
}
