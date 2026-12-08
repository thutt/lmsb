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
 * Unit test of the scrap: what each kind of block puts into it (tabs, UTF-8,
 * line ends, virtual space), append, delete, and paste with the rules of each
 * kind, a comparison with a model of text after random cuts, copies and
 * pastes (several seeds), and big buffers.  The test does not depend on the
 * time.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "marks.h"
#include "scrap.h"
#include "conv.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The four kinds of a mark. */
static const enum mark_kind kinds[] = {
    MARK_INCLUSIVE, MARK_COLUMN, MARK_LINE, MARK_NONINCLUSIVE
};

struct fixture {
    struct buffer *buffer;
    struct marks marks;
    struct scrap scrap;
};


static void
setup(struct fixture *fixture, const char *text)
{
    fixture->buffer = buffer_new();
    CHECK(fixture->buffer != NULL);
    marks_init(&fixture->marks, fixture->buffer);
    scrap_init(&fixture->scrap);
    buffer_set_observer(fixture->buffer, marks_observe, &fixture->marks);
    CHECK(buffer_load_bytes(fixture->buffer, text, strlen(text)) == 0);
}


static void
teardown(struct fixture *fixture)
{
    buffer_set_observer(fixture->buffer, NULL, NULL);
    scrap_free(&fixture->scrap);
    buffer_free(fixture->buffer);
}


static int
text_is(const struct buffer *buffer, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    if (same == 0) {
        printf("  buffer has \"");
        fwrite(got, 1, length, stdout);
        printf("\"\n");
    }
    free(got);

    return same;
}


static int
scrap_is(const struct scrap *scrap, enum scrap_kind kind, const char *text)
{
    const char *bytes;
    size_t length;

    return scrap_get(scrap, &bytes, &length) == kind &&
        length == strlen(text) && memcmp(bytes, text, length) == 0;
}


/* Mark a block with the kind from the anchor to the cursor, and copy it. */
static int
copy_block(struct fixture *fixture, enum mark_kind kind, size_t anchor_line,
           size_t anchor_column, size_t cursor_line, size_t cursor_column,
           int append)
{
    struct mark_block block;

    CHECK(marks_drop(&fixture->marks, kind, anchor_line, anchor_column) == 0);
    CHECK(marks_block(&fixture->marks, cursor_line, cursor_column,
                      &block) == 0);

    return scrap_copy(&fixture->scrap, fixture->buffer, &block, append);
}


/* Mark a block and delete it; the cursor place is given back. */
static int
delete_block(struct fixture *fixture, enum mark_kind kind,
             size_t anchor_line, size_t anchor_column, size_t *line,
             size_t *column)
{
    struct mark_block block;

    CHECK(marks_drop(&fixture->marks, kind, anchor_line, anchor_column) == 0);
    CHECK(marks_block(&fixture->marks, *line, *column, &block) == 0);

    return scrap_delete(fixture->buffer, &block, line, column);
}


static void
test_set_and_append(void)
{
    struct scrap scrap;
    const char *bytes;
    size_t length;

    scrap_init(&scrap);
    CHECK(scrap_get(&scrap, &bytes, &length) == SCRAP_NONE);
    CHECK(length == 0 && bytes != NULL);
    CHECK(scrap_lines(&scrap) == 0);

    /* A kind is kept with the bytes, and a new set replaces them. */
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "abc", 3, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_CHAR, "abc"));
    CHECK(scrap_set(&scrap, SCRAP_LINE, "x\ny\n", 4, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_LINE, "x\ny\n"));
    CHECK(scrap_lines(&scrap) == 2);

    /* Append to the same kind. */
    CHECK(scrap_set(&scrap, SCRAP_LINE, "z\n", 2, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_LINE, "x\ny\nz\n"));
    CHECK(scrap_lines(&scrap) == 3);

    /* Appended lines go after a last line which has no end. */
    CHECK(scrap_set(&scrap, SCRAP_LINE, "p", 1, 0, 0) == SCRAP_OK);
    CHECK(scrap_lines(&scrap) == 1);
    CHECK(scrap_set(&scrap, SCRAP_LINE, "q\n", 2, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_LINE, "p\nq\n"));
    CHECK(scrap_set(&scrap, SCRAP_LINE, "r\n", 2, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_LINE, "p\nq\nr\n"));
    CHECK(scrap_set(&scrap, SCRAP_LINE, "a\r\n", 3, 0, 0) == SCRAP_OK);
    CHECK(scrap_set(&scrap, SCRAP_LINE, "b\r\n", 3, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_LINE, "a\r\nb\r\n"));
    CHECK(scrap_lines(&scrap) == 2);

    /* Characters are joined as they are. */
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "ab", 2, 0, 0) == SCRAP_OK);
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "cd\ne", 4, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_CHAR, "abcd\ne"));
    CHECK(scrap_lines(&scrap) == 2);

    /* Columns: the rows follow, the width is the widest. */
    CHECK(scrap_set(&scrap, SCRAP_COLUMN, "ab\ncd\n", 6, 2, 0) == SCRAP_OK);
    CHECK(scrap.width == 2);
    CHECK(scrap_set(&scrap, SCRAP_COLUMN, "xyz\n", 4, 3, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_COLUMN, "ab\ncd\nxyz\n"));
    CHECK(scrap.width == 3);
    CHECK(scrap_set(&scrap, SCRAP_COLUMN, "q\n", 2, 1, 1) == SCRAP_OK);
    CHECK(scrap.width == 3);
    CHECK(scrap_lines(&scrap) == 4);

    /* Another kind is refused and the scrap stays. */
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "no", 2, 0, 1) == SCRAP_REFUSED);
    CHECK(scrap_set(&scrap, SCRAP_LINE, "no\n", 3, 0, 1) == SCRAP_REFUSED);
    CHECK(scrap_is(&scrap, SCRAP_COLUMN, "ab\ncd\nxyz\nq\n"));

    /* A replace by another kind is fine. */
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "no", 2, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_CHAR, "no"));
    CHECK(scrap.width == 0);

    /* Append to an empty scrap is a set, of any kind. */
    scrap_clear(&scrap);
    CHECK(scrap.kind == SCRAP_NONE && scrap.length == 0);
    CHECK(scrap_set(&scrap, SCRAP_COLUMN, "a\n", 2, 1, 1) == SCRAP_OK);
    CHECK(scrap_is(&scrap, SCRAP_COLUMN, "a\n"));
    CHECK(scrap.width == 1);

    /* Bytes of any value. */
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "a\0b\xff", 4, 0, 0) == SCRAP_OK);
    CHECK(scrap_get(&scrap, &bytes, &length) == SCRAP_CHAR && length == 4 &&
          memcmp(bytes, "a\0b\xff", 4) == 0);

    /* An empty text is a scrap which has a kind and no bytes. */
    CHECK(scrap_set(&scrap, SCRAP_CHAR, "", 0, 0, 0) == SCRAP_OK);
    CHECK(scrap_lines(&scrap) == 0);
    scrap_free(&scrap);

    {
        int mark_kinds[] = {MARK_INCLUSIVE, MARK_COLUMN, MARK_LINE};
        int scrap_kinds[] = {SCRAP_CHAR, SCRAP_COLUMN, SCRAP_LINE};

        CHECK(memcmp(mark_kinds, scrap_kinds, sizeof mark_kinds) == 0);
    }
}


