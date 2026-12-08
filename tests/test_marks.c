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
 * Unit test of the mark: the four kinds with their ends and the block they
 * make (with tabs, UTF-8 and virtual space), the anchor which follows edits
 * made before it, at it, inside it and after it, a comparison with a model
 * which keeps the anchor as a number of bytes after random edits (several
 * seeds), and big buffers.  The test does not depend on the time.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "marks.h"
#include "conv.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fixture {
    struct buffer *buffer;
    struct marks marks;
};


static void
setup(struct fixture *fixture, const char *text)
{
    fixture->buffer = buffer_new();
    CHECK(fixture->buffer != NULL);
    marks_init(&fixture->marks, fixture->buffer);
    buffer_set_observer(fixture->buffer, marks_observe, &fixture->marks);
    CHECK(buffer_load_bytes(fixture->buffer, text, strlen(text)) == 0);
}


static void
teardown(struct fixture *fixture)
{
    buffer_set_observer(fixture->buffer, NULL, NULL);
    buffer_free(fixture->buffer);
}


/* The anchor is at the line and the column. */
static int
anchor_is(const struct fixture *fixture, size_t line, size_t column)
{
    size_t got_line = 99999;
    size_t got_column = 99999;

    return marks_anchor(&fixture->marks, &got_line, &got_column) == 0 &&
        got_line == line && got_column == column;
}


/* The range of the mark with the cursor at the place. */
static int
range_is(const struct fixture *fixture, size_t cursor_line,
         size_t cursor_column, size_t first_line, size_t first_column,
         size_t last_line, size_t last_column)
{
    struct mark_range range;

    return marks_range(&fixture->marks, cursor_line, cursor_column,
                       &range) == 0 &&
        range.kind == fixture->marks.kind &&
        range.first_line == first_line &&
        range.first_column == first_column &&
        range.last_line == last_line && range.last_column == last_column;
}


/* The block of an inclusive or non-inclusive mark. */
static int
text_block_is(const struct fixture *fixture, size_t cursor_line,
              size_t cursor_column, size_t line, size_t offset,
              size_t end_line, size_t end_offset)
{
    struct mark_block block;

    return marks_block(&fixture->marks, cursor_line, cursor_column,
                       &block) == 0 &&
        block.empty == 0 && block.line == line && block.offset == offset &&
        block.end_line == end_line && block.end_offset == end_offset;
}


static int
block_is_empty(const struct fixture *fixture, size_t cursor_line,
               size_t cursor_column)
{
    struct mark_block block;

    return marks_block(&fixture->marks, cursor_line, cursor_column,
                       &block) == 0 && block.empty != 0;
}


static void
test_basics(void)
{
    struct fixture f;
    size_t line = 5;
    size_t column = 6;
    struct mark_range range;
    struct mark_block block;

    setup(&f, "abc\ndef\n");
    CHECK(marks_kind(&f.marks) == MARK_NONE);
    CHECK(marks_anchor(&f.marks, &line, &column) != 0);
    CHECK(line == 5 && column == 6);
    CHECK(marks_swap(&f.marks, &line, &column) != 0);
    CHECK(line == 5 && column == 6);
    CHECK(marks_range(&f.marks, 0, 0, &range) != 0);
    CHECK(marks_block(&f.marks, 0, 0, &block) != 0);
    CHECK(marks_set_kind(&f.marks, MARK_LINE) != 0);

    /* The numbers of the kinds are those of the original. */
    CHECK(MARK_INCLUSIVE == 1 && MARK_COLUMN == 2 && MARK_LINE == 3 &&
          MARK_NONINCLUSIVE == 4 && MARK_NONE == 0);
    CHECK(marks_kind_valid(0) == 0 && marks_kind_valid(5) == 0 &&
          marks_kind_valid(-1) == 0);
    CHECK(marks_kind_valid(1) != 0 && marks_kind_valid(4) != 0);

    /* A kind which is not one is refused and nothing is marked. */
    CHECK(marks_drop(&f.marks, MARK_NONE, 0, 0) != 0);
    CHECK(marks_kind(&f.marks) == MARK_NONE);

    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 2) == 0);
    CHECK(marks_kind(&f.marks) == MARK_INCLUSIVE);
    CHECK(anchor_is(&f, 1, 2));

    /* A second mark replaces the first. */
    CHECK(marks_drop(&f.marks, MARK_LINE, 0, 1) == 0);
    CHECK(marks_kind(&f.marks) == MARK_LINE);
    CHECK(anchor_is(&f, 0, 1));

    CHECK(marks_set_kind(&f.marks, MARK_COLUMN) == 0);
    CHECK(marks_kind(&f.marks) == MARK_COLUMN);
    CHECK(anchor_is(&f, 0, 1));
    CHECK(marks_set_kind(&f.marks, MARK_NONE) != 0);
    CHECK(marks_kind(&f.marks) == MARK_COLUMN);

    marks_raise(&f.marks);
    CHECK(marks_kind(&f.marks) == MARK_NONE);
    CHECK(marks_anchor(&f.marks, &line, &column) != 0);
    marks_raise(&f.marks);
    CHECK(marks_kind(&f.marks) == MARK_NONE);
    teardown(&f);
}


