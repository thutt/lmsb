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
 * Unit test of undo and redo: steps, the grouping of typed characters, the
 * place of the cursor, the modified flag, the limits, a reset, the line ends
 * which must come back exactly, a comparison with a list of snapshots after
 * random edits (several seeds), and big buffers.  The test does not depend on
 * the time.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "undo.h"
#include "conv.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fixture {
    struct buffer *buffer;
    struct undo *undo;
};


static void
setup(struct fixture *fixture, const char *text)
{
    fixture->buffer = buffer_new();
    fixture->undo = undo_new(fixture->buffer);
    CHECK(fixture->buffer != NULL && fixture->undo != NULL);
    buffer_set_observer(fixture->buffer, undo_observe, fixture->undo);
    CHECK(buffer_load_bytes(fixture->buffer, text, strlen(text)) == 0);
}


static void
teardown(struct fixture *fixture)
{
    buffer_set_observer(fixture->buffer, NULL, NULL);
    undo_free(fixture->undo);
    buffer_free(fixture->buffer);
}


/* The whole text of the buffer. */
static int
text_is(const struct buffer *buffer, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    free(got);

    return same;
}


/*
 * A description of the lines of the buffer, line ends included, which is the
 * same for two buffers only if their lines and ends are the same.  The first
 * bytes are the length of the rest.  Free it.
 */
static char *
describe(const struct buffer *buffer)
{
    size_t lines = buffer_line_count(buffer);
    size_t size = sizeof size;
    size_t used = sizeof size;
    char *out;
    size_t i;

    for (i = 0; i < lines; i++) {
        size_t length = 0;

        buffer_line_text(buffer, i, &length);
        size += length + 32;
    }
    out = malloc(size);
    CHECK(out != NULL);
    for (i = 0; i < lines; i++) {
        size_t length = 0;
        const char *text = buffer_line_text(buffer, i, &length);
        enum line_end end = buffer_line_end(buffer, i);

        used += conv_size(sprintf(out + used, "%zu:", length));
        memcpy(out + used, text, length);
        used += length;
        out[used] = end == LINE_END_NONE ? 'N' : end == LINE_END_LF ? 'L' :
            end == LINE_END_CRLF ? 'C' : 'R';
        used++;
    }
    used -= sizeof used;
    memcpy(out, &used, sizeof used);

    return out;
}


static int
same_structure(const char *first, const char *second)
{
    size_t length;

    memcpy(&length, first, sizeof length);

    return memcmp(first, second, sizeof length + length) == 0;
}


/* One whole step: change the buffer, then end the step. */
static void
insert_step(struct fixture *fixture, size_t line, size_t offset,
            const char *text)
{
    CHECK(buffer_insert(fixture->buffer, line, offset, text, strlen(text)) ==
          0);
    undo_boundary(fixture->undo);
}


static void
delete_step(struct fixture *fixture, size_t line, size_t offset,
            size_t end_line, size_t end_offset)
{
    CHECK(buffer_delete(fixture->buffer, line, offset, end_line, end_offset) ==
          0);
    undo_boundary(fixture->undo);
}


static void
test_basic(void)
{
    struct fixture f;
    size_t line = 99;
    size_t offset = 99;

    setup(&f, "abc\ndef\n");
    CHECK(undo_undo_count(f.undo) == 0 && undo_redo_count(f.undo) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) > 0);
    CHECK(undo_redo(f.undo, &line, &offset) > 0);

    insert_step(&f, 0, 1, "XY");
    CHECK(text_is(f.buffer, "aXYbc\ndef\n"));
    CHECK(undo_undo_count(f.undo) == 1);
    delete_step(&f, 1, 0, 1, 2);
    CHECK(text_is(f.buffer, "aXYbc\nf\n"));
    CHECK(undo_undo_count(f.undo) == 2);

    /* Undo of a deletion: the cursor goes to the start of the text put back. */
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "aXYbc\ndef\n"));
    CHECK(line == 1 && offset == 0);
    CHECK(undo_undo_count(f.undo) == 1 && undo_redo_count(f.undo) == 1);

    /* Undo of an insertion: the start of the text which went. */
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "abc\ndef\n"));
    CHECK(line == 0 && offset == 1);
    CHECK(undo_undo(f.undo, &line, &offset) > 0);
    CHECK(undo_redo_count(f.undo) == 2);

    /* Redo of an insertion: the end of the text; of a deletion: the start. */
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "aXYbc\ndef\n"));
    CHECK(line == 0 && offset == 3);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "aXYbc\nf\n"));
    CHECK(line == 1 && offset == 0);
    CHECK(undo_redo(f.undo, &line, &offset) > 0);

    /* A new change discards the steps which were undone. */
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(undo_redo_count(f.undo) == 1);
    insert_step(&f, 0, 0, "Q");
    CHECK(undo_redo_count(f.undo) == 0);
    CHECK(undo_redo(f.undo, &line, &offset) > 0);
    CHECK(text_is(f.buffer, "QaXYbc\ndef\n"));
    teardown(&f);
}


static void
test_multi_line_places(void)
{
    struct fixture f;
    size_t line;
    size_t offset;

    setup(&f, "one\ntwo\nthree\n");
    insert_step(&f, 1, 1, "A\nB\nC");
    CHECK(text_is(f.buffer, "one\ntA\nB\nCwo\nthree\n"));
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "one\ntwo\nthree\n"));
    CHECK(line == 1 && offset == 1);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "one\ntA\nB\nCwo\nthree\n"));
    CHECK(line == 3 && offset == 1);
    teardown(&f);
}


