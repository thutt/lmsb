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
 * Undo and redo.  See undo.h.
 */

#include "undo.h"
#include "conv.h"
#include "unused.h"

#include <stdlib.h>
#include <string.h>

enum char_class {
    CLASS_WORD,
    CLASS_BLANK,
    CLASS_OTHER
};

/*
 * One change: what the buffer reported.  An insertion is undone by deleting
 * its text, a deletion by inserting its bytes again.
 *
 * A line end CR directly before an empty line with the end LF (which an edit
 * can make, see buffer.h) has the same bytes as one line with the end CR LF,
 * so the bytes of a deletion do not tell the lines which it removed.  The
 * buffer therefore reports the ends of the removed lines (struct change), and
 * the op keeps them: the deletion is put back with buffer_insert_with_ends and
 * the lines are the same as before, byte for byte.
 */
struct op {
    int insert;
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    char *bytes;
    size_t length;
    enum line_end *ends;
    size_t ends_count;
};

struct step {
    struct op *ops;
    size_t count;
    size_t capacity;
    size_t bytes;
    int typed;
    enum char_class last_class;
};

/*
 * The steps are steps[head] to steps[head + size - 1]; the first "applied" of
 * them are done and can be undone, the others have been undone and can be
 * redone.  "dropped" counts the steps which were dropped at the front, so
 * that dropped + applied is a number for a place of the history which does
 * not change when steps are dropped; "saved" is that number for the state in
 * which the buffer was last unmodified.
 */
struct undo {
    struct buffer *buffer;
    struct step *steps;
    size_t head;
    size_t size;
    size_t capacity;
    size_t applied;
    unsigned long dropped;
    int saved_valid;
    unsigned long saved;
    struct step current;
    size_t total_bytes;
    size_t max_steps;
    size_t max_bytes;
    int merge;
    int applying;
};


struct undo *
undo_new(struct buffer *buffer)
{
    struct undo *undo = calloc(1, sizeof *undo);

    if (undo == NULL) {
        return NULL;
    }
    undo->buffer = buffer;
    undo->max_steps = UNDO_DEFAULT_STEPS;
    undo->max_bytes = UNDO_DEFAULT_BYTES;
    undo->merge = 1;
    undo->saved_valid = buffer_modified(buffer) == 0;

    return undo;
}


static void
free_step(struct step *step)
{
    size_t i;

    for (i = 0; i < step->count; i++) {
        free(step->ops[i].bytes);
        free(step->ops[i].ends);
    }
    free(step->ops);
    memset(step, 0, sizeof *step);
}


void
undo_clear(struct undo *undo)
{
    size_t i;

    for (i = 0; i < undo->size; i++) {
        free_step(&undo->steps[undo->head + i]);
    }
    free_step(&undo->current);
    undo->head = 0;
    undo->size = 0;
    undo->applied = 0;
    undo->total_bytes = 0;
    undo->saved_valid = buffer_modified(undo->buffer) == 0;
    undo->saved = undo->dropped;
}


void
undo_free(struct undo *undo)
{
    if (undo == NULL) {
        return;
    }
    undo_clear(undo);
    free(undo->steps);
    free(undo);
}


/* The place where bytes put at (line, offset) end. */
static void
span(size_t line, size_t offset, const char *bytes, size_t length,
     size_t *end_line, size_t *end_offset)
{
    size_t i = 0;

    while (i < length) {
        if (bytes[i] == '\r' && i + 1 < length && bytes[i + 1] == '\n') {
            i += 2;
            line++;
            offset = 0;
        } else if (bytes[i] == '\r' || bytes[i] == '\n') {
            i++;
            line++;
            offset = 0;
        } else {
            i++;
            offset++;
        }
    }
    *end_line = line;
    *end_offset = offset;
}


/* The place where the text of an insertion ends, and the place where the
 * text of a deletion ended before it was deleted. */
static void
op_end(const struct op *op, size_t *end_line, size_t *end_offset)
{
    *end_line = op->end_line;
    *end_offset = op->end_offset;
}


/* Whether two pieces of bytes, put side by side, keep their line ends: a CR at
 * the end of the first and an LF at the start of the second would make one
 * line end of two. */
static int
joins_cleanly(const char *first, size_t first_length, const char *second,
              size_t second_length)
{
    return !(first_length > 0 && second_length > 0 &&
             first[first_length - 1] == '\r' && second[0] == '\n');
}