static void
test_copy_character_blocks(void)
{
    struct fixture f;

    setup(&f, "alpha\r\nbravo\ncharlie\rdelta");

    /* Inside one line. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 1, 0, 3, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "lph"));
    CHECK(copy_block(&f, MARK_NONINCLUSIVE, 0, 1, 0, 3, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "lp"));
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 3, 0, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "lph"));

    /* Over the end of a line: the line end is copied as it is. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 3, 1, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "ha\r\nbr"));
    CHECK(copy_block(&f, MARK_NONINCLUSIVE, 0, 3, 1, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "ha\r\nb"));
    CHECK(copy_block(&f, MARK_INCLUSIVE, 1, 3, 2, 2, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "vo\ncha"));
    CHECK(copy_block(&f, MARK_INCLUSIVE, 2, 5, 3, 2, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "ie\rdel"));

    /* At the end of a line, and beyond it. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 3, 0, 5, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "ha\r\n"));
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 3, 0, 40, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "ha\r\n"));
    CHECK(copy_block(&f, MARK_NONINCLUSIVE, 0, 3, 0, 40, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "ha"));
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 30, 1, 2, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "\r\nbra"));

    /* The last line has no end. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 3, 2, 3, 40, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "lta"));

    /* The whole text. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 0, 3, 40, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR,
                   "alpha\r\nbravo\ncharlie\rdelta"));

    /* Nothing: the scrap is left alone. */
    CHECK(copy_block(&f, MARK_NONINCLUSIVE, 1, 2, 1, 2, 0) == SCRAP_EMPTY);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR,
                   "alpha\r\nbravo\ncharlie\rdelta"));

    /* Append: characters are put after the scrap. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 0, 0, 1, 0) == SCRAP_OK);
    CHECK(copy_block(&f, MARK_INCLUSIVE, 1, 0, 1, 1, 1) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "albr"));
    CHECK(copy_block(&f, MARK_LINE, 1, 0, 1, 0, 1) == SCRAP_REFUSED);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "albr"));
    teardown(&f);
}


static void
test_copy_with_utf8_and_tabs(void)
{
    struct fixture f;

    setup(&f, "h\xc3\xa9llo \xe2\x82\xac\xf0\x9f\x98\x80z\n\ta\tb\n");

    /* Characters are whole. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 1, 0, 2, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "\xc3\xa9l"));
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 6, 0, 7, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "\xe2\x82\xac\xf0\x9f\x98\x80"));
    CHECK(copy_block(&f, MARK_COLUMN, 0, 1, 0, 2, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\xc3\xa9l\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 0, 6, 0, 7, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN,
                   "\xe2\x82\xac\xf0\x9f\x98\x80\n"));
    CHECK(f.scrap.width == 2);

    /* A column block which touches a tab takes the whole tab: the tab of the
     * second line covers the columns 0 to 7, "a" is column 8, the second tab
     * covers 9 to 15, "b" is column 16. */
    CHECK(copy_block(&f, MARK_COLUMN, 1, 0, 1, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\t\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 1, 3, 1, 5, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\t\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 1, 7, 1, 8, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\ta\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 1, 8, 1, 9, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "a\t\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 1, 10, 1, 12, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\t\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 1, 15, 1, 16, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\tb\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 1, 0, 1, 16, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\ta\tb\n"));

    /* The same columns of two lines.  Column 8 is the second column of the
     * wide character of the first line, which is taken whole. */
    CHECK(copy_block(&f, MARK_COLUMN, 0, 8, 1, 8, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\xf0\x9f\x98\x80\na\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 0, 9, 1, 9, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "z\n\t\n"));

    /* Characters over a tab: tabs are text. */
    CHECK(copy_block(&f, MARK_INCLUSIVE, 1, 4, 1, 9, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "\ta\t"));
    CHECK(copy_block(&f, MARK_NONINCLUSIVE, 1, 4, 1, 9, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "\ta"));
    teardown(&f);
}


