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
 * Unit test of the pattern engine (src/pattern.c): each special character of
 * the syntax of the original, anchors, tags, sets and errors; the POSIX and
 * the literal syntaxes; UTF-8 and case folding; backward search, regions and
 * column bounds; long lines and the step limit; and a model test which
 * compares the engine with a small backtracking matcher written here.
 */

#include "check.h"
#include "pattern.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RE_FOUND_I 0
#define RE_NOMATCH_I 1
#define F_FOLD 1
#define F_MAX 2
#define F_WORD 4

struct text {
    char *copy;
    const char **lines;
    size_t *lengths;
    int *ends;
    size_t count;
};


static const char *
text_line(void *context, size_t index, size_t *length)
{
    const struct text *t = context;

    *length = t->lengths[index];

    return t->lines[index];
}


static int
text_end(void *context, size_t index)
{
    const struct text *t = context;

    return t->ends[index];
}


/* Split a string at its line feeds.  A line feed ends a line; the last line
 * has no end unless the string ends with a line feed. */
static void
text_make(struct text *t, const char *s)
{
    size_t length = strlen(s);
    size_t i;
    size_t start = 0;
    size_t max = 1;

    for (i = 0; i < length; i++) {
        if (s[i] == '\n') {
            max++;
        }
    }
    t->copy = malloc(length + 1);
    t->lines = malloc(max * sizeof *t->lines);
    t->lengths = malloc(max * sizeof *t->lengths);
    t->ends = malloc(max * sizeof *t->ends);
    memcpy(t->copy, s, length + 1);
    t->count = 0;
    for (i = 0; i <= length; i++) {
        if (i == length && start == length) {
            break;
        }
        if (i == length || s[i] == '\n') {
            t->lines[t->count] = t->copy + start;
            t->lengths[t->count] = i - start;
            t->ends[t->count] = i < length;
            t->count++;
            start = i + 1;
        }
    }
}


static void
text_free(struct text *t)
{
    free(t->copy);
    free(t->lines);
    free(t->lengths);
    free(t->ends);
}


static void
text_view(struct text *t, struct re_text *view)
{
    view->context = t;
    view->lines = t->count;
    view->line = text_line;
    view->has_end = text_end;
    view->bounds = NULL;
}


static struct re_options
options_of(enum re_syntax syntax, unsigned flags)
{
    struct re_options o;

    memset(&o, 0, sizeof o);
    o.syntax = syntax;
    o.fold = (flags & F_FOLD) != 0;
    o.maximal = (flags & F_MAX) != 0;
    o.whole_word = (flags & F_WORD) != 0;

    return o;
}


/* Search from a position; returns the status, or -1 if the pattern is bad. */
static int
search_from(const char *pattern, enum re_syntax syntax, unsigned flags,
            const char *string, size_t line, size_t offset, int backward,
            struct re_match *match)
{
    struct re_options o = options_of(syntax, flags);
    struct re_error error;
    struct re_pattern *p = re_compile(pattern, strlen(pattern), &o, &error);
    struct text t;
    struct re_text view;
    struct re_region region;
    struct re_pos from;
    int status;

    if (p == NULL) {
        return -1;
    }
    text_make(&t, string);
    text_view(&t, &view);
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = t.count;
    region.last.offset = 0;
    from.line = line;
    from.offset = offset;
    status = conv_int(re_exec(p, &view, &region, from, backward, match));
    text_free(&t);
    re_free(p);

    return status;
}


static int
search(const char *pattern, enum re_syntax syntax, unsigned flags,
       const char *string, struct re_match *match)
{
    return search_from(pattern, syntax, flags, string, 0, 0, 0, match);
}


