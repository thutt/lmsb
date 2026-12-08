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
 * The forms of the scanner which need more than a mark (lang_forms.h).  All
 * functions work on one line of text; what goes over lines is kept in
 * struct lang_state.
 */

#include "lang_forms.h"
#include "conv.h"

#include <string.h>


static int
is_blank(int c)
{
    return c == ' ' || c == '\t';
}


static int
is_digit(int c)
{
    return c >= '0' && c <= '9';
}


static int
is_alpha(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}


static int
is_name(int c)
{
    return is_alpha(c) || is_digit(c) || c == '_' || c >= 0x80;
}


static int
is_word_byte(const struct language *lang, int c)
{
    return is_name(c) || (c != 0 && lang->word_chars != NULL &&
                          strchr(lang->word_chars, c) != NULL);
}


static int
in_set(const char *set, int c)
{
    return c != 0 && strchr(set, c) != NULL;
}


static int
byte_at(const char *text, size_t length, size_t at)
{
    return at < length ? conv_uchar(text[at]) : 0;
}


static size_t
skip_blanks(const char *text, size_t length, size_t at)
{
    while (at < length && is_blank(conv_uchar(text[at])) != 0) {
        at++;
    }

    return at;
}


static size_t
skip_back(const char *text, size_t at)
{
    while (at > 0 && is_blank(conv_uchar(text[at - 1])) != 0) {
        at--;
    }

    return at;
}


static size_t
word_end(const struct language *lang, const char *text, size_t length,
         size_t at)
{
    while (at < length && is_word_byte(lang, conv_uchar(text[at])) != 0) {
        at++;
    }

    return at;
}


static size_t
word_start(const struct language *lang, const char *text, size_t end)
{
    while (end > 0 && is_word_byte(lang, conv_uchar(text[end - 1])) != 0) {
        end--;
    }

    return end;
}


static int
has_word(const struct language *lang, const struct lang_words *words,
         const char *text, size_t from, size_t to)
{
    return to > from && lang_words_has(words, text + from, to - from,
                                       lang->case_sensitive) != 0;
}


static void
paint(unsigned char *roles, size_t from, size_t to, int role)
{
    if (roles != NULL && to > from) {
        memset(roles + from, role, to - from);
    }
}


/* ---- Variables inside strings ---- */

/* The end of the bracketed part which opens at "at", or zero. */
static size_t
group_end(const char *text, size_t length, size_t at)
{
    int open = byte_at(text, length, at);
    int close = open == '{' ? '}' : open == '[' ? ']' : ')';
    size_t depth = 0;

    while (at < length) {
        int c = conv_uchar(text[at]);

        if (c == '\\') {
            at += 2;

            continue;
        }
        if (c == open) {
            depth++;
        } else if (c == close) {
            depth--;
            if (depth == 0) {
                return at + 1;
            }
        }
        at++;
    }

    return 0;
}


/* The end of the variable which starts with a sigil at the place, with its
 * subscripts, or zero. */
static size_t
sigil_variable(const struct language *lang, const char *text, size_t length,
               size_t at, int pattern)
{
    int sigil = conv_uchar(text[at]);
    size_t k = at + 1;
    int c;

    if (in_set(lang->variables, sigil) == 0) {
        return 0;
    }
    if (sigil == '$') {
        while (byte_at(text, length, k) == '$' ||
               (byte_at(text, length, k) == '#' &&
                (is_name(byte_at(text, length, k + 1)) != 0 ||
                 byte_at(text, length, k + 1) == '$' ||
                 byte_at(text, length, k + 1) == '{'))) {
            k++;
        }
    }
    c = byte_at(text, length, k);
    if (c == '{') {
        k = group_end(text, length, k);
        if (k == 0) {
            return 0;
        }
    } else if (is_alpha(c) != 0 || c == '_' ||
               (sigil == '$' && is_digit(c) != 0) ||
               (sigil == '@' && c == '$')) {
        if (c == '$') {
            k++;
        }
        while (is_name(byte_at(text, length, k)) != 0 ||
               (byte_at(text, length, k) == ':' &&
                byte_at(text, length, k + 1) == ':' &&
                is_name(byte_at(text, length, k + 2)) != 0)) {
            k += byte_at(text, length, k) == ':' ? 2 : 1;
        }
    } else if (sigil == '$' && (in_set("!@&", c) != 0 || k > at + 1)) {
        return k > at + 1 && in_set("!@&", c) == 0 ? k : k + 1;
    } else {
        return 0;
    }
    for (;;) {
        size_t open = k;
        size_t end;
        int arrow = 0;

        if (byte_at(text, length, open) == '-' &&
            byte_at(text, length, open + 1) == '>') {
            open += 2;
            arrow = 1;
        }
        c = byte_at(text, length, open);
        if (c != '{' && c != '[') {
            break;
        }
        if (arrow == 0 && pattern != 0) {
            /* In a pattern "$x{2,3}" and "$x[a-z]" are no subscripts. */
            int first = byte_at(text, length, open + 1);

            if (c == '[' || (is_alpha(first) == 0 &&
                             in_set("$'\"_", first) == 0)) {
                break;
            }
        }
        end = group_end(text, length, open);
        if (end == 0) {
            break;
        }
        k = end;
    }

    return k;
}