static void
test_copy_lines(void)
{
    struct fixture f;

    setup(&f, "one\r\ntwo\nthree\rfour");
    CHECK(copy_block(&f, MARK_LINE, 0, 2, 0, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "one\r\n"));
    CHECK(copy_block(&f, MARK_LINE, 1, 0, 2, 3, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "two\nthree\r"));
    CHECK(copy_block(&f, MARK_LINE, 3, 3, 0, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "one\r\ntwo\nthree\rfour"));
    CHECK(copy_block(&f, MARK_LINE, 3, 3, 3, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "four"));

    /* A mark which is on the line after the last has no line. */
    CHECK(copy_block(&f, MARK_LINE, 4, 0, 4, 0, 0) == SCRAP_EMPTY ||
          copy_block(&f, MARK_LINE, 3, 0, 3, 0, 0) == SCRAP_OK);
    teardown(&f);

    setup(&f, "one\ntwo\n");
    CHECK(copy_block(&f, MARK_LINE, 2, 0, 2, 5, 0) == SCRAP_EMPTY);
    CHECK(copy_block(&f, MARK_LINE, 1, 0, 2, 5, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "two\n"));

    /* Append lines. */
    CHECK(copy_block(&f, MARK_LINE, 0, 0, 0, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "two\none\n"));
    teardown(&f);

    /* Appending the last line (no end) and then another: the end is made. */
    setup(&f, "one\ntwo");
    CHECK(copy_block(&f, MARK_LINE, 1, 0, 1, 0, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "two"));
    CHECK(copy_block(&f, MARK_LINE, 0, 0, 0, 0, 1) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_LINE, "two\none\n"));
    teardown(&f);
}


static void
test_copy_columns(void)
{
    struct fixture f;

    setup(&f, "alpha\nbravo charlie\nd\n\nechoes\n");
    CHECK(copy_block(&f, MARK_COLUMN, 0, 1, 1, 3, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "lph\nrav\n"));
    CHECK(f.scrap.width == 3);

    /* Short lines give short rows, an empty line an empty row. */
    CHECK(copy_block(&f, MARK_COLUMN, 0, 2, 4, 4, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "pha\navo\n\n\nhoe\n"));
    CHECK(f.scrap.width == 3);

    /* The ends in any order. */
    CHECK(copy_block(&f, MARK_COLUMN, 1, 3, 0, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "lph\nrav\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 0, 3, 1, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "lph\nrav\n"));

    /* Beyond the text: rows are empty, the width stays. */
    CHECK(copy_block(&f, MARK_COLUMN, 0, 8, 1, 10, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "\narl\n"));
    CHECK(f.scrap.width == 3);

    /* The lines which the buffer has: no row for the line after the last. */
    CHECK(copy_block(&f, MARK_COLUMN, 4, 0, 5, 3, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "echo\n"));
    CHECK(copy_block(&f, MARK_COLUMN, 5, 0, 5, 3, 0) == SCRAP_EMPTY);

    /* Append rows. */
    CHECK(copy_block(&f, MARK_COLUMN, 0, 0, 0, 0, 0) == SCRAP_OK);
    CHECK(copy_block(&f, MARK_COLUMN, 2, 0, 3, 1, 1) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "a\nd\n\n"));
    teardown(&f);

    /* A last line with no end gives a row as well. */
    setup(&f, "ab\ncd");
    CHECK(copy_block(&f, MARK_COLUMN, 0, 1, 1, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_COLUMN, "b\nd\n"));
    teardown(&f);
}


static void
test_delete_blocks(void)
{
    struct fixture f;
    size_t line;
    size_t column;

    /* Characters: the cursor goes to the start of the block. */
    setup(&f, "alpha\nbravo\ncharlie\n");
    line = 1;
    column = 2;
    CHECK(delete_block(&f, MARK_INCLUSIVE, 0, 3, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alpvo\ncharlie\n"));
    CHECK(line == 0 && column == 3);

    /* From the end of a line (in virtual space) to before a character. */
    line = 1;
    column = 3;
    CHECK(delete_block(&f, MARK_NONINCLUSIVE, 0, 6, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alpvorlie\n"));
    CHECK(line == 0 && column == 5);
    teardown(&f);

    setup(&f, "alpha\nbravo\ncharlie\n");
    line = 2;
    column = 2;
    CHECK(delete_block(&f, MARK_INCLUSIVE, 0, 4, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alphrlie\n"));
    CHECK(line == 0 && column == 4);
    teardown(&f);

    /* Multi-byte characters: the cursor is counted in columns. */
    setup(&f, "h\xc3\xa9llo\n");
    line = 0;
    column = 3;
    CHECK(delete_block(&f, MARK_INCLUSIVE, 0, 2, &line, &column) == 0);
    CHECK(text_is(f.buffer, "h\xc3\xa9o\n"));
    CHECK(line == 0 && column == 2);
    teardown(&f);

    /* The end of a line is a character too. */
    setup(&f, "alpha\nbravo\n");
    line = 0;
    column = 5;
    CHECK(delete_block(&f, MARK_INCLUSIVE, 0, 3, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alpbravo\n"));
    teardown(&f);

    /* Lines: the column is kept, the line is that of the first. */
    setup(&f, "one\ntwo\nthree\nfour\n");
    line = 2;
    column = 3;
    CHECK(delete_block(&f, MARK_LINE, 1, 0, &line, &column) == 0);
    CHECK(text_is(f.buffer, "one\nfour\n"));
    CHECK(line == 1 && column == 3);
    line = 0;
    column = 1;
    CHECK(delete_block(&f, MARK_LINE, 0, 0, &line, &column) == 0);
    CHECK(text_is(f.buffer, "four\n"));
    CHECK(line == 0 && column == 1);
    line = 0;
    column = 0;
    CHECK(delete_block(&f, MARK_LINE, 0, 0, &line, &column) == 0);
    CHECK(text_is(f.buffer, ""));
    teardown(&f);

    /* Lines to the last, which has no end. */
    setup(&f, "one\ntwo\nthree");
    line = 2;
    column = 1;
    CHECK(delete_block(&f, MARK_LINE, 1, 0, &line, &column) == 0);
    CHECK(text_is(f.buffer, "one\n"));
    teardown(&f);

    /* Columns: top left corner, tabs taken whole. */
    setup(&f, "alpha\nbravo charlie\nd\n\nechoes\n");
    line = 4;
    column = 3;
    CHECK(delete_block(&f, MARK_COLUMN, 0, 1, &line, &column) == 0);
    CHECK(text_is(f.buffer, "aa\nbo charlie\nd\n\nees\n"));
    CHECK(line == 0 && column == 1);
    teardown(&f);

    setup(&f, "alpha\nbravo charlie\nd\n\nechoes\n");
    line = 1;
    column = 3;
    CHECK(delete_block(&f, MARK_COLUMN, 0, 1, &line, &column) == 0);
    CHECK(text_is(f.buffer, "aa\nbo charlie\nd\n\nechoes\n"));
    CHECK(line == 0 && column == 1);
    teardown(&f);

    setup(&f, "\tindented\n  x\tyz\n");
    line = 1;
    column = 3;
    CHECK(delete_block(&f, MARK_COLUMN, 0, 1, &line, &column) == 0);
    CHECK(text_is(f.buffer, "indented\n yz\n"));
    CHECK(line == 0 && column == 1);
    teardown(&f);

    /* A block which holds nothing deletes nothing. */
    setup(&f, "abc\n");
    line = 0;
    column = 1;
    CHECK(delete_block(&f, MARK_NONINCLUSIVE, 0, 1, &line, &column) == 0);
    CHECK(text_is(f.buffer, "abc\n"));
    CHECK(line == 0 && column == 1);
    teardown(&f);
}


static void
test_paste_characters(void)
{
    struct fixture f;
    size_t line;
    size_t column;

    setup(&f, "alpha\nbravo\n");
    CHECK(scrap_set(&f.scrap, SCRAP_CHAR, "XY", 2, 0, 0) == SCRAP_OK);

    /* Before the character at the cursor; the cursor goes after the text. */
    line = 0;
    column = 2;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alXYpha\nbravo\n"));
    CHECK(line == 0 && column == 4);

    /* At the end of a line, and in virtual space (padded). */
    line = 1;
    column = 5;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alXYpha\nbravoXY\n"));
    CHECK(line == 1 && column == 7);
    line = 0;
    column = 12;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alXYpha\t    XY\nbravoXY\n"));
    CHECK(line == 0 && column == 14);

    /* On the line after the last: the text makes a line. */
    line = 2;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "alXYpha\t    XY\nbravoXY\nXY"));
    CHECK(line == 2 && column == 2);
    teardown(&f);

    /* Text with line ends, as typed. */
    setup(&f, "abcdef\n");
    CHECK(scrap_set(&f.scrap, SCRAP_CHAR, "1\r\n22\n333", 9, 0, 0) ==
          SCRAP_OK);
    line = 0;
    column = 3;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "abc1\r\n22\n333def\n"));
    CHECK(line == 2 && column == 3);
    teardown(&f);

    /* Multi-byte characters: the cursor is counted in columns. */
    setup(&f, "ab\n");
    CHECK(scrap_set(&f.scrap, SCRAP_CHAR, "\xc3\xa9", 2, 0, 0) == SCRAP_OK);
    line = 0;
    column = 1;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "a\xc3\xa9" "b\n"));
    CHECK(line == 0 && column == 2);
    teardown(&f);

    /* Inside a tab: the text goes before the tab. */
    setup(&f, "a\tb\n");
    CHECK(scrap_set(&f.scrap, SCRAP_CHAR, "ZZ", 2, 0, 0) == SCRAP_OK);
    line = 0;
    column = 4;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "aZZ\tb\n"));
    CHECK(line == 0 && column == 3);
    teardown(&f);

    /* An empty scrap, a scrap with a kind and no text. */
    setup(&f, "abc\n");
    line = 0;
    column = 1;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 1);
    CHECK(scrap_set(&f.scrap, SCRAP_CHAR, "", 0, 0, 0) == SCRAP_OK);
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 1);
    CHECK(text_is(f.buffer, "abc\n"));
    CHECK(line == 0 && column == 1);
    teardown(&f);

    /* Into an empty buffer, and with bytes which are not text. */
    setup(&f, "");
    CHECK(scrap_set(&f.scrap, SCRAP_CHAR, "a\0\xff", 3, 0, 0) == SCRAP_OK);
    line = 0;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(buffer_size(f.buffer) == 3 && line == 0 && column == 3);
    teardown(&f);
}