/* One command which changes the buffer many times is one step. */
static void
test_one_step_many_changes(void)
{
    struct fixture f;
    size_t line;
    size_t offset;
    size_t i;

    setup(&f, "a\nb\nc\n");
    for (i = 0; i < 10; i++) {
        CHECK(buffer_insert(f.buffer, 1, 0, "xx", 2) == 0);
    }
    CHECK(buffer_replace(f.buffer, 0, 0, 2, 1, "R", 1) == 0);
    CHECK(buffer_split_line(f.buffer, 0, 0) == 0);
    undo_boundary(f.undo);
    CHECK(undo_undo_count(f.undo) == 1);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "a\nb\nc\n"));
    CHECK(undo_undo(f.undo, &line, &offset) > 0);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "\nR\n"));
    teardown(&f);
}


/* A boundary with nothing in it does nothing. */
static void
test_empty_boundaries(void)
{
    struct fixture f;

    setup(&f, "");
    undo_boundary(f.undo);
    undo_boundary(f.undo);
    CHECK(undo_undo_count(f.undo) == 0);
    insert_step(&f, 0, 0, "x");
    undo_boundary(f.undo);
    undo_boundary(f.undo);
    CHECK(undo_undo_count(f.undo) == 1);

    /* An insertion of nothing is no change and so no step. */
    CHECK(buffer_insert(f.buffer, 0, 0, "", 0) == 0);
    undo_boundary(f.undo);
    CHECK(undo_undo_count(f.undo) == 1);
    teardown(&f);
}


/* Type a text one character a step; returns the steps which resulted. */
static size_t
type_string(struct fixture *fixture, size_t line, size_t offset,
            const char *text)
{
    size_t length = strlen(text);
    size_t at = 0;
    size_t before = undo_undo_count(fixture->undo);

    while (at < length) {
        size_t size = buffer_char_length(text, length, at);

        if (text[at] == '\n') {
            CHECK(buffer_insert(fixture->buffer, line, offset, "\n", 1) == 0);
            line++;
            offset = 0;
        } else {
            CHECK(buffer_insert(fixture->buffer, line, offset, text + at,
                                size) == 0);
            offset += size;
        }
        undo_boundary(fixture->undo);
        at += size;
    }

    return undo_undo_count(fixture->undo) - before;
}


/* The texts of the buffer after each undo, until nothing is left. */
static void
undo_all(struct fixture *fixture, char out[][64], size_t max, size_t *count)
{
    size_t line;
    size_t offset;

    *count = 0;
    while (*count < max && undo_undo(fixture->undo, &line, &offset) == 0) {
        size_t length = 0;
        char *bytes = buffer_to_bytes(fixture->buffer, &length);
        size_t kept = length < 63 ? length : 63;

        memcpy(out[*count], bytes, kept);
        out[*count][kept] = '\0';
        free(bytes);
        (*count)++;
    }
}


static void
test_typing_groups(void)
{
    struct fixture f;
    char texts[16][64];
    size_t count;

    /* Words, the blank before a word, punctuation: one step each run. */
    setup(&f, "");
    CHECK(type_string(&f, 0, 0, "alpha beta, x") == 6);
    undo_all(&f, texts, 16, &count);
    CHECK(count == 6);
    CHECK_TEXT(texts[0], "alpha beta, ");
    CHECK_TEXT(texts[1], "alpha beta,");
    CHECK_TEXT(texts[2], "alpha beta");
    CHECK_TEXT(texts[3], "alpha ");
    CHECK_TEXT(texts[4], "alpha");
    CHECK_TEXT(texts[5], "");
    teardown(&f);

    /* Runs of blanks, of punctuation, and digits and the underscore as word
     * characters. */
    setup(&f, "");
    CHECK(type_string(&f, 0, 0, "a_1  \t..;;ab") == 4);
    teardown(&f);

    /* A line end is typed with the punctuation and not with the words. */
    setup(&f, "");
    CHECK(type_string(&f, 0, 0, "ab\ncd") == 3);
    undo_all(&f, texts, 16, &count);
    CHECK(count == 3);
    CHECK_TEXT(texts[0], "ab\n");
    CHECK_TEXT(texts[1], "ab");
    CHECK_TEXT(texts[2], "");
    teardown(&f);

    setup(&f, "");
    CHECK(type_string(&f, 0, 0, ".\n\n") == 1);
    teardown(&f);

    /* UTF-8: a sequence is one character, and above 0x7f is a word
     * character. */
    setup(&f, "");
    CHECK(type_string(&f, 0, 0, "caf\xc3\xa9 \xe2\x82\xac") == 3);
    teardown(&f);

    /* Four bytes of one character in one change are one character; two
     * characters in one change are not typing. */
    setup(&f, "");
    CHECK(type_string(&f, 0, 0, "\xf0\x9f\x98\x80") == 1);
    insert_step(&f, 0, 4, "ab");
    CHECK(undo_undo_count(f.undo) == 2);
    insert_step(&f, 0, 6, "c");
    CHECK(undo_undo_count(f.undo) == 3);
    teardown(&f);
}


