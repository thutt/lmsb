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
 * The primitives of the macro language for marks, the scrap, undo and redo,
 * and the repeat prefix (the list is in docs/MACRO-PRIMITIVES.txt), and the
 * state they work on.
 *
 * One struct macro_marks belongs to the editor.  It owns the mark, the scrap
 * and the history of undo of the buffer, and it is the observer of the
 * buffer, which passes every change on to the mark and to the history (the
 * buffer has one observer only).  The primitives find it through the pointer
 * "marks" of struct macro_editor.
 *
 * Numbering.  The macro language counts lines and columns from ONE, as BRIEF
 * does; marks.h, scrap.h and buffer.h count from zero.  These primitives
 * convert.
 *
 * The editor calls two functions, from the handling of a key.
 * macro_marks_command at the start of every command, which ends the step of
 * undo which was being made (so every command is one step, however many
 * changes it makes).  macro_marks_key with the key and its command, which
 * keeps the repeat prefix: see below.
 *
 * Repeat prefix.  The macro repeat::prefix calls repeat_start (its own full
 * name), which makes the editor wait for a count.  While it waits, digit keys
 * make the count (the first digit starts a new count, as in the original),
 * the key whose command is the prefix macro again multiplies the count by
 * four, Esc cancels, and the next key which has a command is run as many times
 * as the count says, as one step of undo.  The count is at most
 * MACRO_MARKS_REPEAT_MAX.  A command which fails stops the repeating.
 */

#ifndef MACRO_MARKS_H
#define MACRO_MARKS_H

#include "buffer.h"
#include "cursor.h"
#include "macro.h"
#include "marks.h"
#include "scrap.h"
#include "undo.h"

#define MACRO_MARKS_COMMAND 96
#define MACRO_MARKS_REPEAT_MAX 1000000ul

struct macro_marks {
    struct buffer *buffer;
    struct view *view;
    struct marks marks;
    struct scrap scrap;
    struct undo *undo;
    int repeat_pending;
    int repeat_fresh;
    unsigned long repeat_count;
    char repeat_command[MACRO_MARKS_COMMAND];
    void (*chain)(void *context, const struct change *change);
    void *chain_context;    /* Called after the mark and the history. */
};


/*
 * Set up the state for a buffer and its view, and make it the observer of the
 * buffer.  Returns nonzero if memory is short.
 */
int
macro_marks_init(struct macro_marks *marks, struct buffer *buffer,
                 struct view *view);


/* Make the state the observer of another buffer (the table of buffers has
 * more than one). */
void
macro_marks_attach(struct macro_marks *marks, struct buffer *buffer);


/* Take the observer off the buffer and free everything. */
void
macro_marks_free(struct macro_marks *marks);


/* Register the primitives.  They need struct macro_editor.marks.  Returns
 * nonzero on an error (a name already registered). */
int
macro_marks_register(struct macro_engine *engine);


/* A command starts: end the step of undo which was being made, and note
 * whether the buffer is unmodified (the saved state). */
void
macro_marks_command(struct macro_marks *marks);


/* The file has just been written: this is the undo point of the save.  The
 * history ends the step which was being made, so that later changes make a
 * step of their own and do not join it, and notes that the buffer is
 * unmodified now.  An undo which reaches this point clears the modified flag,
 * also when the save was made inside a macro with more changes after it. */
void
macro_marks_saved(struct macro_marks *marks);


/*
 * A key is pressed; "command" is its command, or NULL if it has none, and
 * "text" the text it makes.  Returns how many times to run the command: one
 * when no repeat prefix is waiting, the count when one is, and zero when the
 * key was used up by the prefix (a digit, the prefix again, Esc, or a count of
 * zero).  What the person is to see (the prompt of the count) is written to
 * "note" ("" if nothing).
 */
unsigned long
macro_marks_key(struct macro_marks *marks, const char *name, const char *text,
                const char *command, char *note, size_t size);

#endif