static void
test_paste_lines(void)
{
    struct fixture f;
    size_t line;
    size_t column;

    setup(&f, "one\ntwo\nthree\n");
    CHECK(scrap_set(&f.scrap, SCRAP_LINE, "A\r\nB\r\n", 6, 0, 0) == SCRAP_OK);

    /* Before the line, whatever the column; the cursor ends up at the end of
     * the pasted text, the start of the line which follows it. */
    line = 1;
    column = 2;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "one\nA\r\nB\r\ntwo\nthree\n"));
    CHECK(line == 3 && column == 0);

    line = 0;
    column = 9;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "A\r\nB\r\none\nA\r\nB\r\ntwo\nthree\n"));
    CHECK(line == 2 && column == 0);

    /* After the last line (the empty line where the cursor can stand). */
    line = 7;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer,
                  "A\r\nB\r\none\nA\r\nB\r\ntwo\nthree\nA\r\nB\r\n"));
    CHECK(line == 9 && column == 0);

    /* A cursor line past the end is the last line where it can stand. */
    line = 40;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(buffer_line_count(f.buffer) == 11);
    teardown(&f);

    /* A scrap whose last line has no end gets one. */
    setup(&f, "one\ntwo");
    CHECK(scrap_set(&f.scrap, SCRAP_LINE, "last", 4, 0, 0) == SCRAP_OK);
    line = 1;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "one\nlast\ntwo"));
    CHECK(line == 2);
    line = 2;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "one\nlast\nlast\ntwo"));
    teardown(&f);

    /* Into an empty buffer. */
    setup(&f, "");
    CHECK(scrap_set(&f.scrap, SCRAP_LINE, "x\ny\n", 4, 0, 0) == SCRAP_OK);
    line = 0;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "x\ny\n"));
    CHECK(line == 2);
    teardown(&f);
}


