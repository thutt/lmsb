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
 * Unit test of the text formatting (wrap.h): reformatting on tables of text
 * (long words, UTF-8, tabs, indents, hanging indents, empty lines, margins at
 * the edges, line ends, justification), blocks of lines, paragraph bounds,
 * centering, the break of a line while typing, and properties on generated
 * text.  No display is needed.
 */

#include "check.h"
#include "wrap.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct format_case {
    const char *name;
    const char *input;
    size_t margin;
    int justify;
    const char *expected;
};

static const struct format_case format_cases[] = {
    { "split", "aaa bbb ccc ddd\n", 8, 0, "aaa bbb\nccc ddd\n" },
    { "join", "aaa\nbbb\nccc\n", 20, 0, "aaa bbb ccc\n" },
    { "long word", "short extraordinarily x\n", 10, 0,
      "short\nextraordinarily\nx\n" },
    { "indent kept", "    one two three four five\n", 16, 0,
      "    one two\n    three four\n    five\n" },
    { "hanging indent", "- item one is long\n  continued here\n", 12, 0,
      "- item one\n  is long\n  continued\n  here\n" },
    { "hanging joins", "aaa\n  bbb\n  ccc\n", 40, 0, "aaa bbb ccc\n" },
    { "hanging kept", "- aaa bbb ccc\n  ddd\n", 9, 0,
      "- aaa bbb\n  ccc ddd\n" },
    { "empty line ends", "a b\n\nc d\n", 20, 0, "a b\n\nc d\n" },
    { "blank line ends", "a\n  \nb\n", 20, 0, "a\n  \nb\n" },
    { "indent change starts", "aaa\nbbb\n  ccc\n", 40, 0,
      "aaa bbb\n  ccc\n" },
    { "indent change after hang", "aaa\n  bbb\nddd\n", 40, 0,
      "aaa bbb\nddd\n" },
    { "tab indent", "\tone two three\n", 20, 0, "\tone two\n\tthree\n" },
    { "tabs between words", "a\t\tb\n", 20, 0, "a b\n" },
    { "utf8 columns", "\xc3\xa9\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\xc3\xa0 "
      "\xc3\xa7\xc3\xa7\xc3\xa7\n", 7, 0,
      "\xc3\xa9\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\xc3\xa0\n"
      "\xc3\xa7\xc3\xa7\xc3\xa7\n" },
    { "utf8 four byte", "\xf0\x9f\x98\x80\xf0\x9f\x98\x80 b c\n", 3, 0,
      "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\nb c\n" },
    { "invalid byte", "a\xff b\n", 3, 0, "a\xff\nb\n" },
    { "margin two", "ab cd e\n", 2, 0, "ab\ncd\ne\n" },
    { "word wider than margin", "abc d\n", 2, 0, "abc\nd\n" },
    { "fits exactly", "aaaa bbbb\n", 9, 0, "aaaa bbbb\n" },
    { "one short", "aaaa bbbb\n", 8, 0, "aaaa\nbbbb\n" },
    { "indent as wide as margin", "    a b\n", 4, 0, "    a\n    b\n" },
    { "trailing blanks go", "aaa   \nbbb  \n", 20, 0, "aaa bbb\n" },
    { "crlf kept", "a b\r\nc d\r\n", 20, 0, "a b c d\r\n" },
    { "crlf made", "a b c d\r\n", 3, 0, "a b\r\nc d\r\n" },
    { "cr made", "a b c d\r", 3, 0, "a b\rc d\r" },
    { "no final end", "aaa bbb ccc", 7, 0, "aaa bbb\nccc" },
    { "empty", "", 10, 0, "" },
    { "only empty lines", "\n\n", 10, 0, "\n\n" },
    { "second paragraph", "aa bb\n\ncc dd ee\nff\n", 5, 0,
      "aa bb\n\ncc dd\nee ff\n" },
    { "text before and after", "x\n\naaa\nbbb\n\ny\n", 20, 0,
      "x\n\naaa bbb\n\ny\n" },
    { "justify exact", "aaa bbb ccc ddd eee\n", 11, 1,
      "aaa bbb ccc\nddd eee\n" },
    { "justify two words", "aaa bbb ccc ddd eee\n", 10, 1,
      "aaa    bbb\nccc    ddd\neee\n" },
    { "justify even", "aa bb cc dd\n", 10, 1, "aa  bb  cc\ndd\n" },
    { "justify uneven", "aa bb cc ddd\n", 11, 1, "aa  bb   cc\nddd\n" },
    { "justify one word", "aaaaaaaaa bb cc\n", 9, 1, "aaaaaaaaa\nbb cc\n" },
    { "justify indent", "  aa bb cc dd\n", 12, 1, "  aa  bb  cc\n  dd\n" },
    { "justify last line", "aa bb\n", 20, 1, "aa bb\n" },
    { "justify long word", "aaaaaaaaaaaa bb\n", 5, 1, "aaaaaaaaaaaa\nbb\n" },
    { "justify utf8", "\xc3\xa9\xc3\xa9 bb cc\n", 7, 1,
      "\xc3\xa9\xc3\xa9   bb\ncc\n" }
};


