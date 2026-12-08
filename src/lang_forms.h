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
 * The parts of the scanner for forms which need more than a mark: quoting
 * operators and patterns which may go over lines, variables inside strings
 * and the variables of DOS, text blocks, and the places where a command
 * starts.  Each is switched on by a directive of the data
 * (docs/LANGUAGE-DATA.txt).  Used by lang.c only.
 */

#ifndef LANG_FORMS_H
#define LANG_FORMS_H

#include "lang.h"

#include <stddef.h>

/* The flags of an open quoting operator (struct lang_state, flags). */
#define LANG_QUOTE_TWO 1u           /* Another part follows this one. */
#define LANG_QUOTE_WAIT 2u          /* Between the two parts. */
#define LANG_QUOTE_INTERPOLATE 4u   /* Variables inside are marked. */
#define LANG_QUOTE_LIST 8u          /* A list of words (qw). */
#define LANG_QUOTE_PATTERN 16u      /* A pattern: "[" is a class. */
#define LANG_QUOTE_SLASH 32u        /* A "/" in a class does not close. */


/* Whether a quoting operator or a pattern starts at the place: the offset of
 * its body, with "next" set to the state inside it; zero if none does. */
size_t
lang_forms_quote_start(const struct language *lang, const char *text,
                       size_t length, size_t at, int value,
                       struct lang_state *next);


/* Scan inside a quoting operator from "at"; returns where it ends (the
 * length if it goes on).  With "structure" nothing inside is marked. */
size_t
lang_forms_quote_scan(const struct language *lang, struct lang_state *state,
                      const char *text, size_t length, size_t at,
                      unsigned char *roles, int structure);


/* Give the variables between "from" and "to" of a string their role. */
void
lang_forms_interpolate(const struct language *lang, const char *text,
                       size_t from, size_t to, unsigned char *roles,
                       int pattern);


/* The end of a variable of DOS (%NAME%, !NAME!, %1) at the place, or zero.
 */
size_t
lang_forms_variable(const struct language *lang, const char *text,
                    size_t length, size_t at, int parameter);


/* The variables of DOS inside a string. */
void
lang_forms_variables_in(const struct language *lang, const char *text,
                        size_t from, size_t to, unsigned char *roles,
                        int parameter);


/* Whether a command starts at the place; "separator" is a byte which the
 * file made a separator of commands, or zero. */
int
lang_forms_starts_command(const struct language *lang, const char *text,
                          size_t at, int separator);


/* The end of a label at the place (after "goto" and the like), or zero. */
size_t
lang_forms_label(const struct language *lang, const char *text, size_t length,
                 size_t at, int separator);


/* Whether a word is the name of a hash key and so neither a keyword nor an
 * operator: before "=>" or alone in the braces of a subscript. */
int
lang_forms_is_key(const struct language *lang, const char *text,
                  size_t length, size_t at, size_t end);


/* Take the settings of a command which changes the escape byte, the
 * separator of commands or what is expanded (SETDOS of 4NT). */
void
lang_forms_settings(const struct language *lang, struct lang_state *state,
                    const char *text, size_t length, size_t at);


/* The text block which the line opens, from one; zero if none. */
size_t
lang_forms_block_opens(const struct language *lang, const char *text,
                       size_t length);


/* Whether the line closes the text block: the end of the closing word, or
 * zero. */
size_t
lang_forms_block_closes(const struct language *lang, size_t block,
                        const char *text, size_t length);

#endif
