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
 * The terminal emulator: bytes in, a grid of cells out.  It needs no
 * display and no pseudo terminal; src/termwin.c connects it to both.  The
 * emulator is a VT100 with the extensions which programs such as vi, less,
 * top, ls --color and claude use (the list of the sequences which are
 * supported, and of those which are not, is in docs/TERMINAL-DESIGN.txt).
 *
 * The grid is columns by rows cells of struct term_cell.  The colors of a
 * cell are entries of the color table of the scheme (colors.h): the 16 colors
 * of the terminal are the entries which the scheme gives to the terminal
 * palette numbers 0 to 15, the 256 colors and the 24 bit colors of a program
 * are mapped to the nearest entry of the table, and the default colors are
 * the entries given with term_set_colors.  A wide
 * character fills two cells: the first has the character and the second has
 * the code zero (TERM_WIDE_TAIL).
 *
 * term_feed accepts the bytes of the program in pieces of any size: a piece
 * may end in the middle of a sequence or of a UTF-8 character, and the result
 * is the same as for the whole stream at once (tests/test_term.c checks it).
 * An unknown or broken sequence is skipped; the parser never loses sync.
 * What the terminal has to say to the program (the answer to a cursor
 * position request) is queued and read with term_reply.
 *
 * Scrollback.  A line which scrolls off the top of the main screen (with the
 * scroll region starting at the top row) is kept in a ring of lines, up to a
 * limit (TERM_SCROLLBACK_DEFAULT unless term_set_limit says otherwise).
 */

#ifndef TERM_H
#define TERM_H

#include "colors.h"
#include "screen.h"

#include <stddef.h>
#include <stdint.h>

#define TERM_MAX_COLUMNS 1000
#define TERM_MAX_ROWS 500
#define TERM_SCROLLBACK_DEFAULT 10000
#define TERM_TITLE_MAX 256
#define TERM_REPLY_MAX 512
#define TERM_PARAMS 16
#define TERM_OSC_MAX 512

/* The second cell of a wide character. */
#define TERM_WIDE_TAIL 0

/* The mode which tells "dim": the cells have no bit for it, so dim text
 * takes the color of the terminal palette number 8, the dark grey. */
#define TERM_DIM_COLOR 8

/* A cell of the terminal.  The colors are entries of the color table of the
 * scheme (colors.h); termwin.c turns the pair of a cell into a role when it
 * draws the cell on the screen. */
struct term_cell {
    uint32_t ch;
    uint8_t fg;
    uint8_t bg;
    uint8_t attr;       /* Zero or some of the CELL_ bits. */
    uint32_t mark[SCREEN_MARKS];    /* Combining marks, or zeros. */
};

/* The numbers of the terminal palette of the default colors (colors.h). */
#define TERM_DEFAULT_FG 7
#define TERM_DEFAULT_BG 0

/* A line of the scrollback: the cells up to the last one which is not blank
 * (the rest of the line is blank). */
struct term_row {
    struct term_cell *cells;
    int length;
};

/* The state saved by ESC 7 and restored by ESC 8. */
struct term_saved {
    int x;
    int y;
    int pending;
    uint8_t fg;
    uint8_t bg;
    unsigned int flags;
    int origin;
    int gl;
    uint8_t charset[2];
    int valid;
};

enum term_state {
    TERM_GROUND,
    TERM_ESC,
    TERM_ESC_INTERMEDIATE,
    TERM_CHARSET,
    TERM_HASH,
    TERM_CSI,
    TERM_CSI_IGNORE,
    TERM_OSC,
    TERM_STRING
};

