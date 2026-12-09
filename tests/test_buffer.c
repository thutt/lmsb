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
 * Unit test of the text buffer: the round trip of line ends, the lines, the
 * columns with tabs and UTF-8, the padding of virtual space, the editing
 * primitives, the observer, a comparison with a plain array of bytes after
 * random edits, and a big buffer.  The test does not depend on the time.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "charwidth.h"
#include "check.h"
#include "conv.h"
#include "unused.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOAD(buffer, literal) \
    buffer_load_bytes((buffer), (literal), sizeof (literal) - 1)


/* Check that the whole text of the buffer is the given bytes. */
static int
text_is(const struct buffer *buffer, const char *bytes, size_t length)
{
    size_t got_length = 0;
    char *got = buffer_to_bytes(buffer, &got_length);
    int same = got != NULL && got_length == length &&
        memcmp(got, bytes, length) == 0;

    free(got);

    return same;
}


#define TEXT_IS(buffer, literal) \
    CHECK(text_is((buffer), (literal), sizeof (literal) - 1))


/* A line of the buffer is the given text. */
static int
line_is(const struct buffer *buffer, size_t line, const char *text,
        size_t length)
{
    size_t got_length = 0;
    const char *got = buffer_line_text(buffer, line, &got_length);

    return got != NULL && got_length == length &&
        memcmp(got, text, length) == 0;
}


#define LINE_IS(buffer, line, literal) \
    CHECK(line_is((buffer), (line), (literal), sizeof (literal) - 1))


static void
test_round_trip(void)
{
    static const struct {
        const char *bytes;
        size_t length;
        size_t lines;
    } samples[] = {
        {"", 0, 0},
        {"a", 1, 1},
        {"a\n", 2, 1},
        {"a\nb", 3, 2},
        {"a\nb\n", 4, 2},
        {"a\r\nb\r\n", 6, 2},
        {"a\rb\r", 4, 2},
        {"a\r\n\r\n\n\r", 7, 4},
        {"\n\n\n", 3, 3},
        {"\r", 1, 1},
        {"\r\n", 2, 1},
        {"\r\r\n", 3, 2},
        {"\n\r", 2, 2},
        {"one\ntwo\r\nthree\rfour", 19, 4},
        {"a\0b\n\0\n", 6, 2},
        {"x\x1a" "y\x1a\n\x1a", 6, 2},
        {"\xff\xfe\xc3(\n\xe2\x82\n", 8, 2},
        {"   \t  \n\t\n", 9, 2}
    };
    struct buffer *buffer = buffer_new();
    char all[256];
    size_t i;

    CHECK(buffer != NULL);
    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        CHECK(buffer_load_bytes(buffer, samples[i].bytes,
                                samples[i].length) == 0);
        CHECK(text_is(buffer, samples[i].bytes, samples[i].length));
        CHECK(buffer_line_count(buffer) == samples[i].lines);
        CHECK(buffer_size(buffer) == samples[i].length);
        CHECK(!buffer_modified(buffer));
    }

    /* Every byte value once, and twice in the other order. */
    for (i = 0; i < 256; i++) {
        all[i] = conv_char(conv_i64(i));
    }
    CHECK(buffer_load_bytes(buffer, all, 256) == 0);
    CHECK(text_is(buffer, all, 256));
    for (i = 0; i < 256; i++) {
        all[i] = conv_char(conv_i64(255 - i));
    }
    CHECK(buffer_load_bytes(buffer, all, 256) == 0);
    CHECK(text_is(buffer, all, 256));

    /* The structure of lines and ends. */
    LOAD(buffer, "a\nb\n");
    CHECK(buffer_line_count(buffer) == 2);
    CHECK(buffer_line_end(buffer, 0) == LINE_END_LF);
    CHECK(buffer_line_end(buffer, 1) == LINE_END_LF);
    CHECK(buffer_cursor_lines(buffer) == 3);
    LOAD(buffer, "a\r\nb");
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CRLF);
    CHECK(buffer_line_end(buffer, 1) == LINE_END_NONE);
    CHECK(buffer_cursor_lines(buffer) == 2);
    LOAD(buffer, "a\rb\n");
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CR);
    LOAD(buffer, "");
    CHECK(buffer_line_count(buffer) == 0);
    CHECK(buffer_cursor_lines(buffer) == 1);
    LOAD(buffer, "\n");
    CHECK(buffer_line_count(buffer) == 1);
    LINE_IS(buffer, 0, "");
    CHECK(buffer_line_text(buffer, 0, NULL) != NULL);
    CHECK(buffer_line_text(buffer, 1, NULL) == NULL);

    buffer_free(buffer);
}


static void
test_file_descriptors(void)
{
    struct buffer *buffer = buffer_new();
    struct buffer *again = buffer_new();
    FILE *file = tmpfile();
    static const char bytes[] = "first\r\nsecond\0\x1a\nthird";

    CHECK(buffer != NULL && again != NULL && file != NULL);
    if (file == NULL) {
        buffer_free(buffer);
        buffer_free(again);

        return;
    }
    LOAD(buffer, "first\r\nsecond\0\x1a\nthird");
    CHECK(buffer_save_fd(buffer, fileno(file)) == 0);
    CHECK(lseek(fileno(file), 0, SEEK_SET) == 0);
    CHECK(buffer_load_fd(again, fileno(file)) == 0);
    CHECK(text_is(again, bytes, sizeof bytes - 1));
    CHECK(buffer_line_end(again, 0) == LINE_END_CRLF);
    CHECK(buffer_line_end(again, 2) == LINE_END_NONE);
    fclose(file);
    buffer_free(buffer);
    buffer_free(again);
}


/* Characters of East Asian width take two columns and combining marks
 * none. */