static void
test_typing_breaks(void)
{
    struct fixture f;

    /* A character which is not where the last one ended starts a step. */
    setup(&f, "");
    insert_step(&f, 0, 0, "a");
    insert_step(&f, 0, 0, "b");
    CHECK(undo_undo_count(f.undo) == 2);
    insert_step(&f, 0, 2, "c");
    insert_step(&f, 0, 2, "d");
    CHECK(undo_undo_count(f.undo) == 4);
    teardown(&f);

    /* A step of another kind in between ends the run. */
    setup(&f, "");
    insert_step(&f, 0, 0, "a");
    delete_step(&f, 0, 0, 0, 1);
    insert_step(&f, 0, 0, "b");
    CHECK(undo_undo_count(f.undo) == 3);
    teardown(&f);

    /* Two changes in one command are not typing, nor does the run take them. */
    setup(&f, "");
    insert_step(&f, 0, 0, "a");
    CHECK(buffer_insert(f.buffer, 0, 1, "b", 1) == 0);
    CHECK(buffer_insert(f.buffer, 0, 2, "c", 1) == 0);
    undo_boundary(f.undo);
    CHECK(undo_undo_count(f.undo) == 2);
    insert_step(&f, 0, 3, "d");
    CHECK(undo_undo_count(f.undo) == 3);
    teardown(&f);

    /* A line end of two bytes is one character, and goes with punctuation. */
    setup(&f, "");
    insert_step(&f, 0, 0, ".");
    insert_step(&f, 0, 1, "\r\n");
    insert_step(&f, 1, 0, ".");
    CHECK(undo_undo_count(f.undo) == 1);
    teardown(&f);

    /* Typing which is joined can be switched off. */
    setup(&f, "");
    undo_set_merge(f.undo, 0);
    CHECK(type_string(&f, 0, 0, "abc") == 3);
    undo_set_merge(f.undo, 1);
    teardown(&f);

    /* A typed character in the middle of the text, and after an undo. */
    setup(&f, "xy");
    CHECK(type_string(&f, 0, 1, "ab") == 1);
    {
        size_t line;
        size_t offset;

        CHECK(undo_undo(f.undo, &line, &offset) == 0);
        CHECK(text_is(f.buffer, "xy"));
        CHECK(line == 0 && offset == 1);
        CHECK(type_string(&f, 0, 1, "cd") == 1);
        CHECK(text_is(f.buffer, "xcdy"));
        CHECK(undo_undo(f.undo, &line, &offset) == 0);
        CHECK(text_is(f.buffer, "xy"));
        CHECK(undo_undo(f.undo, &line, &offset) > 0);
    }
    teardown(&f);
}


/* The joining of a typed run must not hide a change in the middle. */
static void
test_typing_run_redo(void)
{
    struct fixture f;
    size_t line;
    size_t offset;

    setup(&f, "");
    type_string(&f, 0, 0, "hello");
    CHECK(undo_bytes(f.undo) == 5);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, ""));
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "hello"));
    CHECK(line == 0 && offset == 5);
    teardown(&f);
}


static void
test_modified_flag(void)
{
    struct fixture f;
    size_t line;
    size_t offset;

    setup(&f, "abc\n");
    CHECK(buffer_modified(f.buffer) == 0);
    insert_step(&f, 0, 0, "1");
    CHECK(buffer_modified(f.buffer) != 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) == 0);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) != 0);

    /* Save in the middle: that state is the unmodified one. */
    insert_step(&f, 0, 4, "x");
    buffer_mark_saved(f.buffer);
    undo_sync(f.undo);
    CHECK(buffer_modified(f.buffer) == 0);
    insert_step(&f, 0, 0, "y");
    insert_step(&f, 0, 0, "z");
    CHECK(undo_undo_count(f.undo) == 4);
    CHECK(buffer_modified(f.buffer) != 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) != 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) == 0);
    CHECK(text_is(f.buffer, "1abcx\n"));
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) != 0);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) == 0);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) != 0);

    /* A change made while the saved state is in the redo steps loses it. */
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) != 0);
    insert_step(&f, 0, 0, "n");
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "abc\n"));
    CHECK(buffer_modified(f.buffer) != 0);
    teardown(&f);

    /* A typed run does not join the step which was saved. */
    setup(&f, "");
    insert_step(&f, 0, 0, "a");
    buffer_mark_saved(f.buffer);
    undo_sync(f.undo);
    insert_step(&f, 0, 1, "b");
    CHECK(undo_undo_count(f.undo) == 2);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "a"));
    CHECK(buffer_modified(f.buffer) == 0);
    teardown(&f);

    /* Undo itself finds a save which the history was not told of. */
    setup(&f, "");
    insert_step(&f, 0, 0, "a");
    insert_step(&f, 0, 1, " ");
    buffer_mark_saved(f.buffer);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) != 0);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_modified(f.buffer) == 0);
    CHECK(text_is(f.buffer, "a "));
    teardown(&f);
}


static void
test_reset(void)
{
    struct fixture f;
    size_t line;
    size_t offset;

    setup(&f, "abc\n");
    insert_step(&f, 0, 0, "1");
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(undo_redo_count(f.undo) == 1);
    insert_step(&f, 0, 0, "2");
    insert_step(&f, 0, 0, "3");
    CHECK(buffer_load_bytes(f.buffer, "new\n", 4) == 0);
    CHECK(undo_undo_count(f.undo) == 0 && undo_redo_count(f.undo) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) > 0);
    CHECK(buffer_modified(f.buffer) == 0);
    CHECK(undo_bytes(f.undo) == 0);

    /* A step which was being made when the text was loaded is gone too. */
    CHECK(buffer_insert(f.buffer, 0, 0, "q", 1) == 0);
    CHECK(buffer_load_bytes(f.buffer, "x\n", 2) == 0);
    undo_boundary(f.undo);
    CHECK(undo_undo_count(f.undo) == 0);
    insert_step(&f, 0, 0, "y");
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "x\n"));
    CHECK(buffer_modified(f.buffer) == 0);
    teardown(&f);
}