static void
test_formats(void)
{
    size_t i;

    for (i = 0; i < sizeof format_cases / sizeof format_cases[0]; i++) {
        const struct format_case *test = &format_cases[i];
        char *out = NULL;
        size_t length = 0;
        char *again = NULL;

        CHECK(wrap_text(test->input, strlen(test->input), test->margin,
                        test->justify, &out, &length) == 0);
        if (out == NULL) {
            continue;
        }
        if (strcmp(out, test->expected) != 0) {
            printf("  case \"%s\": got \"%s\"\n", test->name, out);
        }
        CHECK_TEXT(out, test->expected);
        CHECK(length == strlen(out));
        /* A text which is formatted is not changed by formatting again,
         * except by justification, which is not stable for the last line of
         * a paragraph which was joined. */
        if (test->justify == 0 &&
            strncmp(test->name, "indent change", 13) != 0) {
            CHECK(wrap_text(out, strlen(out), test->margin, 0, &again,
                            NULL) == 0);
            if (again != NULL) {
                CHECK_TEXT(again, out);
            }
            free(again);
        }
        free(out);
    }
}


/* A buffer with a text. */
static struct buffer *
make_buffer(const char *text)
{
    struct buffer *buffer = buffer_new();

    CHECK(buffer != NULL);
    if (buffer != NULL) {
        CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);
    }

    return buffer;
}


static int
text_is(const struct buffer *buffer, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(buffer, &length);
    int same = length == strlen(text) &&
        (length == 0 || memcmp(got, text, length) == 0);

    if (same == 0) {
        printf("  buffer has \"");
        if (got != NULL) {
            fwrite(got, 1, length, stdout);
        }
        printf("\"\n");
    }
    free(got);

    return same;
}


static void
test_bounds(void)
{
    struct buffer *buffer = make_buffer("a\nb\n\nc\n  d\n  e\nf\n");
    size_t first = 99;
    size_t last = 99;

    /* The paragraphs: 0-1, 3-5 (a hanging indent), 6. */
    CHECK(wrap_paragraph_bounds(buffer, 0, &first, &last) == 0);
    CHECK(first == 0 && last == 1);
    CHECK(wrap_paragraph_bounds(buffer, 1, &first, &last) == 0);
    CHECK(first == 0 && last == 1);
    first = 99;
    last = 99;
    CHECK(wrap_paragraph_bounds(buffer, 2, &first, &last) != 0);
    CHECK(first == 99 && last == 99);
    CHECK(wrap_paragraph_bounds(buffer, 3, &first, &last) == 0);
    CHECK(first == 3 && last == 5);
    CHECK(wrap_paragraph_bounds(buffer, 5, &first, &last) == 0);
    CHECK(first == 3 && last == 5);
    CHECK(wrap_paragraph_bounds(buffer, 4, &first, &last) == 0);
    CHECK(first == 3 && last == 5);
    CHECK(wrap_paragraph_bounds(buffer, 6, &first, &last) == 0);
    CHECK(first == 6 && last == 6);
    CHECK(wrap_paragraph_bounds(buffer, 7, &first, &last) != 0);
    CHECK(wrap_paragraph_bounds(buffer, 1000, &first, &last) != 0);
    CHECK(wrap_line_empty(buffer, 2) != 0);
    CHECK(wrap_line_empty(buffer, 0) == 0);
    CHECK(wrap_line_empty(buffer, 1000) != 0);
    buffer_free(buffer);

    /* Lines which differ in indent are paragraphs of their own, also when
     * they are in a run without an empty line. */
    buffer = make_buffer("    a\nb\nc\n    d\n");
    CHECK(wrap_paragraph_bounds(buffer, 1, &first, &last) == 0);
    CHECK(first == 0 && last == 2);
    CHECK(wrap_paragraph_bounds(buffer, 3, &first, &last) == 0);
    CHECK(first == 3 && last == 3);
    buffer_free(buffer);

    /* The first line of a paragraph does not take the lines above it. */
    buffer = make_buffer("x\n  y\n  z\nw\n");
    CHECK(wrap_paragraph_bounds(buffer, 2, &first, &last) == 0);
    CHECK(first == 0 && last == 2);
    CHECK(wrap_paragraph_bounds(buffer, 3, &first, &last) == 0);
    CHECK(first == 3 && last == 3);
    buffer_free(buffer);
}