static void
test_swap(void)
{
    struct fixture f;
    size_t line = 1;
    size_t column = 3;

    setup(&f, "abcdef\nghijkl\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 2) == 0);
    CHECK(marks_swap(&f.marks, &line, &column) == 0);
    CHECK(line == 0 && column == 2);
    CHECK(anchor_is(&f, 1, 3));
    CHECK(marks_swap(&f.marks, &line, &column) == 0);
    CHECK(line == 1 && column == 3);
    CHECK(anchor_is(&f, 0, 2));
    CHECK(marks_kind(&f.marks) == MARK_INCLUSIVE);

    /* The cursor in virtual space and on the line after the last. */
    line = 2;
    column = 7;
    CHECK(marks_swap(&f.marks, &line, &column) == 0);
    CHECK(anchor_is(&f, 2, 7));
    teardown(&f);
}


/* An inclusive mark: the character under the last end is marked. */
static void
test_inclusive(void)
{
    struct fixture f;

    setup(&f, "alpha\nbravo charlie\ndelta\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 1) == 0);

    /* On one line, the cursor after and before the anchor. */
    CHECK(range_is(&f, 0, 3, 0, 1, 0, 3));
    CHECK(text_block_is(&f, 0, 3, 0, 1, 0, 4));
    CHECK(range_is(&f, 0, 0, 0, 0, 0, 1));
    CHECK(text_block_is(&f, 0, 0, 0, 0, 0, 2));

    /* The cursor at the anchor: one character. */
    CHECK(text_block_is(&f, 0, 1, 0, 1, 0, 2));

    /* The end of the line is a character: the line end is marked. */
    CHECK(text_block_is(&f, 0, 5, 0, 1, 1, 0));
    CHECK(text_block_is(&f, 0, 9, 0, 1, 1, 0));
    CHECK(range_is(&f, 0, 9, 0, 1, 0, 9));

    /* Over lines. */
    CHECK(text_block_is(&f, 1, 4, 0, 1, 1, 5));
    CHECK(range_is(&f, 1, 4, 0, 1, 1, 4));
    CHECK(text_block_is(&f, 2, 0, 0, 1, 2, 1));

    /* The anchor after the cursor, on a later line. */
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 2, 3) == 0);
    CHECK(range_is(&f, 0, 2, 0, 2, 2, 3));
    CHECK(text_block_is(&f, 0, 2, 0, 2, 2, 4));
    CHECK(text_block_is(&f, 2, 3, 2, 3, 2, 4));

    /* The cursor on the line after the last: it has no character. */
    CHECK(text_block_is(&f, 3, 0, 2, 3, 3, 0));
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 3, 0) == 0);
    CHECK(block_is_empty(&f, 3, 0));
    CHECK(text_block_is(&f, 2, 4, 2, 4, 3, 0));
    teardown(&f);

    /* A last line with no end: the block ends at the end of the text. */
    setup(&f, "ab\ncd");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 1) == 0);
    CHECK(text_block_is(&f, 1, 5, 0, 1, 1, 2));
    CHECK(text_block_is(&f, 1, 1, 0, 1, 1, 2));
    CHECK(text_block_is(&f, 1, 0, 0, 1, 1, 1));
    teardown(&f);

    /* An empty buffer. */
    setup(&f, "");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 0) == 0);
    CHECK(block_is_empty(&f, 0, 0));
    CHECK(anchor_is(&f, 0, 0));
    teardown(&f);
}