static void
test_wide_and_combining(void)
{
    struct buffer *buffer = buffer_new();
    struct column_info info;
    size_t first = 0;
    size_t last = 0;
    size_t used = 0;

    CHECK(char_width('a') == 1);
    CHECK(char_width(0x4e16) == 2);
    CHECK(char_width(0xff21) == 2);
    CHECK(char_width(0x1f600) == 2);
    CHECK(char_width(0x20000) == 2);
    CHECK(char_width(0x301) == 0);
    CHECK(char_width(0x0e31) == 0);
    CHECK(char_width(0x1161) == 0);
    CHECK(char_width(0x200d) == 0);
    CHECK(char_width(0x200b) == 1);
    CHECK(char_width(0x3b1) == 1);
    CHECK(char_width(0xfffd) == 1);

    /* a, U+4E16, b: b is in the fourth column (3 counted from zero). */
    LOAD(buffer, "a\xe4\xb8\x96" "b\n");
    CHECK(buffer_column_of_offset(buffer, 0, 0) == 0);
    CHECK(buffer_column_of_offset(buffer, 0, 1) == 1);
    CHECK(buffer_column_of_offset(buffer, 0, 4) == 3);
    CHECK(buffer_end_column(buffer, 0) == 4);
    buffer_find_column(buffer, 0, 2, &info);
    CHECK(info.offset == 1 && info.start == 1 && info.end == 3);
    buffer_columns_to_offsets(buffer, 0, 2, 3, &first, &last);
    CHECK(first == 1 && last == 4);

    /* Text put at the second column of the character goes before it. */
    CHECK(buffer_insert_at_column(buffer, 0, 2, "x", 1, NULL, NULL) == 0);
    CHECK(text_is(buffer, "ax\xe4\xb8\x96" "b\n", 7));

    /* e with a combining acute, then b: the mark adds no column. */
    LOAD(buffer, "e\xcc\x81" "b\n");
    CHECK(buffer_column_of_offset(buffer, 0, 3) == 1);
    CHECK(buffer_end_column(buffer, 0) == 2);
    buffer_find_column(buffer, 0, 0, &info);
    CHECK(info.offset == 0 && info.start == 0 && info.end == 1);
    buffer_find_column(buffer, 0, 1, &info);
    CHECK(info.offset == 3);
    CHECK(buffer_cluster_length("e\xcc\x81" "b", 4, 0) == 3);
    buffer_columns_to_offsets(buffer, 0, 0, 1, &first, &last);
    CHECK(first == 0 && last == 3);

    /* A mark with no base takes a column, so that it can be reached. */
    LOAD(buffer, "\xcc\x81" "a\t\xcc\x81" "b\n");
    CHECK(buffer_column_of_offset(buffer, 0, 2) == 1);
    CHECK(buffer_column_of_offset(buffer, 0, 4) == 8);
    CHECK(buffer_column_of_offset(buffer, 0, 6) == 9);
    CHECK(buffer_cluster_length("a\t\xcc\x81", 4, 1) == 1);

    /* A text, and what fits of it. */
    CHECK(buffer_text_columns("a\xe4\xb8\x96" "e\xcc\x81", 7) == 4);
    CHECK(buffer_fit_columns("a\xe4\xb8\x96" "b", 5, 2, &used) == 1);
    CHECK(used == 1);
    CHECK(buffer_fit_columns("e\xcc\x81" "b", 4, 1, &used) == 3);
    CHECK(used == 1);
    buffer_free(buffer);
}


static void
test_characters_and_columns(void)
{
    struct buffer *buffer = buffer_new();
    struct column_info info;
    size_t stops[3] = {0, 3, 6};
    size_t two[2] = {2, 5};
    size_t one[1] = {4};

    /* The length of a character. */
    CHECK(buffer_char_length("a", 1, 0) == 1);
    CHECK(buffer_char_length("\xc3\xa9", 2, 0) == 2);
    CHECK(buffer_char_length("\xe2\x82\xac", 3, 0) == 3);
    CHECK(buffer_char_length("\xf0\x9f\x98\x80", 4, 0) == 4);
    CHECK(buffer_char_length("\xc0\x80", 2, 0) == 1);
    CHECK(buffer_char_length("\xed\xa0\x80", 3, 0) == 1);
    CHECK(buffer_char_length("\xf4\x90\x80\x80", 4, 0) == 1);
    CHECK(buffer_char_length("\xf0\x80\x80\x80", 4, 0) == 1);
    CHECK(buffer_char_length("\xe0\x80\x80", 3, 0) == 1);
    CHECK(buffer_char_length("\xe2\x82", 2, 0) == 1);
    CHECK(buffer_char_length("\xc3", 1, 0) == 1);
    CHECK(buffer_char_length("\x80", 1, 0) == 1);
    CHECK(buffer_char_length("\xff", 1, 0) == 1);
    CHECK(buffer_char_length("ab", 2, 2) == 0);

    /* Tab stops. */
    CHECK(buffer_next_tab_stop(buffer, 0) == 8);
    CHECK(buffer_next_tab_stop(buffer, 7) == 8);
    CHECK(buffer_next_tab_stop(buffer, 8) == 16);
    buffer_set_tab_interval(buffer, 4);
    CHECK(buffer_next_tab_stop(buffer, 0) == 4);
    CHECK(buffer_next_tab_stop(buffer, 5) == 8);
    buffer_set_tab_interval(buffer, 0);
    CHECK(buffer_next_tab_stop(buffer, 5) == 6);
    CHECK(buffer_set_tab_stops(buffer, two, 2) == 0);
    CHECK(buffer_next_tab_stop(buffer, 0) == 2);
    CHECK(buffer_next_tab_stop(buffer, 2) == 5);
    CHECK(buffer_next_tab_stop(buffer, 5) == 8);
    CHECK(buffer_next_tab_stop(buffer, 8) == 11);
    buffer_set_tab_interval(buffer, 8);
    CHECK(buffer_set_tab_stops(buffer, one, 1) == 0);
    CHECK(buffer_next_tab_stop(buffer, 0) == 4);
    CHECK(buffer_next_tab_stop(buffer, 4) == 12);
    CHECK(buffer_set_tab_stops(buffer, stops, 3) == 0);
    CHECK(buffer_next_tab_stop(buffer, 7) == 9);
    stops[1] = 0;
    CHECK(buffer_set_tab_stops(buffer, stops, 3) != 0);
    buffer_set_tab_interval(buffer, 8);

    /* Columns of a line with a tab. */
    LOAD(buffer, "ab\tc\n");
    CHECK(buffer_column_of_offset(buffer, 0, 0) == 0);
    CHECK(buffer_column_of_offset(buffer, 0, 2) == 2);
    CHECK(buffer_column_of_offset(buffer, 0, 3) == 8);
    CHECK(buffer_column_of_offset(buffer, 0, 4) == 9);
    CHECK(buffer_end_column(buffer, 0) == 9);
    buffer_find_column(buffer, 0, 1, &info);
    CHECK(info.offset == 1 && info.start == 1 && info.end == 2 &&
          info.beyond == 0);
    buffer_find_column(buffer, 0, 2, &info);
    CHECK(info.offset == 2 && info.start == 2 && info.end == 8);
    buffer_find_column(buffer, 0, 5, &info);
    CHECK(info.offset == 2 && info.start == 2 && info.end == 8 &&
          info.beyond == 0);
    buffer_find_column(buffer, 0, 7, &info);
    CHECK(info.offset == 2);
    buffer_find_column(buffer, 0, 8, &info);
    CHECK(info.offset == 3 && info.start == 8 && info.end == 9);
    buffer_find_column(buffer, 0, 9, &info);
    CHECK(info.offset == 4 && info.start == 9 && info.end == 9 &&
          info.beyond == 0);
    buffer_find_column(buffer, 0, 14, &info);
    CHECK(info.offset == 4 && info.beyond == 5);

    /* A line of tabs, and tabs at a stop. */
    LOAD(buffer, "\t\t\n");
    CHECK(buffer_end_column(buffer, 0) == 16);
    LOAD(buffer, "1234567\tx\n");
    CHECK(buffer_column_of_offset(buffer, 0, 8) == 8);
    LOAD(buffer, "12345678\tx\n");
    CHECK(buffer_column_of_offset(buffer, 0, 9) == 16);

    /* UTF-8 characters are one column, and so is an invalid byte. */
    LOAD(buffer, "\xc3\xa9x\xe2\x82\xac\xff\xe2\x82");
    CHECK(buffer_column_of_offset(buffer, 0, 2) == 1);
    CHECK(buffer_column_of_offset(buffer, 0, 3) == 2);
    CHECK(buffer_column_of_offset(buffer, 0, 6) == 3);
    CHECK(buffer_column_of_offset(buffer, 0, 7) == 4);
    CHECK(buffer_end_column(buffer, 0) == 6);
    buffer_find_column(buffer, 0, 2, &info);
    CHECK(info.offset == 3 && info.start == 2 && info.end == 3);

    /* The offsets of a range of columns take a tab whole. */
    {
        size_t start;
        size_t end;

        LOAD(buffer, "a\tb\n");
        buffer_columns_to_offsets(buffer, 0, 2, 4, &start, &end);
        CHECK(start == 1 && end == 2);
        buffer_columns_to_offsets(buffer, 0, 0, 3, &start, &end);
        CHECK(start == 0 && end == 2);
        buffer_columns_to_offsets(buffer, 0, 0, 1, &start, &end);
        CHECK(start == 0 && end == 1);
        buffer_columns_to_offsets(buffer, 0, 8, 12, &start, &end);
        CHECK(start == 2 && end == 3);
        buffer_columns_to_offsets(buffer, 0, 20, 30, &start, &end);
        CHECK(start == 3 && end == 3);
        buffer_columns_to_offsets(buffer, 0, 3, 3, &start, &end);
        CHECK(start == 1 && end == 1);
        buffer_columns_to_offsets(buffer, 0, 0, 40, &start, &end);
        CHECK(start == 0 && end == 3);
    }

    buffer_free(buffer);
}