void
lang_forms_interpolate(const struct language *lang, const char *text,
                       size_t from, size_t to, unsigned char *roles,
                       int pattern)
{
    size_t at = from;

    if (lang->variables[0] == '\0' || roles == NULL) {
        return;
    }
    while (at < to) {
        size_t end;

        if (text[at] == '\\') {
            at += 2;

            continue;
        }
        end = sigil_variable(lang, text, to, at, pattern);
        if (end != 0) {
            paint(roles, at, end, lang->variables_role);
            at = end;

            continue;
        }
        at++;
    }
}


/* ---- Quoting operators and patterns ---- */

static int
partner(int open)
{
    return open == '(' ? ')' : open == '[' ? ']' : open == '{' ? '}' :
        open == '<' ? '>' : 0;
}


/* Set the state for the delimiter at "at"; returns the start of the body. */
static size_t
open_quote(struct lang_state *next, const char *text, size_t at,
           unsigned flags)
{
    int open = conv_uchar(text[at]);

    memset(next, 0, sizeof *next);
    next->mode = LANG_MODE_QUOTE;
    next->depth = 1;
    next->flags = flags;
    if (partner(open) != 0) {
        next->open = conv_uchar(text[at]);
        next->close = conv_uchar(conv_char(partner(open)));
    } else {
        next->close = conv_uchar(text[at]);
    }

    return at + 1;
}


size_t
lang_forms_quote_scan(const struct language *lang, struct lang_state *state,
                      const char *text, size_t length, size_t at,
                      unsigned char *roles, int structure)
{
    size_t start = at;
    int in_class = 0;

    while (at < length) {
        int c = conv_uchar(text[at]);

        if ((state->flags & LANG_QUOTE_WAIT) != 0) {
            if (is_blank(c) != 0) {
                at++;

                continue;
            }
            if (c == '#') {
                paint(roles, start, at, LANG_STRING);
                paint(roles, at, length, LANG_COMMENT);

                return length;
            }
            state->flags &= ~LANG_QUOTE_WAIT;
            state->depth = 1;
            state->open = partner(c) != 0 ? conv_uchar(text[at]) : 0;
            state->close = partner(c) != 0 ?
                conv_uchar(conv_char(partner(c))) : conv_uchar(text[at]);
            at++;

            continue;
        }
        if (c == '\\') {
            at += 2;

            continue;
        }
        if ((state->flags & LANG_QUOTE_SLASH) != 0 &&
            (c == '[' || c == ']')) {
            in_class = c == '[';
        }
        if (c == state->close && in_class == 0) {
            state->depth--;
            if (state->depth == 0) {
                if ((state->flags & LANG_QUOTE_TWO) != 0) {
                    state->flags &= ~LANG_QUOTE_TWO;
                    if (state->open != 0) {
                        state->flags |= LANG_QUOTE_WAIT;
                    } else {
                        state->depth = 1;
                    }
                    at++;

                    continue;
                }
                at++;
                paint(roles, start, at, LANG_STRING);
                if (structure == 0 &&
                    (state->flags & LANG_QUOTE_INTERPOLATE) != 0) {
                    lang_forms_interpolate(lang, text, start, at - 1, roles,
                                           (state->flags &
                                            LANG_QUOTE_PATTERN) != 0);
                }
                memset(state, 0, offsetof(struct lang_state, preprocessor));
                state->depth = 0;
                state->flags = 0;
                state->open = 0;
                state->close = 0;
                /* The modifiers are no words of the language. */
                start = at;
                while (at < length && is_alpha(conv_uchar(text[at])) != 0) {
                    at++;
                }
                paint(roles, start, at,
                      structure != 0 ? LANG_STRING : LANG_NORMAL);

                return at;
            }
        } else if (c == state->open) {
            state->depth++;
        }
        at++;
    }
    paint(roles, start, length, LANG_STRING);
    if (structure == 0 && (state->flags & LANG_QUOTE_INTERPOLATE) != 0) {
        lang_forms_interpolate(lang, text, start, length, roles,
                               (state->flags & LANG_QUOTE_PATTERN) != 0);
    }

    return length;
}