static void
test_noninclusive(void)
{
    struct fixture f;

    setup(&f, "alpha\nbravo charlie\ndelta\n");
    CHECK(marks_drop(&f.marks, MARK_NONINCLUSIVE, 0, 1) == 0);
    CHECK(text_block_is(&f, 0, 3, 0, 1, 0, 3));
    CHECK(text_block_is(&f, 0, 5, 0, 1, 0, 5));
    CHECK(text_block_is(&f, 0, 8, 0, 1, 0, 5));
    CHECK(text_block_is(&f, 1, 0, 0, 1, 1, 0));
    CHECK(text_block_is(&f, 1, 5, 0, 1, 1, 5));

    /* The same place: nothing is marked. */
    CHECK(block_is_empty(&f, 0, 1));
    CHECK(range_is(&f, 0, 1, 0, 1, 0, 1));

    /* The cursor before the anchor: the character at the anchor stays out. */
    CHECK(text_block_is(&f, 0, 0, 0, 0, 0, 1));
    CHECK(range_is(&f, 0, 0, 0, 0, 0, 1));

    /* Both in virtual space at the end of a line: nothing. */
    CHECK(marks_drop(&f.marks, MARK_NONINCLUSIVE, 0, 7) == 0);
    CHECK(block_is_empty(&f, 0, 9));
    CHECK(block_is_empty(&f, 0, 5));
    CHECK(text_block_is(&f, 1, 2, 0, 5, 1, 2));

    /* The line after the last. */
    CHECK(marks_drop(&f.marks, MARK_NONINCLUSIVE, 2, 2) == 0);
    CHECK(text_block_is(&f, 3, 0, 2, 2, 3, 0));
    CHECK(text_block_is(&f, 3, 4, 2, 2, 3, 0));
    teardown(&f);
}


static void
test_line_kind(void)
{
    struct fixture f;
    struct mark_block block;

    setup(&f, "one\ntwo\nthree\nfour\n");
    CHECK(marks_drop(&f.marks, MARK_LINE, 1, 2) == 0);
    CHECK(marks_block(&f.marks, 2, 0, &block) == 0);
    CHECK(block.kind == MARK_LINE && block.empty == 0 && block.line == 1 &&
          block.end_line == 2);
    CHECK(range_is(&f, 2, 0, 1, 2, 2, 0));
    CHECK(marks_block(&f.marks, 0, 9, &block) == 0);
    CHECK(block.line == 0 && block.end_line == 1);
    CHECK(range_is(&f, 0, 9, 0, 9, 1, 2));

    /* One line: the cursor on the line of the anchor. */
    CHECK(marks_block(&f.marks, 1, 0, &block) == 0);
    CHECK(block.line == 1 && block.end_line == 1);

    /* The line after the last is not a line. */
    CHECK(marks_block(&f.marks, 4, 0, &block) == 0);
    CHECK(block.empty == 0 && block.line == 1 && block.end_line == 3);
    CHECK(marks_drop(&f.marks, MARK_LINE, 4, 0) == 0);
    CHECK(block_is_empty(&f, 4, 0));
    CHECK(marks_block(&f.marks, 3, 1, &block) == 0);
    CHECK(block.empty == 0 && block.line == 3 && block.end_line == 3);
    CHECK(marks_block(&f.marks, 2, 1, &block) == 0);
    CHECK(block.line == 2 && block.end_line == 3);
    teardown(&f);

    /* Without an end at the last line. */
    setup(&f, "one\ntwo");
    CHECK(marks_drop(&f.marks, MARK_LINE, 0, 0) == 0);
    CHECK(marks_block(&f.marks, 1, 9, &block) == 0);
    CHECK(block.line == 0 && block.end_line == 1 && block.empty == 0);
    teardown(&f);
}


static void
test_column_kind(void)
{
    struct fixture f;
    struct mark_block block;

    setup(&f, "alpha\nbravo charlie\ndelta\n");
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 3) == 0);
    CHECK(marks_block(&f.marks, 2, 1, &block) == 0);
    CHECK(block.kind == MARK_COLUMN && block.empty == 0);
    CHECK(block.line == 0 && block.end_line == 2);
    CHECK(block.first_column == 1 && block.last_column == 3);
    CHECK(range_is(&f, 2, 1, 0, 1, 2, 3));

    /* The ends in the other order. */
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 2, 1) == 0);
    CHECK(marks_block(&f.marks, 0, 3, &block) == 0);
    CHECK(block.line == 0 && block.end_line == 2);
    CHECK(block.first_column == 1 && block.last_column == 3);
    CHECK(range_is(&f, 0, 3, 0, 1, 2, 3));

    /* A single column, and columns in virtual space. */
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 1, 12) == 0);
    CHECK(marks_block(&f.marks, 1, 12, &block) == 0);
    CHECK(block.first_column == 12 && block.last_column == 12);
    CHECK(marks_block(&f.marks, 0, 20, &block) == 0);
    CHECK(block.line == 0 && block.end_line == 1);
    CHECK(block.first_column == 12 && block.last_column == 20);

    /* Lines which are not there: only the lines the buffer has. */
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 2, 0) == 0);
    CHECK(marks_block(&f.marks, 3, 4, &block) == 0);
    CHECK(block.empty == 0 && block.line == 2 && block.end_line == 2);
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 3, 0) == 0);
    CHECK(block_is_empty(&f, 3, 5));
    teardown(&f);
}