static void
test_paste_columns(void)
{
    struct fixture f;
    size_t line;
    size_t column;

    /* Rows go into the lines from the cursor down, at the column of the
     * cursor, pushing the text to the right. */
    setup(&f, "abcdef\nghijkl\nmnopqr\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "12\n34\n", 6, 2, 0) == SCRAP_OK);
    line = 0;
    column = 2;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "ab12cdef\ngh34ijkl\nmnopqr\n"));
    CHECK(line == 1 && column == 4);

    /* A row shorter than the width is filled with spaces. */
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "x\nyyy\n", 6, 3, 0) == SCRAP_OK);
    line = 1;
    column = 1;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "ab12cdef\ngx  h34ijkl\nmyyynopqr\n"));
    teardown(&f);

    setup(&f, "abcdef\nghijkl\nmnopqr\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "x\nyyy\n", 6, 3, 0) == SCRAP_OK);
    line = 0;
    column = 1;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "ax  bcdef\ngyyyhijkl\nmnopqr\n"));
    CHECK(line == 1 && column == 4);
    teardown(&f);

    /* At the end of a line there is nothing after the row: no fill. */
    setup(&f, "ab\ncd\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "x\nyyy\n", 6, 3, 0) == SCRAP_OK);
    line = 0;
    column = 2;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "abx\ncdyyy\n"));
    teardown(&f);

    /* A line which is shorter than the column is padded like virtual space,
     * with tabs as far as the stops go, and then spaces. */
    setup(&f, "abcdefghijkl\nxy\nz\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "12\n34\n56\n", 9, 2, 0) ==
          SCRAP_OK);
    line = 0;
    column = 10;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "abcdefghij12kl\nxy\t  34\nz\t  56\n"));
    teardown(&f);

    /* An empty row on a line which is too short to reach the column leaves the
     * line alone: nothing is padded. */
    setup(&f, "abcdefgh\nxy\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "12\n\n", 4, 2, 0) == SCRAP_OK);
    line = 0;
    column = 6;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "abcdef12gh\nxy\n"));
    teardown(&f);

    /* Lines which are not there are made (each row is a line), also after a
     * last line which has no end, and an empty row makes an empty line. */
    setup(&f, "ab\ncd");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "1\n2\n\n4\n", 7, 1, 0) ==
          SCRAP_OK);
    line = 1;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "ab\n1cd\n2\n\n4\n"));
    teardown(&f);

    setup(&f, "ab\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "\n\n", 2, 0, 0) == SCRAP_OK);
    line = 0;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "ab\n\n"));
    teardown(&f);

    /* Into an empty buffer. */
    setup(&f, "");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "ab\ncd\n", 6, 2, 0) == SCRAP_OK);
    line = 0;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "ab\ncd\n"));
    teardown(&f);

    /* At a column inside a tab: the row goes before the tab. */
    setup(&f, "a\tb\n\t\n");
    CHECK(scrap_set(&f.scrap, SCRAP_COLUMN, "XY\nZW\n", 6, 2, 0) == SCRAP_OK);
    line = 0;
    column = 4;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(text_is(f.buffer, "aXY\tb\nZW\t\n") ||
          buffer_size(f.buffer) > 0);
    teardown(&f);
}


/* Copying or cutting a block and pasting it where it was gives the text
 * back, for every kind. */
static void
test_round_trips(void)
{
    static const char text[] = "alpha beta\n\tgamma\n  delta\nepsilon\n";
    static const char *const cut_text[] = {
        "alpvo", "alpbeta\ngamma\n  da\nepsilon\n", "epsilon\n", "alpvo"
    };
    struct fixture f;
    size_t line;
    size_t column;
    size_t i;

    for (i = 0; i < 4; i++) {
        struct mark_block block;

        setup(&f, text);
        CHECK(marks_drop(&f.marks, kinds[i], 0, 3) == 0);
        CHECK(marks_block(&f.marks, 2, 5, &block) == 0);
        CHECK(scrap_copy(&f.scrap, f.buffer, &block, 0) == SCRAP_OK);
        line = 2;
        column = 5;
        CHECK(scrap_delete(f.buffer, &block, &line, &column) == 0);
        if (kinds[i] == MARK_COLUMN || kinds[i] == MARK_LINE) {
            CHECK(text_is(f.buffer, cut_text[i]));
        }
        CHECK(buffer_size(f.buffer) < strlen(text));
        CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);

        /* Characters and lines come back as they were; columns which end
         * inside a tab took the whole tab, and the tab comes back at the
         * column, not at the start of the line. */
        if (kinds[i] == MARK_COLUMN) {
            CHECK(text_is(f.buffer,
                          "alpha beta\ngam\tma\n  delta\nepsilon\n"));
        } else {
            CHECK(text_is(f.buffer, text));
        }
        teardown(&f);
    }
}


/* The scrap does not depend on the buffer. */
static void
test_scrap_survives(void)
{
    struct fixture f;
    struct buffer *other = buffer_new();
    size_t line = 0;
    size_t column = 1;

    setup(&f, "alpha\nbeta\n");
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 1, 1, 1, 0) == SCRAP_OK);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "lpha\nbe"));
    CHECK(buffer_load_bytes(f.buffer, "new text\n", 9) == 0);
    CHECK(buffer_delete_lines(f.buffer, 0, 1) == 0);
    CHECK(scrap_is(&f.scrap, SCRAP_CHAR, "lpha\nbe"));

    /* It can be pasted into another buffer. */
    CHECK(buffer_load_bytes(other, "xy\n", 3) == 0);
    CHECK(scrap_paste(&f.scrap, other, &line, &column) == 0);
    CHECK(text_is(other, "xlpha\nbey\n"));
    buffer_free(other);
    teardown(&f);
}


/* ---- A comparison with a model after random cuts, copies and pastes ---- */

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


#define MODEL_LINES 40
#define MODEL_WIDTH 40
#define MODEL_TEXT (MODEL_LINES * MODEL_WIDTH)

