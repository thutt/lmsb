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
 * Text formatting for word processing: word wrap at the right margin, the
 * reformatting of paragraphs, and the centering of a line.  The design is in
 * docs/WP-DESIGN.txt.
 *
 * Nothing here knows of X, of the screen or of the cursor.  The functions
 * work on a struct buffer through the editing functions of buffer.h, so
 * every change is seen by the observers of the buffer (undo, marks).  The
 * numbering is that of buffer.h: lines count from ZERO.  The MARGIN is the
 * number of the last column which text may fill, counted from one: a margin
 * of 70 lets a line fill the screen columns 1 to 70 (the end column of
 * buffer.h, which counts from zero, is then at most 70).
 *
 * Characters and columns.  Text is UTF-8.  The width of a character is that
 * of the column rule of buffer.h: a character of East Asian width takes two
 * columns, a combining mark none, the tab goes to the next tab stop of the
 * buffer and every other takes one.  A line is broken only at blanks, so a
 * long run of wide characters without a blank stays whole.  A byte which is
 * not valid UTF-8 counts one column and stays as it is.
 *
 * Blanks.  A blank is a space or a tab.  A line of nothing but blanks is
 * an empty line.
 *
 * Paragraphs.  A paragraph is a run of lines which are not empty.  It starts
 * with a line (the first line, with its indent) and goes on with the lines
 * which have the same indent as the second line of it (the hanging indent;
 * the second line sets it).  A line with another indent starts a new
 * paragraph, and an empty line ends it.  The indents are compared in
 * columns.
 *
 * Reformatting.  The words of the paragraph (runs of characters which are
 * not blanks) are put into lines again: the first line with the bytes of the
 * indent of the old first line, every other line with the bytes of the
 * indent of the old second line (the first one if there was only one line).
 * Words are separated by one space; no word is split, so a word which is
 * wider than the margin has a line of its own.  With justification every
 * line of the paragraph except the last is padded with spaces between the
 * words to end at the margin (the extra spaces go to the gaps on the right).
 * A line with one word is not padded.  The line ends of the buffer are kept:
 * a new line gets the end of the first line of the paragraph.
 */

#ifndef WRAP_H
#define WRAP_H

#include "buffer.h"

#include <stddef.h>

#define WRAP_MARGIN_DEFAULT 70u
#define WRAP_MARGIN_MIN 2u
#define WRAP_MARGIN_MAX 1000u


/* Whether the line is empty or has nothing but blanks (a line which does not
 * exist counts as empty). */
int
wrap_line_empty(const struct buffer *buffer, size_t line);


/*
 * Find the paragraph which holds a line: its first and last line.  Returns
 * nonzero, and sets nothing, if the line is empty or does not exist.
 */
int
wrap_paragraph_bounds(const struct buffer *buffer, size_t line,
                      size_t *first, size_t *last);


/*
 * Reformat every paragraph in the lines "first" to "last" (both included;
 * "last" is cut to the last line).  The range is the whole text for the
 * paragraphs in it: a paragraph does not reach out of it.  Empty lines stay
 * as they are.  Lines which would not change are not touched, so a text
 * which is formatted already makes no change at all.  The last line of the
 * range after the change goes to "*new_last" (it may be NULL).  Returns
 * zero, or nonzero if memory is short, or the margin or the lines are not
 * valid (the text can be changed in part after a failure of memory).
 */
int
wrap_reformat(struct buffer *buffer, size_t first, size_t last,
              size_t margin, int justify, size_t *new_last);


/* Reformat the paragraph which holds the line; "*new_last" is its last line
 * after the change.  Returns nonzero if the line is empty, or as
 * wrap_reformat. */
int
wrap_reformat_paragraph(struct buffer *buffer, size_t line, size_t margin,
                        int justify, size_t *new_last);


/*
 * Center the text of a line between the first column and the margin: the
 * blanks at both ends go and the line gets spaces in front (no tabs).  A line
 * which is wider than the margin has no indent.  An empty line becomes
 * empty.  Returns zero, or nonzero if the line does not exist, the margin is
 * not valid or memory is short.
 */
int
wrap_center(struct buffer *buffer, size_t line, size_t margin);


/*
 * As wrap_center, between a left margin and the right margin: "left" is the
 * number of columns on the left which stay empty (the configuration key
 * margins::left), so that the text is centered between the column left + 1
 * and the margin.  A line which is as wide as the space between them or
 * wider has no indent.  The left margin is used for nothing else: the
 * reformatting and the word wrap know only the right margin.
 */
int
wrap_center_between(struct buffer *buffer, size_t line, size_t left,
                    size_t margin);


/*
 * Word wrap for typing.  If the line is wider than the margin, break it at a
 * blank so that the part which stays fits, and put the rest on a new line
 * with the indent of the line; go on while the new line is too wide.  The
 * blank where the line breaks goes.  The break is the last one which leaves
 * a first part that fits; if no break does, the first one (a word which is
 * wider than the margin stays whole).  A line without a break (one word) is
 * left alone.  "*end_line" is the last line made.  Returns the number of
 * breaks made, or a negative number if memory is short.
 */
int
wrap_break_line(struct buffer *buffer, size_t line, size_t margin,
                size_t *end_line);


/*
 * Reformat a text (string in, string out, for tests and macros): every
 * paragraph of it, with tab stops every 8 columns.  The result is a block
 * from malloc with a zero byte after it ("*out_length" if it is not NULL
 * holds its length).  Returns zero, or nonzero if memory is short or the
 * margin is not valid.
 */
int
wrap_text(const char *text, size_t length, size_t margin, int justify,
          char **out, size_t *out_length);

#endif