/* The anchor inside a tab and in virtual space keeps its column. */
static void
test_tabs_and_virtual_space(void)
{
    struct fixture f;
    struct mark_block block;

    setup(&f, "ab\tx\n\tyz\n");

    /* The tab of the first line covers the columns 2 to 7. */
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 4) == 0);
    CHECK(anchor_is(&f, 0, 4));
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 2) == 0);
    CHECK(anchor_is(&f, 0, 2));
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 7) == 0);
    CHECK(anchor_is(&f, 0, 7));
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 8) == 0);
    CHECK(anchor_is(&f, 0, 8));
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 30) == 0);
    CHECK(anchor_is(&f, 0, 30));

    /* An inclusive mark which ends inside a tab includes the whole tab, and
     * one which starts inside it starts at the tab. */
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 0) == 0);
    CHECK(text_block_is(&f, 0, 5, 0, 0, 0, 3));
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 5) == 0);
    CHECK(text_block_is(&f, 0, 8, 0, 2, 0, 4));
    CHECK(text_block_is(&f, 0, 6, 0, 2, 0, 3));

    /* A non-inclusive mark which ends inside a tab leaves the tab out. */
    CHECK(marks_drop(&f.marks, MARK_NONINCLUSIVE, 0, 0) == 0);
    CHECK(text_block_is(&f, 0, 5, 0, 0, 0, 2));
    CHECK(text_block_is(&f, 0, 8, 0, 0, 0, 3));

    /* A column block: the columns are kept as they are. */
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 4) == 0);
    CHECK(marks_block(&f.marks, 1, 5, &block) == 0);
    CHECK(block.first_column == 4 && block.last_column == 5);
    teardown(&f);

    /* The character of four bytes is wide: it covers the columns 7 and 8. */
    setup(&f, "h\xc3\xa9llo \xe2\x82\xac\xf0\x9f\x98\x80z\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 1) == 0);
    CHECK(text_block_is(&f, 0, 1, 0, 1, 0, 3));
    CHECK(text_block_is(&f, 0, 6, 0, 1, 0, 10));
    CHECK(text_block_is(&f, 0, 7, 0, 1, 0, 14));
    CHECK(marks_drop(&f.marks, MARK_NONINCLUSIVE, 0, 7) == 0);
    CHECK(text_block_is(&f, 0, 9, 0, 10, 0, 14));
    teardown(&f);
}


/* ---- The anchor follows the edits ---- */

static void
test_follow_insertions(void)
{
    struct fixture f;

    /* On the line of the anchor. */
    setup(&f, "abcdef\nghijkl\nmnop\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 3) == 0);
    CHECK(buffer_insert(f.buffer, 1, 1, "XY", 2) == 0);
    CHECK(anchor_is(&f, 1, 5));
    CHECK(buffer_insert(f.buffer, 1, 6, "Z", 1) == 0);
    CHECK(anchor_is(&f, 1, 5));

    /* Text inserted exactly at the anchor goes after it. */
    CHECK(buffer_insert(f.buffer, 1, 5, "QQ", 2) == 0);
    CHECK(anchor_is(&f, 1, 5));

    /* After the anchor: nothing moves. */
    CHECK(buffer_insert(f.buffer, 1, 9, "!", 1) == 0);
    CHECK(anchor_is(&f, 1, 5));

    /* On the lines before and after. */
    CHECK(buffer_insert(f.buffer, 0, 0, "123", 3) == 0);
    CHECK(anchor_is(&f, 1, 5));
    CHECK(buffer_insert(f.buffer, 2, 0, "123", 3) == 0);
    CHECK(anchor_is(&f, 1, 5));

    /* Lines inserted before. */
    CHECK(buffer_insert_lines(f.buffer, 0, "new1\nnew2\n", 10) == 0);
    CHECK(anchor_is(&f, 3, 5));
    CHECK(buffer_insert_lines(f.buffer, 4, "x\n", 2) == 0);
    CHECK(anchor_is(&f, 3, 5));
    teardown(&f);

    /* A line end typed before the anchor on its line: the anchor goes to the
     * new line, and its column is counted from the new start. */
    setup(&f, "abcdef\nghijkl\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 4) == 0);
    CHECK(buffer_split_line(f.buffer, 0, 2) == 0);
    CHECK(anchor_is(&f, 1, 2));
    CHECK(buffer_insert(f.buffer, 0, 1, "a\nb\nc", 5) == 0);
    CHECK(anchor_is(&f, 3, 2));

    /* A split exactly at the anchor leaves the anchor at the end of the first
     * part, where the cursor was. */
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 3, 1) == 0);
    CHECK(buffer_split_line(f.buffer, 3, 1) == 0);
    CHECK(anchor_is(&f, 3, 1));
    teardown(&f);

    /* A text with line ends inserted before the anchor on its line. */
    setup(&f, "abcdef\n");
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 5) == 0);
    CHECK(buffer_insert(f.buffer, 0, 2, "x\r\nyy\rzzz", 9) == 0);
    CHECK(anchor_is(&f, 2, 3 + 3));
    teardown(&f);

    /* Text added at the end of the text, on the line after the last. */
    setup(&f, "abc\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 0) == 0);
    CHECK(buffer_insert(f.buffer, 1, 0, "new\nlines\n", 10) == 0);
    CHECK(anchor_is(&f, 1, 0));
    CHECK(buffer_insert_lines(f.buffer, 0, "top\n", 4) == 0);
    CHECK(anchor_is(&f, 2, 0));
    teardown(&f);
}


