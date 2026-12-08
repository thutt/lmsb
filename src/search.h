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
 * Searching and translating in a buffer.
 *
 * This module joins the pattern engine (pattern.h) to a buffer (buffer.h) and
 * to the marked block (marks.h).  It knows nothing of the cursor, the screen
 * or the macro language; the primitives of macro_search.c do.  Positions are
 * (line, byte offset) pairs, counted from zero, as in buffer.h.
 *
 * Direction.  A forward search finds the first match which starts at or after
 * the position, a backward search the last match which starts at or before it
 * (a match which began before the position may end after it).  "Search again"
 * moves the position one character first (search_step) so that it does not
 * find the match it is standing on.
 *
 * Block.  With a block, the search is limited to it: a match lies wholly
 * inside.  If the position is inside the block the search starts there, else
 * at the top of the block (forward) or at its end (backward).  A column
 * block limits every line to its columns, and no match crosses a line.
 *
 * A search with the option "stay" does not start at the edge of the block when
 * the position is outside it: nothing is found.
 *
 * Wrap.  If the option is set and nothing is found, the search goes on from
 * the other end of the text (or of the block).
 *
 * Translate.  Finds the matches one after the other, from the position in a
 * direction, and replaces them.  The replacement has its own escapes
 * (docs/SEARCH-DESIGN.txt): \0 to \9 for the tags of the match, \c for the
 * cursor, \n, \t, \xHH, \\, and \U \L \E for case.  A search which ignores
 * case may also keep the case of the text it replaces ("keep_case").  Every
 * edit is made with buffer_replace, so the caller's observers (marks, undo)
 * see ordinary changes; the caller makes them one step of undo.
 *
 * Incremental search is a small state machine (struct isearch) which a
 * primitive drives key by key.
 */

#ifndef SEARCH_H
#define SEARCH_H

#include "buffer.h"
#include "marks.h"
#include "pattern.h"

#include <stddef.h>

#define SEARCH_PATTERN_MAX 256

struct search_options {
    enum re_syntax syntax;
    int fold;                   /* Not zero: ignore case. */
    int whole_word;
    int maximal;                /* Closures of RE_BRIEF take the most. */
    int wrap;
    int keep_case;              /* Translate: follow the case of the match. */
    int stay;                   /* A position outside the block finds
                                   nothing, as in search again. */
    unsigned long step_limit;   /* Zero for the default. */
};

enum search_status {
    SEARCH_FOUND,
    SEARCH_NOT_FOUND,
    SEARCH_BAD_PATTERN,
    SEARCH_LIMIT,
    SEARCH_NO_BLOCK,
    SEARCH_CANCELLED
};

struct search_result {
    enum search_status status;
    struct re_pos start;
    struct re_pos end;
    size_t length;              /* In characters. */
    struct re_match match;
    struct re_pos cursor;       /* Where \c put it, else the start. */
    int wrapped;
    char message[RE_MESSAGE];   /* For a bad pattern. */
    size_t error_position;
};


void
search_options_default(struct search_options *options);


/* Move a position one character, over a line end too.  Returns zero at the
 * end (or the start) of the buffer, and the position is not changed. */
int
search_step(const struct buffer *buffer, struct re_pos *pos, int backward);


/* The position in the buffer for a screen column of a line: the offset of
 * the character which covers it, or the end of the text if it is beyond. */
struct re_pos
search_position(const struct buffer *buffer, size_t line, size_t column);


/* Find a pattern.  "block" may be NULL. */
enum search_status
search_find(const struct buffer *buffer, const struct search_options *options,
            const char *pattern, struct re_pos from, int backward,
            const struct mark_block *block, struct search_result *result);


/* The text between two positions of a buffer, with a line feed for every line
 * end, in memory from malloc (free it).  Returns NULL if memory is short. */
char *
search_text(const struct buffer *buffer, struct re_pos from, struct re_pos to,
            size_t *length);


/* Find a pattern in a string; lines of the string end at a line feed.  The
 * start and the length are in bytes, counted from zero. */
enum search_status
search_in_string(const char *pattern, const char *text, size_t length,
                 const struct search_options *options, size_t *start,
                 size_t *match_length, struct search_result *result);


enum translate_mode {
    TRANSLATE_FIRST,            /* Only the first match. */
    TRANSLATE_ALL,
    TRANSLATE_CONFIRM           /* Ask for each match. */
};

/* The answer to a question about a match: 'y' change it, 'n' leave it, 'g'
 * change it and all the others, 'o' change it and stop, or zero to cancel. */
typedef int (*translate_choice)(void *context, struct re_pos start,
                                struct re_pos end);

struct translate_result {
    enum search_status status;
    size_t count;               /* The matches which were replaced. */
    int moved;                  /* Not zero: "cursor" is where it goes. */
    struct re_pos cursor;
    char message[RE_MESSAGE];
    size_t error_position;
};


enum search_status
search_translate(struct buffer *buffer, const struct search_options *options,
                 const char *pattern, const char *replacement,
                 struct re_pos from, int backward,
                 const struct mark_block *block, enum translate_mode mode,
                 translate_choice choice, void *context,
                 struct translate_result *result);


/* Incremental search.  The pattern is plain text (the characters of the
 * syntax are not special).  Keys: text adds to the pattern, Backspace takes
 * a character off, Ctrl-S and Ctrl-R find the next match forward or backward
 * (a second press after a failure wraps), Backspace goes back one action (a
 * character or a search for the next), Enter ends and keeps the place, Escape
 * ends and returns to where the search began. */
enum isearch_event {
    ISEARCH_CONTINUE,
    ISEARCH_ACCEPT,
    ISEARCH_CANCEL
};

#define ISEARCH_HISTORY 256

/* What Backspace goes back to: the pattern, the match and the direction as
 * they were before the last action (a character or a search for the next). */
struct isearch_state {
    size_t length;
    struct re_pos at;
    struct re_pos end;
    int backward;
    int found;
    int failing;
};

struct isearch {
    char pattern[SEARCH_PATTERN_MAX];
    size_t length;
    int backward;
    int fold;
    int failing;                /* The last search found nothing. */
    int wrapped;
    struct re_pos origin;       /* Where the search began. */
    struct re_pos at;           /* The start of the match now shown. */
    struct re_pos end;          /* Its end. */
    int found;
    struct isearch_state trail[ISEARCH_HISTORY];    /* Before each action. */
    size_t trail_count;
};


void
isearch_start(struct isearch *is, struct re_pos origin, int backward,
              int fold);


enum isearch_event
isearch_key(struct isearch *is, const struct buffer *buffer, const char *name,
            const char *text);

#endif
