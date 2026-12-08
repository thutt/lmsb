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
 * Undo and redo of the changes of one buffer.
 *
 * The history is a log of the changes which the observer of the buffer
 * reports (undo_observe is a buffer_observer), and of nothing else: it does
 * not know of cursors, marks or the scrap.  Undoing a step applies the
 * opposite of each of its changes, the last first, so the text is equal byte
 * for byte (and line end for line end) to what it was before the step.  The
 * numbering is that of buffer.h, from zero.
 *
 * Steps.  A step is the set of changes between two boundaries.  The editor
 * calls undo_boundary when a command starts, so that every change made by a
 * command is one step, however many changes it made, and a macro which makes
 * many changes is one step.  A macro which wants more steps calls the
 * primitive undo_boundary between its parts (undo_break), and the parts are
 * then steps even when each is one typed character.
 *
 * Typing.  A step made by a command which inserted one character (a letter, a
 * space, a tab, a line end, one UTF-8 sequence) joins the step before it when
 * that step is such a run of typed characters, ends where this one begins, and
 * the character is of the same class as the last one of the run.  The classes
 * are word characters (letters, digits, the underscore, every byte from 0x80
 * up), blanks (space and tab), and everything else, line ends included.  So
 * "alpha beta, x" is undone in the steps "x", " ", ",", "beta", " " and
 * "alpha", as the manual of the original describes: the previous word, then
 * the space before it, then the word before that.  A run does not join a step
 * which was the saved state of the buffer, so that undoing back to the saved
 * state is exact.
 *
 * Redo.  Undone steps can be done again until a new change is made, which
 * discards them.
 *
 * Cursor.  undo_undo and undo_redo give the place of the change: after an
 * undo it is the start of the text which was put back or taken out; after a
 * redo it is the end of the text which was put back, or the start of the text
 * which was taken out.  The caller moves the cursor there.
 *
 * Modified flag.  The history remembers the state in which the buffer was last
 * seen unmodified (undo_sync, called when a command starts, when the file is
 * saved, and by undo_undo and undo_redo themselves).  When an undo or a redo
 * reaches that state it calls buffer_mark_saved, so that buffer_modified is
 * false again, and when it leaves that state the buffer is modified, as it
 * is after any change.
 *
 * Limits.  The oldest steps are dropped when there are more steps than the
 * limit (default 10000) or more bytes of text in the history than the limit
 * (default 16 MB); the newest step always stays, even when it alone is more
 * than the limit.  Loading text (a reset of the buffer) clears the history.
 * If memory runs short the history is cleared, so that it never goes out of
 * step with the text.
 */

#ifndef UNDO_H
#define UNDO_H

#include "buffer.h"

/* Results of undo_undo and undo_redo besides zero (done) and one (nothing to
 * do): the history was lost, and so is every step in it; or the buffer is
 * read only. */
#define UNDO_LOST (-1)

/* The buffer is read only: nothing was done and the history is kept. */
#define UNDO_READ_ONLY (-2)

#define UNDO_DEFAULT_STEPS 10000
#define UNDO_DEFAULT_BYTES (16u * 1024u * 1024u)

struct undo;


/* A history for the buffer; it does not set the observer, the caller does
 * (undo_observe, with this history as the context).  NULL if memory is
 * short. */
struct undo *
undo_new(struct buffer *buffer);


void
undo_free(struct undo *undo);


/* The observer of the buffer; the context is the history. */
void
undo_observe(void *context, const struct change *change);


/* End the step which is being made.  Without changes it does nothing. */
void
undo_boundary(struct undo *undo);


/* End the step, and see to it that the next step does not join it as typing
 * (a macro which makes its own steps). */
void
undo_break(struct undo *undo);


/* End the step and note whether the buffer is unmodified now, which makes
 * this place of the history the saved state. */
void
undo_sync(struct undo *undo);


/*
 * Undo one step.  Returns zero and the place of the change, or one if there is
 * nothing to undo, or UNDO_LOST if memory ran short or the buffer refused a
 * change while undoing.  The history is cleared after UNDO_LOST.  The text
 * after an undo is the text before the step, byte for byte, line ends
 * included: a deletion is put back with the line ends which the buffer
 * reported for it (buffer_insert_with_ends).
 */
int
undo_undo(struct undo *undo, size_t *line, size_t *offset);


/* The same for redo. */
int
undo_redo(struct undo *undo, size_t *line, size_t *offset);


/* Set the limits and drop what is over; the newest step stays, so a limit of
 * zero keeps one step. */
void
undo_set_limits(struct undo *undo, size_t steps, size_t bytes);


/* Switch the joining of typed characters on or off (it is on at first). */
void
undo_set_merge(struct undo *undo, int on);


/* Forget everything. */
void
undo_clear(struct undo *undo);


/* The steps which can be undone (a step being made counts), the steps which
 * can be redone, and the bytes of text which the history holds. */
size_t
undo_undo_count(const struct undo *undo);


size_t
undo_redo_count(const struct undo *undo);


size_t
undo_bytes(const struct undo *undo);

#endif
