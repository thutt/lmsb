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
 * The table of buffers of lmsb.
 *
 * lmsb holds several buffers.  Each one has its own text (buffer.h), file
 * (files.h), mark and history of undo (macro_marks.h), a name, a number, ten
 * or more bookmarks and the place where the cursor was last (a view).  The
 * scrap and the repeat state belong to the editor and are shared.
 *
 * The slot.  The editor has ONE set of working structures: the buffer
 * pointer, the view, the file and the state of the marks.  They are the
 * "slot", and they always hold the CURRENT buffer, so that every primitive
 * and every test which looks at editor.view or editor.file works with no
 * change.  A buffer which is not current keeps its file, mark and history in
 * its entry.  bufferlist_activate exchanges them: it writes the slot into
 * the entry which was current and loads the slot from the new one.  The
 * addresses of the slot never change.
 *
 * Numbers.  Every buffer has a number, from one, which is never used again.
 * The table keeps the buffers in the order they were made (next and previous
 * go round in that order); bufferlist_order gives the current buffer first
 * and then the others in the order of use, the most recently used first (the
 * buffer list of the person).
 *
 * Bookmarks.  A bookmark has a number from 0 to 99.  A number is held by one
 * buffer at a time (as in the original): dropping it again, in any buffer,
 * moves it.  A bookmark follows the changes of the text.
 *
 * Autosave.  The recovery files are made from struct file pointers which
 * must stay the same, so bufferlist_files gives for each buffer a pointer to
 * a copy ("proxy") which is renewed on every call and stays at its address as
 * long as the buffer exists.  A hook tells the owner of the pointers when a
 * buffer is removed.
 */

#ifndef BUFFERLIST_H
#define BUFFERLIST_H

#include "buffer.h"
#include "cursor.h"
#include "files.h"
#include "highlight.h"
#include "macro_marks.h"
#include "marks.h"
#include "undo.h"

#include <stddef.h>

#define BUFFERLIST_NAME 256
#define BUFFERLIST_BOOKMARKS 100
#define BUFFERLIST_MAX 200

struct bufferlist_slot {
    struct buffer **buffer;
    struct view *view;
    struct file *file;
    struct macro_marks *marks;
};

struct bookmark {
    int set;
    struct marks mark;
};

struct bufent {
    int id;
    char name[BUFFERLIST_NAME];
    int scratch;                /* No question when it is left modified. */
    int unlisted;               /* Not in inq_buffer_count and inq_buffer_at
                                 * (buffer_set_listed). */
    int titled;                 /* The name was given, not made of the file. */
    char base[BUFFERLIST_NAME]; /* The file name which the name was made of. */
    struct buffer *buffer;
    struct file file;           /* Current only when the buffer is not. */
    struct file proxy;          /* For autosave: see above. */
    struct marks marks;         /* As file. */
    struct undo *undo;          /* As file. */
    struct view last;           /* Where the cursor was last. */
    struct bookmark bookmarks[BUFFERLIST_BOOKMARKS];
    unsigned long used;
    struct hl_cache *hl;        /* Syntax highlighting (highlight.h). */
    int keymap;                 /* Key map of the buffer, 0 for none. */
};

typedef void (*bufferlist_hook)(void *context, const struct file *proxy);

typedef void (*bufferlist_change)(void *context, struct bufent *entry,
                                  const struct change *change);

/* A buffer was made (created is 1) or is about to go (created is 0); "path"
 * is the name of its file, or "". */
typedef void (*bufferlist_lifetime)(void *context, int id, int created,
                                    const char *path);

/* A bookmark of the state file whose file is not open yet. */
struct bookmark_pending {
    char *path;
    size_t line;
    size_t column;
};

struct bufferlist {
    struct bufferlist_slot slot;
    struct bookmark_pending pending[BUFFERLIST_BOOKMARKS];
    unsigned char cleared[BUFFERLIST_BOOKMARKS];
    struct bufent **entries;
    size_t count;
    size_t capacity;
    struct bufent *active;
    int next_id;
    unsigned long serial;
    bufferlist_hook removed;
    void *removed_context;
    bufferlist_change changed;
    void *changed_context;
    bufferlist_lifetime lifetime;
    void *lifetime_context;
};


/* Make the table with one entry, which takes over what the slot holds (the
 * buffer, view, file and marks which the editor made).  The slot's marks
 * get the chain of this table.  Returns nonzero if memory is short. */
int
bufferlist_init(struct bufferlist *list, struct bufferlist_slot slot);


/* Free every entry which is not current.  What the slot holds is the
 * editor's to free. */
void
bufferlist_free(struct bufferlist *list);