static void
test_blocks(void)
{
    struct buffer *buffer = make_buffer("a\nb\n\nc\nd\ne\n");
    size_t new_last = 99;

    /* Only the lines of the range are used: a paragraph does not reach out of
     * it. */
    CHECK(wrap_reformat(buffer, 0, 1, 20, 0, &new_last) == 0);
    CHECK(new_last == 0);
    CHECK(text_is(buffer, "a b\n\nc\nd\ne\n"));
    CHECK(wrap_reformat(buffer, 2, 3, 20, 0, &new_last) == 0);
    CHECK(new_last == 2);
    CHECK(text_is(buffer, "a b\n\nc d\ne\n"));

    /* The range may be beyond the end: it is cut. */
    CHECK(wrap_reformat(buffer, 0, 100, 20, 0, &new_last) == 0);
    CHECK(new_last == 2);
    CHECK(text_is(buffer, "a b\n\nc d e\n"));

    /* A range with several paragraphs, and lines which grow. */
    buffer_free(buffer);
    buffer = make_buffer("aaa bbb ccc\n\nddd eee fff\nggg\n");
    CHECK(wrap_reformat(buffer, 0, 3, 7, 0, &new_last) == 0);
    CHECK(new_last == 4);
    CHECK(text_is(buffer, "aaa bbb\nccc\n\nddd eee\nfff ggg\n"));

    /* A range which ends at the first line of a paragraph does not take the
     * lines after it. */
    buffer_free(buffer);
    buffer = make_buffer("a\nb\nc\n");
    CHECK(wrap_reformat(buffer, 0, 0, 20, 0, &new_last) == 0);
    CHECK(new_last == 0);
    CHECK(text_is(buffer, "a\nb\nc\n"));
    CHECK(wrap_reformat(buffer, 1, 1, 20, 0, &new_last) == 0);
    CHECK(text_is(buffer, "a\nb\nc\n"));
    buffer_free(buffer);
    buffer = make_buffer("aaa bbb ccc\n\nddd eee fff\nggg\n");
    CHECK(wrap_reformat(buffer, 0, 3, 7, 0, &new_last) == 0);

    /* Wrong arguments change nothing. */
    CHECK(wrap_reformat(buffer, 3, 1, 20, 0, NULL) != 0);
    CHECK(wrap_reformat(buffer, 100, 200, 20, 0, NULL) != 0);
    CHECK(wrap_reformat(buffer, 0, 3, 1, 0, NULL) != 0);
    CHECK(wrap_reformat(buffer, 0, 3, WRAP_MARGIN_MAX + 1, 0, NULL) != 0);
    CHECK(text_is(buffer, "aaa bbb\nccc\n\nddd eee\nfff ggg\n"));
    CHECK(wrap_reformat_paragraph(buffer, 2, 20, 0, NULL) != 0);
    CHECK(wrap_reformat_paragraph(buffer, 0, 20, 0, &new_last) == 0);
    CHECK(new_last == 0);
    CHECK(text_is(buffer, "aaa bbb ccc\n\nddd eee\nfff ggg\n"));
    buffer_free(buffer);

    /* An empty buffer has nothing to format. */
    buffer = make_buffer("");
    CHECK(wrap_reformat(buffer, 0, 0, 20, 0, NULL) != 0);
    buffer_free(buffer);
}


/* The number of changes which a function makes is seen through the count of
 * the buffer: a text which is formatted is not touched. */
static void
test_no_change(void)
{
    struct buffer *buffer = make_buffer("aaa bbb\nccc\n\nddd\n");
    unsigned long count = buffer_change_count(buffer);

    CHECK(wrap_reformat(buffer, 0, 3, 7, 0, NULL) == 0);
    CHECK(buffer_change_count(buffer) == count);
    CHECK(wrap_center(buffer, 2, 20) == 0);
    CHECK(buffer_change_count(buffer) == count);
    CHECK(wrap_reformat(buffer, 0, 3, 11, 0, NULL) == 0);
    CHECK(buffer_change_count(buffer) != count);
    buffer_free(buffer);
}


