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
 * Syntax highlighting: the role of every byte of the lines of a buffer, for
 * the drawing of the windows (windraw.c) and for the primitives
 * highlight_set, highlight_inq, highlight_role, highlight_set_limit and
 * highlight_inq_limit (macro_highlight.c).  Item C27.
 *
 * The scanner (lang_scan_line) works on one line and carries its state to the
 * next line, so the role of a byte may depend on every line above it (an open
 * block comment, an open string).  Every buffer has a CACHE (struct
 * hl_cache, kept in its table entry) of the scanner state at the start of
 * every HL_STRIDE-th line (a checkpoint), filled lazily from the top as
 * lines are asked for, and a memo of the state of the line scanned last.  To
 * show a line the scan starts at the nearest valid state at or above it, so
 * the cost of showing a window is a few lines and not the lines above it, in
 * a file of any size.
 *
 * The cache follows the buffer through a buffer observer (it is one of the
 * extra observers of buffer_add_observer; the hub of the marks keeps the
 * first one).  An edit in line L makes the checkpoints which start after L
 * invalid and the memo too if it is after L; nothing is scanned at that time.
 * When the checkpoints are made again, an edit which did not change the
 * number of lines leaves the old states in place as candidates: as soon as a
 * checkpoint past the edit is scanned again and has the state it had before,
 * all the old checkpoints after it are valid again and the work stops.  So
 * after an edit only the lines from the change to the first checkpoint whose
 * state is unchanged are scanned again, and only when something asks for
 * them.  An edit which changes the number of lines moves the checkpoints,
 * which are then dropped.
 *
 * Roles.  highlight_line gives, for a line of a buffer, an array of
 * enum lang_role with one entry for each byte of the line, or NULL when the
 * buffer is not highlighted: the person switched it off, the language of the
 * buffer is none or "text", or the buffer is larger than the size limit
 * (4 MB of text by default; 0 means no limit), in which case a notice is
 * made once (highlight_take_notice) for the status row.
 *
 * Language.  The language of a buffer is the one a macro chose with
 * set_language, or else the one of the extension of the file name (the
 * language set is read through the callback "languages").
 */

#ifndef HIGHLIGHT_H
#define HIGHLIGHT_H

#include "buffer.h"
#include "lang.h"

#include <stddef.h>

#define HL_STRIDE 64
#define HL_LIMIT_DEFAULT (4ul * 1024ul * 1024ul)
#define HL_NOTICE 400

struct bufent;
struct bufferlist;

/* The cache of one buffer. */
struct hl_cache {
    struct buffer *buffer;
    const struct language *lang;    /* The language the cache was made for. */
    unsigned revision;              /* And its revision. */
    char chosen[LANG_NAME];         /* The language a macro chose, or "". */
    int off;                        /* The person switched it off. */
    int too_big;                    /* Larger than the limit, last asked. */
    int notified;
    struct lang_state *marks;       /* The state at the start of line
                                     * k * HL_STRIDE. */
    size_t capacity;
    size_t valid;                   /* The marks below this are right. */
    size_t stale;                   /* Marks up to here may be again. */
    size_t dirty;                   /* The last line edited meanwhile. */
    int memo_ok;
    size_t memo_line;               /* The state at the start of this line. */
    struct lang_state memo_state;
    unsigned char *roles;
    size_t roles_capacity;
    unsigned long change;           /* The change count the size is for. */
    size_t size;
    unsigned long scanned;          /* Lines scanned so far (for tests). */
};

/* What all the buffers share. */
struct highlight {
    struct bufferlist *list;
    size_t limit;                   /* The size limit in bytes; 0 for none. */
    const struct lang_set *(*languages)(void *context);
    void *context;
    char notice[HL_NOTICE];
    int notice_pending;
};


void
highlight_init(struct highlight *hl, struct bufferlist *list,
               const struct lang_set *(*languages)(void *context),
               void *context);


/* The cache of an entry, made on the first call; NULL if memory is short. */
struct hl_cache *
highlight_cache(struct highlight *hl, struct bufent *entry);


/* Free a cache and take its observer off the buffer (the table does it when
 * an entry goes). */
void
highlight_cache_free(struct hl_cache *cache);


/* The language the entry is shown with, or NULL for none ("text" is none). */
const struct language *
highlight_language(struct highlight *hl, struct bufent *entry);


/* Choose the language of an entry by name; "" goes back to the one of the
 * file name. */
void
highlight_choose(struct highlight *hl, struct bufent *entry,
                 const char *name);


/* Whether the entry is highlighted now: on, with a language, and not too
 * big. */
int
highlight_active(struct highlight *hl, struct bufent *entry);


/* The person's switch of an entry. */
void
highlight_set(struct highlight *hl, struct bufent *entry, int on);


int
highlight_get(struct highlight *hl, struct bufent *entry);


/* The roles of a line (enum lang_role, one for each byte); *roles is NULL if
 * the entry is not highlighted or the line does not exist.  The array is good
 * until the next call for the entry.  Returns the length of the line. */
size_t
highlight_line(struct highlight *hl, struct bufent *entry, size_t line,
               const unsigned char **roles);


/* The number of lines the scanner has been given for this entry. */
unsigned long
highlight_scanned(struct highlight *hl, struct bufent *entry);


/* The size limit. */
void
highlight_set_limit(struct highlight *hl, size_t limit);


/* Returns nonzero and writes the sentence when a notice is waiting, and
 * forgets it. */
int
highlight_take_notice(struct highlight *hl, char *text, size_t size);

#endif