/* The line ends come back as they were. */
static void
test_line_ends(void)
{
    struct fixture f;
    char *before;
    char *after;
    size_t line;
    size_t offset;

    setup(&f, "a\r\nb\rc\nd");
    before = describe(f.buffer);

    delete_step(&f, 0, 1, 1, 1);
    delete_step(&f, 0, 0, 1, 0);
    insert_step(&f, 0, 0, "x\r");
    insert_step(&f, 1, 0, "\n");
    insert_step(&f, 0, 0, "\r\n\r");
    CHECK(buffer_delete_lines(f.buffer, 0, 2) == 0);
    undo_boundary(f.undo);
    CHECK(buffer_replace(f.buffer, 0, 0, 2, 1, "\n\r\n", 3) == 0);
    undo_boundary(f.undo);
    while (undo_undo(f.undo, &line, &offset) == 0) {
    }
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    while (undo_redo(f.undo, &line, &offset) == 0) {
    }
    while (undo_undo(f.undo, &line, &offset) == 0) {
    }
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    teardown(&f);

    /* A CR which ends one insertion and an LF which starts the next in one
     * command are two line ends, and stay two. */
    setup(&f, "");
    before = describe(f.buffer);
    CHECK(buffer_insert(f.buffer, 0, 0, "a\r", 2) == 0);
    CHECK(buffer_insert(f.buffer, 1, 0, "\nb", 2) == 0);
    undo_boundary(f.undo);
    CHECK(buffer_line_count(f.buffer) == 3);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_line_count(f.buffer) == 3);
    CHECK(buffer_line_end(f.buffer, 0) == LINE_END_CR);
    CHECK(buffer_line_end(f.buffer, 1) == LINE_END_LF);
    free(before);
    teardown(&f);

    /* Two deletions in one command which together hold "\r" "\n". */
    setup(&f, "");
    insert_step(&f, 0, 0, "a\r");
    insert_step(&f, 1, 0, "\n");
    CHECK(buffer_line_count(f.buffer) == 2);
    before = describe(f.buffer);
    CHECK(buffer_delete(f.buffer, 0, 0, 1, 0) == 0);
    CHECK(buffer_delete(f.buffer, 0, 0, 1, 0) == 0);
    undo_boundary(f.undo);
    CHECK(buffer_size(f.buffer) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    teardown(&f);

    /* The same for two deletions which together hold "\r" "\n". */
    setup(&f, "a\r\n\nb");
    before = describe(f.buffer);
    CHECK(buffer_delete(f.buffer, 0, 1, 1, 0) == 0);
    CHECK(text_is(f.buffer, "a\nb"));
    undo_boundary(f.undo);
    CHECK(buffer_delete(f.buffer, 0, 1, 1, 0) == 0);
    undo_boundary(f.undo);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    teardown(&f);
}


/*
 * A line with the end CR before an empty line with the end LF has the bytes
 * of one line with the end CR LF.  The buffer reports the ends of the lines
 * which a deletion removed, so the undo puts back exactly the lines which were
 * there.
 */
static void
test_ambiguous_ends(void)
{
    struct fixture f;
    char *before;
    char *after;
    size_t line;
    size_t offset;

    setup(&f, "");
    insert_step(&f, 0, 0, "a\r");
    insert_step(&f, 1, 0, "\n");
    insert_step(&f, 2, 0, "b");
    CHECK(buffer_line_count(f.buffer) == 3);
    before = describe(f.buffer);
    delete_step(&f, 0, 0, 2, 0);
    CHECK(text_is(f.buffer, "b"));
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    CHECK(buffer_line_end(f.buffer, 0) == LINE_END_CR);
    CHECK(buffer_line_end(f.buffer, 1) == LINE_END_LF);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "b"));
    teardown(&f);

    /* Two pairs, one of them a CR LF: the ends the buffer reports tell which,
     * so the undo is exact (the lines come back as they were). */
    setup(&f, "");
    insert_step(&f, 0, 0, "a\r");
    insert_step(&f, 1, 0, "\n");
    insert_step(&f, 2, 0, "b\r\n");
    CHECK(buffer_line_count(f.buffer) == 3);
    before = describe(f.buffer);
    delete_step(&f, 0, 0, 3, 0);
    CHECK(buffer_size(f.buffer) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    CHECK(buffer_line_end(f.buffer, 0) == LINE_END_CR);
    CHECK(buffer_line_end(f.buffer, 1) == LINE_END_LF);
    CHECK(buffer_line_end(f.buffer, 2) == LINE_END_CRLF);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_size(f.buffer) == 0);
    teardown(&f);

    /* The same through a deletion which starts inside a line. */
    setup(&f, "");
    insert_step(&f, 0, 0, "xa\r");
    insert_step(&f, 1, 0, "\n");
    insert_step(&f, 2, 0, "b\r\ncd");
    before = describe(f.buffer);
    delete_step(&f, 0, 1, 3, 1);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    teardown(&f);
}


/* Deleting with Del and Backspace in a row is joined inside one step; the
 * text must still come back right. */
static void
test_delete_runs(void)
{
    struct fixture f;
    char *before;
    char *after;
    size_t line;
    size_t offset;
    size_t i;

    setup(&f, "0123456789\nabc\n");
    before = describe(f.buffer);
    for (i = 0; i < 4; i++) {
        CHECK(buffer_delete(f.buffer, 0, 2, 0, 3) == 0);
    }
    CHECK(buffer_delete(f.buffer, 0, 1, 0, 2) == 0);
    CHECK(buffer_delete(f.buffer, 0, 0, 0, 1) == 0);
    undo_boundary(f.undo);
    CHECK(text_is(f.buffer, "6789\nabc\n"));
    CHECK(undo_undo_count(f.undo) == 1);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "6789\nabc\n"));
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    free(before);

    /* Backspace over a line end, then more. */
    before = describe(f.buffer);
    CHECK(buffer_delete(f.buffer, 0, 9, 1, 0) == 0);
    CHECK(buffer_delete(f.buffer, 0, 8, 0, 9) == 0);
    CHECK(buffer_delete(f.buffer, 0, 7, 0, 8) == 0);
    undo_boundary(f.undo);
    CHECK(text_is(f.buffer, "0123456abc\n"));
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    after = describe(f.buffer);
    CHECK(same_structure(before, after));
    free(after);
    free(before);
    teardown(&f);
}


