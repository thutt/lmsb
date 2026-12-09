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
 * The pattern engine of lmsb.
 *
 * A pattern is compiled once and matched against text which is a sequence of
 * lines (struct re_text); nothing here knows of buffers.  There are three
 * syntaxes: RE_BRIEF (the syntax of the manual of the original editor),
 * RE_POSIX (POSIX extended style with \d \w \s, non-greedy closures and
 * groups of the form (?:...); no look-behind and no back references) and
 * RE_LITERAL (every byte of the pattern stands for itself).  The syntaxes are
 * written down in docs/SEARCH-DESIGN.txt.
 *
 * Text.  The engine works on bytes with UTF-8 awareness: a character is a
 * valid UTF-8 sequence or one byte which is not part of one.  Case folding
 * covers ASCII, Latin-1 and Latin Extended-A.  A line end is one virtual
 * newline character (code 10) between two lines; the last line of a text has
 * one only if its end says so.  The text of a line never holds a newline.
 *
 * Positions are (line, byte offset) pairs.  A match never contains a newline
 * unless the pattern says so (\n, or a negated set which does not name it).
 *
 * Time.  Matching is a backtracking run with a table of the states already
 * seen, so the time is bounded by the size of the program times the size of
 * the text which is looked at, and a pattern cannot run for ever; a run which
 * needs more steps than its limit stops with RE_LIMIT.  A plain pattern with
 * no newline is found by a linear scan of each line.
 */

#ifndef PATTERN_H
#define PATTERN_H

#include <stddef.h>
#include <stdint.h>

#define RE_TAGS 10
#define RE_MESSAGE 64
#define RE_DEFAULT_STEPS 40000000ul

enum re_syntax {
    RE_LITERAL,
    RE_BRIEF,
    RE_POSIX
};

struct re_options {
    enum re_syntax syntax;
    int fold;                   /* Not zero: upper and lower case are equal. */
    int maximal;                /* Not zero: the closures of RE_BRIEF take
                                   as much as they can, not as little. */
    int whole_word;             /* Not zero: a match is a whole word. */
    int dot_newline;            /* Not zero: the dot matches a line end. */
    unsigned long step_limit;   /* Zero for RE_DEFAULT_STEPS. */
};

struct re_error {
    char message[RE_MESSAGE];
    size_t position;            /* The byte offset in the pattern. */
};

struct re_pos {
    size_t line;
    size_t offset;
};

/* The text.  "line" gives the bytes of a line and their number.  "has_end"
 * tells if a line is followed by a line end.  "bounds" may be NULL; if it is
 * not, it gives the lowest and the highest byte offset which a match may use
 * on a line (a column block), and no match then crosses a line. */
struct re_text {
    void *context;
    size_t lines;
    const char *(*line)(void *context, size_t index, size_t *length);
    int (*has_end)(void *context, size_t index);
    void (*bounds)(void *context, size_t index, size_t *low, size_t *high);
};

/* The part of the text which may be searched: from "first" up to "last",
 * where a match may end at "last".  Use (0, 0) and (lines, 0) for all. */
struct re_region {
    struct re_pos first;
    struct re_pos last;
};

struct re_tag {
    int set;
    struct re_pos start;
    struct re_pos end;
};

struct re_match {
    struct re_pos start;
    struct re_pos end;
    size_t length;              /* In characters; a newline is one. */
    struct re_tag tags[RE_TAGS];
    int has_cursor;             /* The pattern had \c and it matched. */
    struct re_pos cursor;
};

enum re_status {
    RE_FOUND,
    RE_NOMATCH,
    RE_LIMIT
};

struct re_pattern;


/* Make a pattern.  Returns NULL, with the message and the place in "error",
 * if the pattern is bad (or memory is short). */
struct re_pattern *
re_compile(const char *pattern, size_t length, const struct re_options *options,
           struct re_error *error);


void
re_free(struct re_pattern *pattern);


/* The number of tags of the pattern: with RE_BRIEF the groups { } (0 to 9),
 * with RE_POSIX one more than the groups ( ) because tag 0 is the whole
 * match, with RE_LITERAL one (the whole match). */
size_t
re_tag_count(const struct re_pattern *pattern);


/* Find the first match with a start at or after "from" (forward) or the last
 * match with a start at or before "from" (backward), inside the region. */
enum re_status
re_exec(const struct re_pattern *pattern, const struct re_text *text,
        const struct re_region *region, struct re_pos from, int backward,
        struct re_match *match);


/* The number of steps of the last re_exec which used the program. */
unsigned long
re_last_steps(void);


/* Case helpers, for ASCII, Latin-1 and Latin Extended-A. */
uint32_t
re_lower(uint32_t code);


uint32_t
re_upper(uint32_t code);


/* Decode one character at "offset" (which must be inside the text).  Gives
 * its length and sets the code; a byte which is no valid UTF-8 gives its own
 * value. */
size_t
re_decode(const char *text, size_t length, size_t offset, uint32_t *code);


/* Encode a code as UTF-8 into "out" (four bytes at most).  Returns the
 * length. */
size_t
re_encode(uint32_t code, unsigned char *out);

#endif
