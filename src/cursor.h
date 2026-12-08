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
 * The view and the cursor of lmsb.
 *
 * A view looks at a buffer through a window of a given width and height in
 * cells, and holds the cursor.  Nothing here knows of X or of the screen: a
 * front end draws what the view shows.  The numbering is that of buffer.h:
 * lines and columns count from ZERO; a caller which shows them adds one.
 *
 * The cursor is a line and a screen column.  The column may be beyond the end
 * of the text of the line (virtual space), at most VIEW_VIRTUAL_LIMIT columns
 * beyond it, and it may be inside a tab.  The cursor can stand on the lines
 * of the buffer and on the empty line after the last one when the last line
 * has an end (see buffer_cursor_lines).  The view keeps the cursor inside the
 * window: it scrolls when the cursor leaves.
 *
 * Wanted column.  Up and down keep the column: the view remembers the column
 * which a person wants, which every move to the left or right, every edit and
 * every jump sets, and which up, down and the page moves leave alone.  On a
 * line which is shorter the cursor is in virtual space at that column.
 *
 * Moves in a row.  Home and End mean more when they are pressed again at once:
 *
 *   Home      the first column of the line
 *   Home Home the first column of the first line of the window
 *   Home x3   the first column of the first line of the buffer
 *   End       the column after the last character of the line
 *   End End   the end of the last line shown in the window
 *   End x3    the end of the last line of the buffer
 *
 * "At once" means with no other command between.  The view counts the moves
 * itself: every other move of this module resets the count.  A command which
 * is not a move of this module (typing, a search, a menu) must tell the view
 * by calling view_other_command, or the count goes on.
 *
 * Words.  A word is a run of word characters.  A word character is an ASCII
 * letter, digit or underscore; U+00AA, U+00B5 and U+00BA; the letters of
 * U+00C0 to U+00FF (except U+00D7 and U+00F7); and every other character from
 * U+0100 upwards, except the characters of the ranges U+2000 to U+2BFF
 * (punctuation, symbols, arrows, boxes), U+3000 to U+303F, U+FE30 to U+FE4F,
 * the fullwidth punctuation U+FF00 to U+FF0F and U+FF1A to U+FF20, and the
 * pictures from U+1F000 to U+1FAFF.  An invalid byte is not a word character.
 * The rule does not depend on the locale of the machine; it is an
 * approximation of the letters of the languages of the world, and a table of
 * the categories of Unicode is later work.  The end of a line separates words.
 */

#ifndef CURSOR_H
#define CURSOR_H

#include "buffer.h"

/* How far into virtual space the cursor can go, in columns. */
#define VIEW_VIRTUAL_LIMIT 10000

enum view_move {
    VIEW_MOVE_OTHER,
    VIEW_MOVE_HOME,
    VIEW_MOVE_END
};

struct view {
    struct buffer *buffer;
    size_t top;
    size_t left;
    size_t width;
    size_t height;
    size_t line;
    size_t column;
    size_t wanted;
    int wrap;
    enum view_move last_move;
    unsigned int repeat;
};


/* Start a view at the top of the buffer.  Left at the first column does
 * nothing until view_set_wrap says otherwise. */
void
view_init(struct view *view, struct buffer *buffer, size_t width,
          size_t height);


/* Change the size of the window; the cursor stays visible. */
void
view_set_size(struct view *view, size_t width, size_t height);


/* With wrap, left at the first column goes to the end of the line before. */
void
view_set_wrap(struct view *view, int wrap);


/* Tell the view that a command which is not a move of this module ran. */
void
view_other_command(struct view *view);


/* Bring the view back to a valid state after the buffer was changed or
 * loaded behind its back: the cursor is moved inside the buffer. */
void
view_validate(struct view *view);


/* ---- Moves ---- */

void
view_left(struct view *view);


void
view_right(struct view *view);


void
view_up(struct view *view);


void
view_down(struct view *view);


void
view_home(struct view *view);


void
view_end(struct view *view);


/* The end of the line only, with no counting of presses: the primitive
 * end_of_line.  The macro of the End key makes the rule of the presses. */
void
view_end_of_line(struct view *view);


/* The height of the window in lines, with the column kept. */
void
view_page_up(struct view *view);


void
view_page_down(struct view *view);


void
view_word_left(struct view *view);


void
view_word_right(struct view *view);


/* A line past the last goes to the last on which the cursor can stand.  The
 * view scrolls so that the line is in the window; the column stays. */
void
view_goto_line(struct view *view, size_t line);


void
view_goto(struct view *view, size_t line, size_t column);


void
view_top_of_buffer(struct view *view);


/* The end of the last line of the text. */
void
view_end_of_buffer(struct view *view);


/* Scroll the window by lines; the cursor stays on its line while that line is
 * in the window, and is moved to the edge of the window otherwise. */
void
view_scroll_up(struct view *view, size_t lines);


void
view_scroll_down(struct view *view, size_t lines);


/* ---- Editing at the cursor ---- */

/*
 * Each returns zero on success, as buffer_replace does.  Each leaves the
 * cursor where the person expects it and resets the wanted column and the
 * count of moves in a row.
 */

/* Insert the bytes at the cursor (padding virtual space), and put the cursor
 * after them. */
int
view_insert(struct view *view, const char *bytes, size_t length);


/* Break the line at the cursor; the cursor goes to the start of the new line.
 * In virtual space the line is broken at its end. */
int
view_enter(struct view *view);


/* Delete the character before the cursor; at the first column join the line
 * with the one before; in virtual space only move left. */
int
view_backspace(struct view *view);


/* Delete the character under the cursor; at the end of the text join the next
 * line; in virtual space do nothing. */
int
view_delete(struct view *view);

#endif