/* The word before "at" (blanks skipped) is one of the list. */
static int
word_before(const struct language *lang, const struct lang_words *words,
            const char *text, size_t at)
{
    size_t end = skip_back(text, at);

    return has_word(lang, words, text, word_start(lang, text, end), end);
}


/* Whether the operator word "text[at..end]" with the delimiter at "mark"
 * is one. */
static int
good_delimiter(const struct language *lang, const char *text, size_t length,
               size_t at, size_t end, size_t mark)
{
    int c = byte_at(text, length, mark);

    if (c == 0 || (c != '@' && is_word_byte(lang, c) != 0)) {
        return 0;
    }
    if (mark > end) {
        /* "y < 3" has a blank after the "<", "s <a>" has none; a name of
         * two letters (qw) is no value which is compared. */
        return in_set("([{/|!\"'~^", c) ||
            (c == '<' && (end - at > 1 ||
                          in_set(" \t<=", byte_at(text, length,
                                                  mark + 1)) == 0));
    }
    if (c == '?') {
        return in_set(lang->once, c) != 0 &&
            has_word(lang, &lang->once_words, text, at, end) != 0;
    }

    return in_set(" \t=;)]}>.+-*&", c) == 0;
}


static size_t
operator_start(const struct language *lang, const char *text, size_t length,
               size_t at, struct lang_state *next)
{
    size_t end;
    size_t mark;
    unsigned flags = 0;
    size_t body;
    int pairs;

    if (at > 0 && (is_word_byte(lang, conv_uchar(text[at - 1])) != 0 ||
                   in_set(">&:", conv_uchar(text[at - 1])) != 0)) {
        return 0;
    }
    end = word_end(lang, text, length, at);
    /* "m@x@": the "@" is a byte of words, and here the delimiter. */
    for (mark = at + 1; mark < end && mark <= at + 2; mark++) {
        if (text[mark] == '@') {
            end = mark;
        }
    }
    if (end == at || end >= length) {
        return 0;
    }
    pairs = has_word(lang, &lang->quote_pairs, text, at, end);
    if (pairs == 0 && has_word(lang, &lang->quote_words, text, at, end) == 0) {
        return 0;
    }
    /* A file test (-s $name), a name of a sub, or a hash key. */
    if ((at > 0 && text[at - 1] == '-' && end - at == 1) ||
        word_before(lang, &lang->quote_names, text, at) != 0 ||
        lang_forms_is_key(lang, text, length, at, end) != 0) {
        return 0;
    }
    mark = skip_blanks(text, length, end);
    if (good_delimiter(lang, text, length, at, end, mark) == 0) {
        return 0;
    }
    if (pairs != 0) {
        flags |= LANG_QUOTE_TWO;
    }
    if (has_word(lang, &lang->quote_list, text, at, end) != 0) {
        flags |= LANG_QUOTE_LIST;
    }
    if (has_word(lang, &lang->quote_literal, text, at, end) == 0 &&
        text[mark] != '\'') {
        flags |= LANG_QUOTE_INTERPOLATE;
    }
    if (has_word(lang, &lang->quote_patterns, text, at, end) != 0) {
        flags |= LANG_QUOTE_PATTERN;
    }

    /* "%s," and "*y:" are a hash and a glob and no operators. */
    body = (text[mark] == ',' || text[mark] == ':') && at > 0 &&
        in_set("%*", conv_uchar(text[at - 1])) != 0 ? 0 :
        open_quote(next, text, mark, flags);

    return body;
}