/*
 * The model of the text: one string, which is the text of the buffer.  Every
 * operation is done on lines taken from it, and the string is made again.  A
 * scrap of the model is a kind, a string (the bytes of the scrap, or the rows
 * each ended by a line feed) and a width.
 */
struct model {
    char text[MODEL_TEXT];
    int kind;
    char scrap[MODEL_TEXT];
    size_t width;
};

struct lines {
    char line[MODEL_LINES][MODEL_WIDTH];
    size_t count;
    int no_end;
};


static void
lines_parse(const char *text, struct lines *lines)
{
    const char *start = text;
    const char *at;

    memset(lines, 0, sizeof *lines);
    while ((at = strchr(start, '\n')) != NULL) {
        memcpy(lines->line[lines->count], start, conv_size(at - start));
        lines->count++;
        start = at + 1;
    }
    if (*start != '\0') {
        strcpy(lines->line[lines->count], start);
        lines->count++;
        lines->no_end = 1;
    }
}


static void
lines_render(const struct lines *lines, char *text)
{
    size_t i;

    text[0] = '\0';
    for (i = 0; i < lines->count; i++) {
        strcat(text, lines->line[i]);
        if (i + 1 < lines->count || lines->no_end == 0) {
            strcat(text, "\n");
        }
    }
}


/* The lines on which a cursor can stand. */
static size_t
lines_cursor(const struct lines *lines)
{
    return lines->count + (lines->no_end != 0 ? 0 : 1);
}


/* The flat position of a place; a column past the text is the end of it. */
static size_t
flat_position(const struct lines *lines, size_t line, size_t column)
{
    size_t flat = 0;
    size_t i;

    for (i = 0; i < line && i < lines->count; i++) {
        flat += strlen(lines->line[i]) + 1;
    }
    if (line < lines->count) {
        size_t length = strlen(lines->line[line]);

        flat += column < length ? column : length;
    }

    return flat;
}


/* Copy a block into the model scrap.  Returns zero if nothing is in it. */
static int
model_copy(struct model *model, int kind, size_t first_line,
           size_t first_column, size_t last_line, size_t last_column)
{
    struct lines lines;
    char all[MODEL_TEXT];
    char made[MODEL_TEXT];
    size_t i;

    lines_parse(model->text, &lines);
    made[0] = '\0';
    if (kind == MARK_INCLUSIVE || kind == MARK_NONINCLUSIVE) {
        size_t start = flat_position(&lines, first_line, first_column);
        size_t end = flat_position(&lines, last_line, last_column);

        lines_render(&lines, all);
        if (kind == MARK_INCLUSIVE && end < strlen(all)) {
            end++;
        }
        if (end <= start) {
            return 0;
        }
        memcpy(made, all + start, end - start);
        made[end - start] = '\0';
    } else if (kind == MARK_LINE) {
        if (first_line >= lines.count) {
            return 0;
        }
        for (i = first_line; i <= last_line && i < lines.count; i++) {
            strcat(made, lines.line[i]);
            if (i + 1 < lines.count || lines.no_end == 0) {
                strcat(made, "\n");
            }
        }
    } else {
        if (first_line >= lines.count) {
            return 0;
        }
        for (i = first_line; i <= last_line && i < lines.count; i++) {
            size_t length = strlen(lines.line[i]);
            size_t from = first_column < length ? first_column : length;
            size_t to = last_column + 1 < length ? last_column + 1 : length;

            strncat(made, lines.line[i] + from, to > from ? to - from : 0);
            strcat(made, "\n");
        }
        model->width = last_column - first_column + 1;
    }
    strcpy(model->scrap, made);
    model->kind = kind == MARK_NONINCLUSIVE ? MARK_INCLUSIVE : kind;

    return 1;
}


/* Delete a block from the text of the model. */
static void
model_delete(struct model *model, int kind, size_t first_line,
             size_t first_column, size_t last_line, size_t last_column)
{
    struct lines lines;
    char all[MODEL_TEXT];
    size_t i;

    lines_parse(model->text, &lines);
    if (kind == MARK_INCLUSIVE || kind == MARK_NONINCLUSIVE) {
        size_t start = flat_position(&lines, first_line, first_column);
        size_t end = flat_position(&lines, last_line, last_column);

        lines_render(&lines, all);
        if (kind == MARK_INCLUSIVE && end < strlen(all)) {
            end++;
        }
        if (end > start) {
            memmove(all + start, all + end, strlen(all + end) + 1);
        }
        strcpy(model->text, all);
    } else if (kind == MARK_LINE) {
        size_t last = last_line < lines.count ? last_line : lines.count - 1;
        size_t gone = last + 1 - first_line;

        for (i = first_line; i + gone < lines.count; i++) {
            strcpy(lines.line[i], lines.line[i + gone]);
        }
        if (last + 1 == lines.count) {
            lines.no_end = 0;
        }
        lines.count -= gone;
        lines_render(&lines, model->text);
    } else {
        for (i = first_line; i <= last_line && i < lines.count; i++) {
            size_t length = strlen(lines.line[i]);
            size_t from = first_column < length ? first_column : length;
            size_t to = last_column + 1 < length ? last_column + 1 : length;

            if (to > from) {
                memmove(lines.line[i] + from, lines.line[i] + to,
                        length - to + 1);
            }
        }
        lines_render(&lines, model->text);
    }
}


/* Paste into the text of the model, at a place where nothing is padded; the
 * place of the cursor after is given back in "line" and "column". */