static void
test_follow_deletions(void)
{
    struct fixture f;

    setup(&f, "abcdef\nghijkl\nmnopqr\nstuvwx\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 2, 3) == 0);

    /* Before the anchor on its line. */
    CHECK(buffer_delete(f.buffer, 2, 0, 2, 2) == 0);
    CHECK(anchor_is(&f, 2, 1));

    /* After it. */
    CHECK(buffer_delete(f.buffer, 2, 3, 2, 4) == 0);
    CHECK(anchor_is(&f, 2, 1));

    /* Whole lines before it, and after it. */
    CHECK(buffer_delete_lines(f.buffer, 0, 2) == 0);
    CHECK(anchor_is(&f, 0, 1));
    CHECK(buffer_delete_lines(f.buffer, 1, 1) == 0);
    CHECK(anchor_is(&f, 0, 1));

    /* A join of the lines before it moves it up. */
    CHECK(buffer_insert_lines(f.buffer, 0, "p\nq\nr\n", 6) == 0);
    CHECK(anchor_is(&f, 3, 1));
    CHECK(buffer_join_lines(f.buffer, 0) == 0);
    CHECK(anchor_is(&f, 2, 1));
    CHECK(buffer_join_lines(f.buffer, 1) == 0);
    CHECK(anchor_is(&f, 1, 2));

    /* A join of its own line with the one before it: the column grows by the
     * length of the text before. */
    CHECK(buffer_join_lines(f.buffer, 0) == 0);
    CHECK(anchor_is(&f, 0, 2 + 2));
    teardown(&f);

    /* A deletion which covers the anchor puts it at the start. */
    setup(&f, "abcdef\nghijkl\nmnopqr\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 3) == 0);
    CHECK(buffer_delete(f.buffer, 0, 4, 2, 2) == 0);
    CHECK(anchor_is(&f, 0, 4));
    teardown(&f);

    /* A deletion which ends at the anchor: the anchor is at the start, on the
     * text which was after the deletion. */
    setup(&f, "abcdef\nghijkl\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 3) == 0);
    CHECK(buffer_delete(f.buffer, 0, 2, 1, 3) == 0);
    CHECK(anchor_is(&f, 0, 2));
    teardown(&f);

    /* A deletion which starts at the anchor leaves it. */
    setup(&f, "abcdef\nghijkl\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 3) == 0);
    CHECK(buffer_delete(f.buffer, 0, 3, 1, 3) == 0);
    CHECK(anchor_is(&f, 0, 3));
    teardown(&f);

    /* The line of the anchor goes away. */
    setup(&f, "one\ntwo\nthree\nfour\n");
    CHECK(marks_drop(&f.marks, MARK_LINE, 2, 4) == 0);
    CHECK(buffer_delete_lines(f.buffer, 1, 2) == 0);
    CHECK(anchor_is(&f, 1, 0));
    CHECK(buffer_delete_lines(f.buffer, 1, 1) == 0);
    CHECK(anchor_is(&f, 1, 0));
    CHECK(buffer_delete_lines(f.buffer, 0, 1) == 0);
    CHECK(anchor_is(&f, 0, 0));
    CHECK(buffer_line_count(f.buffer) == 0);
    teardown(&f);

    /* Replacing the text of a line: the anchor goes to the start of it. */
    setup(&f, "one\ntwo\nthree\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 2) == 0);
    CHECK(buffer_replace_line(f.buffer, 1, "TWO and more", 12) == 0);
    CHECK(anchor_is(&f, 1, 0));
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 2, 5) == 0);
    CHECK(buffer_replace_line(f.buffer, 2, "x", 1) == 0);
    CHECK(anchor_is(&f, 2, 0));
    teardown(&f);
}


/* An anchor in virtual space, on the line after the last, and inside a tab
 * when the text around it changes. */
static void
test_follow_special_places(void)
{
    struct fixture f;

    /* Virtual space: the extra columns stay while the line end is there. */
    setup(&f, "ab\ncd\n");
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 6) == 0);
    CHECK(anchor_is(&f, 0, 6));
    CHECK(buffer_insert(f.buffer, 0, 0, "xyz", 3) == 0);
    CHECK(anchor_is(&f, 0, 9));
    CHECK(buffer_delete(f.buffer, 0, 0, 0, 2) == 0);
    CHECK(anchor_is(&f, 0, 7));

    /* Text added at the end of the line, where the anchor is: the anchor
     * stays before it and stands at its start. */
    CHECK(buffer_insert(f.buffer, 0, 3, "WW", 2) == 0);
    CHECK(anchor_is(&f, 0, 3));
    teardown(&f);

    /* A tab: the anchor inside it keeps its place in the tab. */
    setup(&f, "ab\tx\n");
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 4) == 0);
    CHECK(buffer_insert(f.buffer, 0, 1, "Z", 1) == 0);
    CHECK(anchor_is(&f, 0, 5));

    /* The tab gets narrower: the anchor stays inside it. */
    CHECK(buffer_insert(f.buffer, 0, 1, "12345", 5) == 0);
    CHECK(anchor_is(&f, 0, 10));
    CHECK(buffer_insert(f.buffer, 0, 1, "1", 1) == 0);
    CHECK(anchor_is(&f, 0, 11));
    teardown(&f);

    /* A tab which becomes one column wide: the anchor is at its start. */
    setup(&f, "a\tb\n");
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 5) == 0);
    CHECK(buffer_insert(f.buffer, 0, 0, "123456", 6) == 0);
    CHECK(anchor_is(&f, 0, 7));
    teardown(&f);

    /* The anchor inside a tab, and the tab is deleted: at the start. */
    setup(&f, "ab\tx\n");
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 0, 4) == 0);
    CHECK(buffer_delete(f.buffer, 0, 2, 0, 3) == 0);
    CHECK(anchor_is(&f, 0, 2));
    teardown(&f);

    /* The line after the last. */
    setup(&f, "one\ntwo\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 2, 5) == 0);
    CHECK(anchor_is(&f, 2, 5));
    CHECK(buffer_insert_lines(f.buffer, 0, "zero\n", 5) == 0);
    CHECK(anchor_is(&f, 3, 5));

    /* The last line loses its end: the line after it is gone, and the anchor
     * goes to the end of the text. */
    CHECK(buffer_delete(f.buffer, 2, 3, 3, 0) == 0);
    CHECK(anchor_is(&f, 2, 3));
    teardown(&f);

    /* Everything is deleted. */
    setup(&f, "one\ntwo\nthree\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 1, 2) == 0);
    CHECK(buffer_delete(f.buffer, 0, 0, 3, 0) == 0);
    CHECK(anchor_is(&f, 0, 0));
    CHECK(buffer_insert(f.buffer, 0, 0, "new\n", 4) == 0);
    CHECK(anchor_is(&f, 0, 0));
    teardown(&f);
}


static void
test_reset_removes_the_mark(void)
{
    struct fixture f;

    setup(&f, "abc\n");
    CHECK(marks_drop(&f.marks, MARK_LINE, 0, 1) == 0);
    CHECK(buffer_load_bytes(f.buffer, "xyz\n", 4) == 0);
    CHECK(marks_kind(&f.marks) == MARK_NONE);
    CHECK(marks_drop(&f.marks, MARK_LINE, 0, 1) == 0);
    CHECK(buffer_insert(f.buffer, 0, 0, "q", 1) == 0);
    CHECK(marks_kind(&f.marks) == MARK_LINE);
    teardown(&f);
}


/* Changes while there is no mark do nothing to a mark dropped later. */
static void
test_no_mark_no_effect(void)
{
    struct fixture f;

    setup(&f, "abc\ndef\n");
    CHECK(buffer_insert(f.buffer, 0, 1, "xyz", 3) == 0);
    CHECK(buffer_delete(f.buffer, 1, 0, 1, 1) == 0);
    CHECK(marks_kind(&f.marks) == MARK_NONE);
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 2) == 0);
    CHECK(anchor_is(&f, 0, 2));
    teardown(&f);
}