/* Whether a pattern may start at the place: a value does not stand before
 * it. */
static int
pattern_place(const struct language *lang, const char *text, size_t length,
              size_t at, int once, int value, int *bound)
{
    size_t before = skip_back(text, at);
    size_t first;
    int c;
    int next;

    *bound = 0;
    if (before == 0) {
        /* As the lines before say: after a value a "/" divides. */
        *bound = value == 0;

        return *bound;
    }
    c = conv_uchar(text[before - 1]);
    /* After these marks or a word of regex-words a "/" can not divide, so
     * the pattern may go over lines. */
    if (is_word_byte(lang, c) == 0) {
        *bound = in_set(once != 0 ? "(,=~!{;&|" : "(,=~!{;&|?:", c);

        return *bound;
    }
    first = word_start(lang, text, before);
    if (has_word(lang, &lang->regex_words, text, first, before) != 0) {
        *bound = 1;

        return 1;
    }
    /* "like /x/": a bare word, a blank, and no blank after the "/". */
    c = conv_uchar(text[first]);
    next = byte_at(text, length, at + 1);

    *bound = lang->regex_after_word != 0 && once == 0 && before < at &&
        (is_alpha(c) != 0 || c == '_') &&
        (first == 0 || in_set(">{%&", conv_uchar(text[first - 1])) == 0) &&
        next != 0 && in_set(" \t=/", next) == 0;

    return *bound;
}


static size_t
pattern_start(const struct language *lang, const char *text, size_t length,
              size_t at, int value, struct lang_state *next)
{
    int c = conv_uchar(text[at]);
    int once = in_set(lang->once, c);
    struct lang_state probe;
    unsigned flags = LANG_QUOTE_INTERPOLATE | LANG_QUOTE_PATTERN |
        LANG_QUOTE_SLASH;
    int bound;
    size_t body;

    if (lang->regex_words.count == 0 || (c != '/' && once == 0) ||
        pattern_place(lang, text, length, at, once, value, &bound) == 0) {
        return 0;
    }
    if (once != 0 && (is_blank(byte_at(text, length, at + 1)) != 0 ||
                      at + 1 >= length)) {
        return 0;
    }
    body = open_quote(next, text, at, flags);
    probe = *next;
    lang_forms_quote_scan(lang, &probe, text, length, body, NULL, 1);
    /* "(?:" and the like are groups of a pattern and start none which
     * goes over lines. */
    if (probe.mode == LANG_MODE_QUOTE &&
        (bound == 0 || lang->quote_multiline == 0 ||
         (once != 0 && in_set(":=!<", byte_at(text, length, at + 1))))) {
        return 0;
    }

    return body;
}


size_t
lang_forms_quote_start(const struct language *lang, const char *text,
                       size_t length, size_t at, int value,
                       struct lang_state *next)
{
    size_t body = operator_start(lang, text, length, at, next);

    if (body != 0 && lang->quote_multiline == 0) {
        struct lang_state probe = *next;

        lang_forms_quote_scan(lang, &probe, text, length, body, NULL, 1);
        if (probe.mode == LANG_MODE_QUOTE) {
            body = 0;
        }
    }
    if (body == 0) {
        body = pattern_start(lang, text, length, at, value, next);
    }

    return body;
}


int
lang_forms_is_key(const struct language *lang, const char *text,
                  size_t length, size_t at, size_t end)
{
    size_t after;
    size_t before;
    size_t first;

    if (lang->key_mark[0] == '\0') {
        return 0;
    }
    after = skip_blanks(text, length, end);
    if (after + strlen(lang->key_mark) <= length &&
        memcmp(text + after, lang->key_mark, strlen(lang->key_mark)) == 0) {
        return 1;
    }
    before = skip_back(text, at);
    if (byte_at(text, length, after) != '}' || before == 0 ||
        text[before - 1] != '{' || before < 2) {
        return 0;
    }
    before--;
    if (in_set("}]", conv_uchar(text[before - 1])) != 0 ||
        (before > 1 && text[before - 1] == '>' && text[before - 2] == '-')) {
        return 1;
    }
    first = word_start(lang, text, before);

    return first < before && (in_set("$@", conv_uchar(text[first])) != 0 ||
                              (first > 0 && text[first - 1] == '$'));
}