/* Make room for one more change in the step. */
static int
reserve_op(struct step *step)
{
    struct op *grown;
    size_t capacity;

    if (step->count < step->capacity) {
        return 0;
    }
    capacity = step->capacity == 0 ? 4 : step->capacity * 2;
    grown = realloc(step->ops, capacity * sizeof *grown);
    if (grown == NULL) {
        return 1;
    }
    step->ops = grown;
    step->capacity = capacity;

    return 0;
}


/* Append bytes to the bytes of a change, at the end or at the start. */
static int
grow_bytes(struct op *op, const char *bytes, size_t length, int at_start)
{
    char *grown = realloc(op->bytes, op->length + length);

    if (grown == NULL) {
        return 1;
    }
    if (at_start != 0) {
        memmove(grown + length, grown, op->length);
        memcpy(grown, bytes, length);
    } else {
        memcpy(grown + op->length, bytes, length);
    }
    op->bytes = grown;
    op->length += length;

    return 0;
}


/*
 * Add a change to the step which is being made.  Changes which continue the
 * last one are joined to it: text inserted where the last insertion ended,
 * text deleted at the place where the last deletion was (the Del key) or
 * just before it (the Backspace key).  This only saves memory; the text is
 * the same.
 */
static int
record(struct undo *undo, const struct change *change)
{
    struct step *step = &undo->current;
    int insert = change->kind == CHANGE_INSERT;
    struct op *last = step->count > 0 ? &step->ops[step->count - 1] : NULL;
    struct op *op;
    struct op fresh;
    char *copy;

    memset(&fresh, 0, sizeof fresh);
    fresh.insert = insert;
    fresh.line = change->line;
    fresh.offset = change->offset;
    fresh.end_line = change->end_line;
    fresh.end_offset = change->end_offset;
    fresh.length = change->length;
    if (insert == 0) {
        fresh.ends_count = change->ends_count;
    }
    if (last != NULL && last->insert == insert) {
        if (insert != 0 && last->end_line == change->line &&
            last->end_offset == change->offset &&
            joins_cleanly(last->bytes, last->length, change->bytes,
                          change->length)) {
            step->bytes += change->length;
            last->end_line = change->end_line;
            last->end_offset = change->end_offset;

            return grow_bytes(last, change->bytes, change->length, 0);
        }
        if (insert == 0 && last->ends_count == 0 && fresh.ends_count == 0 &&
            last->line == change->line && last->offset == change->offset &&
            joins_cleanly(last->bytes, last->length, change->bytes,
                          change->length)) {
            step->bytes += change->length;
            if (grow_bytes(last, change->bytes, change->length, 0) != 0) {
                return 1;
            }
            span(last->line, last->offset, last->bytes, last->length,
                 &last->end_line, &last->end_offset);

            return 0;
        }
        if (insert == 0 && last->ends_count == 0 && fresh.ends_count == 0 &&
            change->end_line == last->line &&
            change->end_offset == last->offset &&
            joins_cleanly(change->bytes, change->length, last->bytes,
                          last->length)) {
            step->bytes += change->length;
            last->line = change->line;
            last->offset = change->offset;
            if (grow_bytes(last, change->bytes, change->length, 1) != 0) {
                return 1;
            }
            span(last->line, last->offset, last->bytes, last->length,
                 &last->end_line, &last->end_offset);

            return 0;
        }
    }
    if (reserve_op(step) != 0) {
        return 1;
    }
    copy = malloc(change->length);
    if (copy == NULL) {
        return 1;
    }
    memcpy(copy, change->bytes, change->length);
    if (fresh.ends_count > 0) {
        fresh.ends = malloc(fresh.ends_count * sizeof *fresh.ends);
        if (fresh.ends == NULL) {
            free(copy);

            return 1;
        }
        memcpy(fresh.ends, change->ends,
               fresh.ends_count * sizeof *fresh.ends);
    }
    op = &step->ops[step->count];
    *op = fresh;
    op->bytes = copy;
    step->count++;
    step->bytes += change->length;

    return 0;
}


/* Drop the steps which were undone: a new change makes them useless. */
static void
discard_redo(struct undo *undo)
{
    while (undo->size > undo->applied) {
        undo->size--;
        undo->total_bytes -= undo->steps[undo->head + undo->size].bytes;
        free_step(&undo->steps[undo->head + undo->size]);
    }
    if (undo->saved_valid && undo->saved > undo->dropped + undo->applied) {
        undo->saved_valid = 0;
    }
}