/* ---- A comparison with a model after random edits ---- */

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
    const char *text;

    *line = random_below(state, buffer_cursor_lines(buffer));
    *offset = 0;
    text = buffer_line_text(buffer, *line, &length);
    if (text != NULL) {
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


static char last_edit[200];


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
    last_edit[0] = '\0';
    switch (random_below(state, 9)) {
    case 0:
    case 1:
        snprintf(last_edit, sizeof last_edit, "insert (%zu,%zu) %zu bytes",
                 line, offset, length);
        CHECK(buffer_insert(buffer, line, offset, bytes, length) == 0);
        break;
    case 2:
        snprintf(last_edit, sizeof last_edit, "delete (%zu,%zu)-(%zu,%zu)",
                 line, offset, end_line, end_offset);
        CHECK(buffer_delete(buffer, line, offset, end_line, end_offset) == 0);
        break;
    case 3:
        snprintf(last_edit, sizeof last_edit,
                 "replace (%zu,%zu)-(%zu,%zu) %zu bytes", line, offset,
                 end_line, end_offset, length);
        CHECK(buffer_replace(buffer, line, offset, end_line, end_offset,
                             bytes, length) == 0);
        break;
    case 4:
        snprintf(last_edit, sizeof last_edit, "split (%zu,%zu)", line,
                 offset);
        CHECK(buffer_split_line(buffer, line, offset) == 0);
        break;
    case 5:
        if (lines > 0) {
            size_t where = random_below(state, lines);

            snprintf(last_edit, sizeof last_edit, "join %zu", where);
            buffer_join_lines(buffer, where);
        }
        break;
    case 6:
        if (lines > 0) {
            size_t where = random_below(state, lines);

            snprintf(last_edit, sizeof last_edit, "replace_line %zu", where);
            CHECK(buffer_replace_line(buffer, where, bytes, length) == 0);
        }
        break;
    case 7:
        if (lines > 0) {
            size_t where = random_below(state, lines);
            size_t count = 1 + random_below(state, 3);

            snprintf(last_edit, sizeof last_edit, "delete_lines %zu %zu",
                     where, count);
            CHECK(buffer_delete_lines(buffer, where, count) == 0);
        }
        break;
    default: {
        size_t where = random_below(state, buffer_cursor_lines(buffer));

        snprintf(last_edit, sizeof last_edit, "insert_lines %zu %zu bytes",
                 where, length);
        CHECK(buffer_insert_lines(buffer, where, length > 0 ? bytes : "x",
                                  length > 0 ? length : 1) == 0);
        break;
    }
    }
}