static void
test_limits(void)
{
    struct fixture f;
    size_t line;
    size_t offset;
    size_t i;
    size_t count = 0;

    /* The steps. */
    setup(&f, "");
    undo_set_merge(f.undo, 0);
    undo_set_limits(f.undo, 5, 1000000);
    for (i = 0; i < 20; i++) {
        insert_step(&f, 0, i, "x");
    }
    CHECK(undo_undo_count(f.undo) == 5);
    while (undo_undo(f.undo, &line, &offset) == 0) {
        count++;
    }
    CHECK(count == 5);
    CHECK(buffer_size(f.buffer) == 15);
    CHECK(buffer_modified(f.buffer) != 0);
    teardown(&f);

    /* The bytes. */
    setup(&f, "");
    undo_set_limits(f.undo, 1000, 100);
    for (i = 0; i < 20; i++) {
        insert_step(&f, i, 0, "0123456789\n");
    }
    CHECK(undo_bytes(f.undo) <= 100);
    CHECK(undo_undo_count(f.undo) == 9);
    teardown(&f);

    /* Exactly the limit is not over it. */
    setup(&f, "");
    undo_set_limits(f.undo, 1000, 33);
    for (i = 0; i < 3; i++) {
        insert_step(&f, i, 0, "0123456789\n");
    }
    CHECK(undo_undo_count(f.undo) == 3 && undo_bytes(f.undo) == 33);
    insert_step(&f, 3, 0, "0");
    CHECK(undo_undo_count(f.undo) == 3 && undo_bytes(f.undo) == 23);
    teardown(&f);

    /* The newest step stays, even when it alone is over the limit. */
    setup(&f, "");
    undo_set_limits(f.undo, 1000, 4);
    insert_step(&f, 0, 0, "abcdefghijkl\n");
    CHECK(undo_undo_count(f.undo) == 1);
    insert_step(&f, 1, 0, "mnopqrstuvwx\n");
    CHECK(undo_undo_count(f.undo) == 1);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(text_is(f.buffer, "abcdefghijkl\n"));
    teardown(&f);

    /* The saved state which is dropped cannot be reached again. */
    setup(&f, "");
    undo_set_merge(f.undo, 0);
    undo_set_limits(f.undo, 3, 1000000);
    insert_step(&f, 0, 0, "a");
    buffer_mark_saved(f.buffer);
    undo_sync(f.undo);
    for (i = 1; i < 6; i++) {
        insert_step(&f, 0, i, "b");
    }
    CHECK(undo_undo_count(f.undo) == 3);
    while (undo_undo(f.undo, &line, &offset) == 0) {
        CHECK(buffer_modified(f.buffer) != 0);
    }
    CHECK(buffer_size(f.buffer) == 3);
    teardown(&f);

    /* Limits of zero mean one. */
    setup(&f, "");
    undo_set_merge(f.undo, 0);
    undo_set_limits(f.undo, 0, 0);
    insert_step(&f, 0, 0, "a");
    insert_step(&f, 0, 1, "b");
    CHECK(undo_undo_count(f.undo) == 1);
    teardown(&f);

    /* A big drop at once. */
    setup(&f, "");
    undo_set_merge(f.undo, 0);
    for (i = 0; i < 3000; i++) {
        insert_step(&f, 0, i, "x");
    }
    CHECK(undo_undo_count(f.undo) == 3000);
    undo_set_limits(f.undo, 10, 1000000);
    CHECK(undo_undo_count(f.undo) == 10);
    undo_set_limits(f.undo, 100000, 1000000);
    for (i = 0; i < 100; i++) {
        insert_step(&f, 0, 0, "y");
    }
    CHECK(undo_undo_count(f.undo) == 110);
    teardown(&f);
}


/* The default limits are the ones of the documentation. */
static void
test_default_limits(void)
{
    struct fixture f;
    size_t i;

    setup(&f, "");
    undo_set_merge(f.undo, 0);
    for (i = 0; i < UNDO_DEFAULT_STEPS + 50; i++) {
        insert_step(&f, 0, 0, "x");
    }
    CHECK(undo_undo_count(f.undo) == UNDO_DEFAULT_STEPS);
    CHECK(UNDO_DEFAULT_STEPS == 10000);
    CHECK(UNDO_DEFAULT_BYTES == 16u * 1024u * 1024u);
    teardown(&f);
}


/* ---- A comparison with a list of snapshots after random edits ---- */

static uint32_t
random_next(uint32_t *state)
{
    uint32_t x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;

    return x;
}


static size_t
random_below(uint32_t *state, size_t limit)
{
    return random_next(state) % limit;
}


/* Choose bytes made of letters, tabs, UTF-8 and every kind of line end. */
static size_t
random_bytes(uint32_t *state, char *out)
{
    static const char *const pieces[] = {
        "a", "b", "xyz", " ", "\t", "\n", "\r\n", "\r", "\xc3\xa9",
        "\xe2\x82\xac", "\xf0\x9f\x98\x80", "line", ".", "", "q\nr"
    };
    size_t count = random_below(state, 4);
    size_t used = 0;
    size_t i;

    for (i = 0; i < count; i++) {
        const char *piece = pieces[random_below(state, 15)];

        memcpy(out + used, piece, strlen(piece));
        used += strlen(piece);
    }

    return used;
}


static void
random_position(const struct buffer *buffer, uint32_t *state, size_t *line,
                size_t *offset)
{
    size_t length = 0;

    *line = random_below(state, buffer_cursor_lines(buffer));
    *offset = 0;
    if (buffer_line_text(buffer, *line, &length) != NULL) {
        /* An offset which is the start of a character. */
        const char *text = buffer_line_text(buffer, *line, &length);
        size_t want = random_below(state, length + 1);
        size_t at = 0;

        while (at < want) {
            at += buffer_char_length(text, length, at);
        }
        *offset = at > length ? length : at;
    }
}


static int
position_before(size_t line, size_t offset, size_t other_line,
                size_t other_offset)
{
    return line < other_line || (line == other_line && offset < other_offset);
}


/* A description of the edits of the last action, shown when a check fails. */
static char edit_log[2048];