struct term {
    int columns;
    int rows;
    struct term_cell *cells;         /* The screen which is shown. */
    struct term_cell *other;         /* The other screen (main or alternate). */
    int alternate;              /* Not zero while the alternate screen shows. */
    int x;
    int y;
    int pending;                /* The cursor is past the last column. */
    int top;                    /* The scroll region, both rows included. */
    int bottom;
    uint8_t default_fg;
    uint8_t default_bg;
    uint8_t fg;                 /* The pen. */
    uint8_t bg;
    unsigned int flags;         /* TERM_PEN_ bits. */
    int origin;
    int autowrap;
    int insert;
    int newline;
    int cursor_visible;
    int application_cursor;
    int bracketed_paste;
    int gl;                     /* The charset in use: 0 or 1. */
    uint8_t charset[2];         /* 'B' ascii or '0' graphics. */
    unsigned char *tabs;
    struct term_saved saved;
    const struct color_scheme *scheme;
    uint32_t last_char;
    enum term_state state;
    uint32_t code;              /* The UTF-8 character being decoded. */
    int need;
    uint32_t minimum;
    int params[TERM_PARAMS];
    int param_count;
    int param_open;
    int marker;
    int intermediate;
    int string_escape;
    int charset_slot;
    char osc[TERM_OSC_MAX];
    size_t osc_length;
    char title[TERM_TITLE_MAX];
    unsigned long title_serial;
    char reply[TERM_REPLY_MAX];
    size_t reply_length;
    struct term_row *ring;
    size_t ring_capacity;
    size_t ring_head;
    size_t ring_count;
    size_t limit;
};

/* Bits of the pen (struct term, flags). */
#define TERM_PEN_BOLD 0x01
#define TERM_PEN_DIM 0x02
#define TERM_PEN_ITALIC 0x04
#define TERM_PEN_UNDERLINE 0x08
#define TERM_PEN_REVERSE 0x10


/* A terminal of blank cells.  The size is cut to the maximum.  Returns NULL
 * when memory is short. */
struct term *
term_new(int columns, int rows);


void
term_free(struct term *term);


/* The table entries of the default colors (new cells and a reset pen).
 * Cells which are already there keep theirs. */
void
term_set_colors(struct term *term, uint8_t fg, uint8_t bg);


/* The scheme whose terminal palette and table the colors of 16, 256 and 24
 * bits are matched to; it must stay valid.  NULL is the active scheme
 * (colors_active). */
void
term_set_palette(struct term *term, const struct color_scheme *scheme);


/* The most lines of scrollback; lines beyond it are dropped, oldest first.
 * Zero keeps none. */
void
term_set_limit(struct term *term, size_t lines);


/* Interpret bytes of the program. */
void
term_feed(struct term *term, const char *data, size_t length);


/* Change the size.  The text stays where it is, the cursor is kept inside,
 * the scroll region is the whole screen, and rows which no longer fit at the
 * top of the main screen go to the scrollback.  Returns nonzero if memory is
 * short (nothing changes). */
int
term_resize(struct term *term, int columns, int rows);


/* The cell at a place (from zero), or NULL outside. */
const struct term_cell *
term_cell(const struct term *term, int column, int row);


/* The answers which the terminal has for the program, up to "size" bytes;
 * they are removed from the queue.  Returns how many. */
size_t
term_reply(struct term *term, char *out, size_t size);


/* The title which the program set with an OSC sequence (a UTF-8 string, which
 * has no control characters), "" if none. */
const char *
term_title(const struct term *term);


/* ---- The scrollback ---- */

size_t
term_scrollback_count(const struct term *term);


/* A line of the scrollback, index 0 is the oldest; NULL when there is none. */
const struct term_row *
term_scrollback_row(const struct term *term, size_t index);


void
term_scrollback_clear(struct term *term);


/* The text of cells as UTF-8, without the trailing blanks and without the
 * tails of wide characters; a character which does not fit is left out.
 * Returns the length. */
size_t
term_cells_text(const struct term_cell *cells, int count, char *out,
                size_t size);


/* ---- Characters and keys ---- */

/* The columns which a character takes: 0 (combining), 1 or 2 (wide). */
int
term_char_width(uint32_t code);


/*
 * The bytes which a terminal sends for an editor key: "name" and "mods" are
 * those of the key event (keynames.h: Left, Alt-x, Shift-Ctrl-Home, F5,
 * Keypad-Enter), "text" is the text which the key makes (UTF-8, or "").
 * "application" is not zero when the program has set the application cursor
 * keys.  Returns the number of bytes written to "out" (at most "size"), or
 * zero for a key which a terminal has no bytes for.
 */
size_t
term_key_bytes(const char *name, const char *text, int mods, int application,
               char *out, size_t size);


/* The text of a paste, with the markers for bracketed paste when "bracketed"
 * is not zero.  Returns a block from malloc (freed by the caller) and its
 * length in "length", or NULL when memory is short. */
char *
term_paste_bytes(const char *text, size_t length, int bracketed,
                 size_t *out_length);

#endif