/* The distance of a place from the start of the text, in bytes. */
static size_t
flat_of(const struct buffer *buffer, size_t line, size_t offset)
{
    size_t flat = 0;
    size_t i;

    for (i = 0; i < line && i < buffer_line_count(buffer); i++) {
        size_t length = 0;
        enum line_end end = buffer_line_end(buffer, i);

        buffer_line_text(buffer, i, &length);
        flat += length + (end == LINE_END_CRLF ? 2 :
                          end == LINE_END_NONE ? 0 : 1);
    }

    return flat + offset;
}


/*
 * The model: the anchor is a number of bytes from the start of the text.  An
 * insertion at or before it which starts before it moves it on by the length;
 * a deletion before it pulls it back; one which covers it puts it at the
 * start.  The model gets the same changes as the mark, from its own observer,
 * and uses only the lengths and the distances of the places.
 */
struct model {
    const struct buffer *buffer;
    int marked;
    size_t anchor;
};


static void
model_observe(void *context, const struct change *change)
{
    struct model *model = context;
    size_t start = flat_of(model->buffer, change->line, change->offset);

    if (change->kind == CHANGE_RESET) {
        model->marked = 0;

        return;
    }
    if (model->marked == 0) {
        return;
    }
    if (change->kind == CHANGE_INSERT) {
        if (model->anchor > start) {
            model->anchor += change->length;
        }
    } else if (model->anchor > start + change->length) {
        model->anchor -= change->length;
    } else if (model->anchor > start) {
        model->anchor = start;
    }
}


struct both {
    struct marks *marks;
    struct model *model;
};


static void
both_observe(void *context, const struct change *change)
{
    struct both *both = context;

    marks_observe(both->marks, change);
    model_observe(both->model, change);
}


static void
run_model(uint32_t seed, size_t steps)
{
    struct buffer *buffer = buffer_new();
    struct marks marks;
    struct model model;
    struct both both;
    uint32_t state = seed;
    size_t step;
    int before = failures;

    marks_init(&marks, buffer);
    model.buffer = buffer;
    model.marked = 0;
    model.anchor = 0;
    both.marks = &marks;
    both.model = &model;
    buffer_set_observer(buffer, both_observe, &both);
    CHECK(buffer_load_bytes(buffer, "start\nof\tthe text\n", 18) == 0);

    for (step = 0; step < steps; step++) {
        size_t choice = random_below(&state, 12);

        if (choice == 0) {
            size_t line;
            size_t offset;

            random_position(buffer, &state, &line, &offset);
            CHECK(marks_drop(&marks, MARK_INCLUSIVE, line,
                             buffer_column_of_offset(buffer, line, offset)) ==
                  0);
            model.marked = 1;
            model.anchor = flat_of(buffer, line, offset);
        } else if (choice == 1) {
            marks_raise(&marks);
            model.marked = 0;
        } else if (choice == 2 && random_below(&state, 40) == 0) {
            char text[8] = "r\nq\n";

            CHECK(buffer_load_bytes(buffer, text, 4) == 0);
        } else {
            random_edit(buffer, &state);
        }
        CHECK((marks_kind(&marks) != MARK_NONE) == (model.marked != 0));
        if (model.marked != 0 && marks_kind(&marks) != MARK_NONE) {
            CHECK(flat_of(buffer, marks.line, marks.offset) == model.anchor);
            CHECK(marks.line < buffer_cursor_lines(buffer));
        }
        if (failures != before) {
            printf("marks model failed: seed %" PRIu32 " step %zu after: "
                   "%s\n  mark line %zu offset %zu extra %zu, model flat "
                   "%zu, mark flat %zu\n", seed, step, last_edit, marks.line,
                   marks.offset, marks.extra, model.anchor,
                   flat_of(buffer, marks.line, marks.offset));
            break;
        }
    }
    buffer_set_observer(buffer, NULL, NULL);
    buffer_free(buffer);
}


