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
 * Unit test of the search of a buffer (src/search.c): direction, wrap, the
 * block in all its kinds, stepping, the search in a string, translate with
 * tags, case rules, confirmation and blocks, incremental search, and a
 * buffer of 300000 lines.  No display is needed.
 */

#include "buffer.h"
#include "check.h"
#include "marks.h"
#include "search.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct buffer *
make(const char *text)
{
    struct buffer *b = buffer_new();

    CHECK(b != NULL);
    CHECK(buffer_load_bytes(b, text, strlen(text)) == 0);

    return b;
}


static struct re_pos
at(size_t line, size_t offset)
{
    struct re_pos p;

    p.line = line;
    p.offset = offset;

    return p;
}


static struct search_options
options(enum re_syntax syntax, int fold)
{
    struct search_options o;

    search_options_default(&o);
    o.syntax = syntax;
    o.fold = fold;

    return o;
}


/* The whole text of a buffer, with line feeds for every line end. */
static char *
text_of(const struct buffer *b)
{
    size_t length;
    char *bytes = buffer_to_bytes(b, &length);
    char *copy = malloc(length + 1);

    memcpy(copy, bytes, length);
    copy[length] = '\0';
    free(bytes);

    return copy;
}


static void
expect_text(const struct buffer *b, const char *wanted, int line)
{
    char *got = text_of(b);

    if (strcmp(got, wanted) != 0) {
        printf("FAILED %s:%d: text \"%s\", wanted \"%s\"\n", __FILE__, line,
               got, wanted);
        failures++;
    }
    free(got);
}

#define EXPECT_TEXT(b, wanted) expect_text(b, wanted, __LINE__)