/* ---- The variables of DOS ---- */

size_t
lang_forms_variable(const struct language *lang, const char *text,
                    size_t length, size_t at, int parameter)
{
    int c = byte_at(text, length, at);
    size_t k = at + 1;
    int next = byte_at(text, length, k);

    if (lang->percent == 0 || c == 0) {
        return 0;
    }
    if (c == lang->delayed) {
        if (next == 0 || is_blank(next) != 0 || next == c) {
            return 0;
        }
        while (k < length && conv_uchar(text[k]) != c) {
            k++;
        }

        return k < length ? k + 1 : 0;
    }
    if (c != lang->percent) {
        return 0;
    }
    if (next == c) {
        /* %%i and %%~nxi of FOR; two percents alone are one percent. */
        k++;
        if (byte_at(text, length, k) == '~') {
            k++;
            while (is_alpha(byte_at(text, length, k)) != 0) {
                k++;
            }

            return k;
        }

        return is_alpha(byte_at(text, length, k)) != 0 &&
            is_name(byte_at(text, length, k + 1)) == 0 ? k + 1 : 0;
    }
    if (next == '~') {
        k++;
        while (is_alpha(byte_at(text, length, k)) != 0 ||
               in_set("$:", byte_at(text, length, k)) != 0) {
            k++;
        }

        return is_digit(byte_at(text, length, k)) != 0 ? k + 1 : k;
    }
    if (parameter != 0 && next == parameter) {
        return k + 1;
    }
    if (is_digit(next) != 0) {
        /* "%2&": the second argument and all after it. */
        return parameter != 0 && byte_at(text, length, k + 1) == parameter ?
            k + 2 : k + 1;
    }
    if (in_set("*#$&?", next) != 0) {
        return k + 1;
    }
    if (next == '@') {
        /* A function of 4NT: %@name[arguments]. */
        k++;
        while (is_name(byte_at(text, length, k)) != 0) {
            k++;
        }
        if (byte_at(text, length, k) == '[') {
            size_t end = group_end(text, length, k);

            return end != 0 ? end : length;
        }

        return k;
    }
    if (is_name(next) == 0) {
        return 0;
    }
    while (k < length && conv_uchar(text[k]) != c &&
           in_set("\"&|<>", conv_uchar(text[k])) == 0) {
        k++;
    }
    if (k < length && conv_uchar(text[k]) == c) {
        size_t name = at + 1;

        while (is_name(byte_at(text, length, name)) != 0) {
            name++;
        }
        /* Blanks are in a name only as in %ProgramFiles(x86)% or after
         * the colon of a replacement. */
        if (name == k || in_set(":(", byte_at(text, length, name)) != 0) {
            return k + 1;
        }
    }
    /* A variable of 4NT without the closing percent. */
    k = at + 1;
    while (is_name(byte_at(text, length, k)) != 0) {
        k++;
    }

    return k;
}


void
lang_forms_variables_in(const struct language *lang, const char *text,
                        size_t from, size_t to, unsigned char *roles,
                        int parameter)
{
    size_t at = from;

    while (at < to && lang->percent != 0) {
        size_t end = lang_forms_variable(lang, text, to, at, parameter);

        if (end != 0) {
            paint(roles, at, end, lang->percent_role);
            at = end;

            continue;
        }
        /* Two percents are one. */
        at += conv_uchar(text[at]) == lang->percent &&
            byte_at(text, to, at + 1) == lang->percent ? 2 : 1;
    }
}


/* ---- Where commands start ---- */

/* Whether a separator of commands, or what always starts one, ends at "at".
 */
static int
after_separator(const struct language *lang, const char *text, size_t at,
                int separator)
{
    size_t i;
    int c;

    if (at == 0) {
        return 1;
    }
    c = conv_uchar(text[at - 1]);
    if (separator < 0) {
        return c == '(';
    }
    if (in_set("&|(", c) != 0 || (separator != 0 && c == separator)) {
        return 1;
    }
    for (i = 0; i < lang->separators.count; i++) {
        const char *mark = lang->separators.items[i];
        size_t n = strlen(mark);

        if (n > 0 && at >= n && memcmp(text + at - n, mark, n) == 0) {
            return 1;
        }
    }

    return 0;
}