/* ---- Big buffers ---- */

static void
test_big(void)
{
    enum { LINES = 300000, LONG_LINE = 16 * 1024 * 1024 };
    struct fixture f;
    char *text = malloc(LINES * 12 + 1);
    size_t used = 0;
    size_t i;
    size_t line;
    size_t column;

    CHECK(text != NULL);
    for (i = 0; i < LINES; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    setup(&f, "");
    CHECK(buffer_load_bytes(f.buffer, text, used) == 0);
    CHECK(marks_drop(&f.marks, MARK_COLUMN, 200000, 3) == 0);
    CHECK(buffer_insert_lines(f.buffer, 100, "inserted\n", 9) == 0);
    CHECK(anchor_is(&f, 200001, 3));
    CHECK(buffer_delete_lines(f.buffer, 1000, 10000) == 0);
    CHECK(anchor_is(&f, 190001, 3));
    for (i = 0; i < 2000; i++) {
        CHECK(buffer_insert(f.buffer, (i * 7919) % 100000, 0, "+", 1) == 0);
    }
    CHECK(anchor_is(&f, 190001, 3));
    for (i = 0; i < 2000; i++) {
        CHECK(buffer_insert(f.buffer, 190001, 0, "-", 1) == 0);
    }
    CHECK(anchor_is(&f, 190001, 3 + 2000));
    CHECK(buffer_delete(f.buffer, 0, 0, buffer_line_count(f.buffer), 0) == 0);
    CHECK(anchor_is(&f, 0, 0));
    free(text);

    /* A line of 16 MB with the mark far in it. */
    text = malloc(LONG_LINE);
    CHECK(text != NULL);
    memset(text, 'x', LONG_LINE);
    CHECK(buffer_load_bytes(f.buffer, text, LONG_LINE) == 0);
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, LONG_LINE / 2) == 0);
    CHECK(buffer_insert(f.buffer, 0, 0, "<<", 2) == 0);
    CHECK(anchor_is(&f, 0, LONG_LINE / 2 + 2));
    CHECK(buffer_split_line(f.buffer, 0, 10) == 0);
    CHECK(anchor_is(&f, 1, LONG_LINE / 2 + 2 - 10));
    CHECK(buffer_join_lines(f.buffer, 0) == 0);
    CHECK(anchor_is(&f, 0, LONG_LINE / 2 + 2));
    CHECK(marks_anchor(&f.marks, &line, &column) == 0);
    free(text);
    teardown(&f);
}


/* A mark takes a wide character whole, and a character with its combining
 * marks. */
static void
test_wide_and_combining(void)
{
    struct fixture f;

    setup(&f, "a\xe4\xb8\x96" "e\xcc\x81" "b\n");
    CHECK(marks_drop(&f.marks, MARK_INCLUSIVE, 0, 2) == 0);
    CHECK(anchor_is(&f, 0, 2));
    CHECK(text_block_is(&f, 0, 2, 0, 1, 0, 4));
    CHECK(text_block_is(&f, 0, 3, 0, 1, 0, 7));
    teardown(&f);
}


int
main(void)
{
    uint32_t seed;

    test_basics();
    test_swap();
    test_inclusive();
    test_noninclusive();
    test_line_kind();
    test_column_kind();
    test_tabs_and_virtual_space();
    test_follow_insertions();
    test_follow_deletions();
    test_follow_special_places();
    test_reset_removes_the_mark();
    test_no_mark_no_effect();
    test_big();
    test_wide_and_combining();
    for (seed = 1; seed <= 16; seed++) {
        run_model(seed, 4000);
    }
    if (failures != 0) {
        printf("test_marks: %d checks failed\n", failures);

        return 1;
    }
    printf("test_marks: all checks passed\n");

    return 0;
}