static void
test_find(void)
{
    struct buffer *b = make("one two\nthree two\nfour\n");
    struct search_options o = options(RE_BRIEF, 0);
    struct search_result r;

    CHECK(search_find(b, &o, "two", at(0, 0), 0, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 0 && r.start.offset == 4 && r.end.offset == 7);
    CHECK(r.length == 3 && r.wrapped == 0);
    CHECK(search_find(b, &o, "two", at(0, 5), 0, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 6);
    CHECK(search_find(b, &o, "two", at(1, 7), 0, NULL, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "two", at(1, 5), 1, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 0 && r.start.offset == 4);
    CHECK(search_find(b, &o, "two", at(1, 6), 1, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 6);
    CHECK(search_find(b, &o, "two", at(0, 3), 1, NULL, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "TWO", at(0, 0), 0, NULL, &r) ==
          SEARCH_NOT_FOUND);
    o.fold = 1;
    CHECK(search_find(b, &o, "TWO", at(0, 0), 0, NULL, &r) == SEARCH_FOUND);
    o.fold = 0;

    /* The line end is found with \n, and the last line of the buffer has a
     * virtual empty line after it. */
    CHECK(search_find(b, &o, "four\\n", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.end.line == 3 && r.end.offset == 0 && r.length == 5);
    CHECK(search_find(b, &o, "o\\nt", at(0, 0), 0, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 0 && r.start.offset == 6 && r.end.line == 1);
    CHECK(search_find(b, &o, "x", at(9, 0), 1, NULL, &r) == SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "o", at(3, 0), 1, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 2 && r.start.offset == 1);

    /* Wrap. */
    o.wrap = 1;
    CHECK(search_find(b, &o, "one", at(1, 0), 0, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 0 && r.wrapped == 1);
    CHECK(search_find(b, &o, "four", at(0, 0), 1, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 2 && r.wrapped == 1);
    CHECK(search_find(b, &o, "zzz", at(0, 0), 0, NULL, &r) ==
          SEARCH_NOT_FOUND);
    o.wrap = 0;

    /* Whole word and the kinds of pattern. */
    o.whole_word = 1;
    CHECK(search_find(b, &o, "on", at(0, 0), 0, NULL, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "one", at(0, 0), 0, NULL, &r) == SEARCH_FOUND);
    o.whole_word = 0;
    o.syntax = RE_POSIX;
    CHECK(search_find(b, &o, "t\\w+e", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.length == 5);
    o.syntax = RE_LITERAL;
    CHECK(search_find(b, &o, "t.o", at(0, 0), 0, NULL, &r) ==
          SEARCH_NOT_FOUND);
    o.syntax = RE_BRIEF;

    /* Errors and the cursor of the pattern. */
    CHECK(search_find(b, &o, "{", at(0, 0), 0, NULL, &r) ==
          SEARCH_BAD_PATTERN);
    CHECK(strcmp(r.message, "Mismatched braces or brackets.") == 0);
    CHECK(search_find(b, &o, "thr\\cee", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.cursor.line == 1 && r.cursor.offset == 3 && r.start.offset == 0);
    buffer_free(b);

    /* Nothing to find in an empty buffer. */
    b = make("");
    CHECK(search_find(b, &o, "a", at(0, 0), 0, NULL, &r) == SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "a", at(0, 0), 1, NULL, &r) == SEARCH_NOT_FOUND);
    buffer_free(b);
}


static void
test_step_and_position(void)
{
    struct buffer *b = make("a\xc3\xa9\xe2\x82\xac" "z\r\nxy\nq");
    struct re_pos p = at(0, 0);

    CHECK(search_step(b, &p, 0) != 0 && p.offset == 1);
    CHECK(search_step(b, &p, 0) != 0 && p.offset == 3);
    CHECK(search_step(b, &p, 0) != 0 && p.offset == 6);
    CHECK(search_step(b, &p, 0) != 0 && p.offset == 7);
    CHECK(search_step(b, &p, 0) != 0 && p.line == 1 && p.offset == 0);
    CHECK(search_step(b, &p, 1) != 0 && p.line == 0 && p.offset == 7);
    CHECK(search_step(b, &p, 1) != 0 && p.offset == 6);
    CHECK(search_step(b, &p, 1) != 0 && p.offset == 3);
    CHECK(search_step(b, &p, 1) != 0 && p.offset == 1);
    CHECK(search_step(b, &p, 1) != 0 && p.offset == 0);
    CHECK(search_step(b, &p, 1) == 0 && p.line == 0 && p.offset == 0);
    p = at(2, 1);
    CHECK(search_step(b, &p, 0) == 0 && p.line == 2 && p.offset == 1);
    p = at(1, 2);
    CHECK(search_step(b, &p, 0) != 0 && p.line == 2 && p.offset == 0);
    buffer_free(b);

    /* The position of a column: a tab covers several, a column beyond the
     * text is the end of it. */
    b = make("\tab\n");
    p = search_position(b, 0, 0);
    CHECK(p.offset == 0);
    p = search_position(b, 0, 4);
    CHECK(p.offset == 0);
    p = search_position(b, 0, 8);
    CHECK(p.offset == 1);
    p = search_position(b, 0, 9);
    CHECK(p.offset == 2);
    p = search_position(b, 0, 40);
    CHECK(p.offset == 3);
    buffer_free(b);
}


static struct mark_block
block(enum mark_kind kind, size_t line, size_t offset, size_t end_line,
      size_t end_offset)
{
    struct mark_block m;

    memset(&m, 0, sizeof m);
    m.kind = kind;
    m.line = line;
    m.offset = offset;
    m.end_line = end_line;
    m.end_offset = end_offset;

    return m;
}


static void
test_blocks(void)
{
    struct buffer *b = make("ab ab\nab ab\nab ab\nab ab\n");
    struct search_options o = options(RE_BRIEF, 0);
    struct search_result r;
    struct mark_block m;

    /* Characters: from (1,1) up to but not including (2,3). */
    m = block(MARK_INCLUSIVE, 1, 1, 2, 3);
    CHECK(search_find(b, &o, "ab", at(0, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 3);
    CHECK(search_find(b, &o, "ab", at(1, 4), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 2 && r.start.offset == 0);
    CHECK(search_find(b, &o, "ab", at(2, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 2 && r.start.offset == 0);
    CHECK(search_find(b, &o, "ab", at(2, 1), 0, &m, &r) == SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "ab ", at(0, 0), 1, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 2 && r.start.offset == 0);
    CHECK(search_find(b, &o, "ab", at(1, 3), 1, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 3);
    CHECK(search_find(b, &o, "ab", at(1, 2), 1, &m, &r) == SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "b a", at(0, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 1);
    CHECK(search_find(b, &o, "b ab\nab a", at(0, 0), 0, &m, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "ab a", at(0, 0), 0, &m, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "b\\nab", at(0, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 4);
    o.wrap = 1;
    CHECK(search_find(b, &o, "ab", at(2, 1), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 3 && r.wrapped != 0);
    o.wrap = 0;

    /* Lines: the lines 1 and 2 with their line ends. */
    m = block(MARK_LINE, 1, 0, 2, 0);
    CHECK(search_find(b, &o, "ab", at(0, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 0);
    CHECK(search_find(b, &o, "ab", at(3, 0), 1, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 2 && r.start.offset == 3);
    CHECK(search_find(b, &o, "ab\\n", at(2, 3), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.end.line == 3 && r.end.offset == 0);
    CHECK(search_find(b, &o, "ab", at(2, 4), 0, &m, &r) == SEARCH_NOT_FOUND);

    /* Columns 3 to 4 of every line of the lines 0 to 3: no line ends. */
    m = block(MARK_COLUMN, 0, 0, 3, 0);
    m.first_column = 3;
    m.last_column = 4;
    CHECK(search_find(b, &o, "ab", at(0, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 0 && r.start.offset == 3);
    CHECK(search_find(b, &o, "ab", at(0, 4), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 1 && r.start.offset == 3);
    CHECK(search_find(b, &o, " a", at(0, 0), 0, &m, &r) == SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "a", at(0, 0), 0, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.offset == 3);
    CHECK(search_find(b, &o, "ab", at(9, 0), 1, &m, &r) == SEARCH_FOUND);
    CHECK(r.start.line == 3 && r.start.offset == 3);
    CHECK(search_find(b, &o, "ab\\n", at(0, 0), 0, &m, &r) ==
          SEARCH_NOT_FOUND);

    /* A block with nothing in it. */
    m = block(MARK_INCLUSIVE, 0, 0, 0, 0);
    m.empty = 1;
    CHECK(search_find(b, &o, "ab", at(0, 0), 0, &m, &r) == SEARCH_NO_BLOCK);
    m.kind = MARK_NONE;
    m.empty = 0;
    CHECK(search_find(b, &o, "ab", at(0, 0), 0, &m, &r) == SEARCH_NO_BLOCK);
    buffer_free(b);
}


static void
test_string(void)
{
    struct search_options o = options(RE_BRIEF, 0);
    struct search_result r;
    size_t start;
    size_t length;

    CHECK(search_in_string("b*d", "abcd abcd", 9, &o, &start, &length, &r) ==
          SEARCH_FOUND);
    CHECK(start == 1 && length == 3);
    CHECK(search_in_string("x", "abc", 3, &o, &start, &length, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(start == 0 && length == 0);
    CHECK(search_in_string("c\\nd", "abc\ndef", 7, &o, &start, &length, &r) ==
          SEARCH_FOUND);
    CHECK(start == 2 && length == 3);
    CHECK(search_in_string("d", "abc\ndef", 7, &o, &start, &length, &r) ==
          SEARCH_FOUND);
    CHECK(start == 4);
    CHECK(search_in_string("c\\n", "abc\n", 4, &o, &start, &length, &r) ==
          SEARCH_FOUND);
    CHECK(start == 2 && length == 2);
    CHECK(search_in_string("<", "", 0, &o, &start, &length, &r) ==
          SEARCH_FOUND);
    CHECK(start == 0 && length == 0);
    CHECK(search_in_string("a", "", 0, &o, &start, &length, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_in_string("[", "abc", 3, &o, &start, &length, &r) ==
          SEARCH_BAD_PATTERN);
    CHECK(r.error_position == 0);
    o.fold = 1;
    CHECK(search_in_string("BC", "abc", 3, &o, &start, &length, &r) ==
          SEARCH_FOUND);
    CHECK(start == 1);
}


struct script {
    const char *answers;
    size_t next;
    size_t asked;
    struct re_pos first;
    struct re_pos last_end;
};


static int
scripted(void *context, struct re_pos start, struct re_pos end)
{
    struct script *s = context;
    int answer = s->answers[s->next];

    s->last_end = end;
    if (s->asked == 0) {
        s->first = start;
    }
    s->asked++;
    if (answer == '\0') {
        return 0;
    }
    s->next++;
    if (answer == '.') {
        return 0;
    }

    return answer;
}


/* Translate in a copy of the text and compare the result. */
static void
translate_case(int line, const char *text, enum re_syntax syntax, int fold,
               int keep_case, const char *pattern, const char *replacement,
               struct re_pos from, int backward, enum translate_mode mode,
               const char *answers, const char *wanted, size_t count)
{
    struct buffer *b = make(text);
    struct search_options o = options(syntax, fold);
    struct translate_result r;
    struct script s;
    char *got;

    o.keep_case = keep_case;
    s.answers = answers;
    s.next = 0;
    s.asked = 0;
    search_translate(b, &o, pattern, replacement, from, backward, NULL, mode,
                     scripted, &s, &r);
    got = text_of(b);
    if (strcmp(got, wanted) != 0 || r.count != count) {
        printf("FAILED %s:%d: \"%s\" -> \"%s\": text \"%s\" count %zu, "
               "wanted \"%s\" count %zu\n", __FILE__, line, pattern,
               replacement, got, r.count, wanted, count);
        failures++;
    }
    free(got);
    buffer_free(b);
}

#define TR(text, syntax, fold, keep, pattern, replacement, from, backward,   \
           mode, answers, wanted, count)                                     \
    translate_case(__LINE__, text, syntax, fold, keep, pattern, replacement, \
                   from, backward, mode, answers, wanted, count)


static void
test_translate(void)
{
    struct buffer *b;
    struct search_options o = options(RE_BRIEF, 0);
    struct translate_result r;
    struct script s;
    struct mark_block m;

    TR("a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_FIRST, "",
       "b a a\n", 1);
    TR("a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_ALL, "",
       "b b b\n", 3);
    TR("a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 2), 0, TRANSLATE_ALL, "",
       "a b b\n", 2);
    TR("a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 4), 1, TRANSLATE_ALL, "",
       "b b b\n", 3);
    TR("a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 2), 1, TRANSLATE_ALL, "",
       "b b a\n", 2);
    TR("a a a\n", RE_BRIEF, 0, 0, "a", "xx", at(0, 4), 1, TRANSLATE_ALL, "",
       "xx xx xx\n", 3);
    TR("a a\n", RE_BRIEF, 0, 0, "a", "aa", at(0, 0), 0, TRANSLATE_ALL, "",
       "aa aa\n", 2);
    TR("a a\n", RE_BRIEF, 0, 0, "a", "", at(0, 0), 0, TRANSLATE_ALL, "",
       " \n", 2);
    TR("a\nb\n", RE_BRIEF, 0, 0, "z", "y", at(0, 0), 0, TRANSLATE_ALL, "",
       "a\nb\n", 0);

    /* Tags. */
    TR("lookout cookin\n", RE_BRIEF, 0, 0, "{[lc]ook}{{out}|{in}}", "\\1\\0",
       at(0, 0), 0, TRANSLATE_ALL, "", "outlook incook\n", 2);
    TR("Hi world, hi world\n", RE_BRIEF, 0, 0, "{[Hh]i} world", "\\0 there",
       at(0, 0), 0, TRANSLATE_ALL, "", "Hi there, hi there\n", 2);
    TR("ab\n", RE_POSIX, 0, 0, "(a)(b)", "\\2\\1\\0", at(0, 0), 0,
       TRANSLATE_ALL, "", "baab\n", 1);
    TR("a.b\n", RE_LITERAL, 0, 0, "a.b", "\\1&", at(0, 0), 0, TRANSLATE_ALL,
       "", "\\1&\n", 1);

    /* Escapes of the replacement. */
    TR("a,b\n", RE_BRIEF, 0, 0, ",", "\\n", at(0, 0), 0, TRANSLATE_ALL, "",
       "a\nb\n", 1);
    TR("a b\n", RE_BRIEF, 0, 0, " ", "\\t", at(0, 0), 0, TRANSLATE_ALL, "",
       "a\tb\n", 1);
    TR("a b\n", RE_BRIEF, 0, 0, " ", "\\x41\\x4a", at(0, 0), 0,
       TRANSLATE_ALL, "", "aAJb\n", 1);
    TR("a b\n", RE_BRIEF, 0, 0, " ", "\\\\?*", at(0, 0), 0, TRANSLATE_ALL, "",
       "a\\?*b\n", 1);
    TR("foo bar\n", RE_BRIEF, 0, 0, "{foo} {bar}", "\\U\\0\\E-\\L\\1X",
       at(0, 0), 0, TRANSLATE_ALL, "", "FOO-barx\n", 1);
    TR("a\n", RE_BRIEF, 0, 0, "a", "\\q\\", at(0, 0), 0, TRANSLATE_ALL, "",
       "q\\\n", 1);

    /* Case. */
    TR("hello Hello HELLO hElLo\n", RE_BRIEF, 1, 1, "hello", "world",
       at(0, 0), 0, TRANSLATE_ALL, "", "world World WORLD world\n", 4);
    TR("hello Hello HELLO\n", RE_BRIEF, 1, 0, "hello", "world", at(0, 0), 0,
       TRANSLATE_ALL, "", "world world world\n", 3);
    TR("a A\n", RE_BRIEF, 1, 1, "a", "b", at(0, 0), 0, TRANSLATE_ALL, "",
       "b B\n", 2);
    TR("hello\n", RE_BRIEF, 0, 1, "hello", "world", at(0, 0), 0,
       TRANSLATE_ALL, "", "world\n", 1);

    TR("a A\n", RE_BRIEF, 1, 1, "a", "xyz", at(0, 0), 0, TRANSLATE_ALL, "",
       "xyz Xyz\n", 2);
    TR("A AB\n", RE_BRIEF, 1, 1, "a", "xyz", at(0, 0), 0, TRANSLATE_ALL, "",
       "Xyz XyzB\n", 2);
    TR("AB\n", RE_BRIEF, 1, 1, "ab", "xyz", at(0, 0), 0, TRANSLATE_ALL, "",
       "XYZ\n", 1);
    TR("foo bar\n", RE_BRIEF, 0, 0, "{foo} {bar}", "\\Ufoo\\Ebar", at(0, 0), 0,
       TRANSLATE_ALL, "", "FOObar\n", 1);
    TR("aaa\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_ALL, "",
       "bbb\n", 3);
    TR("aaa\n", RE_BRIEF, 0, 0, "a", "bb", at(0, 0), 0, TRANSLATE_ALL, "",
       "bbbbbb\n", 3);

    /* Empty matches and the line ends. */
    TR("a\nb\nc\n", RE_BRIEF, 0, 0, "<", "> ", at(0, 0), 0, TRANSLATE_ALL, "",
       "> a\n> b\n> c\n", 3);
    TR("a\nb\n", RE_BRIEF, 0, 0, ">", ";", at(0, 0), 0, TRANSLATE_ALL, "",
       "a;\nb;\n", 2);
    TR("a\nb\n", RE_BRIEF, 0, 0, "\\n", " ", at(0, 0), 0, TRANSLATE_ALL, "",
       "a b ", 2);
    TR("a\r\nb\r\n", RE_BRIEF, 0, 0, "b", "x", at(0, 0), 0, TRANSLATE_ALL,
       "", "a\r\nx\r\n", 1);
    TR("ab\n", RE_BRIEF, 0, 0, "x@", "-", at(0, 0), 0, TRANSLATE_ALL, "",
       "-a-b-\n", 3);

    /* Confirmation. */
    TR("a a a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_CONFIRM,
       "ynyo", "b a b b a\n", 3);
    TR("a a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_CONFIRM,
       "ng", "a b b b\n", 3);
    TR("a a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_CONFIRM,
       "y.", "b a a a\n", 1);
    TR("a a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 0), 0, TRANSLATE_CONFIRM,
       "nnnn", "a a a a\n", 0);
    TR("a a a\n", RE_BRIEF, 0, 0, "a", "b", at(0, 4), 1, TRANSLATE_CONFIRM,
       "yn", "a a b\n", 1);

    /* The result: where the cursor goes. */
    b = make("a a a a\n");
    s.answers = "ynyo";
    s.next = 0;
    s.asked = 0;
    CHECK(search_translate(b, &o, "a", "bb", at(0, 0), 0, NULL,
                           TRANSLATE_CONFIRM, scripted, &s, &r) ==
          SEARCH_FOUND);
    CHECK(r.moved != 0 && r.cursor.line == 0 && r.cursor.offset == 0);
    CHECK(s.first.line == 0 && s.first.offset == 0 && s.asked == 4);
    EXPECT_TEXT(b, "bb a bb bb\n");
    CHECK(search_translate(b, &o, "bb", "\\cX", at(0, 0), 0, NULL,
                           TRANSLATE_FIRST, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.moved != 0 && r.cursor.offset == 0);
    CHECK(search_translate(b, &o, "a", "[\\c]", at(0, 0), 0, NULL,
                           TRANSLATE_FIRST, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.cursor.offset == 3);
    EXPECT_TEXT(b, "X [] bb bb\n");
    CHECK(search_translate(b, &o, "bb", "ccc", at(0, 0), 0, NULL,
                           TRANSLATE_ALL, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.count == 2 && r.cursor.offset == 12);
    CHECK(search_translate(b, &o, "zzz", "y", at(0, 0), 0, NULL,
                           TRANSLATE_ALL, NULL, NULL, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(r.moved == 0 && r.count == 0);
    CHECK(search_translate(b, &o, "a", "\\1", at(0, 0), 0, NULL,
                           TRANSLATE_ALL, NULL, NULL, &r) ==
          SEARCH_BAD_PATTERN);
    CHECK(strcmp(r.message, "No such group in pattern.") == 0);
    CHECK(search_translate(b, &o, "{c}", "\\0", at(0, 0), 0, NULL,
                           TRANSLATE_FIRST, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(search_translate(b, &o, "{c}", "\\1", at(0, 0), 0, NULL,
                           TRANSLATE_FIRST, NULL, NULL, &r) ==
          SEARCH_BAD_PATTERN);
    CHECK(search_translate(b, &o, "a{", "b", at(0, 0), 0, NULL,
                           TRANSLATE_ALL, NULL, NULL, &r) ==
          SEARCH_BAD_PATTERN);
    CHECK(search_translate(b, &o, "a", "b", at(0, 0), 0, NULL,
                           TRANSLATE_CONFIRM, NULL, NULL, &r) ==
          SEARCH_NOT_FOUND || r.status == SEARCH_CANCELLED);
    buffer_free(b);

    /* Cancelled by the person. */
    b = make("a a\n");
    s.answers = "y";
    s.next = 0;
    s.asked = 0;
    CHECK(search_translate(b, &o, "a", "b", at(0, 0), 0, NULL,
                           TRANSLATE_CONFIRM, scripted, &s, &r) ==
          SEARCH_CANCELLED);
    CHECK(r.count == 1 && r.moved != 0);
    EXPECT_TEXT(b, "b a\n");
    buffer_free(b);

    /* Blocks: the end of the block moves with the text. */
    b = make("ab\nab\nab\n");
    m = block(MARK_LINE, 0, 0, 1, 0);
    CHECK(search_translate(b, &o, "ab", "xyz\nw", at(2, 0), 0, &m,
                           TRANSLATE_ALL, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.count == 2);
    EXPECT_TEXT(b, "xyz\nw\nxyz\nw\nab\n");
    buffer_free(b);
    b = make("a\nb\nc\nd\n");
    m = block(MARK_LINE, 0, 0, 2, 0);
    CHECK(search_translate(b, &o, "{a\\nb}|d", "X", at(0, 0), 0, &m,
                           TRANSLATE_ALL, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.count == 1);
    EXPECT_TEXT(b, "X\nc\nd\n");
    buffer_free(b);
    b = make("aaa\naaa\naaa\n");
    m = block(MARK_INCLUSIVE, 0, 1, 1, 2);
    CHECK(search_translate(b, &o, "a", "bb", at(2, 0), 0, &m, TRANSLATE_ALL,
                           NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.count == 4);
    EXPECT_TEXT(b, "abbbb\nbbbba\naaa\n");
    buffer_free(b);
    b = make("aaa\naaa\naaa\n");
    CHECK(search_translate(b, &o, "a", "bb", at(1, 3), 1, &m, TRANSLATE_ALL,
                           NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.count == 4);
    EXPECT_TEXT(b, "abbbb\nbbbba\naaa\n");
    buffer_free(b);
    b = make("abcd\nabcd\nabcd\n");
    m = block(MARK_COLUMN, 0, 0, 1, 0);
    m.first_column = 1;
    m.last_column = 2;
    CHECK(search_translate(b, &o, "[a-d]", "XX", at(0, 0), 0, &m,
                           TRANSLATE_ALL, NULL, NULL, &r) == SEARCH_FOUND);
    CHECK(r.count == 2);
    EXPECT_TEXT(b, "aXXcd\naXXcd\nabcd\n");
    buffer_free(b);
    b = make("abcd\n");
    m = block(MARK_INCLUSIVE, 0, 0, 0, 0);
    m.empty = 1;
    CHECK(search_translate(b, &o, "a", "b", at(0, 0), 0, &m, TRANSLATE_ALL,
                           NULL, NULL, &r) == SEARCH_NO_BLOCK);
    buffer_free(b);
}


static void
test_isearch(void)
{
    struct buffer *b = make("hello world\nhelp\nxhel\n");
    struct isearch is;

    isearch_start(&is, at(0, 0), 0, 0);
    CHECK(isearch_key(&is, b, "h", "h") == ISEARCH_CONTINUE);
    CHECK(is.found != 0 && is.at.line == 0 && is.at.offset == 0);
    isearch_key(&is, b, "e", "e");
    isearch_key(&is, b, "l", "l");
    isearch_key(&is, b, "p", "p");
    CHECK(is.found != 0 && is.at.line == 1 && is.at.offset == 0 &&
          is.end.offset == 4);
    isearch_key(&is, b, "x", "x");
    CHECK(is.found == 0 && is.failing != 0);
    isearch_key(&is, b, "Backspace", "");
    CHECK(is.found != 0 && is.at.line == 1 && is.length == 4);
    isearch_key(&is, b, "Backspace", "");
    CHECK(is.found != 0 && is.at.line == 0 && is.length == 3 &&
          is.at.offset == 0);
    isearch_key(&is, b, "Ctrl-s", "");
    CHECK(is.found != 0 && is.at.line == 1 && is.at.offset == 0);
    isearch_key(&is, b, "Ctrl-s", "");
    CHECK(is.found != 0 && is.at.line == 2 && is.at.offset == 1);
    isearch_key(&is, b, "Ctrl-s", "");
    CHECK(is.found == 0 && is.failing != 0);
    isearch_key(&is, b, "Ctrl-s", "");
    CHECK(is.found != 0 && is.at.line == 0 && is.wrapped != 0);
    isearch_key(&is, b, "Ctrl-r", "");
    CHECK(is.found == 0 && is.backward != 0);
    isearch_key(&is, b, "Ctrl-r", "");
    CHECK(is.found != 0 && is.backward != 0 && is.at.line == 2);
    isearch_key(&is, b, "Ctrl-r", "");
    CHECK(is.found != 0 && is.at.line == 1);
    CHECK(isearch_key(&is, b, "Left", "") == ISEARCH_CONTINUE);
    CHECK(isearch_key(&is, b, "Esc", "") == ISEARCH_CANCEL);
    CHECK(isearch_key(&is, b, "Enter", "") == ISEARCH_ACCEPT);
    CHECK(is.origin.line == 0 && is.origin.offset == 0);

    /* Plain text: the characters of the syntax are not special. */
    buffer_free(b);
    b = make("a*b\naxb\n");
    isearch_start(&is, at(0, 0), 0, 0);
    isearch_key(&is, b, "a", "a");
    isearch_key(&is, b, "star", "*");
    isearch_key(&is, b, "b", "b");
    CHECK(is.found != 0 && is.at.line == 0 && is.end.offset == 3);
    isearch_key(&is, b, "Ctrl-s", "");
    CHECK(is.found == 0);
    buffer_free(b);

    /* Case, and characters of more than one byte. */
    b = make("na\xc3\xafve NA\xc3\x8fVE\n");
    isearch_start(&is, at(0, 7), 0, 1);
    isearch_key(&is, b, "a", "a");
    isearch_key(&is, b, "i", "\xc3\xaf");
    CHECK(is.found != 0 && is.at.offset == 8);
    isearch_key(&is, b, "Backspace", "");
    CHECK(is.length == 1 && is.pattern[1] == '\0');
    isearch_start(&is, at(0, 0), 0, 0);
    isearch_key(&is, b, "N", "N");
    CHECK(is.found != 0 && is.at.offset == 7);
    isearch_key(&is, b, "Backspace", "");
    isearch_key(&is, b, "Backspace", "");
    CHECK(is.length == 0 && is.found != 0);
    buffer_free(b);
}


static void
test_big(void)
{
    size_t lines = 300000;
    size_t i;
    char *text = malloc(lines * 12 + 1);
    size_t used = 0;
    struct buffer *b = buffer_new();
    struct search_options o = options(RE_BRIEF, 0);
    struct search_result r;
    struct translate_result t;

    for (i = 0; i < lines; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    CHECK(buffer_load_bytes(b, text, used) == 0);
    free(text);
    CHECK(buffer_line_count(b) == lines);
    CHECK(search_find(b, &o, "line 299999", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == lines - 1);
    o.syntax = RE_LITERAL;
    CHECK(search_find(b, &o, "line 299999", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == lines - 1);
    CHECK(search_find(b, &o, "line 5", at(lines - 1, 0), 1, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == 59999);
    o.syntax = RE_BRIEF;
    CHECK(search_find(b, &o, "line 2999[0-9][0-9]", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == 299900);
    CHECK(search_find(b, &o, "e 1{[0-9]}+x", at(0, 0), 0, NULL, &r) ==
          SEARCH_NOT_FOUND);
    CHECK(search_find(b, &o, "<line 0>", at(lines - 1, 0), 1, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == 0);
    o.syntax = RE_POSIX;
    CHECK(search_find(b, &o, "^line 2\\d{5}$", at(0, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.start.line == 200000);
    o.syntax = RE_BRIEF;
    o.wrap = 1;
    CHECK(search_find(b, &o, "line 7", at(lines - 1, 0), 0, NULL, &r) ==
          SEARCH_FOUND);
    CHECK(r.wrapped != 0 && r.start.line == 7);
    CHECK(search_translate(b, &o, "line 299999", "LAST", at(0, 0), 0, NULL,
                           TRANSLATE_ALL, NULL, NULL, &t) == SEARCH_FOUND);
    CHECK(t.count == 1);
    CHECK(search_find(b, &o, "LAST", at(0, 0), 0, NULL, &r) == SEARCH_FOUND);
    CHECK(r.start.line == lines - 1);
    buffer_free(b);
}


int
main(void)
{
    test_find();
    test_step_and_position();
    test_blocks();
    test_string();
    test_translate();
    test_isearch();
    test_big();
    if (failures != 0) {
        printf("test_search: %d checks failed\n", failures);

        return 1;
    }
    printf("test_search: all checks passed\n");

    return 0;
}