static size_t
back_over_prefix(const char *text, size_t at)
{
    while (at > 0 && (is_blank(conv_uchar(text[at - 1])) != 0 ||
                      text[at - 1] == '@')) {
        at--;
    }

    return at;
}


/* One operand of a condition: a quoted or bare word. */
static size_t
operand_end(const char *text, size_t length, size_t at)
{
    int quoted = 0;

    while (at < length) {
        int c = conv_uchar(text[at]);

        if (c == '"') {
            quoted = !quoted;
        } else if (quoted == 0 && (is_blank(c) != 0 ||
                                   (c == '=' &&
                                    byte_at(text, length, at + 1) == '='))) {
            break;
        }
        at++;
    }

    return at;
}


/* Where the command after the condition of an "if" starts, from the end of
 * the word "if". */
static size_t
condition_end(const struct language *lang, const char *text, size_t length,
              size_t at)
{
    at = skip_blanks(text, length, at);
    while (at < length) {
        size_t end = operand_end(text, length, at);

        if (text[at] == '/' ||
            has_word(lang, &lang->condition_prefix, text, at, end) != 0) {
            at = skip_blanks(text, length, end);

            continue;
        }
        if (has_word(lang, &lang->condition_unary, text, at, end) != 0) {
            end = operand_end(text, length, skip_blanks(text, length, end));

            return skip_blanks(text, length, end);
        }
        at = skip_blanks(text, length, end);
        end = operand_end(text, length, at);
        if (byte_at(text, length, at) == '=' &&
            byte_at(text, length, at + 1) == '=') {
            at = skip_blanks(text, length, at + 2);
        } else if (has_word(lang, &lang->condition_binary, text, at, end) !=
                   0) {
            at = skip_blanks(text, length, end);
        } else {
            return at;
        }

        return skip_blanks(text, length, operand_end(text, length, at));
    }

    return at;
}


int
lang_forms_starts_command(const struct language *lang, const char *text,
                          size_t at, int separator)
{
    size_t before = back_over_prefix(text, at);
    size_t start;
    size_t first;
    size_t end;
    size_t i;
    size_t k;

    if (after_separator(lang, text, before, separator) != 0) {
        return 1;
    }
    /* The first word of the line, past closing parentheses. */
    first = 0;
    while (first < at && (is_blank(conv_uchar(text[first])) != 0 ||
                          in_set("@)", conv_uchar(text[first])) != 0)) {
        first++;
    }
    end = word_end(lang, text, at, first);
    start = word_start(lang, text, before);
    for (i = 0; i < lang->after_count; i++) {
        const struct lang_align *entry = &lang->afters[i];
        size_t n = strlen(entry->word);

        if (before - start != n) {
            continue;
        }
        for (k = 0; k < n; k++) {
            int a = conv_uchar(text[start + k]) | 0x20;

            if (a != (conv_uchar(entry->word[k]) | 0x20)) {
                break;
            }
        }
        if (k == n && (has_word(lang, &entry->openers, text, first, end) != 0 ||
                       (skip_back(text, start) > 0 &&
                        text[skip_back(text, start) - 1] == ')'))) {
            return 1;
        }
    }
    /* The command of "if CONDITION command". */
    for (k = 0; k < at; k++) {
        size_t word;

        if (is_word_byte(lang, conv_uchar(text[k])) == 0 ||
            (k > 0 && is_word_byte(lang, conv_uchar(text[k - 1])) != 0)) {
            continue;
        }
        word = word_end(lang, text, at, k);
        if (has_word(lang, &lang->condition_words, text, k, word) != 0 &&
            lang_forms_starts_command(lang, text, k, separator) != 0 &&
            back_over_prefix(text, condition_end(lang, text, at, word)) ==
            before) {
            return 1;
        }
    }

    return 0;
}