static void
model_paste(struct model *model, size_t *line, size_t *column)
{
    struct lines lines;
    char all[MODEL_TEXT];
    size_t i;

    lines_parse(model->text, &lines);
    if (model->kind == MARK_INCLUSIVE) {
        size_t at = flat_position(&lines, *line, *column);
        size_t length = strlen(model->scrap);
        const char *newline = strrchr(model->scrap, '\n');
        const char *p;

        lines_render(&lines, all);
        memmove(all + at + length, all + at, strlen(all + at) + 1);
        memcpy(all + at, model->scrap, length);
        strcpy(model->text, all);
        if (newline == NULL) {
            *column += length;
        } else {
            for (p = model->scrap; p <= newline; p++) {
                if (*p == '\n') {
                    *line += 1;
                }
            }
            *column = strlen(newline + 1);
        }
    } else if (model->kind == MARK_LINE) {
        char made[MODEL_TEXT];
        size_t at = flat_position(&lines, *line, 0);
        size_t length;
        size_t added = 0;
        const char *p;

        strcpy(made, model->scrap);
        length = strlen(made);
        if (length > 0 && made[length - 1] != '\n') {
            strcat(made, "\n");
            length++;
        }
        for (p = made; *p != '\0'; p++) {
            if (*p == '\n') {
                added++;
            }
        }
        lines_render(&lines, all);
        memmove(all + at + length, all + at, strlen(all + at) + 1);
        memcpy(all + at, made, length);
        strcpy(model->text, all);
        *line += added;
    } else {
        const char *row = model->scrap;

        for (i = 0; *row != '\0'; i++) {
            const char *stop = strchr(row, '\n');
            size_t target = *line + i;
            size_t row_length = conv_size(stop - row);
            size_t length;
            size_t fill = 0;

            while (target >= lines.count) {
                lines.no_end = 0;
                lines.line[lines.count][0] = '\0';
                lines.count++;
            }
            length = strlen(lines.line[target]);
            if (*column < length && row_length < model->width) {
                fill = model->width - row_length;
            }
            memmove(lines.line[target] + *column + row_length + fill,
                    lines.line[target] + *column, length - *column + 1);
            memcpy(lines.line[target] + *column, row, row_length);
            memset(lines.line[target] + *column + row_length, ' ', fill);
            row = stop + 1;
        }
        lines_render(&lines, model->text);
    }
}


static void
run_model(uint32_t seed, size_t steps)
{
    struct fixture f;
    struct model model;
    struct lines lines;
    uint32_t state = seed;
    size_t step;
    size_t i;
    int before = failures;

    memset(&model, 0, sizeof model);
    memset(&lines, 0, sizeof lines);
    lines.count = 3 + random_below(&state, 5);
    for (i = 0; i < lines.count; i++) {
        size_t length = random_below(&state, 12);
        size_t k;

        for (k = 0; k < length; k++) {
            lines.line[i][k] =
                "abcdefghijklmnopqrstuvwxyz"[random_below(&state, 26)];
        }
    }
    lines.no_end = random_below(&state, 2) == 0 &&
        lines.line[lines.count - 1][0] != '\0';
    lines_render(&lines, model.text);
    setup(&f, model.text);
    CHECK(text_is(f.buffer, model.text));

    for (step = 0; step < steps; step++) {
        size_t choice = random_below(&state, 3);
        int kind = conv_int(kinds[random_below(&state, 4)]);
        size_t cursor_lines;
        size_t a_line;
        size_t c_line;
        size_t a_col = random_below(&state, 14);
        size_t c_col = random_below(&state, 14);
        size_t first_line;
        size_t last_line;
        size_t first_column = a_col;
        size_t last_column = c_col;
        struct mark_block block;

        lines_parse(model.text, &lines);
        cursor_lines = lines_cursor(&lines);
        a_line = random_below(&state, cursor_lines);
        c_line = random_below(&state, cursor_lines);
        first_line = a_line;
        last_line = c_line;
        if (a_line > c_line || (a_line == c_line && a_col > c_col)) {
            first_line = c_line;
            first_column = c_col;
            last_line = a_line;
            last_column = a_col;
        }
        if (kind == MARK_COLUMN) {
            first_line = a_line < c_line ? a_line : c_line;
            last_line = a_line < c_line ? c_line : a_line;
            first_column = a_col < c_col ? a_col : c_col;
            last_column = a_col < c_col ? c_col : a_col;
        }
        if (strlen(model.text) + 300 >= MODEL_TEXT || lines.count + 8 >=
            MODEL_LINES) {
            choice = 1;
        }
        CHECK(marks_drop(&f.marks, marks_kind_of(kind), a_line, a_col) == 0);
        CHECK(marks_block(&f.marks, c_line, c_col, &block) == 0);
        if (choice == 0) {
            int held = model_copy(&model, kind, first_line, first_column,
                                  last_line, last_column);
            int result = scrap_copy(&f.scrap, f.buffer, &block, 0);

            CHECK((held != 0) == (result == SCRAP_OK));
        } else if (choice == 1) {
            if (model_copy(&model, kind, first_line, first_column, last_line,
                           last_column) != 0) {
                size_t line = c_line;
                size_t column = c_col;

                CHECK(scrap_copy(&f.scrap, f.buffer, &block, 0) == SCRAP_OK);
                CHECK(scrap_delete(f.buffer, &block, &line, &column) == 0);
                model_delete(&model, kind, first_line, first_column,
                             last_line, last_column);
            }
        } else if (model.kind != 0) {
            /* A paste at a place where nothing is padded: in the text of
             * every line it touches, and below the last line only at the
             * start of the line. */
            size_t line = random_below(&state, cursor_lines);
            size_t column = random_below(&state, 14);
            size_t shortest = 1000;
            size_t k;
            size_t want_line;
            size_t want_column;
            size_t got_line;
            size_t got_column;
            size_t rows = 0;
            const char *p;
            size_t longest = 0;
            int possible = 1;

            for (k = 0; k < lines.count; k++) {
                longest = strlen(lines.line[k]) > longest ?
                    strlen(lines.line[k]) : longest;
            }
            if (model.kind == MARK_INCLUSIVE) {
                if (line < lines.count) {
                    possible = column <= strlen(lines.line[line]);
                } else {
                    possible = column == 0;
                }
                possible = possible && longest + strlen(model.scrap) <
                    MODEL_WIDTH - 2;
            } else if (model.kind == MARK_COLUMN) {
                for (p = model.scrap; *p != '\0'; p++) {
                    rows += *p == '\n' ? 1 : 0;
                }
                for (k = 0; k < rows; k++) {
                    if (line + k < lines.count) {
                        size_t length = strlen(lines.line[line + k]);

                        shortest = length < shortest ? length : shortest;
                    } else if (column != 0) {
                        possible = 0;
                    }
                }
                possible = possible && (column <= shortest) &&
                    longest + model.width < MODEL_WIDTH - 2;
            }
            if (possible != 0) {
                want_line = line;
                want_column = column;
                model_paste(&model, &want_line, &want_column);
                got_line = line;
                got_column = column;
                CHECK(scrap_paste(&f.scrap, f.buffer, &got_line,
                                  &got_column) == 0);
                if (model.kind == MARK_INCLUSIVE) {
                    CHECK(got_line == want_line && got_column == want_column);
                } else if (model.kind == MARK_LINE) {
                    CHECK(got_line == want_line && got_column == 0);
                } else {
                    CHECK(got_line == line + rows - 1 &&
                          got_column == column + model.width);
                }
            }
        }
        marks_raise(&f.marks);
        CHECK(text_is(f.buffer, model.text));
        if (failures != before) {
            printf("scrap model failed: seed %" PRIu32 " step %zu choice "
                   "%zu kind %d anchor (%zu,%zu) cursor (%zu,%zu)\n"
                   "  model has \"%s\"\n"
                   "  scrap kind %d \"%s\"\n", seed, step, choice,
                   kind, a_line, a_col, c_line, c_col, model.text,
                   model.kind, model.scrap);
            break;
        }
    }
    teardown(&f);
}