struct center_case {
    const char *input;
    size_t margin;
    const char *expected;
};

static const struct center_case center_cases[] = {
    { "abc\n", 11, "    abc\n" },
    { "abcd\n", 11, "   abcd\n" },
    { "  abc  \n", 11, "    abc\n" },
    { "\t abc\t\n", 11, "    abc\n" },
    { "    abc\n", 11, "    abc\n" },
    { "abcdefghijkl\n", 11, "abcdefghijkl\n" },
    { "abcdefghijk\n", 11, "abcdefghijk\n" },
    { "abcdefghij\n", 11, "abcdefghij\n" },
    { "  abcdefghijkl  \n", 11, "abcdefghijkl\n" },
    { "   \n", 11, "\n" },
    { "\n", 11, "\n" },
    { "a b  c\n", 12, "   a b  c\n" },
    { "\xc3\xa9\xc3\xa9\n", 6, "  \xc3\xa9\xc3\xa9\n" },
    { "x\r\n", 5, "  x\r\n" },
    { "x", 5, "  x" },
    { "a\n", 2, "a\n" }
};


static void
test_center(void)
{
    size_t i;

    for (i = 0; i < sizeof center_cases / sizeof center_cases[0]; i++) {
        const struct center_case *test = &center_cases[i];
        struct buffer *buffer = make_buffer(test->input);

        CHECK(wrap_center(buffer, 0, test->margin) == 0);
        if (text_is(buffer, test->expected) == 0) {
            printf("  center case %zu\n", i);
        }
        CHECK(text_is(buffer, test->expected));
        buffer_free(buffer);
    }

    /* Only the line is changed, and a line which is not there is refused. */
    {
        struct buffer *buffer = make_buffer("a\nb\nc\n");

        CHECK(wrap_center(buffer, 1, 5) == 0);
        CHECK(text_is(buffer, "a\n  b\nc\n"));
        CHECK(wrap_center(buffer, 3, 5) != 0);
        CHECK(wrap_center(buffer, 1, 1) != 0);
        CHECK(wrap_center(buffer, 1, WRAP_MARGIN_MAX + 1) != 0);
        CHECK(text_is(buffer, "a\n  b\nc\n"));
        buffer_free(buffer);
    }
}


/* Centering between a left margin and the right margin. */
static void
test_center_between(void)
{
    struct buffer *buffer;

    /* Left zero is wrap_center; the space is the columns 11 to 40, so
     * "abc" goes to the offset 10 + (30 - 3) / 2 = 23. */
    buffer = make_buffer("abc\n");
    CHECK(wrap_center_between(buffer, 0, 10, 40) == 0);
    CHECK(text_is(buffer, "                       abc\n"));
    buffer_free(buffer);
    buffer = make_buffer("abc\n");
    CHECK(wrap_center_between(buffer, 0, 0, 40) == 0);
    CHECK(text_is(buffer, "                  abc\n"));
    buffer_free(buffer);

    /* A line as wide as the space or wider has no indent; a left margin
     * which is not before the right margin is no margin. */
    buffer = make_buffer("   abcdefghijklmnopqrstuvwxyzabcd   \n");
    CHECK(wrap_center_between(buffer, 0, 10, 40) == 0);
    CHECK(text_is(buffer, "abcdefghijklmnopqrstuvwxyzabcd\n"));
    buffer_free(buffer);
    buffer = make_buffer("abcdefghijklmnopqrstuvwxyzabc\n");
    CHECK(wrap_center_between(buffer, 0, 10, 40) == 0);
    CHECK(text_is(buffer, "          abcdefghijklmnopqrstuvwxyzabc\n"));
    buffer_free(buffer);
    buffer = make_buffer("ab\n");
    CHECK(wrap_center_between(buffer, 0, 40, 40) == 0);
    CHECK(text_is(buffer, "ab\n"));
    CHECK(wrap_center_between(buffer, 0, 50, 40) == 0);
    CHECK(text_is(buffer, "ab\n"));
    CHECK(wrap_center_between(buffer, 5, 10, 40) != 0);
    CHECK(wrap_center_between(buffer, 0, 10, 1) != 0);
    buffer_free(buffer);

    /* An empty line stays empty. */
    buffer = make_buffer("\n");
    CHECK(wrap_center_between(buffer, 0, 10, 40) == 0);
    CHECK(text_is(buffer, "\n"));
    buffer_free(buffer);
}