static void
log_edit(const char *what, size_t line, size_t offset, size_t end_line,
         size_t end_offset, const char *bytes, size_t length)
{
    size_t used = strlen(edit_log);
    size_t i;

    used += conv_size(snprintf(edit_log + used, sizeof edit_log - used,
                              "  %s (%zu,%zu)-(%zu,%zu) \"", what, line,
                              offset, end_line, end_offset));
    for (i = 0; i < length && used + 8 < sizeof edit_log; i++) {
        unsigned int c = conv_byte(bytes[i]);

        if (c == '\n') {
            used += conv_size(snprintf(edit_log + used, 8, "\\n"));
        } else if (c == '\r') {
            used += conv_size(snprintf(edit_log + used, 8, "\\r"));
        } else if (c >= ' ' && c < 0x7f) {
            edit_log[used++] = bytes[i];
        } else {
            used += conv_size(snprintf(edit_log + used, 8, "\\x%02x", c));
        }
    }
    if (used + 4 < sizeof edit_log) {
        snprintf(edit_log + used, 4, "\"\n");
    }
}


/* The lines of a buffer as readable text (free it). */
static char *
readable(const struct buffer *buffer)
{
    size_t lines = buffer_line_count(buffer);
    size_t size = 64;
    size_t used = 0;
    char *out;
    size_t i;

    for (i = 0; i < lines; i++) {
        size_t length = 0;

        buffer_line_text(buffer, i, &length);
        size += length * 4 + 40;
    }
    out = malloc(size);
    CHECK(out != NULL);
    if (out == NULL) {
        return NULL;
    }
    out[0] = '\0';
    for (i = 0; i < lines; i++) {
        size_t length = 0;
        const char *text = buffer_line_text(buffer, i, &length);
        enum line_end end = buffer_line_end(buffer, i);
        size_t k;

        used += conv_size(sprintf(out + used, "    %zu: \"", i));
        for (k = 0; k < length; k++) {
            unsigned int c = conv_byte(text[k]);

            if (c >= ' ' && c < 0x7f) {
                out[used++] = text[k];
            } else {
                used += conv_size(sprintf(out + used, "\\x%02x", c));
            }
        }
        used += conv_size(sprintf(out + used, "\" %s\n",
                                 end == LINE_END_NONE ? "none" :
                                 end == LINE_END_LF ? "LF" :
                                 end == LINE_END_CRLF ? "CRLF" : "CR"));
    }

    return out;
}


/* One random change of the buffer. */
static void
random_edit(struct buffer *buffer, uint32_t *state)
{
    char bytes[64];
    size_t length = random_bytes(state, bytes);
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    size_t lines = buffer_line_count(buffer);

    random_position(buffer, state, &line, &offset);
    random_position(buffer, state, &end_line, &end_offset);
    if (position_before(end_line, end_offset, line, offset) != 0) {
        size_t t = line;

        line = end_line;
        end_line = t;
        t = offset;
        offset = end_offset;
        end_offset = t;
    }
    switch (random_below(state, 9)) {
    case 0:
    case 1:
        log_edit("insert", line, offset, line, offset, bytes, length);
        CHECK(buffer_insert(buffer, line, offset, bytes, length) == 0);
        break;
    case 2:
        log_edit("delete", line, offset, end_line, end_offset, "", 0);
        CHECK(buffer_delete(buffer, line, offset, end_line, end_offset) == 0);
        break;
    case 3:
        log_edit("replace", line, offset, end_line, end_offset, bytes,
                 length);
        CHECK(buffer_replace(buffer, line, offset, end_line, end_offset,
                             bytes, length) == 0);
        break;
    case 4:
        log_edit("split", line, offset, line, offset, "", 0);
        CHECK(buffer_split_line(buffer, line, offset) == 0);
        break;
    case 5:
        if (lines > 0) {
            size_t where = random_below(state, lines);

            log_edit("join", where, 0, 0, 0, "", 0);
            buffer_join_lines(buffer, where);
        }
        break;
    case 6:
        if (lines > 0) {
            size_t where = random_below(state, lines);

            log_edit("replace_line", where, 0, 0, 0, bytes, length);
            CHECK(buffer_replace_line(buffer, where, bytes, length) == 0);
        }
        break;
    case 7:
        if (lines > 0) {
            size_t where = random_below(state, lines);
            size_t count = 1 + random_below(state, 3);

            log_edit("delete_lines", where, count, 0, 0, "", 0);
            CHECK(buffer_delete_lines(buffer, where, count) == 0);
        }
        break;
    default: {
        size_t where = random_below(state, buffer_cursor_lines(buffer));

        log_edit("insert_lines", where, 0, 0, 0, length > 0 ? bytes : "x",
                 length > 0 ? length : 1);
        CHECK(buffer_insert_lines(buffer, where, length > 0 ? bytes : "x",
                                  length > 0 ? length : 1) == 0);
        break;
    }
    }
}


#define MAX_SNAPSHOTS 4096

/* The model: a snapshot of the lines after every step, and the number of the
 * snapshot which the buffer must have. */
struct model {
    char *snapshots[MAX_SNAPSHOTS];
    char *texts[MAX_SNAPSHOTS];
    char *logs[MAX_SNAPSHOTS];
    size_t count;
    size_t position;
    int saved_valid;
    size_t saved;
};


static void
model_push(struct model *model, const struct buffer *buffer)
{
    while (model->count > model->position + 1) {
        free(model->snapshots[model->count - 1]);
        free(model->texts[model->count - 1]);
        free(model->logs[model->count - 1]);
        model->count--;
    }
    if (model->saved_valid && model->saved > model->position) {
        model->saved_valid = 0;
    }
    CHECK(model->count < MAX_SNAPSHOTS);
    model->snapshots[model->count] = describe(buffer);
    model->texts[model->count] = readable(buffer);
    model->logs[model->count] = malloc(strlen(edit_log) + 1);
    strcpy(model->logs[model->count], edit_log);
    model->count++;
    model->position = model->count - 1;
}