void
undo_observe(void *context, const struct change *change)
{
    struct undo *undo = context;

    if (undo->applying) {
        return;
    }
    if (change->kind == CHANGE_RESET) {
        undo_clear(undo);

        return;
    }
    if (undo->current.count == 0) {
        discard_redo(undo);
    }
    if (record(undo, change) != 0) {
        undo_clear(undo);
    }
}


/* Drop the oldest step. */
static void
drop_head(struct undo *undo)
{
    undo->total_bytes -= undo->steps[undo->head].bytes;
    free_step(&undo->steps[undo->head]);
    undo->head++;
    undo->size--;
    undo->applied--;
    undo->dropped++;
    if (undo->head >= 1024 && undo->head >= undo->size) {
        memmove(undo->steps, undo->steps + undo->head,
                undo->size * sizeof *undo->steps);
        undo->head = 0;
    }
}


static void
enforce_limits(struct undo *undo)
{
    while (undo->applied > 1 &&
           (undo->size > undo->max_steps ||
            undo->total_bytes > undo->max_bytes)) {
        drop_head(undo);
    }
}


/* The class of the first character of the bytes. */
static enum char_class
class_of(const char *bytes, size_t length)
{
    unsigned int first = conv_byte(bytes[0]);

    LMSB_UNUSED(length);
    if (first == ' ' || first == '\t') {
        return CLASS_BLANK;
    }
    if ((first >= '0' && first <= '9') || (first >= 'a' && first <= 'z') ||
        (first >= 'A' && first <= 'Z') || first == '_' || first >= 0x80) {
        return CLASS_WORD;
    }

    return CLASS_OTHER;
}


/* Whether the bytes are one character typed: a UTF-8 sequence (or a byte
 * which is none) or one line end. */
static int
is_one_character(const char *bytes, size_t length)
{
    if (length == 0) {
        return 0;
    }
    if (length == 2 && bytes[0] == '\r' && bytes[1] == '\n') {
        return 1;
    }

    return buffer_char_length(bytes, length, 0) == length;
}


/* Whether the step which was just made can join the one before it. */
static int
can_join(const struct undo *undo)
{
    const struct step *step = &undo->current;
    const struct step *top;
    const struct op *top_op;
    size_t end_line;
    size_t end_offset;

    if (undo->merge == 0 || undo->size == 0 || undo->applied != undo->size ||
        step->count != 1 || step->ops[0].insert == 0 ||
        is_one_character(step->ops[0].bytes, step->ops[0].length) == 0) {
        return 0;
    }
    top = &undo->steps[undo->head + undo->size - 1];
    if (top->typed == 0 ||
        (undo->saved_valid && undo->saved == undo->dropped + undo->applied)) {
        return 0;
    }
    top_op = &top->ops[0];
    op_end(top_op, &end_line, &end_offset);

    return end_line == step->ops[0].line &&
        end_offset == step->ops[0].offset &&
        top->last_class == class_of(step->ops[0].bytes, step->ops[0].length) &&
        joins_cleanly(top_op->bytes, top_op->length, step->ops[0].bytes,
                      step->ops[0].length);
}


/* Make room for one more step. */
static int
reserve_step(struct undo *undo)
{
    struct step *grown;
    size_t capacity;

    if (undo->head + undo->size < undo->capacity) {
        return 0;
    }
    capacity = undo->capacity == 0 ? 16 : undo->capacity * 2;
    grown = realloc(undo->steps, capacity * sizeof *grown);
    if (grown == NULL) {
        return 1;
    }
    undo->steps = grown;
    undo->capacity = capacity;

    return 0;
}


void
undo_boundary(struct undo *undo)
{
    struct step *step = &undo->current;

    if (step->count == 0) {
        return;
    }
    step->typed = step->count == 1 && step->ops[0].insert != 0 &&
        is_one_character(step->ops[0].bytes, step->ops[0].length);
    if (step->typed) {
        step->last_class = class_of(step->ops[0].bytes, step->ops[0].length);
    }
    if (can_join(undo) != 0) {
        struct step *top = &undo->steps[undo->head + undo->size - 1];

        if (grow_bytes(&top->ops[0], step->ops[0].bytes, step->ops[0].length,
                       0) != 0) {
            undo_clear(undo);

            return;
        }
        top->ops[0].end_line = step->ops[0].end_line;
        top->ops[0].end_offset = step->ops[0].end_offset;
        top->bytes += step->bytes;
        top->last_class = step->last_class;
        undo->total_bytes += step->bytes;
        free_step(step);
        enforce_limits(undo);

        return;
    }
    if (reserve_step(undo) != 0) {
        undo_clear(undo);

        return;
    }
    undo->steps[undo->head + undo->size] = *step;
    memset(step, 0, sizeof *step);
    undo->size++;
    undo->applied++;
    undo->total_bytes += undo->steps[undo->head + undo->size - 1].bytes;
    enforce_limits(undo);
}