struct break_case {
    const char *input;
    size_t margin;
    int breaks;
    const char *expected;
};

static const struct break_case break_cases[] = {
    { "aaa bbb ccc\n", 7, 1, "aaa bbb\nccc\n" },
    { "aaa bbb ccc\n", 11, 0, "aaa bbb ccc\n" },
    { "aaa bbb ccc\n", 10, 1, "aaa bbb\nccc\n" },
    { "aaa bbb ccc", 7, 1, "aaa bbb\nccc" },
    { "    aaa bbb ccc\n", 9, 2, "    aaa\n    bbb\n    ccc\n" },
    { "abcdefghijk\n", 5, 0, "abcdefghijk\n" },
    { "abcdefghijk l\n", 5, 1, "abcdefghijk\nl\n" },
    { "aaa   bbb ccc\n", 7, 1, "aaa\nbbb ccc\n" },
    { "aaa bbb    ccc\n", 8, 1, "aaa bbb\nccc\n" },
    { "aaa\tbbb\n", 7, 1, "aaa\nbbb\n" },
    { "\taaa bbb\n", 11, 1, "\taaa\n\tbbb\n" },
    { "aaa bbb \n", 7, 0, "aaa bbb \n" },
    { "aaa bbb  x\r\n", 8, 1, "aaa bbb\r\nx\r\n" },
    { "\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0 cc\n", 5, 1,
      "\xc3\xa9\xc3\xa9 \xc3\xa0\xc3\xa0\ncc\n" },
    { "aaaaaaaaa b c d e\n", 5, 2, "aaaaaaaaa\nb c d\ne\n" },
    { "   \n", 2, 0, "   \n" }
};


static void
test_break(void)
{
    size_t i;

    for (i = 0; i < sizeof break_cases / sizeof break_cases[0]; i++) {
        const struct break_case *test = &break_cases[i];
        struct buffer *buffer = make_buffer(test->input);
        size_t end_line = 99;
        int breaks = wrap_break_line(buffer, 0, test->margin, &end_line);

        if (breaks != test->breaks || text_is(buffer, test->expected) == 0) {
            printf("  break case %zu: %d breaks\n", i, breaks);
        }
        CHECK(breaks == test->breaks);
        CHECK(text_is(buffer, test->expected));
        CHECK(test->breaks != 0 || end_line == 0);
        buffer_free(buffer);
    }
}


/* A generator of numbers which does not change from run to run. */
static uint32_t seed = 12345;

static uint32_t
next_random(void)
{
    seed = seed * 1103515245u + 12345u;

    return (seed >> 8) & 0xffffu;
}


/* A made up text: words of one to twelve letters (some are UTF-8), blanks of
 * one to three characters, some tabs, line breaks, and empty lines. */
static char *
make_text(size_t words)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyz";
    size_t size = words * 20 + 16;
    char *text = malloc(size);
    size_t at = 0;
    size_t i;

    if (text == NULL) {
        return NULL;
    }
    for (i = 0; i < words; i++) {
        uint32_t length = 1 + next_random() % 12;
        uint32_t k;
        uint32_t pick = next_random() % 10;

        for (k = 0; k < length; k++) {
            if (next_random() % 7 == 0) {
                memcpy(text + at, "\xc3\xa9", 2);
                at += 2;
            } else {
                text[at++] = letters[next_random() % 26];
            }
        }
        if (pick == 0) {
            text[at++] = '\n';
            text[at++] = '\n';
        } else if (pick < 3) {
            text[at++] = '\n';
        } else if (pick == 3) {
            text[at++] = '\t';
        } else {
            text[at++] = ' ';
        }
    }
    text[at] = '\0';

    return text;
}


/* The width of the text of a line which has no tab, in characters. */
static size_t
width_of(const char *text, size_t length)
{
    size_t width = 0;
    size_t offset = 0;

    while (offset < length) {
        offset += buffer_char_length(text, length, offset);
        width++;
    }

    return width;
}


/* The words of a text, joined by single spaces, which is what formatting must
 * keep (the empty lines are kept by the paragraphs). */