static void
run_model(uint32_t seed, size_t actions)
{
    struct fixture f;
    struct model model;
    uint32_t state = seed;
    size_t action;
    size_t i;
    size_t line = 0;
    size_t offset = 0;
    char *now;
    int before = failures;

    memset(&model, 0, sizeof model);
    setup(&f, "start\nof the\ttext\n");

    /* One snapshot for each step needs the joining of typed characters off;
     * it is tested by itself below. */
    undo_set_merge(f.undo, 0);
    model.snapshots[0] = describe(f.buffer);
    model.texts[0] = readable(f.buffer);
    model.logs[0] = malloc(1);
    model.logs[0][0] = '\0';
    model.count = 1;
    model.saved_valid = 1;

    for (action = 0; action < actions; action++) {
        size_t choice = random_below(&state, 20);

        edit_log[0] = '\0';
        if (choice < 13 || (choice < 17 && model.count == 1)) {
            unsigned long changes = buffer_change_count(f.buffer);
            size_t edits = 1 + random_below(&state, 3);

            for (i = 0; i < edits; i++) {
                random_edit(f.buffer, &state);
            }
            undo_boundary(f.undo);
            if (buffer_change_count(f.buffer) != changes) {
                model_push(&model, f.buffer);
            }
        } else if (choice < 15) {
            int result = undo_undo(f.undo, &line, &offset);

            if (model.position > 0) {
                size_t length = 0;

                CHECK(result == 0);
                model.position--;
                now = describe(f.buffer);
                if (same_structure(now, model.snapshots[model.position]) ==
                    0) {
                    char *got = readable(f.buffer);

                    printf("undoing:\n%sgave:\n%swanted:\n%s",
                           model.logs[model.position + 1], got,
                           model.texts[model.position]);
                    free(got);
                }
                CHECK(same_structure(now, model.snapshots[model.position]));
                free(now);

                /* The place is a place of the buffer. */
                CHECK(line < buffer_cursor_lines(f.buffer));
                if (buffer_line_text(f.buffer, line, &length) != NULL) {
                    CHECK(offset <= length);
                } else {
                    CHECK(offset == 0);
                }
            } else {
                CHECK(result > 0);
            }
        } else if (choice < 17) {
            int result = undo_redo(f.undo, &line, &offset);

            if (model.position + 1 < model.count) {
                CHECK(result == 0);
                model.position++;
                now = describe(f.buffer);
                CHECK(same_structure(now, model.snapshots[model.position]));
                free(now);
                CHECK(line < buffer_cursor_lines(f.buffer));
            } else {
                CHECK(result > 0);
            }
        } else if (choice < 19) {
            /* The file is saved. */
            buffer_mark_saved(f.buffer);
            undo_sync(f.undo);
            model.saved_valid = 1;
            model.saved = model.position;
        } else {
            undo_sync(f.undo);
        }
        CHECK(undo_undo_count(f.undo) == model.position);
        CHECK(undo_redo_count(f.undo) == model.count - 1 - model.position);
        CHECK((buffer_modified(f.buffer) != 0) ==
              !(model.saved_valid && model.saved == model.position));
        if (failures != before) {
            printf("undo model failed: seed %" PRIu32 " action %zu\n",
                   seed, action);
            break;
        }
    }

    /* Undo everything: the text at the start, then redo everything. */
    for (;;) {
        int result = undo_undo(f.undo, &line, &offset);

        if (result != 0) {
            break;
        }
    }
    now = describe(f.buffer);
    CHECK(same_structure(now, model.snapshots[0]));
    free(now);
    while (undo_redo(f.undo, &line, &offset) == 0) {
    }
    now = describe(f.buffer);
    CHECK(same_structure(now, model.snapshots[model.count - 1]));
    free(now);
    teardown(&f);
    for (i = 0; i < model.count; i++) {
        free(model.snapshots[i]);
        free(model.texts[i]);
        free(model.logs[i]);
    }
}


/*
 * The joining of typed characters against its rule written again: one line of
 * ASCII text, characters typed at random places (mostly where the last one
 * ended), now and then a change which is not typing.  The model keeps a text
 * for each step; a typed character replaces the last text when it joins.
 */

static int
class_of_char(char c)
{
    if (c == ' ' || c == '\t') {
        return 1;
    }
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
        (c >= 'A' && c <= 'Z') || c == '_') {
        return 0;
    }

    return 2;
}


static void
run_typing_model(uint32_t seed, size_t actions)
{
    static const char alphabet[] = "ab_9 \t.,Z";
    struct fixture f;
    char *steps[MAX_SNAPSHOTS];
    size_t count = 1;
    uint32_t state = seed;
    size_t action;
    size_t last_end = 0;
    int last_typed = 0;
    int last_class = 0;
    size_t line;
    size_t offset;
    size_t i;
    int before = failures;

    setup(&f, "");
    steps[0] = describe(f.buffer);
    for (action = 0; action < actions && count < MAX_SNAPSHOTS - 2;
         action++) {
        size_t length = 0;
        size_t kind = random_below(&state, 20);

        buffer_line_text(f.buffer, 0, &length);
        if (kind < 17) {
            char c = alphabet[random_below(&state, sizeof alphabet - 1)];
            size_t at = random_below(&state, 4) == 0 ?
                random_below(&state, length + 1) : last_end;

            if (at > length) {
                at = length;
            }
            CHECK(buffer_insert(f.buffer, 0, at, &c, 1) == 0);
            undo_boundary(f.undo);
            if (last_typed != 0 && at == last_end &&
                class_of_char(c) == last_class) {
                free(steps[count - 1]);
                steps[count - 1] = describe(f.buffer);
            } else {
                steps[count] = describe(f.buffer);
                count++;
            }
            last_typed = 1;
            last_class = class_of_char(c);
            last_end = at + 1;
        } else if (kind < 19 && length > 0) {
            CHECK(buffer_delete(f.buffer, 0, 0, 0, 1) == 0);
            undo_boundary(f.undo);
            steps[count] = describe(f.buffer);
            count++;
            last_typed = 0;
        } else {
            CHECK(buffer_insert(f.buffer, 0, 0, "kk", 2) == 0);
            undo_boundary(f.undo);
            steps[count] = describe(f.buffer);
            count++;
            last_typed = 0;
        }
        CHECK(undo_undo_count(f.undo) == count - 1);
        if (failures != before) {
            printf("typing model failed: seed %" PRIu32 " action %zu\n",
                   seed, action);
            break;
        }
    }
    for (i = count - 1; i > 0; i--) {
        char *now;

        CHECK(undo_undo(f.undo, &line, &offset) == 0);
        now = describe(f.buffer);
        CHECK(same_structure(now, steps[i - 1]));
        free(now);
    }
    CHECK(undo_undo(f.undo, &line, &offset) > 0);
    for (i = 1; i < count; i++) {
        char *now;

        CHECK(undo_redo(f.undo, &line, &offset) == 0);
        now = describe(f.buffer);
        CHECK(same_structure(now, steps[i]));
        free(now);
    }
    teardown(&f);
    for (i = 0; i < count; i++) {
        free(steps[i]);
    }
}