static void
test_padding(void)
{
    struct buffer *buffer = buffer_new();
    size_t end_line;
    size_t end_offset;

    /* The case seen in BRIEF: 19 characters, "Z" at the 26th column. */
    LOAD(buffer, "abcdefghijklmnopqrs\n");
    CHECK(buffer_insert_at_column(buffer, 0, 25, "Z", 1, &end_line,
                                  &end_offset) == 0);
    TEXT_IS(buffer, "abcdefghijklmnopqrs\t Z\n");
    CHECK(end_line == 0 && end_offset == 22);

    /* No tab is possible: spaces only. */
    LOAD(buffer, "ab\n");
    CHECK(buffer_insert_at_column(buffer, 0, 5, "Z", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "ab   Z\n");

    /* A line of tabs, and a column right at a tab stop. */
    LOAD(buffer, "\t\t\n");
    CHECK(buffer_insert_at_column(buffer, 0, 20, "Z", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "\t\t    Z\n");
    LOAD(buffer, "ab\n");
    CHECK(buffer_insert_at_column(buffer, 0, 8, "Z", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "ab\tZ\n");
    LOAD(buffer, "ab\n");
    CHECK(buffer_insert_at_column(buffer, 0, 16, "Z", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "ab\t\tZ\n");

    /* Other tab stops. */
    LOAD(buffer, "ab\n");
    buffer_set_tab_interval(buffer, 4);
    CHECK(buffer_insert_at_column(buffer, 0, 9, "Z", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "ab\t\t Z\n");
    buffer_set_tab_interval(buffer, 8);

    /* At the end of the text, and in the text: no padding. */
    LOAD(buffer, "ab\n");
    CHECK(buffer_insert_at_column(buffer, 0, 2, "Z", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "abZ\n");
    CHECK(buffer_insert_at_column(buffer, 0, 1, "Y", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "aYbZ\n");

    /* A column inside a tab: the text goes before the tab. */
    LOAD(buffer, "\tx\n");
    CHECK(buffer_insert_at_column(buffer, 0, 3, "Q", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "Q\tx\n");

    /* On the line after the last, and in an empty buffer. */
    LOAD(buffer, "a\n");
    CHECK(buffer_insert_at_column(buffer, 1, 10, "x", 1, &end_line,
                                  &end_offset) == 0);
    TEXT_IS(buffer, "a\n\t  x");
    CHECK(buffer_line_count(buffer) == 2);
    CHECK(end_line == 1 && end_offset == 4);
    LOAD(buffer, "");
    CHECK(buffer_insert_at_column(buffer, 0, 3, "x", 1, NULL, NULL) == 0);
    TEXT_IS(buffer, "   x");

    /* Text with a line end: the end position is on the new line. */
    LOAD(buffer, "ab\n");
    CHECK(buffer_insert_at_column(buffer, 0, 1, "X\nYY", 4, &end_line,
                                  &end_offset) == 0);
    TEXT_IS(buffer, "aX\nYYb\n");
    CHECK(end_line == 1 && end_offset == 2);

    /* After a last line with no end the line after it is not valid. */
    LOAD(buffer, "a");
    CHECK(buffer_insert_at_column(buffer, 1, 0, "x", 1, NULL, NULL) == 1);
    TEXT_IS(buffer, "a");

    buffer_free(buffer);
}


static void
test_editing(void)
{
    struct buffer *buffer = buffer_new();
    size_t line;
    size_t offset;

    /* Insert in a line. */
    LOAD(buffer, "hello\nworld\n");
    CHECK(buffer_insert(buffer, 0, 5, ", you", 5) == 0);
    TEXT_IS(buffer, "hello, you\nworld\n");
    CHECK(buffer_insert(buffer, 1, 0, "big ", 4) == 0);
    TEXT_IS(buffer, "hello, you\nbig world\n");

    /* Line ends in the inserted text make lines. */
    CHECK(buffer_insert(buffer, 0, 5, "\r\n--\r", 5) == 0);
    TEXT_IS(buffer, "hello\r\n--\r, you\nbig world\n");
    CHECK(buffer_line_count(buffer) == 4);
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CRLF);
    CHECK(buffer_line_end(buffer, 1) == LINE_END_CR);
    LINE_IS(buffer, 2, ", you");

    /* Delete inside a line, across lines, and a whole line end. */
    CHECK(buffer_delete(buffer, 2, 0, 2, 2) == 0);
    TEXT_IS(buffer, "hello\r\n--\ryou\nbig world\n");
    CHECK(buffer_delete(buffer, 1, 1, 3, 3) == 0);
    TEXT_IS(buffer, "hello\r\n- world\n");
    CHECK(buffer_line_count(buffer) == 2);
    CHECK(buffer_delete(buffer, 0, 5, 1, 0) == 0);
    TEXT_IS(buffer, "hello- world\n");
    CHECK(buffer_line_count(buffer) == 1);

    /* Split and join; a split line gets the default end. */
    buffer_set_default_end(buffer, LINE_END_CRLF);
    CHECK(buffer_split_line(buffer, 0, 5) == 0);
    TEXT_IS(buffer, "hello\r\n- world\n");
    CHECK(buffer_join_lines(buffer, 0) == 0);
    TEXT_IS(buffer, "hello- world\n");
    CHECK(buffer_join_lines(buffer, 0) == 0);
    TEXT_IS(buffer, "hello- world");
    CHECK(buffer_join_lines(buffer, 0) == 1);
    CHECK(buffer_join_lines(buffer, 5) == 1);
    buffer_set_default_end(buffer, LINE_END_NONE);
    CHECK(buffer_default_end(buffer) == LINE_END_LF);

    /* Replace a line, and delete and insert whole lines. */
    LOAD(buffer, "a\nb\nc\nd");
    CHECK(buffer_replace_line(buffer, 1, "BB", 2) == 0);
    TEXT_IS(buffer, "a\nBB\nc\nd");
    CHECK(buffer_delete_lines(buffer, 1, 2) == 0);
    TEXT_IS(buffer, "a\nd");
    CHECK(buffer_insert_lines(buffer, 1, "x\ny", 3) == 0);
    TEXT_IS(buffer, "a\nx\ny\nd");
    CHECK(buffer_delete_lines(buffer, 2, 5) == 0);
    TEXT_IS(buffer, "a\nx\n");
    CHECK(buffer_delete_lines(buffer, 0, 1) == 0);
    TEXT_IS(buffer, "x\n");
    CHECK(buffer_insert_lines(buffer, 1, "t\n", 2) == 0);
    TEXT_IS(buffer, "x\nt\n");
    CHECK(buffer_insert_lines(buffer, 2, "end", 3) == 0);
    TEXT_IS(buffer, "x\nt\nend\n");
    CHECK(buffer_delete_lines(buffer, 0, 3) == 0);
    TEXT_IS(buffer, "");
    CHECK(buffer_line_count(buffer) == 0);
    CHECK(buffer_delete_lines(buffer, 0, 1) == 1);
    CHECK(buffer_delete_lines(buffer, 0, 0) == 0);

    /* Positions which are not valid. */
    LOAD(buffer, "ab\ncd\n");
    CHECK(buffer_insert(buffer, 0, 3, "x", 1) == 1);
    CHECK(buffer_insert(buffer, 3, 0, "x", 1) == 1);
    CHECK(buffer_insert(buffer, 2, 1, "x", 1) == 1);
    CHECK(buffer_delete(buffer, 1, 0, 0, 0) == 1);
    CHECK(buffer_delete(buffer, 0, 2, 0, 1) == 1);
    CHECK(buffer_replace(buffer, 0, 0, 5, 0, "", 0) == 1);
    CHECK(buffer_insert(buffer, 2, 0, "", 0) == 0);
    TEXT_IS(buffer, "ab\ncd\n");

    /* The line after the last: text there makes lines. */
    CHECK(buffer_insert(buffer, 2, 0, "ef\ngh", 5) == 0);
    TEXT_IS(buffer, "ab\ncd\nef\ngh");
    CHECK(buffer_line_count(buffer) == 4);
    CHECK(buffer_insert(buffer, 4, 0, "x", 1) == 1);

    /* The end of the text, and a last line with nothing in it. */
    buffer_end_position(buffer, &line, &offset);
    CHECK(line == 3 && offset == 2);
    LOAD(buffer, "ab\n");
    buffer_end_position(buffer, &line, &offset);
    CHECK(line == 1 && offset == 0);
    CHECK(buffer_insert(buffer, 1, 0, "\n", 1) == 0);
    TEXT_IS(buffer, "ab\n\n");
    CHECK(buffer_line_count(buffer) == 2);
    LOAD(buffer, "ab");
    CHECK(buffer_delete(buffer, 0, 0, 0, 2) == 0);
    CHECK(buffer_line_count(buffer) == 0);
    TEXT_IS(buffer, "");
    LOAD(buffer, "ab");
    CHECK(buffer_insert(buffer, 0, 2, "\n", 1) == 0);
    CHECK(buffer_line_count(buffer) == 1);
    TEXT_IS(buffer, "ab\n");
    buffer_end_position(buffer, &line, &offset);
    CHECK(line == 1 && offset == 0);
    buffer_end_position(buffer, &line, &offset);
    LOAD(buffer, "");
    buffer_end_position(buffer, &line, &offset);
    CHECK(line == 0 && offset == 0);

    /* The count of changes and the modified flag. */
    LOAD(buffer, "x\n");
    CHECK(!buffer_modified(buffer));
    CHECK(buffer_insert(buffer, 0, 0, "y", 1) == 0);
    CHECK(buffer_modified(buffer));
    buffer_mark_saved(buffer);
    CHECK(!buffer_modified(buffer));
    CHECK(buffer_insert(buffer, 0, 0, "", 0) == 0);
    CHECK(!buffer_modified(buffer));

    /* The flag set by hand: the old flag comes back, the text stays. */
    CHECK(buffer_set_modified(buffer, 1) == 0);
    CHECK(buffer_modified(buffer));
    CHECK(buffer_set_modified(buffer, 5) == 1);
    CHECK(buffer_modified(buffer));
    CHECK(buffer_set_modified(buffer, 0) == 1);
    CHECK(!buffer_modified(buffer));
    CHECK(buffer_set_modified(buffer, 0) == 0);
    CHECK(buffer_insert(buffer, 0, 0, "z", 1) == 0);
    CHECK(buffer_modified(buffer));
    CHECK(buffer_set_modified(buffer, 0) == 1);
    CHECK(!buffer_modified(buffer));
    CHECK(buffer_insert(buffer, 0, 0, "w", 1) == 0);
    CHECK(buffer_modified(buffer));

    buffer_free(buffer);
}


/* ---- Changes seen by an observer ---- */

struct log {
    size_t count;
    struct change last;
    char bytes[64];
    enum line_end ends[16];
    size_t ends_count;
    struct buffer *copy;
};


static void
observe(void *context, const struct change *change)
{
    struct log *log = context;

    log->count++;
    log->last = *change;
    log->ends_count = 0;
    if (change->kind == CHANGE_DELETE && change->ends_count <= 16) {
        log->ends_count = change->ends_count;
        if (change->ends_count > 0) {
            memcpy(log->ends, change->ends,
                   change->ends_count * sizeof log->ends[0]);
        }
    }
    if (change->length > 0 && change->length < sizeof log->bytes) {
        memcpy(log->bytes, change->bytes, change->length);
        log->last.bytes = log->bytes;
    }
    if (log->copy != NULL && change->kind == CHANGE_INSERT) {
        CHECK(buffer_insert(log->copy, change->line, change->offset,
                            change->bytes, change->length) == 0);
    } else if (log->copy != NULL && change->kind == CHANGE_DELETE) {
        CHECK(buffer_delete(log->copy, change->line, change->offset,
                            change->end_line, change->end_offset) == 0);
    }
}


/*
 * A deletion reports the ends of the lines it removed, and
 * buffer_insert_with_ends puts them back exactly, also where the bytes are
 * ambiguous: a CR end directly before an empty line with the end LF has the
 * bytes of one line with the end CR LF.
 */
static void
test_ends_report(void)
{
    struct buffer *buffer = buffer_new();
    struct log log;
    char *before;
    char *after;
    size_t before_length = 0;
    size_t after_length = 0;
    enum line_end hints[3];

    memset(&log, 0, sizeof log);
    CHECK(buffer != NULL);
    CHECK(buffer_insert(buffer, 0, 0, "a\r", 2) == 0);
    CHECK(buffer_insert(buffer, 1, 0, "\n", 1) == 0);
    CHECK(buffer_insert(buffer, 2, 0, "b\r\ncd", 5) == 0);
    CHECK(buffer_line_count(buffer) == 4);
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CR);
    CHECK(buffer_line_end(buffer, 1) == LINE_END_LF);
    CHECK(buffer_line_end(buffer, 2) == LINE_END_CRLF);
    before = buffer_to_bytes(buffer, &before_length);
    CHECK(before != NULL);
    buffer_set_observer(buffer, observe, &log);

    /* Delete from inside the first line to inside the last one. */
    CHECK(buffer_delete(buffer, 0, 1, 3, 1) == 0);
    CHECK(log.last.kind == CHANGE_DELETE);
    CHECK(log.ends_count == 3);
    CHECK(log.ends[0] == LINE_END_CR);
    CHECK(log.ends[1] == LINE_END_LF);
    CHECK(log.ends[2] == LINE_END_CRLF);
    CHECK(log.last.length == 6);
    hints[0] = log.ends[0];
    hints[1] = log.ends[1];
    hints[2] = log.ends[2];
    buffer_set_observer(buffer, NULL, NULL);
    TEXT_IS(buffer, "ad");

    /* The bytes alone make one CR LF end of the first two ends. */
    CHECK(buffer_insert(buffer, 0, 1, "\r\nb\r\nc", 6) == 0);
    CHECK(buffer_line_count(buffer) == 3);
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CRLF);
    CHECK(buffer_delete(buffer, 0, 1, 2, 1) == 0);
    TEXT_IS(buffer, "ad");

    /* With the ends given the lines are the same as before. */
    CHECK(buffer_insert_with_ends(buffer, 0, 1, "\r\nb\r\nc", 6, hints, 3) ==
          0);
    CHECK(buffer_line_count(buffer) == 4);
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CR);
    CHECK(buffer_line_end(buffer, 1) == LINE_END_LF);
    CHECK(buffer_line_end(buffer, 2) == LINE_END_CRLF);
    CHECK(buffer_line_end(buffer, 3) == LINE_END_NONE);
    after = buffer_to_bytes(buffer, &after_length);
    CHECK(after != NULL);
    CHECK(after_length == before_length);
    CHECK(after != NULL && before != NULL &&
          memcmp(after, before, before_length) == 0);
    free(after);
    free(before);

    /* With no ends given it reads the bytes, as buffer_insert does. */
    buffer_free(buffer);
    buffer = buffer_new();
    CHECK(buffer != NULL);
    CHECK(buffer_insert_with_ends(buffer, 0, 0, "x\r\ny\rz\n", 7, NULL, 0) ==
          0);
    CHECK(buffer_line_count(buffer) == 3);
    CHECK(buffer_line_end(buffer, 0) == LINE_END_CRLF);
    CHECK(buffer_line_end(buffer, 1) == LINE_END_CR);
    CHECK(buffer_line_end(buffer, 2) == LINE_END_LF);
    buffer_free(buffer);
}


static void
test_observer(void)
{
    struct buffer *buffer = buffer_new();
    struct log log;

    memset(&log, 0, sizeof log);
    buffer_set_observer(buffer, observe, &log);

    LOAD(buffer, "ab\ncd\n");
    CHECK(log.count == 1 && log.last.kind == CHANGE_RESET);

    log.count = 0;
    CHECK(buffer_insert(buffer, 0, 1, "XY", 2) == 0);
    CHECK(log.count == 1 && log.last.kind == CHANGE_INSERT);
    CHECK(log.last.line == 0 && log.last.offset == 1);
    CHECK(log.last.end_line == 0 && log.last.end_offset == 3);
    CHECK(log.last.length == 2 && memcmp(log.last.bytes, "XY", 2) == 0);

    log.count = 0;
    CHECK(buffer_insert(buffer, 1, 1, "1\r\n2", 4) == 0);
    CHECK(log.count == 1 && log.last.kind == CHANGE_INSERT);
    CHECK(log.last.end_line == 2 && log.last.end_offset == 1);

    log.count = 0;
    CHECK(buffer_delete(buffer, 0, 2, 1, 2) == 0);
    CHECK(log.count == 1 && log.last.kind == CHANGE_DELETE);
    CHECK(log.last.line == 0 && log.last.offset == 2);
    CHECK(log.last.end_line == 1 && log.last.end_offset == 2);
    CHECK(log.last.length == 5 && memcmp(log.last.bytes, "Yb\nc1", 5) == 0);

    /* A replacement is a deletion and an insertion. */
    log.count = 0;
    CHECK(buffer_replace(buffer, 0, 0, 0, 1, "zz", 2) == 0);
    CHECK(log.count == 2 && log.last.kind == CHANGE_INSERT);

    /* Nothing changes, nothing is reported. */
    log.count = 0;
    CHECK(buffer_insert(buffer, 0, 0, "", 0) == 0);
    CHECK(buffer_insert(buffer, 99, 0, "x", 1) == 1);
    CHECK(log.count == 0);

    buffer_set_observer(buffer, NULL, NULL);
    CHECK(buffer_insert(buffer, 0, 0, "q", 1) == 0);
    CHECK(log.count == 0);
    buffer_free(buffer);
}


/* ---- A comparison with an array of bytes after random edits ---- */

struct model {
    char *bytes;
    size_t length;
};

/* A description of the last edit, shown when a comparison fails. */
static char last_edit[160];
static char before_text[1024];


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


/* The distance of the start of a line from the start of the text, in bytes. */
static size_t
line_start(const struct buffer *buffer, size_t line)
{
    size_t flat = 0;
    size_t i;

    for (i = 0; i < line && i < buffer_line_count(buffer); i++) {
        size_t text_length = 0;
        enum line_end end = buffer_line_end(buffer, i);

        buffer_line_text(buffer, i, &text_length);
        flat += text_length + (end == LINE_END_CRLF ? 2 :
                               end == LINE_END_NONE ? 0 : 1);
    }

    return flat;
}


/* Choose a valid position; "flat" is its distance from the start of the text
 * in bytes. */
static void
random_position(const struct buffer *buffer, uint32_t *state, size_t *line,
                size_t *offset, size_t *flat)
{
    size_t choices = buffer_cursor_lines(buffer);
    size_t length = 0;

    *line = random_below(state, choices);
    *offset = 0;
    if (buffer_line_text(buffer, *line, &length) != NULL) {
        *offset = random_below(state, length + 1);
    }
    *flat = line_start(buffer, *line) + *offset;
}


static void
model_replace(struct model *model, size_t from, size_t to, const char *bytes,
              size_t length)
{
    size_t tail = model->length - to;
    size_t new_length = model->length - (to - from) + length;
    char *larger;

    /* The block grows before the tail moves, and shrinks after it. */
    if (new_length > model->length) {
        larger = realloc(model->bytes, new_length + 1);
        CHECK(larger != NULL);
        model->bytes = larger;
    }
    memmove(model->bytes + from + length, model->bytes + to, tail);
    memcpy(model->bytes + from, bytes, length);
    if (new_length < model->length) {
        larger = realloc(model->bytes, new_length + 1);
        CHECK(larger != NULL);
        model->bytes = larger;
    }
    model->length = new_length;
}


static void
random_bytes(uint32_t *state, char *bytes, size_t length)
{
    static const char alphabet[] = {'a', 'b', 'c', '\n', '\r', '\t', '\0',
                                    '\x1a', '\xc3', '\xa9', ' '};
    size_t i;

    for (i = 0; i < length; i++) {
        bytes[i] = alphabet[random_below(state, sizeof alphabet)];
    }
}


/* True if the bytes end with a line end (LF or CR). */
static int
ends_with_line_end(const char *bytes, size_t length)
{
    return length > 0 && (bytes[length - 1] == '\n' ||
                          bytes[length - 1] == '\r');
}


/* The size in bytes of the end of a line. */
static size_t
end_length(const struct buffer *buffer, size_t line)
{
    enum line_end end = buffer_line_end(buffer, line);

    return end == LINE_END_CRLF ? 2 : end == LINE_END_NONE ? 0 : 1;
}


/*
 * Apply one random edit to the buffer and to the model, which holds the same
 * text as a plain array of bytes.  The model is the simplest thing that can
 * work: an edit is the replacement of a range of bytes.
 */
static void
random_edit(struct buffer *buffer, struct model *model, uint32_t *state,
            size_t *kind_used)
{
    size_t line;
    size_t offset;
    size_t flat;
    size_t end_line;
    size_t end_offset;
    size_t end_flat;
    size_t length = random_below(state, 7);
    size_t kind = random_below(state, 9);
    size_t lines = buffer_line_count(buffer);
    char bytes[8];

    random_bytes(state, bytes, length);
    random_position(buffer, state, &line, &offset, &flat);
    random_position(buffer, state, &end_line, &end_offset, &end_flat);
    if (end_flat < flat) {
        size_t t;

        t = line; line = end_line; end_line = t;
        t = offset; offset = end_offset; end_offset = t;
        t = flat; flat = end_flat; end_flat = t;
    }
    *kind_used = kind;
    snprintf(last_edit, sizeof last_edit,
             "kind %zu at (%zu,%zu)-(%zu,%zu) flat %zu-%zu with %zu bytes",
             kind, line, offset, end_line, end_offset, flat, end_flat,
             length);
    {
        size_t shown = model->length < sizeof before_text / 2 ?
            model->length : sizeof before_text / 2;
        size_t i;

        before_text[0] = '\0';
        for (i = 0; i < shown; i++) {
            char one[8];

            snprintf(one, sizeof one, "%02x",
                     conv_uint(model->bytes[i] & 0xff));
            strcat(before_text, one);
        }
    }

    switch (kind) {
    case 0:
    case 1:
        CHECK(buffer_insert(buffer, line, offset, bytes, length) == 0);
        model_replace(model, flat, flat, bytes, length);
        break;
    case 2:
        CHECK(buffer_delete(buffer, line, offset, end_line, end_offset) == 0);
        model_replace(model, flat, end_flat, "", 0);
        break;
    case 3:
        CHECK(buffer_replace(buffer, line, offset, end_line, end_offset,
                             bytes, length) == 0);
        model_replace(model, flat, end_flat, bytes, length);
        break;
    case 4:
        CHECK(buffer_split_line(buffer, line, offset) == 0);
        model_replace(model, flat, flat, "\n", 1);
        break;
    case 5:
        if (lines > 0) {
            size_t where = random_below(state, lines);
            size_t text_length = 0;
            size_t from;

            buffer_line_text(buffer, where, &text_length);
            from = line_start(buffer, where) + text_length;
            if (where + 1 == lines && end_length(buffer, where) == 0) {
                CHECK(buffer_join_lines(buffer, where) == 1);
            } else {
                size_t gone = end_length(buffer, where);

                CHECK(buffer_join_lines(buffer, where) == 0);
                model_replace(model, from, from + gone, "", 0);
            }
        }
        break;
    case 6:
        if (lines > 0) {
            size_t where = random_below(state, lines);
            size_t text_length = 0;
            size_t from = line_start(buffer, where);

            buffer_line_text(buffer, where, &text_length);
            CHECK(buffer_replace_line(buffer, where, bytes, length) == 0);
            model_replace(model, from, from + text_length, bytes, length);
        }
        break;
    case 7:
        if (lines > 0) {
            size_t where = random_below(state, lines);
            size_t count = 1 + random_below(state, 4);
            size_t from = line_start(buffer, where);
            size_t to = where + count >= lines ? model->length :
                line_start(buffer, where + count);

            CHECK(buffer_delete_lines(buffer, where, count) == 0);
            model_replace(model, from, to, "", 0);
        }
        break;
    default: {
        size_t where = random_below(state, buffer_cursor_lines(buffer));
        size_t from = line_start(buffer, where);
        size_t last = 0;
        char block[16];
        size_t used = length;

        memcpy(block, bytes, length);
        LMSB_UNUSED(last);
        /* Bytes which do not end in a line end get the default end; no
         * bytes at all make one empty line. */
        if (length == 0 || !ends_with_line_end(bytes, length)) {
            block[used++] = '\n';
        }
        CHECK(buffer_insert_lines(buffer, where, bytes, length) == 0);
        model_replace(model, from, from, block, used);
        break;
    }
    }
}


static void
run_model(uint32_t seed, size_t steps)
{
    struct buffer *buffer = buffer_new();
    struct buffer *copy = buffer_new();
    struct model model = {NULL, 0};
    struct log log;
    uint32_t state = seed;
    size_t step;
    int before = failures;

    memset(&log, 0, sizeof log);
    log.copy = copy;
    model.bytes = malloc(1);
    buffer_set_observer(buffer, observe, &log);

    for (step = 0; step < steps; step++) {
        size_t kind = 0;
        size_t got_length = 0;
        char *got;

        random_edit(buffer, &model, &state, &kind);
        got = buffer_to_bytes(buffer, &got_length);
        CHECK(got != NULL && got_length == model.length &&
              memcmp(got, model.bytes, got_length) == 0);
        free(got);

        /* The observer saw every change: its copy is the same. */
        got = buffer_to_bytes(copy, &got_length);
        CHECK(got != NULL && got_length == model.length &&
              memcmp(got, model.bytes, got_length) == 0);
        free(got);
        CHECK(buffer_size(buffer) == model.length);
        if (failures != before) {
            size_t i;

            printf("model failed: seed %u step %zu kind %zu\n  %s\n",
                   conv_uint(seed), step, kind, last_edit);
            printf("  before %s\n  model  ", before_text);
            for (i = 0; i < model.length && i < 400; i++) {
                printf("%02x", conv_uint(model.bytes[i] & 0xff));
            }
            printf("\n  buffer ");
            got = buffer_to_bytes(buffer, &got_length);
            for (i = 0; got != NULL && i < got_length && i < 400; i++) {
                printf("%02x", conv_uint(got[i] & 0xff));
            }
            printf("\n");
            free(got);
            break;
        }
    }

    free(model.bytes);
    buffer_free(buffer);
    buffer_free(copy);
}


/* ---- A big buffer ---- */

static void
test_big(void)
{
    enum { LINES = 300000, FAR_EDITS = 400, LONG_LINE = 3000000 };
    struct buffer *buffer = buffer_new();
    char *text = malloc(conv_size(LINES) * 12 + 1);
    size_t used = 0;
    size_t i;
    uint32_t state = 12345;
    size_t expected_size;
    size_t removed = 0;
    size_t length = 0;
    const char *got;
    char *whole;

    CHECK(buffer != NULL && text != NULL);
    for (i = 0; i < LINES; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    expected_size = used;
    CHECK(buffer_load_bytes(buffer, text, used) == 0);
    CHECK(buffer_line_count(buffer) == LINES);
    CHECK(buffer_size(buffer) == expected_size);
    LINE_IS(buffer, 0, "line 0");
    LINE_IS(buffer, 123456, "line 123456");
    LINE_IS(buffer, LINES - 1, "line 299999");

    /* Lines made and removed in the middle, then many edits far apart. */
    CHECK(buffer_insert_lines(buffer, 150000, "inserted\n", 9) == 0);
    CHECK(buffer_line_count(buffer) == LINES + 1);
    LINE_IS(buffer, 150000, "inserted");
    LINE_IS(buffer, 150001, "line 150000");
    for (i = 1000; i < 6000; i++) {
        char one[32];

        removed += conv_size(sprintf(one, "line %zu\n", i));
    }
    CHECK(buffer_delete_lines(buffer, 1000, 5000) == 0);
    CHECK(buffer_line_count(buffer) == LINES + 1 - 5000);
    LINE_IS(buffer, 999, "line 999");
    LINE_IS(buffer, 1000, "line 6000");
    for (i = 0; i < FAR_EDITS; i++) {
        size_t line = random_below(&state, buffer_line_count(buffer));

        CHECK(buffer_insert(buffer, line, 0, "+", 1) == 0);
        got = buffer_line_text(buffer, line, &length);
        CHECK(got != NULL && got[0] == '+');
    }
    CHECK(buffer_size(buffer) == expected_size + 9 - removed + FAR_EDITS);
    CHECK(buffer_delete(buffer, 0, 0, buffer_line_count(buffer), 0) == 0);
    CHECK(buffer_line_count(buffer) == 0);
    CHECK(buffer_size(buffer) == 0);
    free(text);

    /* A line of some megabytes, edited in the middle and at its ends. */
    text = malloc(LONG_LINE + 3);
    CHECK(text != NULL);
    memset(text, 'x', LONG_LINE);
    text[LONG_LINE] = '\r';
    text[LONG_LINE + 1] = '\n';
    CHECK(buffer_load_bytes(buffer, text, LONG_LINE + 2) == 0);
    CHECK(buffer_line_count(buffer) == 1);
    CHECK(buffer_end_column(buffer, 0) == LONG_LINE);
    for (i = 0; i < 100; i++) {
        CHECK(buffer_insert(buffer, 0, LONG_LINE / 2, "ab", 2) == 0);
    }
    CHECK(buffer_insert(buffer, 0, 0, "<", 1) == 0);
    got = buffer_line_text(buffer, 0, &length);
    CHECK(got != NULL && length == LONG_LINE + 201);
    CHECK(got[0] == '<' && got[LONG_LINE / 2 + 1] == 'a');
    CHECK(buffer_split_line(buffer, 0, LONG_LINE / 2) == 0);
    CHECK(buffer_line_count(buffer) == 2);
    CHECK(buffer_join_lines(buffer, 0) == 0);
    whole = buffer_to_bytes(buffer, &length);
    CHECK(whole != NULL && length == LONG_LINE + 201 + 2);
    CHECK(whole == NULL || (whole[length - 2] == '\r' &&
                            whole[length - 1] == '\n'));
    free(whole);
    free(text);
    buffer_free(buffer);
}


/* ---- A file of 16 MB ---- */

/*
 * The documented size of a file which lmsb edits is 16 MB: the buffer has no
 * limit of its own, and this test shows that a whole file of that size, and
 * one line of that size, load, edit and save without a loss.
 */
static void
test_sixteen_megabytes(void)
{
    enum { MEGABYTES = 16 * 1024 * 1024 };
    struct buffer *buffer = buffer_new();
    char *text = malloc(MEGABYTES);
    char *whole;
    size_t used = 0;
    size_t length = 0;
    size_t i = 0;

    CHECK(buffer != NULL && text != NULL);

    /* Many lines, of different lengths and with every kind of line end. */
    while (used + 40 < MEGABYTES) {
        const char *end = (i % 3 == 0) ? "\n" : (i % 3 == 1) ? "\r\n" : "\r";

        used += conv_size(sprintf(text + used, "line %zu %.*s%s", i,
                                  conv_uint_to_int(i % 20),
                                  "                    ", end));
        i++;
    }
    memset(text + used, 'z', MEGABYTES - used);
    used = MEGABYTES;
    CHECK(buffer_load_bytes(buffer, text, used) == 0);
    CHECK(buffer_size(buffer) == MEGABYTES);
    CHECK(buffer_insert_lines(buffer, buffer_line_count(buffer) / 2,
                              "middle\n", 7) == 0);
    CHECK(buffer_delete_lines(buffer, buffer_line_count(buffer) / 2, 1) == 0);
    whole = buffer_to_bytes(buffer, &length);
    CHECK(whole != NULL && length == MEGABYTES);
    CHECK(whole == NULL || memcmp(whole, text, MEGABYTES) == 0);
    free(whole);

    /* One line of 16 MB, edited at its start, middle and end. */
    memset(text, 'x', MEGABYTES);
    CHECK(buffer_load_bytes(buffer, text, MEGABYTES) == 0);
    CHECK(buffer_line_count(buffer) == 1);
    CHECK(buffer_size(buffer) == MEGABYTES);
    CHECK(buffer_insert(buffer, 0, 0, "<", 1) == 0);
    CHECK(buffer_insert(buffer, 0, MEGABYTES / 2, "||", 2) == 0);
    CHECK(buffer_insert(buffer, 0, MEGABYTES + 3, ">", 1) == 0);
    CHECK(buffer_split_line(buffer, 0, MEGABYTES / 2) == 0);
    CHECK(buffer_join_lines(buffer, 0) == 0);
    whole = buffer_to_bytes(buffer, &length);
    CHECK(whole != NULL && length == conv_size(MEGABYTES) + 4);
    CHECK(whole == NULL || (whole[0] == '<' && whole[length - 1] == '>' &&
                            whole[MEGABYTES / 2] == '|' &&
                            whole[MEGABYTES / 2 + 1] == '|'));
    free(whole);
    free(text);
    buffer_free(buffer);
}


/* ---- More than one observer ---- */

struct order_log {
    int calls[8];
    size_t count;
};

struct tagged {
    struct order_log *order;
    int tag;
    struct log log;
};


static void
observe_tagged(void *context, const struct change *change)
{
    struct tagged *tagged = context;

    tagged->order->calls[tagged->order->count] = tagged->tag;
    tagged->order->count++;
    observe(&tagged->log, change);
}


static void
test_extra_observers(void)
{
    struct buffer *buffer = buffer_new();
    struct order_log order;
    struct tagged first;
    struct tagged second;
    struct tagged third;
    struct tagged more[BUFFER_EXTRA_OBSERVERS];
    size_t i;

    CHECK(buffer != NULL);
    memset(&order, 0, sizeof order);
    memset(&first, 0, sizeof first);
    memset(&second, 0, sizeof second);
    memset(&third, 0, sizeof third);
    first.order = &order;
    first.tag = 1;
    second.order = &order;
    second.tag = 2;
    third.order = &order;
    third.tag = 3;

    /* An added observer alone hears everything, also the bytes of a
     * deletion. */
    CHECK(buffer_add_observer(buffer, observe_tagged, &second) == 0);
    CHECK(buffer_load_bytes(buffer, "hello\nworld\n", 12) == 0);
    CHECK(second.log.count == 1);
    CHECK(second.log.last.kind == CHANGE_RESET);
    CHECK(buffer_delete(buffer, 0, 1, 1, 2) == 0);
    CHECK(second.log.count == 2);
    CHECK(second.log.last.kind == CHANGE_DELETE);
    CHECK(second.log.last.length == 7);
    CHECK(second.log.last.bytes != NULL &&
          memcmp(second.log.last.bytes, "ello\nwo", 7) == 0);

    /* The first observer is called first, then the added ones in order, and
     * buffer_set_observer works as before. */
    buffer_set_observer(buffer, observe_tagged, &first);
    CHECK(buffer_add_observer(buffer, observe_tagged, &third) == 0);
    order.count = 0;
    CHECK(buffer_insert(buffer, 0, 0, "x", 1) == 0);
    CHECK(order.count == 3);
    CHECK(order.calls[0] == 1 && order.calls[1] == 2 && order.calls[2] == 3);
    CHECK(first.log.count == 1 && second.log.count == 3 &&
          third.log.count == 1);

    /* The same observer and context twice count once. */
    CHECK(buffer_add_observer(buffer, observe_tagged, &third) == 0);
    order.count = 0;
    CHECK(buffer_insert(buffer, 0, 0, "y", 1) == 0);
    CHECK(order.count == 3);

    /* Removing one leaves the others; removing what is not there is
     * harmless; the observer of buffer_set_observer is not touched. */
    buffer_remove_observer(buffer, observe_tagged, &second);
    buffer_remove_observer(buffer, observe_tagged, &second);
    buffer_remove_observer(buffer, observe, &second);
    order.count = 0;
    CHECK(buffer_insert(buffer, 0, 0, "z", 1) == 0);
    CHECK(order.count == 2);
    CHECK(order.calls[0] == 1 && order.calls[1] == 3);
    buffer_set_observer(buffer, NULL, NULL);
    order.count = 0;
    CHECK(buffer_insert(buffer, 0, 0, "w", 1) == 0);
    CHECK(order.count == 1 && order.calls[0] == 3);
    buffer_remove_observer(buffer, observe_tagged, &third);
    order.count = 0;
    CHECK(buffer_insert(buffer, 0, 0, "v", 1) == 0);
    CHECK(order.count == 0);

    /* The table has a limit, and a freed place can be used again. */
    memset(more, 0, sizeof more);
    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        more[i].order = &order;
        more[i].tag = conv_uint_to_int(i);
        CHECK(buffer_add_observer(buffer, observe_tagged, &more[i]) == 0);
    }
    CHECK(buffer_add_observer(buffer, observe_tagged, &first) != 0);
    buffer_remove_observer(buffer, observe_tagged, &more[3]);
    CHECK(buffer_add_observer(buffer, observe_tagged, &first) == 0);
    for (i = 0; i < BUFFER_EXTRA_OBSERVERS; i++) {
        buffer_remove_observer(buffer, observe_tagged, &more[i]);
    }
    buffer_remove_observer(buffer, observe_tagged, &first);
    buffer_free(buffer);
}


/* The line of an old number, or 100 + the result when it is not found. */
static size_t
old_line(struct buffer *buffer, size_t number)
{
    size_t line = 0;
    int found = buffer_old_line(buffer, number, &line);

    return found == BUFFER_OLD_FOUND ? line : 100 + conv_size(found);
}


/* Old line numbers (worklist C66): the numbers of the lines when the text was
 * loaded or last saved. */
static void
test_old_lines(void)
{
    struct buffer *buffer = buffer_new();
    size_t line = 7;

    CHECK(buffer != NULL);
    CHECK(buffer_load_bytes(buffer, "a\nb\nc\nd\ne\nf\n", 12) == 0);

    /* Nothing changed: the number is the number (from 0 in the result). */
    CHECK(old_line(buffer, 1) == 0);
    CHECK(old_line(buffer, 6) == 5);

    /* Beyond the lines: the last line a cursor can stand on, which is the
     * empty line after the last line end. */
    CHECK(buffer_old_line(buffer, 7, &line) == BUFFER_OLD_BEYOND);
    CHECK(line == 6);
    CHECK(buffer_old_line(buffer, 99, &line) == BUFFER_OLD_BEYOND);
    CHECK(line == 6);
    CHECK(buffer_old_line(buffer, 0, &line) == BUFFER_OLD_UNKNOWN);

    /* Lines put in at the start of line 1 are before it. */
    CHECK(buffer_insert(buffer, 0, 0, "\n\n", 2) == 0);
    CHECK(old_line(buffer, 1) == 2);
    CHECK(old_line(buffer, 6) == 7);
    CHECK(buffer_old_line(buffer, 7, &line) == BUFFER_OLD_BEYOND);
    CHECK(line == 8);

    /* A line split inside keeps its number on the first part. */
    CHECK(buffer_insert(buffer, 3, 0, "xy", 2) == 0);
    CHECK(buffer_split_line(buffer, 3, 1) == 0);
    CHECK(old_line(buffer, 2) == 3);
    CHECK(old_line(buffer, 3) == 5);

    /* The lines are joined again: the number of the first part stays. */
    CHECK(buffer_join_lines(buffer, 3) == 0);
    CHECK(old_line(buffer, 2) == 3);
    CHECK(old_line(buffer, 3) == 4);

    /* Taking a line away loses its number, and the lines after it move up. */
    CHECK(buffer_delete_lines(buffer, 4, 1) == 0);
    CHECK(old_line(buffer, 3) == 100 + BUFFER_OLD_GONE);
    CHECK(old_line(buffer, 4) == 4);
    CHECK(old_line(buffer, 6) == 6);

    /* Joining the empty line of the start with the one after it: the line
     * which starts in its first column is the one kept. */
    CHECK(buffer_join_lines(buffer, 0) == 0);
    CHECK(old_line(buffer, 1) == 1);
    CHECK(buffer_join_lines(buffer, 0) == 0);
    CHECK(old_line(buffer, 1) == 0);

    /* Saving starts the numbers again, as the lines are. */
    buffer_mark_saved(buffer);
    CHECK(old_line(buffer, 1) == 0);
    CHECK(old_line(buffer, 3) == 2);
    CHECK(buffer_insert(buffer, 0, 0, "\n", 1) == 0);
    CHECK(old_line(buffer, 1) == 1);
    CHECK(old_line(buffer, 3) == 3);
    buffer_mark_saved(buffer);
    CHECK(buffer_delete_lines(buffer, 0, 1) == 0);
    CHECK(old_line(buffer, 1) == 100 + BUFFER_OLD_GONE);
    CHECK(old_line(buffer, 2) == 0);

    /* Loading again starts the numbers again too. */
    CHECK(buffer_load_bytes(buffer, "p\nq\n", 4) == 0);
    CHECK(old_line(buffer, 2) == 1);
    buffer_free(buffer);

    /* A new buffer which is typed into: its lines are new, but the text of
     * the lines at the end is found (they count as loaded as empty). */
    buffer = buffer_new();
    CHECK(buffer != NULL);
    CHECK(buffer_insert(buffer, 0, 0, "one\ntwo\n", 8) == 0);
    CHECK(buffer_old_line(buffer, 1, &line) == BUFFER_OLD_BEYOND);
    buffer_free(buffer);
}


int
main(void)
{
    test_round_trip();
    test_file_descriptors();
    test_characters_and_columns();
    test_wide_and_combining();
    test_padding();
    test_editing();
    test_observer();
    test_extra_observers();
    test_old_lines();
    test_ends_report();
    test_big();
    test_sixteen_megabytes();
    {
        uint32_t seed;

        for (seed = 1; seed <= 12; seed++) {
            run_model(seed, 4000);
        }
    }

    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
