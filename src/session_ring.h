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
 * The ring of the scrap: the last N scraps, newest first, so that an older
 * one can be looked at, picked and pasted.  The scrap itself (scrap.h) holds
 * only the newest text; the ring remembers the ones it replaced.  The ring
 * knows nothing of buffers or of the macro engine: it holds copies of bytes,
 * the kind of block (the numbers of scrap.h) and the width of a column block.
 *
 * Rules.  An empty scrap is never put in.  A scrap which is longer than the
 * byte limit is not put in (the scrap itself is not touched; only the ring
 * leaves it out).  A scrap equal to one which the ring holds (same kind,
 * width and bytes) moves that entry to the front instead of making a second
 * one.  When there are more entries than the limit, the oldest go.  A limit of
 * zero turns the ring off and empties it.
 *
 * The file (ring.txt in the state directory, see docs/STATE-FORMAT.txt) is
 * plain ASCII text with a version line.  A line which cannot be understood is
 * skipped and counted; a file which is not a ring file at all, or has a newer
 * version, is moved aside (NAME.bad) with a message and the ring starts
 * empty: reading never fails the program.
 */

#ifndef SESSION_RING_H
#define SESSION_RING_H

#include <stddef.h>

#define SRING_LIMIT_MAX 100
#define SRING_BYTES_MAX 1048576
#define SRING_LABEL_COLUMNS 48
#define SRING_FILE_VERSION 1
#define SRING_CHUNK 1000

enum sring_result {
    SRING_ADDED,        /* A new entry is at the front. */
    SRING_MOVED,        /* An equal entry moved to the front. */
    SRING_SKIPPED,      /* Empty, too long, or the ring is off. */
    SRING_MEMORY        /* Out of memory; the ring is as it was. */
};

struct sring_entry {
    int kind;
    char *bytes;
    size_t length;
    size_t width;
};

struct sring {
    struct sring_entry *items;
    size_t count;
    size_t capacity;
    size_t limit;           /* The most entries; zero is off. */
    size_t max_bytes;       /* The longest entry. */
    unsigned long serial;   /* Counts the changes; the writer compares it. */
};

enum sring_load_status {
    SRING_LOAD_OK,          /* Read; "problems" lines were skipped. */
    SRING_LOAD_MISSING,     /* No such file: the ring is empty. */
    SRING_LOAD_ASIDE,       /* Corrupt or too new: moved aside. */
    SRING_LOAD_ERROR        /* Could not be read (the message says why). */
};


void
sring_init(struct sring *ring, size_t limit, size_t max_bytes);


void
sring_free(struct sring *ring);


/* Change the limits; the oldest entries which no longer fit go.  A limit
 * above SRING_LIMIT_MAX and a byte limit above SRING_BYTES_MAX are cut to
 * them. */
void
sring_set_limits(struct sring *ring, size_t limit, size_t max_bytes);


void
sring_clear(struct sring *ring);


enum sring_result
sring_push(struct sring *ring, int kind, const char *bytes, size_t length,
           size_t width);


/* The entry with the index (0 is the newest), or NULL. */
const struct sring_entry *
sring_get(const struct sring *ring, size_t index);


/* Remove the entry with the index; returns nonzero if there is none. */
int
sring_remove(struct sring *ring, size_t index);


/* The text for a list: the first line of the entry (tabs and other control
 * bytes shown as blanks, cut at SRING_LABEL_COLUMNS with "..." when longer),
 * then the kind and the size in bytes.  Always ends with NUL. */
void
sring_label(const struct sring_entry *entry, char *out, size_t size);


/* The text of a ring file, in a block from malloc, newest entry first. */
char *
sring_text(const struct sring *ring, size_t *length);


/* Read the text of a ring file into an empty ring (the entries beyond the
 * limit are dropped).  Returns the number of lines skipped as bad, or -1 if
 * the text is not a ring file (no version line, a section which is not a
 * ring) or has a newer version; *newer is then 1 for the newer version. */
int
sring_parse(struct sring *ring, const char *text, size_t length, int *newer);


/* Read a ring file; see the statuses above.  The message is empty unless
 * something was odd. */
enum sring_load_status
sring_load(struct sring *ring, const char *path, char *message, size_t size);


/* Write the ring file atomically (mode 0600).  Returns zero, or nonzero with
 * the message. */
int
sring_save(const struct sring *ring, const char *path, char *message,
           size_t size);

#endif