size_t
lang_forms_label(const struct language *lang, const char *text, size_t length,
                 size_t at, int separator)
{
    size_t before = skip_back(text, at);
    size_t start = word_start(lang, text, before);
    size_t end = at;
    int colon = byte_at(text, length, at) == ':';

    if (before == at || start == before ||
        !(has_word(lang, &lang->label_words, text, start, before) != 0 ||
          (colon != 0 &&
           has_word(lang, &lang->label_colon_words, text, start,
                    before) != 0)) ||
        lang_forms_starts_command(lang, text, start, separator) == 0) {
        return 0;
    }
    while (end < length && is_blank(conv_uchar(text[end])) == 0 &&
           in_set("&|<>()%!", conv_uchar(text[end])) == 0) {
        end++;
    }

    return end > at ? end : 0;
}


/* The argument of "/X": "-N" switches off, "+N" on again, "0" all on. */
static void
switch_off(const struct language *lang, struct lang_state *state,
           const char *text, size_t length, size_t at)
{
    int sign = byte_at(text, length, at);
    unsigned bits = 0;
    unsigned k;

    if (sign == '0') {
        state->off = 0;

        return;
    }
    for (at++; is_digit(byte_at(text, length, at)) != 0; at++) {
        for (k = 0; k < 4; k++) {
            if (in_set(lang->off_digits[k], byte_at(text, length, at)) != 0) {
                bits |= 1u << k;
            }
        }
    }
    if (sign == '-') {
        state->off |= conv_uchar(conv_char(conv_int(bits)));
    } else if (sign == '+') {
        state->off &= conv_uchar(conv_char(conv_int(~bits & 15u)));
    }
}


void
lang_forms_settings(const struct language *lang, struct lang_state *state,
                    const char *text, size_t length, size_t at)
{
    while (at + 2 < length && text[at] != '&') {
        if (text[at] == '/') {
            int option = conv_uchar(text[at + 1]) | 0x20;
            unsigned char byte = conv_uchar(text[at + 2]);

            if (option == lang->setting_separator) {
                state->separator = byte;
            } else if (option == lang->setting_escape) {
                state->escape = byte;
            } else if (option == lang->setting_parameter) {
                state->parameter = byte;
            } else if (option == lang->setting_off) {
                switch_off(lang, state, text, length, at + 2);
            }
        }
        at++;
    }
}


/* ---- Text blocks ---- */

size_t
lang_forms_block_opens(const struct language *lang, const char *text,
                       size_t length)
{
    size_t first = skip_blanks(text, length, 0);
    size_t end;
    size_t last = length;
    size_t i;

    while (first < length && text[first] == '@') {
        first++;
    }
    end = word_end(lang, text, length, first);
    while (last > 0 && is_blank(conv_uchar(text[last - 1])) != 0) {
        last--;
    }
    for (i = 0; i < lang->block_count; i++) {
        const struct lang_text_block *block = &lang->text_blocks[i];
        struct lang_words one;
        char *item[1];
        char word[LANG_MARK];
        size_t after = skip_blanks(text, length, end);

        memcpy(word, block->open, sizeof word);
        item[0] = word;
        memset(&one, 0, sizeof one);
        one.items = item;
        one.count = 1;
        one.sorted = 1;
        if (has_word(lang, &one, text, first, end) == 0) {
            continue;
        }
        if (block->last != 0) {
            if (last > after && conv_uchar(text[last - 1]) == block->last &&
                (after + 1 >= length || text[after + 1] != '>')) {
                return i + 1;
            }
        } else if (after >= length || in_set(">|", byte_at(text, length,
                                                           after)) != 0) {
            return i + 1;
        }
    }

    return 0;
}


size_t
lang_forms_block_closes(const struct language *lang, size_t block,
                        const char *text, size_t length)
{
    const char *close = lang->text_blocks[block].close;
    size_t n = strlen(close);
    size_t first = skip_blanks(text, length, 0);
    size_t i;

    if (first + n > length) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        int a = conv_uchar(text[first + i]);
        int b = conv_uchar(close[i]);

        if (lang->case_sensitive == 0 && is_alpha(a) != 0) {
            a |= 0x20;
            b |= 0x20;
        }
        if (a != b) {
            return 0;
        }
    }
    if (is_name(conv_uchar(close[0])) != 0) {
        return is_name(byte_at(text, length, first + n)) == 0 ? first + n : 0;
    }

    return skip_blanks(text, length, first + n) == length ? first + n : 0;
}