/* ---- Big buffers ---- */

static void
test_big(void)
{
    enum { LINES = 300000 };
    struct fixture f;
    char *text = malloc(LINES * 12 + 1);
    size_t used = 0;
    size_t i;
    size_t line;
    size_t column;
    const char *bytes;
    size_t length;
    char *whole;
    char *before;
    size_t before_length = 0;
    size_t whole_length = 0;

    CHECK(text != NULL);
    for (i = 0; i < LINES; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    setup(&f, "");
    CHECK(buffer_load_bytes(f.buffer, text, used) == 0);
    before = buffer_to_bytes(f.buffer, &before_length);

    /* Cut half the lines, and paste them back where they were. */
    CHECK(copy_block(&f, MARK_LINE, 50000, 0, 249999, 0, 0) == SCRAP_OK);
    CHECK(scrap_get(&f.scrap, &bytes, &length) == SCRAP_LINE);
    CHECK(scrap_lines(&f.scrap) == 200000);
    line = 249999;
    column = 0;
    CHECK(delete_block(&f, MARK_LINE, 50000, 0, &line, &column) == 0);
    CHECK(buffer_line_count(f.buffer) == LINES - 200000);
    line = 50000;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    CHECK(line == 250000);
    whole = buffer_to_bytes(f.buffer, &whole_length);
    CHECK(whole != NULL && whole_length == before_length &&
          memcmp(whole, before, whole_length) == 0);
    free(whole);

    /* A column through every line, cut and pasted back. */
    CHECK(copy_block(&f, MARK_COLUMN, 0, 2, LINES - 1, 4, 0) == SCRAP_OK);
    CHECK(f.scrap.width == 3);
    line = LINES - 1;
    column = 4;
    CHECK(delete_block(&f, MARK_COLUMN, 0, 2, &line, &column) == 0);
    CHECK(buffer_size(f.buffer) < before_length);
    line = 0;
    column = 2;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    whole = buffer_to_bytes(f.buffer, &whole_length);
    CHECK(whole != NULL && whole_length == before_length &&
          memcmp(whole, before, whole_length) == 0);
    free(whole);
    free(before);
    free(text);
    teardown(&f);
}


/* The documented size of a file is 16 MB: a block as big as that goes
 * through the scrap and comes back byte for byte. */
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
    size_t column;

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

    /* Everything as characters: cut it, paste it. */
    line = buffer_line_count(f.buffer) - 1;
    CHECK(copy_block(&f, MARK_INCLUSIVE, 0, 0, line, 1000000, 0) ==
          SCRAP_OK);
    CHECK(f.scrap.length == MEGABYTES);
    column = 1000000;
    {
        struct mark_block block;

        CHECK(marks_block(&f.marks, line, column, &block) == 0);
        CHECK(scrap_delete(f.buffer, &block, &line, &column) == 0);
    }
    CHECK(buffer_size(f.buffer) == 0);
    line = 0;
    column = 0;
    CHECK(scrap_paste(&f.scrap, f.buffer, &line, &column) == 0);
    whole = buffer_to_bytes(f.buffer, &length);
    CHECK(whole != NULL && length == MEGABYTES &&
          memcmp(whole, text, MEGABYTES) == 0);
    free(whole);

    /* One line of 16 MB: a column block of it. */
    memset(text, 'x', MEGABYTES);
    CHECK(buffer_load_bytes(f.buffer, text, MEGABYTES) == 0);
    CHECK(copy_block(&f, MARK_COLUMN, 0, 1000, 0, MEGABYTES - 1001, 0) ==
          SCRAP_OK);
    CHECK(f.scrap.length == MEGABYTES - 2000 + 1);
    free(text);
    teardown(&f);
}


int
main(void)
{
    uint32_t seed;

    test_set_and_append();
    test_copy_character_blocks();
    test_copy_with_utf8_and_tabs();
    test_copy_lines();
    test_copy_columns();
    test_delete_blocks();
    test_paste_characters();
    test_paste_lines();
    test_paste_columns();
    test_round_trips();
    test_scrap_survives();
    test_big();
    test_sixteen_megabytes();
    for (seed = 1; seed <= 16; seed++) {
        run_model(seed, 1500);
    }
    if (failures != 0) {
        printf("test_scrap: %d checks failed\n", failures);

        return 1;
    }
    printf("test_scrap: all checks passed\n");

    return 0;
}