/* Expect a first match from line sl, offset so, to line el, offset eo. */
#define EXPECT(pattern, syntax, flags, string, sl, so, el, eo)               \
    do {                                                                     \
        struct re_match m_;                                                  \
        int status_ = search(pattern, syntax, flags, string, &m_);           \
                                                                             \
        if (status_ != RE_FOUND_I) {                                     \
            printf("FAILED %s:%d: \"%s\" in \"%s\": status %d\n", __FILE__,  \
                   __LINE__, pattern, string, status_);                      \
            failures++;                                                      \
        } else if (m_.start.line != (sl) || m_.start.offset != (so) ||       \
                   m_.end.line != (el) || m_.end.offset != (eo)) {           \
            printf("FAILED %s:%d: \"%s\" in \"%s\": got %zu:%zu-%zu:%zu\n",  \
                   __FILE__, __LINE__, pattern, string, m_.start.line,       \
                   m_.start.offset, m_.end.line, m_.end.offset);             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define BRIEF(pattern, string, so, eo) \
    EXPECT(pattern, RE_BRIEF, 0, string, 0, so, 0, eo)

#define NOMATCH(pattern, syntax, flags, string)                              \
    do {                                                                     \
        struct re_match m_;                                                  \
        int status_ = search(pattern, syntax, flags, string, &m_);           \
                                                                             \
        if (status_ != RE_NOMATCH_I) {                                   \
            printf("FAILED %s:%d: \"%s\" in \"%s\": status %d, wanted "      \
                   "no match\n", __FILE__, __LINE__, pattern, string,        \
                   status_);                                                 \
            failures++;                                                      \
        }                                                                    \
    } while (0)


/* Expect a bad pattern with a message and the place of the error. */
static void
bad(int line, const char *pattern, enum re_syntax syntax, const char *message,
    size_t position)
{
    struct re_options o = options_of(syntax, 0);
    struct re_error error;
    struct re_pattern *p = re_compile(pattern, strlen(pattern), &o, &error);

    if (p != NULL) {
        printf("FAILED %s:%d: \"%s\" should be bad\n", __FILE__, line,
               pattern);
        failures++;
        re_free(p);

        return;
    }
    if (strcmp(error.message, message) != 0 || error.position != position) {
        printf("FAILED %s:%d: \"%s\": \"%s\" at %zu, wanted \"%s\" at %zu\n",
               __FILE__, line, pattern, error.message, error.position,
               message, position);
        failures++;
    }
}

#define BAD(pattern, syntax, message, position) \
    bad(__LINE__, pattern, syntax, message, position)


/* Expect a bad pattern with a message, wherever the error is. */
static void
bad_message(int line, const char *pattern, enum re_syntax syntax,
            const char *message)
{
    struct re_options o = options_of(syntax, 0);
    struct re_error error;
    struct re_pattern *p = re_compile(pattern, strlen(pattern), &o, &error);

    if (p != NULL) {
        printf("FAILED %s:%d: \"%s\" should be bad\n", __FILE__, line,
               pattern);
        failures++;
        re_free(p);

        return;
    }
    if (strcmp(error.message, message) != 0) {
        printf("FAILED %s:%d: \"%s\": \"%s\", wanted \"%s\"\n", __FILE__,
               line, pattern, error.message, message);
        failures++;
    }
}


static void
test_simple_and_wildcards(void)
{
    const char *sentence = "Today, she sells sea shells by the sea shore.";
    struct re_match m;
    size_t expected_start[] = { 7, 11, 15, 17 };
    size_t expected_length[] = { 3, 2, 4, 2 };
    size_t from = 0;
    size_t i;

    BRIEF("she", sentence, 7, 10);
    BRIEF("sea", sentence, 17, 20);
    NOMATCH("zebra", RE_BRIEF, 0, sentence);
    for (i = 0; i < 4; i++) {
        CHECK(search_from("s*e", RE_BRIEF, 0, sentence, 0, from, 0, &m) ==
              RE_FOUND_I);
        CHECK(m.start.offset == expected_start[i]);
        CHECK(m.end.offset - m.start.offset == expected_length[i]);
        from = m.start.offset + 1;
    }
    BRIEF("t?p", "tap top tip", 0, 3);
    BRIEF("t?p", "xx top tip", 3, 6);
    NOMATCH("t?p", RE_BRIEF, 0, "trap");
    BRIEF("t*o", "sporty orange", 4, 8);
    NOMATCH("t*o", RE_BRIEF, 0, "smart\noranges");
    BRIEF("t*o", "trowel", 0, 3);
    BRIEF("?", "x", 0, 1);
    NOMATCH("?", RE_BRIEF, 0, "");
}


static void
test_brief_specials(void)
{
    struct re_match m;

    /* Cursor positioning. */
    CHECK(search("Response=\\c", RE_BRIEF, 0, "x Response=5", &m) ==
          RE_FOUND_I);
    CHECK(m.has_cursor != 0 && m.cursor.offset == 11 && m.start.offset == 2);
    CHECK(search("sho*\\ce", RE_BRIEF, 0, "a shore", &m) == RE_FOUND_I);
    CHECK(m.has_cursor != 0 && m.cursor.offset == 6);
    CHECK(search("last", RE_BRIEF, 0, "last", &m) == RE_FOUND_I);
    CHECK(m.has_cursor == 0);
    CHECK(search("\\ca\\cb", RE_BRIEF, 0, "ab", &m) == RE_FOUND_I);
    CHECK(m.cursor.offset == 1);

    /* Hexadecimal, newline and tab. */
    BRIEF("\\x41", "xxA", 2, 3);
    BRIEF("\\x4", "\x04", 0, 1);
    BRIEF("\\x41B", "AB", 0, 2);
    BRIEF("\\xZ", "xZ", 0, 2);
    EXPECT(";\\n", RE_BRIEF, 0, "a;\nb", 0, 1, 1, 0);
    EXPECT(";\\nif", RE_BRIEF, 0, "x;\nif y", 0, 1, 1, 2);
    NOMATCH(";\\nif", RE_BRIEF, 0, "x;\nxif");
    BRIEF("\\t8", "a\t8", 1, 3);
    BRIEF("ini\\tt", "ini\tt", 0, 5);
    BRIEF("\\tt", "a\tt", 1, 3);

    /* A raw line feed in the pattern is the line end. */
    EXPECT("a\nb", RE_BRIEF, 0, "xa\nb", 0, 1, 1, 1);
    EXPECT("a\nb", RE_POSIX, 0, "xa\nb", 0, 1, 1, 1);
    EXPECT("a\n", RE_BRIEF, 0, "xa\nb", 0, 1, 1, 0);

    /* Beginning and end of a line, never the line end itself. */
    EXPECT("<if", RE_BRIEF, 0, "x if\nif x", 1, 0, 1, 2);
    EXPECT("%if", RE_BRIEF, 0, "x if\nif x", 1, 0, 1, 2);
    BRIEF("x>", "xx", 1, 2);
    BRIEF("x$", "xx", 1, 2);
    EXPECT("\\t>", RE_BRIEF, 0, "a\tb\t\nc", 0, 3, 0, 4);
    EXPECT("<\\t>", RE_BRIEF, 0, "a\n\t\nb", 1, 0, 1, 1);
    BRIEF(">", "abc", 3, 3);
    BRIEF("<", "abc", 0, 0);
    NOMATCH("c>x", RE_BRIEF, 0, "c\nx");

    /* Closures take as few as possible. */
    BRIEF("Hel@o", "Heo", 0, 3);
    BRIEF("Hel@o", "Helo", 0, 4);
    BRIEF("Hel@o", "Helllo", 0, 6);
    BRIEF("Hel+o", "Helllo", 0, 6);
    NOMATCH("Hel+o", RE_BRIEF, 0, "Heo");
    BRIEF("0@1", "0001", 0, 4);
    BRIEF("0+1", "x0001", 1, 5);
    BRIEF("ab@", "abbb", 0, 1);
    BRIEF("ab+", "abbb", 0, 2);
    BRIEF("\\t@y", "\t\ty", 0, 3);
    BRIEF("\\t+y", "y\t\ty", 1, 4);
    BRIEF("a@", "aaa", 0, 0);

    /* Maximal closure when asked for. */
    EXPECT("ab@", RE_BRIEF, F_MAX, "abbb", 0, 0, 0, 4);
    EXPECT("ab+", RE_BRIEF, F_MAX, "abbb", 0, 0, 0, 4);
    EXPECT("s*e", RE_BRIEF, F_MAX, "she sells sea", 0, 0, 0, 12);
    EXPECT("[~ ]+", RE_BRIEF, F_MAX, "word more", 0, 0, 0, 4);
    EXPECT("[~ ]+", RE_BRIEF, 0, "word more", 0, 0, 0, 1);

    /* Either or: the character before and after. */
    BRIEF("a|b", "xb", 1, 2);
    BRIEF("him|her", "himer", 0, 5);
    NOMATCH("him|her", RE_BRIEF, 0, "him");
    BRIEF("{him}|{her}", "xher", 1, 4);
    BRIEF("{him}|{her}", "him", 0, 3);
    BRIEF("a|b@c", "abbac", 0, 5);
    BRIEF("a@b|c", "aaac", 0, 4);
    BRIEF("a|b|cd", "xcd", 1, 3);
    BRIEF("x{a}|{ab}", "xab", 0, 2);
    BRIEF("x{ab}|{a}", "xab", 0, 3);
    EXPECT("x{a}|{ab}", RE_BRIEF, 0, "xab", 0, 0, 0, 2);
    BRIEF("<|[ \\t]\\ca", "x a", 1, 3);
    BRIEF("<|[ \\t]b", "b", 0, 1);
}


static void
test_brief_groups_and_sets(void)
{
    struct re_match m;
    struct re_options o = options_of(RE_BRIEF, 0);
    struct re_error error;
    struct re_pattern *p;

    BRIEF("{hello}+", "hellohello", 0, 5);
    EXPECT("{hello}+", RE_BRIEF, F_MAX, "hellohello", 0, 0, 0, 10);
    BRIEF("{100}|{101}", "x101", 1, 4);
    BRIEF("1001|101", "x100101", 1, 7);
    NOMATCH("1001|101", RE_BRIEF, 0, "10101");

    /* The tags are numbered by the opening brace. */
    CHECK(search("{[Hh]i} world", RE_BRIEF, 0, "say Hi world", &m) ==
          RE_FOUND_I);
    CHECK(m.tags[0].set != 0 && m.tags[0].start.offset == 4 &&
          m.tags[0].end.offset == 6);
    CHECK(search("{{if}|{else}}", RE_BRIEF, 0, "an else", &m) == RE_FOUND_I);
    CHECK(m.tags[0].set != 0 && m.tags[0].start.offset == 3 &&
          m.tags[0].end.offset == 7);
    CHECK(m.tags[1].set == 0);
    CHECK(m.tags[2].set != 0 && m.tags[2].start.offset == 3);
    CHECK(search("{[lc]ook}{{out}|{in}}", RE_BRIEF, 0, "cookin", &m) ==
          RE_FOUND_I);
    CHECK(m.tags[0].end.offset == 4 && m.tags[1].start.offset == 4 &&
          m.tags[1].end.offset == 6 && m.tags[2].set == 0 &&
          m.tags[3].set != 0 && m.tags[3].start.offset == 4);
    CHECK(search("{a}{b}{c}{d}{e}{f}{g}{h}{i}{j}", RE_BRIEF, 0,
                 "abcdefghij", &m) == RE_FOUND_I);
    CHECK(m.tags[9].set != 0 && m.tags[9].start.offset == 9);
    p = re_compile("{a}{b}", 6, &o, &error);
    CHECK(p != NULL && re_tag_count(p) == 2);
    re_free(p);

    /* Sets. */
    BRIEF("[AEIOU]", "xxAx", 2, 3);
    NOMATCH("[AEIOU]", RE_BRIEF, 0, "aeiou");
    BRIEF("[<>?]", "a?b", 1, 2);
    BRIEF("[A-Za-z0-9_]+", "--ab_9--", 2, 3);
    BRIEF("[~0-9]", "12x", 2, 3);
    BRIEF("[ \\t\\n]", "a\tb", 1, 2);
    BRIEF("[\\[\\]]", "a]", 1, 2);
    BRIEF("[~A-Z]", "ABc", 2, 3);
    BRIEF("[a-a]", "ba", 1, 2);
    BRIEF("[-a]", "x-", 1, 2);
    BRIEF("[a-]", "x-", 1, 2);
    BRIEF("[{}|+?@*<%>$]", "a$", 1, 2);
    BRIEF("[\\x41-\\x43]", "xB", 1, 2);
    BRIEF("[~ \\t\\n]+", "a b", 0, 1);
    /* A negated set takes the line end unless it names it. */
    EXPECT("[~a]", RE_BRIEF, 0, "a\nb", 0, 1, 1, 0);
    EXPECT("[~a\\n]", RE_BRIEF, 0, "a\nb", 1, 0, 1, 1);
    NOMATCH("[ \\t]x", RE_BRIEF, 0, "a\nx");

    /* Override. */
    BRIEF("\\|", "a|b", 1, 2);
    BRIEF("\\\\", "a\\b", 1, 2);
    BRIEF("\\q", "q", 0, 1);
    BRIEF("\\?\\*\\@\\+", "?*@+", 0, 4);
    BRIEF("\\{a\\}", "{a}", 0, 3);
    BRIEF("\\<a\\>", "<a>", 0, 3);
    BRIEF("a]", "a]", 0, 2);

    /* The words of the manual. */
    EXPECT("<|[ \\t]\\c[~ \\t]+[ \\t\\n]", RE_BRIEF, F_MAX, "if  word x", 0,
           0, 0, 3);
    EXPECT("if[ \\t]@(\\c*)", RE_BRIEF, 0, "if ( x )", 0, 0, 0, 8);
}


static void
test_brief_errors(void)
{
    BAD("", RE_BRIEF, "Null pattern or group.", 0);
    BAD("{}", RE_BRIEF, "Null pattern or group.", 1);
    BAD("a{", RE_BRIEF, "Mismatched braces or brackets.", 2);
    BAD("a}", RE_BRIEF, "Mismatched braces or brackets.", 1);
    BAD("[ab", RE_BRIEF, "Mismatched braces or brackets.", 0);
    BAD("@a", RE_BRIEF, "Invalid closure.", 0);
    BAD("a@@", RE_BRIEF, "Invalid closure.", 2);
    BAD("<@", RE_BRIEF, "Invalid closure.", 1);
    BAD("{@}", RE_BRIEF, "Invalid closure.", 1);
    BAD("a|", RE_BRIEF, "Illegal use of |.", 1);
    BAD("|a", RE_BRIEF, "Illegal use of |.", 0);
    BAD("a||b", RE_BRIEF, "Illegal use of |.", 1);
    BAD("\\c|a", RE_BRIEF, "Illegal use of |.", 2);
    BAD("a\\", RE_BRIEF, "Invalid character after '\\'.", 1);
    BAD("[z-a]", RE_BRIEF, "Invalid range.", 2);
    BAD("[[]", RE_BRIEF, "Illegal character within [].", 1);
    BAD("[\\c]", RE_BRIEF, "Illegal use of \\c within [].", 1);
    BAD("[]", RE_BRIEF, "Null pattern or group.", 0);
    BAD("a\\1", RE_BRIEF, "No substitution allowed in pattern.", 1);
    BAD("{a}{b}{c}{d}{e}{f}{g}{h}{i}{j}{k}", RE_BRIEF, "Too many groups.",
        30);
}


static void
test_posix_and_literal(void)
{
    struct re_match m;

    EXPECT("a+b", RE_POSIX, 0, "xaaab", 0, 1, 0, 5);
    EXPECT("(ab)+", RE_POSIX, 0, "xababab", 0, 1, 0, 7);
    EXPECT("a{2,3}", RE_POSIX, 0, "a aaaa", 0, 2, 0, 5);
    EXPECT("a{2}", RE_POSIX, 0, "aaaa", 0, 0, 0, 2);
    EXPECT("a{2,}", RE_POSIX, 0, "aaaa", 0, 0, 0, 4);
    EXPECT("a{0,1}b", RE_POSIX, 0, "aab", 0, 1, 0, 3);
    EXPECT("\\d+", RE_POSIX, 0, "ab 123 x", 0, 3, 0, 6);
    EXPECT("\\w+", RE_POSIX, 0, "  foo_1 ", 0, 2, 0, 7);
    EXPECT("\\s+", RE_POSIX, 0, "a \t b", 0, 1, 0, 4);
    EXPECT("\\D\\W\\S", RE_POSIX, 0, "1a b!c", 0, 1, 0, 4);
    EXPECT("a.*b", RE_POSIX, 0, "xaabab", 0, 1, 0, 6);
    EXPECT("a.*?b", RE_POSIX, 0, "xaabab", 0, 1, 0, 4);
    EXPECT("a+?", RE_POSIX, 0, "aaa", 0, 0, 0, 1);
    EXPECT("a??b", RE_POSIX, 0, "ab", 0, 0, 0, 2);
    EXPECT("(?:a|b)c", RE_POSIX, 0, "xbc", 0, 1, 0, 3);
    EXPECT("^abc$", RE_POSIX, 0, "x\nabc\ny", 1, 0, 1, 3);
    EXPECT("\\bfoo\\b", RE_POSIX, 0, "foobar foo", 0, 7, 0, 10);
    EXPECT("\\Boo", RE_POSIX, 0, "oo foo", 0, 4, 0, 6);
    EXPECT("[[:alpha:]]+", RE_POSIX, 0, "12abc3", 0, 2, 0, 5);
    EXPECT("[[:digit:][:space:]]+", RE_POSIX, 0, "a1 2b", 0, 1, 0, 4);
    EXPECT("[^a-c]", RE_POSIX, 0, "abcd", 0, 3, 0, 4);
    EXPECT("[]a]+", RE_POSIX, 0, "x]a]", 0, 1, 0, 4);
    EXPECT("[\\d_]+", RE_POSIX, 0, "a_1b", 0, 1, 0, 3);
    EXPECT("a|b|c", RE_POSIX, 0, "xc", 0, 1, 0, 2);
    EXPECT("a|", RE_POSIX, 0, "b", 0, 0, 0, 0);
    EXPECT("x\\.y", RE_POSIX, 0, "xzy x.y", 0, 4, 0, 7);
    EXPECT("a\\nb", RE_POSIX, 0, "a\nb", 0, 0, 1, 1);
    EXPECT("a.b", RE_POSIX, F_FOLD, "xA-B", 0, 1, 0, 4);
    NOMATCH("a.b", RE_POSIX, 0, "a\nb");
    CHECK(search("(a)(b)?(c)", RE_POSIX, 0, "ac", &m) == RE_FOUND_I);
    CHECK(m.tags[0].set != 0 && m.tags[1].set != 0 &&
          m.tags[2].set == 0 && m.tags[3].set != 0);
    CHECK(m.tags[3].start.offset == 1 && m.tags[0].end.offset == 2);
    BAD("(", RE_POSIX, "Mismatched braces or brackets.", 0);
    BAD("a)", RE_POSIX, "Mismatched braces or brackets.", 1);
    BAD("a**", RE_POSIX, "Invalid closure.", 2);
    BAD("*a", RE_POSIX, "Invalid closure.", 0);
    BAD("a{3,2}", RE_POSIX, "Invalid repeat count.", 1);
    BAD("a{x}", RE_POSIX, "Invalid repeat count.", 1);
    BAD("a{1000}", RE_POSIX, "Invalid repeat count.", 1);
    BAD("(a)\\1", RE_POSIX, "Back references are not supported.", 3);
    BAD("[[:foo:]]", RE_POSIX, "Unknown class name.", 1);
    BAD("[a", RE_POSIX, "Mismatched braces or brackets.", 0);
    BAD("", RE_POSIX, "Null pattern or group.", 0);
    BAD("(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)", RE_POSIX, "Too many groups.", 27);

    /* Plain text: every byte stands for itself. */
    EXPECT("a.b*", RE_LITERAL, 0, "axb a.b* a.b", 0, 4, 0, 8);
    EXPECT("{x}", RE_LITERAL, 0, "a {x}", 0, 2, 0, 5);
    EXPECT("A.B", RE_LITERAL, F_FOLD, "a.b", 0, 0, 0, 3);
    NOMATCH("A.B", RE_LITERAL, 0, "a.b");
    EXPECT("a\nb", RE_LITERAL, 0, "xa\nb", 0, 1, 1, 1);
    EXPECT("aa", RE_LITERAL, 0, "xaaa", 0, 1, 0, 3);
    EXPECT("abab", RE_LITERAL, 0, "ababab abab", 0, 0, 0, 4);
    EXPECT("aab", RE_LITERAL, 0, "aaaab", 0, 2, 0, 5);
    CHECK(search("a.b", RE_LITERAL, 0, "a.b", &m) == RE_FOUND_I);
    CHECK(m.length == 3 && m.tags[0].set != 0);
    CHECK(search("a\nb", RE_LITERAL, 0, "a\nb", &m) == RE_FOUND_I);
    CHECK(m.length == 3 && m.tags[0].set != 0 && m.tags[0].end.line == 1);
    BAD("", RE_LITERAL, "Null pattern or group.", 0);

    /* A pattern of plain characters is found by the scan in any syntax. */
    EXPECT("needle", RE_BRIEF, 0, "hay\nneedle", 1, 0, 1, 6);
    EXPECT("needle", RE_POSIX, F_FOLD, "hay\nNEEDLE", 1, 0, 1, 6);
}


static void
test_words_utf8_fold(void)
{
    struct re_match m;

    EXPECT("foo", RE_BRIEF, F_WORD, "foobar foo", 0, 7, 0, 10);
    EXPECT("foo", RE_LITERAL, F_WORD, "xfoo foo", 0, 5, 0, 8);
    EXPECT("fo@o", RE_BRIEF, F_WORD, "foot foo", 0, 5, 0, 8);
    EXPECT("(", RE_LITERAL, F_WORD, "x( (", 0, 1, 0, 2);
    NOMATCH("foo", RE_BRIEF, F_WORD, "foobar barfoo");
    EXPECT("foo", RE_BRIEF, F_WORD, "foo_bar foo", 0, 8, 0, 11);
    EXPECT("foo", RE_BRIEF, F_WORD, "x-foo-y", 0, 2, 0, 5);
    EXPECT("foo", RE_BRIEF, F_WORD, "\xc3\xa9" "foo foo", 0, 6, 0, 9);

    /* Case. */
    EXPECT("abc", RE_BRIEF, F_FOLD, "xABc", 0, 1, 0, 4);
    NOMATCH("abc", RE_BRIEF, 0, "ABC");
    EXPECT("[a-c]+", RE_BRIEF, F_FOLD | F_MAX, "xABC", 0, 1, 0, 4);
    EXPECT("[A-C]", RE_BRIEF, F_FOLD, "xb", 0, 1, 0, 2);
    NOMATCH("[A-C]", RE_BRIEF, 0, "xb");
    EXPECT("[~a]", RE_BRIEF, F_FOLD, "Aab", 0, 2, 0, 3);

    /* UTF-8: a character is one unit. */
    EXPECT("?", RE_BRIEF, 0, "\xc3\xa9", 0, 0, 0, 2);
    CHECK(search("?x", RE_BRIEF, 0, "\xe2\x82\xac" "x", &m) == RE_FOUND_I);
    CHECK(m.length == 2 && m.end.offset == 4);
    EXPECT("a?b", RE_BRIEF, 0, "a\xf0\x9f\x98\x80" "b", 0, 0, 0, 6);
    EXPECT("[\xc3\xa9]", RE_BRIEF, 0, "xe\xc3\xa9", 0, 2, 0, 4);
    EXPECT("[\xc3\xa0-\xc3\xa9]", RE_BRIEF, 0, "x\xc3\xa8", 0, 1, 0, 3);
    EXPECT("\xc3\xa9", RE_BRIEF, F_FOLD, "\xc3\x89", 0, 0, 0, 2);
    EXPECT("\xc3\x89", RE_LITERAL, F_FOLD, "x\xc3\xa9", 0, 1, 0, 3);
    EXPECT("\xc5\xa1", RE_POSIX, F_FOLD, "\xc5\xa0", 0, 0, 0, 2);
    EXPECT("\xc3\xbf", RE_BRIEF, F_FOLD, "\xc5\xb8", 0, 0, 0, 2);
    NOMATCH("\xc3\xa9", RE_BRIEF, 0, "\xc3\x89");
    /* A byte which is no UTF-8 is a character of its own. */
    EXPECT("?", RE_BRIEF, 0, "\xff", 0, 0, 0, 1);
    EXPECT("a?b", RE_BRIEF, 0, "a\xe9" "b", 0, 0, 0, 3);
    EXPECT("\xff", RE_LITERAL, 0, "a\xff", 0, 1, 0, 2);
    EXPECT("\xe9", RE_BRIEF, 0, "\xc3\xa9\xe9", 0, 2, 0, 3);
    EXPECT("?", RE_BRIEF, 0, "\xc0\x80", 0, 0, 0, 1);
    EXPECT("?", RE_BRIEF, 0, "\xed\xa0\x80", 0, 0, 0, 1);
    EXPECT("?", RE_BRIEF, 0, "\xed\xbf\xbf", 0, 0, 0, 1);
    EXPECT("?", RE_BRIEF, 0, "\xe0\x82\x80", 0, 0, 0, 1);
    EXPECT("?", RE_BRIEF, 0, "\xf0\x80\x80\x80", 0, 0, 0, 1);
    EXPECT("?", RE_BRIEF, 0, "\xf4\x90\x80\x80", 0, 0, 0, 1);
    EXPECT("?", RE_BRIEF, 0, "\xf4\x8f\xbf\xbf", 0, 0, 0, 4);
    EXPECT("?", RE_BRIEF, 0, "\xed\x9f\xbf", 0, 0, 0, 3);
    EXPECT("?", RE_BRIEF, 0, "\xe2\x82", 0, 0, 0, 1);
    CHECK(re_lower('A') == 'a' && re_upper('z') == 'Z');
    CHECK(re_lower('@') == '@' && re_lower('[') == '[' && re_lower('Z') == 'z');
    CHECK(re_upper('`') == '`' && re_upper('{') == '{' && re_upper('a') == 'A');

    /* Decoding reads no byte past the end of the text it is given. */
    {
        char *exact = malloc(2);
        uint32_t code = 0;

        exact[0] = '\xe2';
        exact[1] = '\x82';
        CHECK(re_decode(exact, 2, 0, &code) == 1 && code >= 0x110000);
        CHECK(re_decode(exact, 1, 0, &code) == 1);
        free(exact);
    }
    CHECK(re_lower(0xC9) == 0xE9 && re_upper(0xE9) == 0xC9);
    CHECK(re_lower(0xD7) == 0xD7 && re_upper(0xF7) == 0xF7);
    CHECK(re_lower(0x100) == 0x101 && re_upper(0x101) == 0x100);
    CHECK(re_lower(0x139) == 0x13A && re_upper(0x13A) == 0x139);
    CHECK(re_lower(0x178) == 0xFF && re_upper(0xFF) == 0x178);
    CHECK(re_lower('1') == '1' && re_lower(0x4E00) == 0x4E00);
}


/* Backward search, regions and column bounds. */
static void
bounds_of(void *context, size_t index, size_t *low, size_t *high)
{
    const struct text *t = context;

    *low = 2;
    *high = 5;
    if (index >= t->count) {
        *low = 0;
        *high = 0;
    }
}


static void
test_directions_and_regions(void)
{
    struct re_match m;
    struct re_options o = options_of(RE_BRIEF, 0);
    struct re_error error;
    struct re_pattern *p;
    struct text t;
    struct re_text view;
    struct re_region region;
    struct re_pos from;
    const char *s = "ab ab\nab ab\nxab";

    /* The last match which starts at or before the position. */
    CHECK(search_from("ab", RE_BRIEF, 0, s, 1, 3, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 3);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 1, 2, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 0);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 1, 0, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 0);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 0, 2, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 0 && m.start.offset == 0);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 0, 0, 1, &m) == RE_FOUND_I);
    CHECK(m.start.offset == 0);
    CHECK(search_from("zz", RE_BRIEF, 0, s, 2, 3, 1, &m) == RE_NOMATCH_I);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 9, 0, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 2 && m.start.offset == 1);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 9, 0, 0, &m) == RE_NOMATCH_I);
    CHECK(search_from("a*b", RE_BRIEF, 0, s, 1, 4, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 3);
    CHECK(search_from("[ab]+", RE_BRIEF, F_MAX, s, 1, 4, 1, &m) ==
          RE_FOUND_I);
    CHECK(m.start.offset == 4 && m.end.offset == 5);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 0, 1, 0, &m) == RE_FOUND_I);
    CHECK(m.start.offset == 3);
    CHECK(search_from("ab", RE_BRIEF, 0, s, 0, 4, 0, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 0);
    CHECK(search_from("ab", RE_LITERAL, 0, s, 0, 4, 0, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 0);
    CHECK(search_from("ab", RE_LITERAL, 0, s, 1, 4, 1, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 3);
    CHECK(search_from("ab", RE_LITERAL, 0, s, 1, 3, 0, &m) == RE_FOUND_I);
    CHECK(m.start.line == 1 && m.start.offset == 3);

    /* Backward steps go over whole characters. */
    CHECK(search_from("?", RE_BRIEF, 0, "a\xc3\xa9", 0, 3, 1, &m) ==
          RE_FOUND_I);
    CHECK(m.start.offset == 1 && m.end.offset == 3);
    CHECK(search_from("?", RE_BRIEF, 0, "\xe2\x82\xac", 0, 3, 1, &m) ==
          RE_FOUND_I);
    CHECK(m.start.offset == 0 && m.end.offset == 3);
    CHECK(search_from("?", RE_BRIEF, 0, "\xf0\x9f\x98\x80", 0, 4, 1,
                      &m) == RE_FOUND_I);
    CHECK(m.start.offset == 0 && m.end.offset == 4);

    /* A region: the match must lie inside it. */
    text_make(&t, s);
    text_view(&t, &view);
    p = re_compile("ab", 2, &o, &error);
    region.first.line = 0;
    region.first.offset = 1;
    region.last.line = 1;
    region.last.offset = 4;
    from.line = 0;
    from.offset = 1;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    CHECK(m.start.line == 0 && m.start.offset == 3);
    from.line = 1;
    from.offset = 4;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    CHECK(re_exec(p, &view, &region, from, 1, &m) == RE_FOUND);
    CHECK(m.start.line == 1 && m.start.offset == 0);
    region.last.offset = 3;
    from.offset = 3;
    CHECK(re_exec(p, &view, &region, from, 1, &m) == RE_FOUND);
    CHECK(m.start.line == 1 && m.start.offset == 0);
    re_free(p);

    /* A pattern which needs a line end cannot use one beyond the region. */
    p = re_compile("b\\na", 4, &o, &error);
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = 1;
    region.last.offset = 1;
    from.line = 0;
    from.offset = 0;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    region.last.offset = 0;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    re_free(p);

    /* Column bounds: bytes 2 to 5 of each line, and no line ends. */
    view.bounds = bounds_of;
    p = re_compile("ab", 2, &o, &error);
    region.last.line = t.count;
    region.last.offset = 0;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    CHECK(m.start.line == 0 && m.start.offset == 3);
    from.line = 0;
    from.offset = 4;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    CHECK(m.start.line == 1 && m.start.offset == 3);
    re_free(p);
    p = re_compile("b\\na", 4, &o, &error);
    from.offset = 0;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    re_free(p);
    text_free(&t);
}


static void
test_long_and_limits(void)
{
    struct re_options o = options_of(RE_BRIEF, 0);
    struct re_error error;
    struct re_pattern *p;
    struct text t;
    struct re_text view;
    struct re_region region;
    struct re_pos from;
    struct re_match m;
    size_t n = 1000000;
    char *big = malloc(n + 2);
    size_t i;

    for (i = 0; i < n; i++) {
        big[i] = 'a';
    }
    big[n] = '\0';
    text_make(&t, big);
    text_view(&t, &view);
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = t.count;
    region.last.offset = 0;
    from.line = 0;
    from.offset = 0;

    /* A closure over a million bytes takes steps in proportion to them. */
    p = re_compile("a*b", 3, &o, &error);
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    CHECK(re_last_steps() < 20 * n);
    re_free(p);
    p = re_compile("{a+}+b", 6, &o, &error);
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    CHECK(re_last_steps() < 50 * n);
    re_free(p);
    p = re_compile("{{a+}+}+{b|c}d", 14, &o, &error);
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    CHECK(re_last_steps() < 100 * n);
    re_free(p);
    p = re_compile("{a|a}{a|a}{a|a}{a|a}{a|a}{a|a}{a|a}{a|a}b", 41, &o, &error);
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
    CHECK(re_last_steps() < 100 * n);
    re_free(p);

    /* The match at the very end. */
    big[n - 1] = 'z';
    text_free(&t);
    text_make(&t, big);
    text_view(&t, &view);
    p = re_compile("a*z", 3, &o, &error);
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    CHECK(m.start.offset == 0 && m.end.offset == n);
    re_free(p);
    p = re_compile("z", 1, &o, &error);
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    CHECK(m.start.offset == n - 1);
    from.offset = n;
    CHECK(re_exec(p, &view, &region, from, 1, &m) == RE_FOUND);
    CHECK(m.start.offset == n - 1);
    re_free(p);
    o.syntax = RE_LITERAL;
    p = re_compile("aaz", 3, &o, &error);
    from.offset = 0;
    CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
    CHECK(m.start.offset == n - 3);
    CHECK(re_last_steps() == 0);
    re_free(p);
    text_free(&t);
    free(big);

    /* The step limit stops a run, and so does a table which is full. */
    text_make(&t, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    text_view(&t, &view);
    region.last.line = t.count;
    o.syntax = RE_BRIEF;
    {
        char heavy[400];

        for (i = 0; i < 150; i++) {
            memcpy(heavy + 2 * i, "a*", 2);
        }
        heavy[300] = 'b';
        o.step_limit = 1;
        p = re_compile(heavy, 301, &o, &error);
        from.offset = 0;
        CHECK(p != NULL);
        CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_LIMIT);
        re_free(p);
        o.step_limit = 0;
        p = re_compile(heavy, 301, &o, &error);
        CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
        CHECK(re_last_steps() > 5400);
        re_free(p);
    }
    text_free(&t);

    /* Many lines: the table is cleared at each line, not grown for ever. */
    {
        size_t lines = 20000;
        char *many = malloc(lines * 8 + 1);

        for (i = 0; i < lines; i++) {
            memcpy(many + i * 8, "abcabc  ", 8);
            many[i * 8 + 7] = '\n';
        }
        many[lines * 8] = '\0';
        text_make(&t, many);
        text_view(&t, &view);
        region.last.line = t.count;
        p = re_compile("{c|b}@d", 7, &o, &error);
        from.offset = 0;
        CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_NOMATCH);
        re_free(p);
        many[lines * 8 - 4] = 'c';
        many[lines * 8 - 3] = 'd';
        text_free(&t);
        text_make(&t, many);
        text_view(&t, &view);
        region.last.line = t.count;
        p = re_compile("c+d", 3, &o, &error);
        CHECK(re_exec(p, &view, &region, from, 0, &m) == RE_FOUND);
        CHECK(m.start.line == lines - 1);
        re_free(p);
        text_free(&t);
        free(many);
    }

    /* Bad patterns do not blow up. */
    BAD("{{{{{{{{{{{x}}}}}}}}}}}", RE_BRIEF, "Too many groups.", 10);
    {
        char deep[1100];

        for (i = 0; i < 250; i++) {
            memcpy(deep + 3 * i, "(?:", 3);
        }
        deep[750] = 'a';
        memset(deep + 751, ')', 250);
        deep[1001] = '\0';
        BAD(deep, RE_POSIX, "Pattern nested too deeply.", 600);
    }
    {
        char huge[5000];

        memset(huge, 'a', sizeof huge - 1);
        huge[sizeof huge - 1] = '\0';
        BAD(huge, RE_BRIEF, "Pattern too long.", 4096);
    }
    BAD("a{255}{255}", RE_POSIX, "Invalid closure.", 6);
    BAD("(a{255}){255}{255}", RE_POSIX, "Invalid closure.", 13);
    bad_message(__LINE__, "((((a{255}){255}){255}){255}){255}", RE_POSIX,
                "Pattern too large.");
}


/* ---- The model test ---- */

enum tn_type {
    T_CHAR,
    T_ANY,
    T_SET,
    T_CAT,
    T_ALT,
    T_REP,
    T_GROUP,
    T_BOL,
    T_EOL
};

struct tn {
    enum tn_type type;
    char ch;
    unsigned mask;
    int a;
    int b;
    int plus;
};

static struct tn tree[512];
static int tree_count;
static int group_count;
static unsigned long seed = 12345;


static int
rnd(int n)
{
    int value;

    seed = seed * 6364136223846793005ul + 1442695040888963407ul;
    value = (seed >> 33) & 0x7fff;

    return value % n;
}


static int
tn_new(enum tn_type type)
{
    tree[tree_count].type = type;
    tree[tree_count].ch = 0;
    tree[tree_count].mask = 0;
    tree[tree_count].a = -1;
    tree[tree_count].b = -1;
    tree[tree_count].plus = 0;

    return tree_count++;
}


static int
gen_simple(void)
{
    int r = rnd(6);
    int n;

    if (r < 3) {
        n = tn_new(T_CHAR);
        tree[n].ch = "abc"[rnd(3)];
    } else if (r < 4) {
        n = tn_new(T_ANY);
    } else {
        n = tn_new(T_SET);
        tree[n].mask = conv_uint(1 + rnd(7));
    }

    return n;
}


static int
gen_cat(int depth);


/* An item which can be followed by a closure. */
static int
gen_closable(int depth)
{
    int r = rnd(8);
    int n;

    if (r < 4) {
        return gen_simple();
    }
    if (r < 6) {
        n = tn_new(T_ALT);
        tree[n].a = gen_simple();
        tree[n].b = gen_simple();

        return n;
    }
    if (depth < 2 && group_count < 8) {
        group_count++;
        n = tn_new(T_GROUP);
        tree[n].a = gen_cat(depth + 1);

        return n;
    }

    return gen_simple();
}


static int
gen_item(int depth)
{
    int r = rnd(12);
    int n;

    if (r == 0) {
        return tn_new(T_BOL);
    }
    if (r == 1) {
        return tn_new(T_EOL);
    }
    if (r < 5) {
        n = tn_new(T_REP);
        tree[n].a = gen_closable(depth);
        tree[n].plus = rnd(2);

        return n;
    }

    return gen_closable(depth);
}


static int
gen_cat(int depth)
{
    int count = 1 + rnd(3);
    int node = gen_item(depth);
    int i;

    for (i = 1; i < count; i++) {
        int next = gen_item(depth);
        int cat = tn_new(T_CAT);

        tree[cat].a = node;
        tree[cat].b = next;
        node = cat;
    }

    return node;
}


static void
render(int n, int posix, int lazy, char *out, size_t *used)
{
    const struct tn *t = &tree[n];
    int i;

    switch (t->type) {
    case T_CHAR:
        out[(*used)++] = t->ch;
        break;
    case T_ANY:
        out[(*used)++] = posix != 0 ? '.' : '?';
        break;
    case T_SET:
        out[(*used)++] = '[';
        for (i = 0; i < 3; i++) {
            if ((t->mask & (1u << i)) != 0) {
                out[(*used)++] = "abc"[i];
            }
        }
        out[(*used)++] = ']';
        break;
    case T_CAT:
        render(t->a, posix, lazy, out, used);
        render(t->b, posix, lazy, out, used);
        break;
    case T_ALT:
        if (posix != 0) {
            memcpy(out + *used, "(?:", 3);
            *used += 3;
        }
        render(t->a, posix, lazy, out, used);
        out[(*used)++] = '|';
        render(t->b, posix, lazy, out, used);
        if (posix != 0) {
            out[(*used)++] = ')';
        }
        break;
    case T_GROUP:
        out[(*used)++] = posix != 0 ? '(' : '{';
        render(t->a, posix, lazy, out, used);
        out[(*used)++] = posix != 0 ? ')' : '}';
        break;
    case T_REP:
        render(t->a, posix, lazy, out, used);
        if (posix != 0) {
            out[(*used)++] = t->plus != 0 ? '+' : '*';
            if (lazy != 0) {
                out[(*used)++] = '?';
            }
        } else {
            out[(*used)++] = t->plus != 0 ? '+' : '@';
        }
        break;
    case T_BOL:
        out[(*used)++] = posix != 0 ? '^' : '<';
        break;
    case T_EOL:
        out[(*used)++] = posix != 0 ? '$' : '>';
        break;
    default:
        break;
    }
}


/* The reference matcher: continuations, and the priority of the engine. */
struct kont {
    int node;               /* The node to match next, or -1 at the end. */
    const struct kont *next;
    int repeat;             /* Not zero: the end of an iteration. */
    int rep_node;
    size_t entry;
    int count;
};

static const char *ref_text;
static size_t ref_length;
static int ref_lazy;
static int ref_fold;
static size_t ref_end;


static int
rmatch(int n, size_t i, const struct kont *k);


static int
rcont(size_t i, const struct kont *k);


static int
rrep(int n, size_t i, int count, const struct kont *k)
{
    int min = tree[n].plus;
    struct kont body;

    body.node = tree[n].a;
    body.next = k;
    body.repeat = 1;
    body.rep_node = n;
    body.entry = i;
    body.count = count + 1;
    if (ref_lazy != 0) {
        if (count >= min && rcont(i, k)) {
            return 1;
        }

        return rmatch(tree[n].a, i, &body);
    }
    if (rmatch(tree[n].a, i, &body)) {
        return 1;
    }

    return count >= min && rcont(i, k);
}


static int
rcont(size_t i, const struct kont *k)
{
    if (k->repeat != 0) {
        if (i == k->entry && k->count > tree[k->rep_node].plus) {
            return 0;
        }

        return rrep(k->rep_node, i, k->count, k->next);
    }
    if (k->node < 0) {
        ref_end = i;

        return 1;
    }

    return rmatch(k->node, i, k->next);
}


static int
rmatch(int n, size_t i, const struct kont *k)
{
    const struct tn *t = &tree[n];
    struct kont then;
    int c;

    switch (t->type) {
    case T_CHAR:
        c = i < ref_length ? ref_text[i] : -1;
        if (ref_fold && c >= 'A' && c <= 'Z') {
            c += 32;
        }

        return c == t->ch && rcont(i + 1, k);
    case T_ANY:
        return i < ref_length && ref_text[i] != '\n' && rcont(i + 1, k);
    case T_SET:
        c = i < ref_length ? ref_text[i] : -1;
        if (ref_fold && c >= 'A' && c <= 'Z') {
            c += 32;
        }

        return c >= 'a' && c <= 'c' && (t->mask & (1u << (c - 'a'))) != 0 &&
            rcont(i + 1, k);
    case T_CAT:
        then.node = t->b;
        then.next = k;
        then.repeat = 0;

        return rmatch(t->a, i, &then);
    case T_ALT:
        return rmatch(t->a, i, k) || rmatch(t->b, i, k);
    case T_GROUP:
        return rmatch(t->a, i, k);
    case T_REP:
        return rrep(n, i, 0, k);
    case T_BOL:
        return (i == 0 || ref_text[i - 1] == '\n') && rcont(i, k);
    case T_EOL:
        return (i == ref_length || ref_text[i] == '\n') && rcont(i, k);
    default:
        break;
    }

    return 0;
}


/* The reference answer: the first start (in the order of the direction) which
 * matches.  Returns 1 and the start and end offsets, or 0. */
static int
reference(int root, int backward, size_t *start, size_t *end)
{
    struct kont last;
    size_t i;

    last.node = -1;
    last.next = NULL;
    last.repeat = 0;
    for (i = 0; i <= ref_length; i++) {
        size_t at = backward != 0 ? ref_length - i : i;

        if (rmatch(root, at, &last)) {
            *start = at;
            *end = ref_end;

            return 1;
        }
    }

    return 0;
}


/* The flat offset of a position in a text made by text_make. */
static size_t
flat_of(const struct text *t, struct re_pos pos)
{
    size_t flat = 0;
    size_t i;

    for (i = 0; i < pos.line; i++) {
        flat += t->lengths[i] + 1;
    }

    return flat + pos.offset;
}


static void
model_case(int root, const char *string, unsigned flags, int posix, int lazy,
           int *reported)
{
    char pattern[512];
    size_t used = 0;
    struct re_options o;
    struct re_error error;
    struct re_pattern *p;
    struct text t;
    struct re_text view;
    struct re_region region;
    struct re_pos from;
    struct re_match m;
    int backward;

    render(root, posix, lazy, pattern, &used);
    pattern[used] = '\0';
    o = options_of(posix != 0 ? RE_POSIX : RE_BRIEF,
                   (flags & F_FOLD) | (posix == 0 && lazy == 0 ? F_MAX : 0));
    p = re_compile(pattern, used, &o, &error);
    if (p == NULL) {
        printf("FAILED model: \"%s\" does not compile: %s at %zu\n", pattern,
               error.message, error.position);
        failures++;

        return;
    }
    text_make(&t, string);
    text_view(&t, &view);
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = t.count;
    region.last.offset = 0;
    ref_text = string;
    ref_length = strlen(string);
    ref_lazy = lazy;
    ref_fold = (flags & F_FOLD) != 0;
    for (backward = 0; backward < 2; backward++) {
        size_t start = 0;
        size_t end = 0;
        int expected = reference(root, backward, &start, &end);
        enum re_status status;

        from.line = 0;
        from.offset = 0;
        if (backward != 0) {
            from.line = t.count - 1;
            from.offset = t.lengths[t.count - 1];
        }
        status = re_exec(p, &view, &region, from, backward, &m);
        if ((expected != 0) != (status == RE_FOUND) ||
            (expected != 0 && (flat_of(&t, m.start) != start ||
                               flat_of(&t, m.end) != end))) {
            if (*reported < 10) {
                printf("FAILED model: %s \"%s\" (%s%s) in \"%s\" %s: "
                       "engine %d %zu-%zu, reference %d %zu-%zu\n",
                       posix != 0 ? "posix" : "brief", pattern,
                       lazy != 0 ? "lazy" : "greedy",
                       (flags & F_FOLD) != 0 ? ", fold" : "", string,
                       backward != 0 ? "backward" : "forward",
                       status == RE_FOUND,
                       status == RE_FOUND ? flat_of(&t, m.start) : 0,
                       status == RE_FOUND ? flat_of(&t, m.end) : 0, expected,
                       start, end);
            }
            (*reported)++;
            failures++;
        }
    }
    text_free(&t);
    re_free(p);
}


static void
test_model(void)
{
    int round;
    int reported = 0;

    for (round = 0; round < 6000; round++) {
        char string[16];
        size_t length = conv_size(rnd(11));
        size_t i;
        int root;
        unsigned flags = rnd(4) == 0 ? F_FOLD : 0;
        int variant;

        for (i = 0; i < length; i++) {
            int r = rnd(20);
            int letter = rnd(3);

            string[i] = r == 0 ? '\n' : "abc"[letter];
            if ((flags & F_FOLD) != 0 && rnd(2) == 0 && string[i] != '\n') {
                string[i] = "ABC"[letter];
            }
        }
        if (length > 0 && string[length - 1] == '\n') {
            string[length - 1] = 'a';
        }
        string[length] = '\0';
        if (length == 0) {
            string[0] = 'a';
            string[1] = '\0';
        }
        tree_count = 0;
        group_count = 0;
        root = gen_cat(0);
        for (variant = 0; variant < 4; variant++) {
            model_case(root, string, flags, variant >= 2, variant % 2 == 0,
                       &reported);
        }
    }
    CHECK(reported == 0);
}


int
main(void)
{
    test_simple_and_wildcards();
    test_brief_specials();
    test_brief_groups_and_sets();
    test_brief_errors();
    test_posix_and_literal();
    test_words_utf8_fold();
    test_directions_and_regions();
    test_long_and_limits();
    test_model();
    if (failures != 0) {
        printf("test_pattern: %d checks failed\n", failures);

        return 1;
    }
    printf("test_pattern: all checks passed\n");

    return 0;
}