static char *
squeeze(const char *text)
{
    size_t length = strlen(text);
    char *out = malloc(length + 1);
    size_t at = 0;
    size_t i;
    int pending = 0;

    if (out == NULL) {
        return NULL;
    }
    for (i = 0; i < length; i++) {
        if (text[i] == ' ' || text[i] == '\t' || text[i] == '\n') {
            pending = at > 0;
        } else {
            if (pending != 0) {
                out[at++] = ' ';
                pending = 0;
            }
            out[at++] = text[i];
        }
    }
    out[at] = '\0';

    return out;
}


static void
test_generated(void)
{
    static const size_t margins[] = { 2, 3, 8, 20, 40, 79 };
    size_t m;
    int round;

    for (round = 0; round < 6; round++) {
        char *text = make_text(400);

        CHECK(text != NULL);
        if (text == NULL) {
            return;
        }
        for (m = 0; m < sizeof margins / sizeof margins[0]; m++) {
            int justify;

            for (justify = 0; justify < 2; justify++) {
                char *out = NULL;
                char *again = NULL;
                char *words_in = squeeze(text);
                char *words_out;
                const char *line;
                size_t length = 0;
                int bad_width = 0;

                CHECK(wrap_text(text, strlen(text), margins[m], justify,
                                &out, &length) == 0);
                if (out == NULL) {
                    free(words_in);
                    continue;
                }
                words_out = squeeze(out);
                CHECK(words_in != NULL && words_out != NULL);
                if (words_in != NULL && words_out != NULL) {
                    CHECK_TEXT(words_out, words_in);
                }

                /* No line is wider than the margin unless it is one word. */
                line = out;
                while (*line != '\0') {
                    size_t n = strcspn(line, "\n");

                    if (width_of(line, n) > margins[m] &&
                        memchr(line, ' ', n) != NULL &&
                        line[0] != ' ' && line[0] != '\t') {
                        bad_width++;
                    }
                    line += line[n] == '\0' ? n : n + 1;
                }
                CHECK(bad_width == 0);
                if (justify == 0) {
                    CHECK(wrap_text(out, strlen(out), margins[m], 0, &again,
                                    NULL) == 0);
                    if (again != NULL) {
                        CHECK_TEXT(again, out);
                    }
                    free(again);
                }
                free(words_in);
                free(words_out);
                free(out);
            }
        }
        free(text);
    }
}


/* A paragraph of three hundred thousand words takes a moment, not a minute. */
static void
test_big(void)
{
    size_t words = 300000;
    size_t size = words * 4 + 1;
    char *text = malloc(size);
    char *out = NULL;
    size_t length = 0;
    size_t i;
    size_t lines = 0;

    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    for (i = 0; i < words; i++) {
        memcpy(text + i * 4, "ab  ", 4);
    }
    text[size - 1] = '\0';
    CHECK(wrap_text(text, strlen(text), 70, 0, &out, &length) == 0);
    if (out != NULL) {
        for (i = 0; i < length; i++) {
            if (out[i] == '\n') {
                lines++;
            }
        }
        CHECK(lines == 13043);
    }
    free(out);
    free(text);
}


/* The margin counts columns: a wide character is two, a combining mark
 * none. */
static void
test_wide_words(void)
{
    struct buffer *buffer = make_buffer("\xe4\xb8\x96\xe4\xb8\x96 ab cd\n");
    size_t last = 0;

    CHECK(wrap_reformat(buffer, 0, 0, 6, 0, &last) == 0);
    CHECK(text_is(buffer, "\xe4\xb8\x96\xe4\xb8\x96\nab cd\n"));
    buffer_free(buffer);

    buffer = make_buffer("e\xcc\x81" "e\xcc\x81 ab cd\n");
    CHECK(wrap_reformat(buffer, 0, 0, 5, 0, &last) == 0);
    CHECK(text_is(buffer, "e\xcc\x81" "e\xcc\x81 ab\ncd\n"));
    buffer_free(buffer);

    buffer = make_buffer("\xe4\xb8\x96\n");
    CHECK(wrap_center(buffer, 0, 10) == 0);
    CHECK(text_is(buffer, "    \xe4\xb8\x96\n"));
    buffer_free(buffer);
}


int
main(void)
{
    test_formats();
    test_bounds();
    test_blocks();
    test_no_change();
    test_center();
    test_center_between();
    test_break();
    test_generated();
    test_big();
    test_wide_words();
    if (failures != 0) {
        printf("test_wrap: %d checks failed\n", failures);

        return 1;
    }
    printf("test_wrap: all checks passed\n");

    return 0;
}