/* ---- Big buffers ---- */

static void
test_big_lines(void)
{
    enum { LINES = 300000, EDITS = UNDO_DEFAULT_STEPS + 2500 };
    struct fixture f;
    char *text = malloc(LINES * 12 + 1);
    size_t used = 0;
    size_t i;
    size_t length = 0;
    char *snapshot = NULL;
    size_t snapshot_length = 0;
    char *whole;
    size_t line;
    size_t offset;

    CHECK(text != NULL);
    for (i = 0; i < LINES; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    setup(&f, "");
    CHECK(buffer_load_bytes(f.buffer, text, used) == 0);
    undo_set_merge(f.undo, 0);
    for (i = 0; i < EDITS; i++) {
        if (i == 2500) {
            snapshot = buffer_to_bytes(f.buffer, &snapshot_length);
        }
        CHECK(buffer_insert(f.buffer, (i * 7919) % LINES, 0, "+", 1) == 0);
        undo_boundary(f.undo);
    }
    CHECK(undo_undo_count(f.undo) == UNDO_DEFAULT_STEPS);
    while (undo_undo(f.undo, &line, &offset) == 0) {
    }
    whole = buffer_to_bytes(f.buffer, &length);
    CHECK(snapshot != NULL && whole != NULL && length == snapshot_length &&
          memcmp(whole, snapshot, length) == 0);
    free(whole);
    free(snapshot);

    /* A deletion of many lines in one step, and then redo. */
    CHECK(buffer_delete_lines(f.buffer, 10, 200000) == 0);
    undo_boundary(f.undo);
    CHECK(buffer_line_count(f.buffer) == LINES - 200000);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(buffer_line_count(f.buffer) == LINES);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_line_count(f.buffer) == LINES - 200000);
    free(text);
    teardown(&f);
}


/* The documented size of a file is 16 MB: everything deleted in one step
 * comes back byte for byte, and the step stays although it is the limit. */
static void
test_sixteen_megabytes(void)
{
    enum { MEGABYTES = 16 * 1024 * 1024 };
    struct fixture f;
    char *text = malloc(MEGABYTES);
    char *whole;
    size_t used = 0;
    size_t length = 0;
    size_t i = 0;
    int pad = 0;
    size_t line;
    size_t offset;

    CHECK(text != NULL);
    while (used + 40 < MEGABYTES) {
        const char *end = (i % 3 == 0) ? "\n" : (i % 3 == 1) ? "\r\n" : "\r";

        used += conv_size(sprintf(text + used, "line %zu %*s%s", i, pad, "",
                                  end));
        pad = (pad + 1) % 20;
        i++;
    }
    memset(text + used, 'z', MEGABYTES - used);
    setup(&f, "");
    CHECK(buffer_load_bytes(f.buffer, text, MEGABYTES) == 0);
    CHECK(buffer_delete(f.buffer, 0, 0, buffer_line_count(f.buffer), 0) == 1);
    {
        size_t end_line;
        size_t end_offset;

        buffer_end_position(f.buffer, &end_line, &end_offset);
        CHECK(buffer_delete(f.buffer, 0, 0, end_line, end_offset) == 0);
    }
    undo_boundary(f.undo);
    CHECK(buffer_size(f.buffer) == 0);
    CHECK(undo_undo_count(f.undo) == 1);
    CHECK(undo_bytes(f.undo) == MEGABYTES);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    whole = buffer_to_bytes(f.buffer, &length);
    CHECK(whole != NULL && length == MEGABYTES &&
          memcmp(whole, text, MEGABYTES) == 0);
    free(whole);
    CHECK(buffer_modified(f.buffer) == 0);

    /* A line of 16 MB, edited, undone, redone. */
    memset(text, 'x', MEGABYTES);
    CHECK(buffer_load_bytes(f.buffer, text, MEGABYTES) == 0);
    insert_step(&f, 0, MEGABYTES / 2, "<>");
    insert_step(&f, 0, 0, "A\nB");
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    CHECK(undo_undo(f.undo, &line, &offset) == 0);
    whole = buffer_to_bytes(f.buffer, &length);
    CHECK(whole != NULL && length == MEGABYTES &&
          memcmp(whole, text, MEGABYTES) == 0);
    free(whole);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(undo_redo(f.undo, &line, &offset) == 0);
    CHECK(buffer_size(f.buffer) == MEGABYTES + 5);
    free(text);
    teardown(&f);
}


int
main(void)
{
    uint32_t seed;

    test_basic();
    test_multi_line_places();
    test_one_step_many_changes();
    test_empty_boundaries();
    test_typing_groups();
    test_typing_breaks();
    test_typing_run_redo();
    test_modified_flag();
    test_reset();
    test_line_ends();
    test_ambiguous_ends();
    test_delete_runs();
    test_limits();
    test_default_limits();
    test_big_lines();
    test_sixteen_megabytes();
    for (seed = 1; seed <= 16; seed++) {
        run_model(seed, 3000);
        run_typing_model(seed, 1500);
    }
    if (failures != 0) {
        printf("test_undo: %d checks failed\n", failures);

        return 1;
    }
    printf("test_undo: all checks passed\n");

    return 0;
}