void
undo_break(struct undo *undo)
{
    undo_boundary(undo);
    if (undo->size > 0 && undo->applied == undo->size) {
        undo->steps[undo->head + undo->size - 1].typed = 0;
    }
}


void
undo_sync(struct undo *undo)
{
    undo_boundary(undo);
    if (buffer_modified(undo->buffer) == 0) {
        undo->saved_valid = 1;
        undo->saved = undo->dropped + undo->applied;
    }
}


/* After a step was undone or redone: the buffer is unmodified exactly when it
 * is in the saved state. */
static void
sync_modified(struct undo *undo)
{
    if (undo->saved_valid && undo->saved == undo->dropped + undo->applied) {
        buffer_mark_saved(undo->buffer);
    }
}


/* Put the bytes of a deletion back, with the line ends it had. */
static int
put_back(struct undo *undo, const struct op *op)
{
    return buffer_insert_with_ends(undo->buffer, op->line, op->offset,
                                   op->bytes, op->length, op->ends,
                                   op->ends_count);
}


/* Undo or redo one change; returns nonzero if the buffer refused. */
static int
apply(struct undo *undo, const struct op *op, int forward)
{
    if ((op->insert != 0) == forward) {
        if (op->insert != 0) {
            return buffer_insert(undo->buffer, op->line, op->offset,
                                 op->bytes, op->length);
        }

        return put_back(undo, op);
    }

    return buffer_delete(undo->buffer, op->line, op->offset, op->end_line,
                         op->end_offset);
}


int
undo_undo(struct undo *undo, size_t *line, size_t *offset)
{
    struct step *step;
    size_t i;

    if (buffer_refuse(undo->buffer) != 0) {
        return UNDO_READ_ONLY;
    }
    undo_sync(undo);
    if (undo->applied == 0) {
        return 1;
    }
    step = &undo->steps[undo->head + undo->applied - 1];
    undo->applying = 1;
    for (i = step->count; i > 0; i--) {
        if (apply(undo, &step->ops[i - 1], 0) != 0) {
            undo->applying = 0;
            undo_clear(undo);

            return UNDO_LOST;
        }
    }
    undo->applying = 0;
    *line = step->ops[0].line;
    *offset = step->ops[0].offset;
    undo->applied--;
    sync_modified(undo);

    return 0;
}


int
undo_redo(struct undo *undo, size_t *line, size_t *offset)
{
    struct step *step;
    const struct op *last;
    size_t i;

    if (buffer_refuse(undo->buffer) != 0) {
        return UNDO_READ_ONLY;
    }
    undo_sync(undo);
    if (undo->applied == undo->size) {
        return 1;
    }
    step = &undo->steps[undo->head + undo->applied];
    undo->applying = 1;
    for (i = 0; i < step->count; i++) {
        if (apply(undo, &step->ops[i], 1) != 0) {
            undo->applying = 0;
            undo_clear(undo);

            return UNDO_LOST;
        }
    }
    undo->applying = 0;
    last = &step->ops[step->count - 1];
    if (last->insert != 0) {
        op_end(last, line, offset);
    } else {
        *line = last->line;
        *offset = last->offset;
    }
    undo->applied++;
    sync_modified(undo);

    return 0;
}


void
undo_set_limits(struct undo *undo, size_t steps, size_t bytes)
{
    undo->max_steps = steps;
    undo->max_bytes = bytes;
    enforce_limits(undo);
}


void
undo_set_merge(struct undo *undo, int on)
{
    undo->merge = on != 0;
}


size_t
undo_undo_count(const struct undo *undo)
{
    return undo->applied + (undo->current.count > 0 ? 1 : 0);
}


size_t
undo_redo_count(const struct undo *undo)
{
    return undo->size - undo->applied;
}


size_t
undo_bytes(const struct undo *undo)
{
    return undo->total_bytes + undo->current.bytes;
}