/* Tell the table about the buffers which go away (the proxy of the entry) and
 * about every change of the current buffer (for the other windows). */
void
bufferlist_set_hooks(struct bufferlist *list, bufferlist_hook removed,
                     void *removed_context, bufferlist_change changed,
                     void *changed_context);


/* Tell about the buffers which are made and which go away (NULL for none). */
void
bufferlist_set_lifetime(struct bufferlist *list, bufferlist_lifetime lifetime,
                        void *context);


/* Make an empty buffer with a name (made unique when it is taken) and put it
 * at the end of the table.  It is not current.  Returns NULL if memory is
 * short or the table is full. */
struct bufent *
bufferlist_add(struct bufferlist *list, const char *name, int scratch);


/* Make the entry the current buffer: the slot holds it.  Does nothing to a
 * view; windows.h does that. */
void
bufferlist_activate(struct bufferlist *list, struct bufent *entry);


/* Remove an entry which is not current and free it.  Returns nonzero for the
 * current one. */
int
bufferlist_remove(struct bufferlist *list, struct bufent *entry);


size_t
bufferlist_count(const struct bufferlist *list);


struct bufent *
bufferlist_at(const struct bufferlist *list, size_t index);


struct bufent *
bufferlist_find_id(const struct bufferlist *list, int id);


struct bufent *
bufferlist_find_name(const struct bufferlist *list, const char *name);


/* The buffer of the file with this path (names are compared as whole paths),
 * or NULL. */
struct bufent *
bufferlist_find_path(const struct bufferlist *list, const char *path);


/* The next and the previous buffer in the table, round the end. */
struct bufent *
bufferlist_next(const struct bufferlist *list, const struct bufent *entry);


struct bufent *
bufferlist_prev(const struct bufferlist *list, const struct bufent *entry);


/* The current entry, then the others in the order of use, the most recent
 * first (a new entry counts as used).  Returns how many
 * were written (at most "max"). */
size_t
bufferlist_order(const struct bufferlist *list, struct bufent **out,
                 size_t max);


/* The file of an entry, wherever it is kept now. */
struct file *
bufferlist_file(const struct bufferlist *list, struct bufent *entry);


/* The marks and the history of an entry, wherever they are kept now. */
struct marks *
bufferlist_marks(const struct bufferlist *list, struct bufent *entry);


struct undo *
bufferlist_undo(const struct bufferlist *list, struct bufent *entry);


int
bufferlist_modified(const struct bufferlist *list, struct bufent *entry);


/* Give the entry a name; if another entry has it, "<2>", "<3>" ... follow. */
void
bufferlist_rename(struct bufferlist *list, struct bufent *entry,
                  const char *name);


/* The name which a file of this path gives: the name without directory. */
void
bufferlist_name_of_path(const char *path, char *name, size_t size);


/* Make the name of the current entry follow the name of its file, unless the
 * name was given: to be called after anything which may change the file. */
void
bufferlist_sync_name(struct bufferlist *list);


/* Note that the entry was used now (for the order of use). */
void
bufferlist_touch(struct bufferlist *list, struct bufent *entry);


/* The pointers for autosave, current first; "max" at most.  Returns how
 * many. */
size_t
bufferlist_files(struct bufferlist *list, struct file **out, size_t max);


/* The bookmarks of the table. */

/* Drop bookmark "number" in the entry at a line and column (from zero),
 * taking it from any other entry.  Returns nonzero for a bad number. */
int
bufferlist_bookmark_drop(struct bufferlist *list, struct bufent *entry,
                         int number, size_t line, size_t column);


/* Where the bookmark is: the entry which holds it, or NULL; line and column
 * from zero. */
struct bufent *
bufferlist_bookmark_find(const struct bufferlist *list, int number,
                         size_t *line, size_t *column);


/* Remove the bookmark of the number from every entry, and note that it is
 * to go from the state file too (cleared). */
void
bufferlist_bookmark_clear(struct bufferlist *list, int number);


/* A bookmark of the state file whose file is not open: kept (a copy of the
 * path) until the file is opened (bufferlist_bookmark_claim) or the number
 * is dropped or cleared.  Returns nonzero if memory is short or the number
 * is bad. */
int
bufferlist_bookmark_pend(struct bufferlist *list, int number, const char *path,
                         size_t line, size_t column);


/* The pending bookmark of the number, or NULL. */
const struct bookmark_pending *
bufferlist_bookmark_pending(const struct bufferlist *list, int number);


/* Turn the pending bookmarks of the file of this entry into real ones. */
void
bufferlist_bookmark_claim(struct bufferlist *list, struct bufent *entry);

#endif
