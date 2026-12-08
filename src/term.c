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
 * The terminal emulator.  See term.h and docs/TERMINAL-DESIGN.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "term.h"
#include "charwidth.h"

#include "colors.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PARAM_LIMIT 65535
#define TAB_WIDTH 8
#define REPLACEMENT 0xfffd

/* The DOS color of each of the eight ANSI colors. */
static const uint8_t ansi_to_dos[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

/* The characters of the DEC special graphics set, from 0x60 to 0x7e.  Only
 * characters which every font of the default list has, or which lmsb draws
 * itself, are used (docs/DISPLAY-CHARS.txt): the diamond is the card suit, the
 * control pictures are the letters H, F, C, L, N and V, and the scan lines are
 * the upper eighth block, the line and the lower eighth block. */
static const uint32_t graphics[31] = {
    0x2666, 0x2592, 'H', 'F', 'C', 'L', 0x00b0, 0x00b1,
    'N', 'V', 0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x2594,
    0x2500, 0x2500, 0x2500, 0x2581, 0x251c, 0x2524, 0x2534, 0x252c,
    0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7
};


/* ---- Characters ---- */

/* The format characters which the terminal drops too: the marks of direction
 * and of joining, the line and paragraph separators and the byte order mark. */
static int
is_format(uint32_t code)
{
    return (code >= 0x200b && code <= 0x200f) ||
        (code >= 0x2028 && code <= 0x202e) ||
        (code >= 0x2060 && code <= 0x2064) || code == 0xfeff;
}


int
term_char_width(uint32_t code)
{
    if (is_format(code) != 0) {
        return 0;
    }

    return char_width(code);
}


/* ---- Colors ---- */

static struct color_scheme builtin_scheme;
static int builtin_ready;


static const struct rgb *
palette_of(const struct term *term)
{
    if (term->palette != NULL) {
        return term->palette;
    }
    if (builtin_ready == 0) {
        colors_default(&builtin_scheme);
        builtin_ready = 1;
    }

    return builtin_scheme.palette;
}


/* The levels of the color cube of the 256 color palette of xterm, and its
 * 24 greys. */
static const uint8_t cube_levels[6] = { 0, 95, 135, 175, 215, 255 };

static const uint8_t grey_levels[24] = {
    8, 18, 28, 38, 48, 58, 68, 78, 88, 98, 108, 118, 128, 138, 148, 158,
    168, 178, 188, 198, 208, 218, 228, 238
};


/* The color of number n of the usual 256 color palette of xterm. */
static struct rgb
xterm_color(int n)
{
    struct rgb color;

    if (n < 232) {
        int index = n - 16;

        color.red = cube_levels[index / 36];
        color.green = cube_levels[(index / 6) % 6];
        color.blue = cube_levels[index % 6];

        return color;
    }
    color.red = grey_levels[n - 232];
    color.green = grey_levels[n - 232];
    color.blue = grey_levels[n - 232];

    return color;
}


/* The palette number which is nearest to a color.  The numbers of the roles
 * of the scheme are not candidates. */
static uint8_t
nearest(const struct term *term, int red, int green, int blue)
{
    const struct rgb *palette = palette_of(term);
    long best = -1;
    uint8_t found = 0;
    int i;

    for (i = 0; i < PALETTE_COUNT; i++) {
        long dr;
        long dg;
        long db;
        long distance;

        if (i >= COLORS_ROLE_BASE && i < COLORS_ROLE_BASE + 2 * ROLE_COUNT) {
            continue;
        }
        dr = red - palette[i].red;
        dg = green - palette[i].green;
        db = blue - palette[i].blue;
        distance = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (best < 0 || distance < best) {
            best = distance;
            found = conv_uchar(i);
        }
    }

    return found;
}


/* The palette number for a color of the 16 colors of a terminal. */
static uint8_t
ansi_color(int n)
{
    return conv_uchar(ansi_to_dos[n & 7] + (n >= 8 ? 8 : 0));
}


static uint8_t
indexed_color(const struct term *term, int n)
{
    struct rgb color;

    if (n < 0) {
        n = 0;
    }
    if (n > 255) {
        n = 255;
    }
    if (n < 16) {
        return ansi_color(n);
    }
    color = xterm_color(n);

    return nearest(term, color.red, color.green, color.blue);
}


/* ---- The grid ---- */

static struct cell *
at(const struct term *term, int column, int row)
{
    return term->cells + row * term->columns + column;
}


static void
blank_cell(const struct term *term, struct cell *cell)
{
    cell->ch = ' ';
    cell->fg = term->default_fg;
    cell->bg = term->bg;
    cell->attr = 0;
    screen_clear_marks(cell);
}


static void
blank_cells_plain(struct cell *cells, size_t count, uint8_t fg, uint8_t bg)
{
    size_t i;

    for (i = 0; i < count; i++) {
        cells[i].ch = ' ';
        cells[i].fg = fg;
        cells[i].bg = bg;
        cells[i].attr = 0;
        screen_clear_marks(&cells[i]);
    }
}


/* Blank the cells of a row from "from" up to but not including "to".  A wide
 * character which is cut by an end of the range is blanked whole. */
static void
blank_range(struct term *term, int row, int from, int to)
{
    int column;

    if (from < 0) {
        from = 0;
    }
    if (to > term->columns) {
        to = term->columns;
    }
    if (from >= to) {
        return;
    }
    if (from > 0 && at(term, from, row)->ch == TERM_WIDE_TAIL) {
        blank_cell(term, at(term, from - 1, row));
    }
    if (to < term->columns && at(term, to, row)->ch == TERM_WIDE_TAIL) {
        blank_cell(term, at(term, to, row));
    }
    for (column = from; column < to; column++) {
        blank_cell(term, at(term, column, row));
    }
}


static void
blank_rows(struct term *term, int from, int to)
{
    int row;

    for (row = from; row < to; row++) {
        blank_range(term, row, 0, term->columns);
    }
}


/* ---- The scrollback ---- */

static void
row_free(struct term_row *row)
{
    free(row->cells);
    row->cells = NULL;
    row->length = 0;
}


static int
cell_is_blank(const struct term *term, const struct cell *cell)
{
    return cell->ch == ' ' && cell->bg == term->default_bg && cell->attr == 0;
}


/* Keep a copy of a row of the main screen. */
static void
scrollback_push(struct term *term, const struct cell *cells)
{
    struct term_row *slot;
    int length = term->columns;

    if (term->limit == 0) {
        return;
    }
    while (length > 0 && cell_is_blank(term, &cells[length - 1]) != 0) {
        length--;
    }
    if (term->ring_count == term->limit) {
        slot = &term->ring[term->ring_head];
        row_free(slot);
        term->ring_head = (term->ring_head + 1) % term->ring_capacity;
        term->ring_count--;
    } else if (term->ring_count == term->ring_capacity) {
        size_t capacity = term->ring_capacity == 0 ? 64 :
            term->ring_capacity * 2;
        struct term_row *bigger;
        size_t i;

        if (capacity > term->limit) {
            capacity = term->limit;
        }
        bigger = calloc(capacity, sizeof *bigger);
        if (bigger == NULL) {
            return;
        }
        for (i = 0; i < term->ring_count; i++) {
            bigger[i] = term->ring[(term->ring_head + i) %
                                   term->ring_capacity];
        }
        free(term->ring);
        term->ring = bigger;
        term->ring_capacity = capacity;
        term->ring_head = 0;
    }
    slot = &term->ring[(term->ring_head + term->ring_count) %
                       term->ring_capacity];
    slot->cells = NULL;
    slot->length = 0;
    if (length > 0) {
        slot->cells = malloc(conv_size(length) * sizeof *slot->cells);
        if (slot->cells == NULL) {
            return;
        }
        memcpy(slot->cells, cells, conv_size(length) * sizeof *slot->cells);
        slot->length = length;
    }
    term->ring_count++;
}


size_t
term_scrollback_count(const struct term *term)
{
    return term->ring_count;
}


const struct term_row *
term_scrollback_row(const struct term *term, size_t index)
{
    if (index >= term->ring_count) {
        return NULL;
    }

    return &term->ring[(term->ring_head + index) % term->ring_capacity];
}


void
term_scrollback_clear(struct term *term)
{
    size_t i;

    for (i = 0; i < term->ring_count; i++) {
        row_free(&term->ring[(term->ring_head + i) % term->ring_capacity]);
    }
    term->ring_count = 0;
    term->ring_head = 0;
}


void
term_set_limit(struct term *term, size_t lines)
{
    size_t drop;

    term->limit = lines;
    if (term->ring_count <= lines) {
        return;
    }
    drop = term->ring_count - lines;
    while (drop > 0) {
        row_free(&term->ring[term->ring_head]);
        term->ring_head = (term->ring_head + 1) % term->ring_capacity;
        term->ring_count--;
        drop--;
    }
}


/* ---- Scrolling ---- */

/* Scroll the rows top..bottom up by n; the lines which leave at the top go to
 * the scrollback when "keep" is not zero. */
static void
scroll_up(struct term *term, int top, int bottom, int n, int keep)
{
    int height = bottom - top + 1;
    int row;

    if (n > height) {
        n = height;
    }
    if (n <= 0) {
        return;
    }
    if (keep != 0 && top == 0 && term->alternate == 0) {
        for (row = 0; row < n; row++) {
            scrollback_push(term, at(term, 0, row));
        }
    }
    memmove(at(term, 0, top), at(term, 0, top + n),
            conv_size(height - n) * conv_size(term->columns) *
            sizeof (struct cell));
    blank_rows(term, bottom - n + 1, bottom + 1);
}


static void
scroll_down(struct term *term, int top, int bottom, int n)
{
    int height = bottom - top + 1;

    if (n > height) {
        n = height;
    }
    if (n <= 0) {
        return;
    }
    memmove(at(term, 0, top + n), at(term, 0, top),
            conv_size(height - n) * conv_size(term->columns) *
            sizeof (struct cell));
    blank_rows(term, top, top + n);
}


static void
line_feed(struct term *term)
{
    if (term->y == term->bottom) {
        scroll_up(term, term->top, term->bottom, 1, 1);
    } else if (term->y < term->rows - 1) {
        term->y++;
    }
}


static void
reverse_index(struct term *term)
{
    if (term->y == term->top) {
        scroll_down(term, term->top, term->bottom, 1);
    } else if (term->y > 0) {
        term->y--;
    }
}


/* ---- Printing ---- */

/* The pen as the colors of a cell. */
static void
pen_cell(const struct term *term, uint32_t code, struct cell *cell)
{
    uint8_t fg = term->fg;
    uint8_t bg = term->bg;

    if ((term->flags & TERM_PEN_DIM) != 0 && fg == term->default_fg) {
        fg = TERM_DIM_COLOR;
    }
    if ((term->flags & TERM_PEN_REVERSE) != 0) {
        uint8_t swap = fg;

        fg = bg;
        bg = swap;
    }
    cell->ch = code;
    cell->fg = fg;
    cell->bg = bg;
    cell->attr = 0;
    screen_clear_marks(cell);
    if ((term->flags & TERM_PEN_BOLD) != 0) {
        cell->attr |= CELL_BOLD;
    }
    if ((term->flags & TERM_PEN_ITALIC) != 0) {
        cell->attr |= CELL_ITALIC;
    }
    if ((term->flags & TERM_PEN_UNDERLINE) != 0) {
        cell->attr |= CELL_UNDERLINE;
    }
}


static void
carriage_return(struct term *term)
{
    term->x = 0;
    term->pending = 0;
}


static void
print_char(struct term *term, uint32_t code)
{
    int width = term_char_width(code);
    struct cell *cell;

    if (width == 0) {
        return;
    }
    if (width == 2 && term->columns < 2) {
        width = 1;
    }
    if (term->pending != 0) {
        term->pending = 0;
        if (term->autowrap != 0) {
            carriage_return(term);
            line_feed(term);
        }
    }
    if (width == 2 && term->x == term->columns - 1) {
        if (term->autowrap != 0) {
            blank_range(term, term->y, term->x, term->x + 1);
            carriage_return(term);
            line_feed(term);
        } else {
            term->x = term->columns - 2;
        }
    }
    if (term->insert != 0) {
        int from = term->x;
        int count = width;

        if (from + count > term->columns) {
            count = term->columns - from;
        }
        if (count > 0) {
            memmove(at(term, from + count, term->y), at(term, from, term->y),
                    conv_size(term->columns - from - count) *
                    sizeof (struct cell));
        }
    }
    blank_range(term, term->y, term->x, term->x + width);
    cell = at(term, term->x, term->y);
    pen_cell(term, code, cell);
    if (width == 2) {
        pen_cell(term, TERM_WIDE_TAIL, at(term, term->x + 1, term->y));
    }
    term->last_char = code;
    term->x += width;
    if (term->x >= term->columns) {
        term->x = term->columns - 1;
        term->pending = term->autowrap != 0;
    }
}


/* A character of the program, with the set of characters in use. */
static void
print_decoded(struct term *term, uint32_t code)
{
    if (code >= 0x60 && code <= 0x7e &&
        term->charset[term->gl] == '0') {
        code = graphics[code - 0x60];
    }
    print_char(term, code);
}


/* ---- Cursor movement ---- */

static void
move_to(struct term *term, int row, int column)
{
    int low = term->origin != 0 ? term->top : 0;
    int high = term->origin != 0 ? term->bottom : term->rows - 1;

    if (term->origin != 0) {
        row += term->top;
    }
    term->y = row < low ? low : row > high ? high : row;
    term->x = column < 0 ? 0 : column >= term->columns ?
        term->columns - 1 : column;
    term->pending = 0;
}


static void
move_relative(struct term *term, int dx, int dy)
{
    int low = 0;
    int high = term->rows - 1;
    int y = term->y + dy;
    int x = term->x + dx;

    if (dy != 0) {
        /* The scroll region holds the cursor when it started inside. */
        if (term->y >= term->top && term->y <= term->bottom) {
            low = term->top;
            high = term->bottom;
        }
        y = y < low ? low : y > high ? high : y;
    }
    term->y = y;
    term->x = x < 0 ? 0 : x >= term->columns ? term->columns - 1 : x;
    term->pending = 0;
}


static void
tab_forward(struct term *term, int count)
{
    while (count > 0) {
        int column = term->x + 1;

        while (column < term->columns - 1 && term->tabs[column] == 0) {
            column++;
        }
        term->x = column < term->columns ? column : term->columns - 1;
        count--;
    }
    term->pending = 0;
}


static void
tab_backward(struct term *term, int count)
{
    while (count > 0) {
        int column = term->x - 1;

        while (column > 0 && term->tabs[column] == 0) {
            column--;
        }
        term->x = column > 0 ? column : 0;
        count--;
    }
    term->pending = 0;
}


static void
tabs_reset(struct term *term)
{
    int i;

    for (i = 0; i < term->columns; i++) {
        term->tabs[i] = i % TAB_WIDTH == 0 && i > 0;
    }
}


/* ---- Modes, the pen and the saved cursor ---- */

static void
pen_reset(struct term *term)
{
    term->fg = term->default_fg;
    term->bg = term->default_bg;
    term->flags = 0;
}


static void
save_cursor(struct term *term)
{
    struct term_saved *saved = &term->saved;

    saved->x = term->x;
    saved->y = term->y;
    saved->pending = term->pending;
    saved->fg = term->fg;
    saved->bg = term->bg;
    saved->flags = term->flags;
    saved->origin = term->origin;
    saved->gl = term->gl;
    saved->charset[0] = term->charset[0];
    saved->charset[1] = term->charset[1];
    saved->valid = 1;
}


static void
restore_cursor(struct term *term)
{
    struct term_saved *saved = &term->saved;

    if (saved->valid == 0) {
        term->x = 0;
        term->y = 0;
        term->pending = 0;
        pen_reset(term);
        term->origin = 0;
        term->gl = 0;
        term->charset[0] = 'B';
        term->charset[1] = 'B';

        return;
    }
    term->x = saved->x < term->columns ? saved->x : term->columns - 1;
    term->y = saved->y < term->rows ? saved->y : term->rows - 1;
    term->pending = saved->pending;
    term->fg = saved->fg;
    term->bg = saved->bg;
    term->flags = saved->flags;
    term->origin = saved->origin;
    term->gl = saved->gl;
    term->charset[0] = saved->charset[0];
    term->charset[1] = saved->charset[1];
}


static void
switch_screen(struct term *term, int alternate, int clear)
{
    struct cell *swap;

    if (term->alternate == alternate) {
        return;
    }
    swap = term->cells;
    term->cells = term->other;
    term->other = swap;
    term->alternate = alternate;
    if (clear != 0) {
        blank_rows(term, 0, term->rows);
    }
}


static void
soft_reset(struct term *term)
{
    pen_reset(term);
    term->origin = 0;
    term->autowrap = 1;
    term->insert = 0;
    term->newline = 0;
    term->cursor_visible = 1;
    term->application_cursor = 0;
    term->bracketed_paste = 0;
    term->gl = 0;
    term->charset[0] = 'B';
    term->charset[1] = 'B';
    term->top = 0;
    term->bottom = term->rows - 1;
    term->saved.valid = 0;
}


static void
full_reset(struct term *term)
{
    soft_reset(term);
    if (term->alternate != 0) {
        switch_screen(term, 0, 0);
    }
    term->bg = term->default_bg;
    blank_rows(term, 0, term->rows);
    blank_cells_plain(term->other,
                      conv_size(term->rows) * conv_size(term->columns),
                      term->default_fg, term->default_bg);
    tabs_reset(term);
    term->x = 0;
    term->y = 0;
    term->pending = 0;
    term->title[0] = '\0';
    term->title_serial++;
    term->last_char = ' ';
}


static void
set_mode(struct term *term, int private, int mode, int on)
{
    if (private == 0) {
        if (mode == 4) {
            term->insert = on;
        } else if (mode == 20) {
            term->newline = on;
        }

        return;
    }
    switch (mode) {
    case 1:
        term->application_cursor = on;
        break;
    case 6:
        term->origin = on;
        move_to(term, 0, 0);
        break;
    case 7:
        term->autowrap = on;
        break;
    case 25:
        term->cursor_visible = on;
        break;
    case 47:
        switch_screen(term, on, 0);
        break;
    case 1047:
        switch_screen(term, on, on);
        break;
    case 1048:
        if (on != 0) {
            save_cursor(term);
        } else {
            restore_cursor(term);
        }
        break;
    case 1049:
        if (on != 0) {
            save_cursor(term);
            switch_screen(term, 1, 1);
        } else {
            switch_screen(term, 0, 0);
            restore_cursor(term);
        }
        break;
    case 2004:
        term->bracketed_paste = on;
        break;
    default:
        break;
    }
}


/* ---- Replies ---- */

static void
reply_text(struct term *term, const char *text)
{
    size_t length = strlen(text);

    if (term->reply_length + length > sizeof term->reply) {
        return;
    }
    memcpy(term->reply + term->reply_length, text, length);
    term->reply_length += length;
}


size_t
term_reply(struct term *term, char *out, size_t size)
{
    size_t count = term->reply_length < size ? term->reply_length : size;

    memcpy(out, term->reply, count);
    memmove(term->reply, term->reply + count, term->reply_length - count);
    term->reply_length -= count;

    return count;
}


/* ---- Control sequences ---- */

/* Parameter i, or "fallback" if it is missing or zero. */
static int
param(const struct term *term, int i, int fallback)
{
    if (i >= term->param_count || term->params[i] == 0) {
        return fallback;
    }

    return term->params[i];
}


/* Parameter i, or zero if it is missing. */
static int
param_raw(const struct term *term, int i)
{
    return i < term->param_count ? term->params[i] : 0;
}


static void
erase_display(struct term *term, int kind)
{
    if (kind == 0) {
        blank_range(term, term->y, term->x, term->columns);
        blank_rows(term, term->y + 1, term->rows);
    } else if (kind == 1) {
        blank_rows(term, 0, term->y);
        blank_range(term, term->y, 0, term->x + 1);
    } else if (kind == 2) {
        blank_rows(term, 0, term->rows);
    } else if (kind == 3) {
        term_scrollback_clear(term);
    }
}


static void
erase_line(struct term *term, int kind)
{
    if (kind == 0) {
        blank_range(term, term->y, term->x, term->columns);
    } else if (kind == 1) {
        blank_range(term, term->y, 0, term->x + 1);
    } else if (kind == 2) {
        blank_range(term, term->y, 0, term->columns);
    }
}


static void
insert_lines(struct term *term, int n)
{
    if (term->y < term->top || term->y > term->bottom) {
        return;
    }
    scroll_down(term, term->y, term->bottom, n);
    carriage_return(term);
}


static void
delete_lines(struct term *term, int n)
{
    if (term->y < term->top || term->y > term->bottom) {
        return;
    }
    scroll_up(term, term->y, term->bottom, n, 0);
    carriage_return(term);
}


static void
insert_chars(struct term *term, int n)
{
    int room = term->columns - term->x;
    int split;

    if (n > room) {
        n = room;
    }
    if (n <= 0) {
        return;
    }
    if (term->x > 0 && at(term, term->x, term->y)->ch == TERM_WIDE_TAIL) {
        blank_cell(term, at(term, term->x - 1, term->y));
    }
    split = room - n > 0 &&
        at(term, term->columns - n, term->y)->ch == TERM_WIDE_TAIL;
    memmove(at(term, term->x + n, term->y), at(term, term->x, term->y),
            conv_size(room - n) * sizeof (struct cell));
    blank_range(term, term->y, term->x, term->x + n);
    if (split != 0) {
        blank_cell(term, at(term, term->columns - 1, term->y));
    }
    term->pending = 0;
}


static void
delete_chars(struct term *term, int n)
{
    int room = term->columns - term->x;

    if (n > room) {
        n = room;
    }
    if (n <= 0) {
        return;
    }
    blank_range(term, term->y, term->x, term->x + 1);
    blank_range(term, term->y, term->x + n - 1, term->x + n);
    memmove(at(term, term->x, term->y), at(term, term->x + n, term->y),
            conv_size(room - n) * sizeof (struct cell));
    {
        int column;

        for (column = term->columns - n; column < term->columns; column++) {
            blank_cell(term, at(term, column, term->y));
        }
    }
    if (at(term, term->x, term->y)->ch == TERM_WIDE_TAIL) {
        blank_cell(term, at(term, term->x, term->y));
    }
    term->pending = 0;
}


static void
erase_chars(struct term *term, int n)
{
    blank_range(term, term->y, term->x, term->x + n);
}


/* The color of SGR 38 or 48 with its arguments: "5;n" or "2;r;g;b".  Returns
 * the number of parameters used after the first. */
static int
extended_color(const struct term *term, int i, uint8_t *color)
{
    int kind = param_raw(term, i + 1);

    if (kind == 5) {
        *color = indexed_color(term, param_raw(term, i + 2));

        return 2;
    }
    if (kind == 2) {
        *color = nearest(term, param_raw(term, i + 2) & 255,
                         param_raw(term, i + 3) & 255,
                         param_raw(term, i + 4) & 255);

        return 4;
    }

    return 1;
}


static void
sgr(struct term *term)
{
    int i;

    if (term->param_count == 0) {
        pen_reset(term);

        return;
    }
    for (i = 0; i < term->param_count; i++) {
        int value = term->params[i];

        if (value == 0) {
            pen_reset(term);
        } else if (value == 1) {
            term->flags |= TERM_PEN_BOLD;
        } else if (value == 2) {
            term->flags |= TERM_PEN_DIM;
        } else if (value == 3) {
            term->flags |= TERM_PEN_ITALIC;
        } else if (value == 4 || value == 21) {
            term->flags |= TERM_PEN_UNDERLINE;
        } else if (value == 7) {
            term->flags |= TERM_PEN_REVERSE;
        } else if (value == 22) {
            term->flags &= ~conv_uint(TERM_PEN_BOLD | TERM_PEN_DIM);
        } else if (value == 23) {
            term->flags &= ~conv_uint(TERM_PEN_ITALIC);
        } else if (value == 24) {
            term->flags &= ~conv_uint(TERM_PEN_UNDERLINE);
        } else if (value == 27) {
            term->flags &= ~conv_uint(TERM_PEN_REVERSE);
        } else if (value >= 30 && value <= 37) {
            term->fg = ansi_color(value - 30);
        } else if (value == 38) {
            i += extended_color(term, i, &term->fg);
        } else if (value == 39) {
            term->fg = term->default_fg;
        } else if (value >= 40 && value <= 47) {
            term->bg = ansi_color(value - 40);
        } else if (value == 48) {
            i += extended_color(term, i, &term->bg);
        } else if (value == 49) {
            term->bg = term->default_bg;
        } else if (value >= 90 && value <= 97) {
            term->fg = ansi_color(value - 90 + 8);
        } else if (value >= 100 && value <= 107) {
            term->bg = ansi_color(value - 100 + 8);
        }
    }
}


static void
set_modes(struct term *term, int on)
{
    int i;

    for (i = 0; i < term->param_count; i++) {
        set_mode(term, term->marker == '?', term->params[i], on);
    }
}


static void
report_status(struct term *term)
{
    char text[48];
    int kind = param_raw(term, 0);

    if (kind == 5 && term->marker == 0) {
        reply_text(term, "\033[0n");
    } else if (kind == 6) {
        int row = term->y + 1 - (term->origin != 0 ? term->top : 0);

        snprintf(text, sizeof text, "\033[%s%d;%dR",
                 term->marker == '?' ? "?" : "", row, term->x + 1);
        reply_text(term, text);
    }
}


static void
set_region(struct term *term)
{
    int top = param(term, 0, 1);
    int bottom = param(term, 1, term->rows);

    if (bottom > term->rows) {
        bottom = term->rows;
    }
    if (top >= bottom) {
        return;
    }
    term->top = top - 1;
    term->bottom = bottom - 1;
    move_to(term, 0, 0);
}


static void
repeat_char(struct term *term, int n)
{
    if (n > TERM_MAX_COLUMNS * TERM_MAX_ROWS) {
        n = TERM_MAX_COLUMNS * TERM_MAX_ROWS;
    }
    while (n > 0) {
        print_char(term, term->last_char);
        n--;
    }
}


static void
csi_dispatch(struct term *term, int final)
{
    int marker = term->marker;

    if (term->intermediate != 0) {
        if (term->intermediate == '!' && final == 'p') {
            soft_reset(term);
        }

        return;
    }
    if (marker != 0 && marker != '?') {
        if (marker == '>' && final == 'c') {
            reply_text(term, "\033[>0;0;0c");
        }

        return;
    }
    if (marker == '?') {
        switch (final) {
        case 'h':
            set_modes(term, 1);
            break;
        case 'l':
            set_modes(term, 0);
            break;
        case 'n':
            report_status(term);
            break;
        default:
            break;
        }

        return;
    }
    switch (final) {
    case '@':
        insert_chars(term, param(term, 0, 1));
        break;
    case 'A':
        move_relative(term, 0, -param(term, 0, 1));
        break;
    case 'B':
    case 'e':
        move_relative(term, 0, param(term, 0, 1));
        break;
    case 'C':
    case 'a':
        move_relative(term, param(term, 0, 1), 0);
        break;
    case 'D':
        move_relative(term, -param(term, 0, 1), 0);
        break;
    case 'E':
        move_relative(term, 0, param(term, 0, 1));
        term->x = 0;
        break;
    case 'F':
        move_relative(term, 0, -param(term, 0, 1));
        term->x = 0;
        break;
    case 'G':
    case '`':
        move_to(term, term->origin != 0 ? term->y - term->top : term->y,
                param(term, 0, 1) - 1);
        break;
    case 'H':
    case 'f':
        move_to(term, param(term, 0, 1) - 1, param(term, 1, 1) - 1);
        break;
    case 'I':
        tab_forward(term, param(term, 0, 1));
        break;
    case 'J':
        erase_display(term, param_raw(term, 0));
        break;
    case 'K':
        erase_line(term, param_raw(term, 0));
        break;
    case 'L':
        insert_lines(term, param(term, 0, 1));
        break;
    case 'M':
        delete_lines(term, param(term, 0, 1));
        break;
    case 'P':
        delete_chars(term, param(term, 0, 1));
        break;
    case 'S':
        scroll_up(term, term->top, term->bottom, param(term, 0, 1), 1);
        break;
    case 'T':
        scroll_down(term, term->top, term->bottom, param(term, 0, 1));
        break;
    case 'X':
        erase_chars(term, param(term, 0, 1));
        break;
    case 'Z':
        tab_backward(term, param(term, 0, 1));
        break;
    case 'b':
        repeat_char(term, param(term, 0, 1));
        break;
    case 'c':
        if (param_raw(term, 0) == 0) {
            reply_text(term, "\033[?1;2c");
        }
        break;
    case 'd':
        move_to(term, param(term, 0, 1) - 1, term->x);
        break;
    case 'g':
        if (param_raw(term, 0) == 0) {
            term->tabs[term->x] = 0;
        } else if (param_raw(term, 0) == 3) {
            memset(term->tabs, 0, conv_size(term->columns));
        }
        break;
    case 'h':
        set_modes(term, 1);
        break;
    case 'l':
        set_modes(term, 0);
        break;
    case 'm':
        sgr(term);
        break;
    case 'n':
        report_status(term);
        break;
    case 'r':
        set_region(term);
        break;
    case 's':
        save_cursor(term);
        break;
    case 'u':
        restore_cursor(term);
        break;
    default:
        break;
    }
}


/* ---- The parser ---- */

static void
csi_start(struct term *term)
{
    term->state = TERM_CSI;
    term->param_count = 0;
    term->param_open = 0;
    term->marker = 0;
    term->intermediate = 0;
    memset(term->params, 0, sizeof term->params);
}


static void
osc_dispatch(struct term *term)
{
    const char *text = term->osc;
    int kind = 0;
    size_t used = 0;
    size_t i;

    term->osc[term->osc_length] = '\0';
    while (text[used] >= '0' && text[used] <= '9' && kind < 1000) {
        kind = kind * 10 + (text[used] - '0');
        used++;
    }
    if (text[used] != ';' || (kind != 0 && kind != 2)) {
        return;
    }
    used++;
    for (i = 0; text[used + i] != '\0' && i + 1 < sizeof term->title; i++) {
        unsigned char c = conv_uchar(text[used + i]);

        term->title[i] = c < 0x20 || c == 0x7f ? '?' : conv_char(c);
    }
    term->title[i] = '\0';
    term->title_serial++;
}


static void
execute(struct term *term, unsigned char c)
{
    switch (c) {
    case 0x08:
        if (term->x > 0) {
            term->x--;
        }
        term->pending = 0;
        break;
    case 0x09:
        tab_forward(term, 1);
        break;
    case 0x0a:
    case 0x0b:
    case 0x0c:
        line_feed(term);
        if (term->newline != 0) {
            carriage_return(term);
        }
        break;
    case 0x0d:
        carriage_return(term);
        break;
    case 0x0e:
        term->gl = 1;
        break;
    case 0x0f:
        term->gl = 0;
        break;
    default:
        break;
    }
}


static void
esc_dispatch(struct term *term, unsigned char c)
{
    term->state = TERM_GROUND;
    switch (c) {
    case '7':
        save_cursor(term);
        break;
    case '8':
        restore_cursor(term);
        break;
    case 'D':
        line_feed(term);
        break;
    case 'E':
        line_feed(term);
        carriage_return(term);
        break;
    case 'M':
        reverse_index(term);
        break;
    case 'H':
        term->tabs[term->x] = 1;
        break;
    case 'c':
        full_reset(term);
        break;
    default:
        break;
    }
}


/* A byte in the ground state, which includes UTF-8 decoding.  Returns nonzero
 * if the byte must be looked at again in the (new) state. */
static int
ground_byte(struct term *term, unsigned char c)
{
    if (term->need > 0) {
        if ((c & 0xc0) == 0x80) {
            term->code = (term->code << 6) | (c & 0x3f);
            term->need--;
            if (term->need == 0) {
                uint32_t code = term->code;

                if (code < term->minimum || code > 0x10ffff ||
                    (code >= 0xd800 && code <= 0xdfff)) {
                    code = REPLACEMENT;
                }
                print_decoded(term, code);
            }

            return 0;
        }
        term->need = 0;
        print_decoded(term, REPLACEMENT);
    }
    if (c < 0x20) {
        if (c == 0x1b) {
            term->state = TERM_ESC;
        } else {
            execute(term, c);
        }
    } else if (c < 0x7f) {
        print_decoded(term, c);
    } else if (c == 0x7f) {
        return 0;
    } else if (c >= 0xc2 && c <= 0xdf) {
        term->code = c & 0x1f;
        term->need = 1;
        term->minimum = 0x80;
    } else if (c >= 0xe0 && c <= 0xef) {
        term->code = c & 0x0f;
        term->need = 2;
        term->minimum = 0x800;
    } else if (c >= 0xf0 && c <= 0xf4) {
        term->code = c & 0x07;
        term->need = 3;
        term->minimum = 0x10000;
    } else {
        print_decoded(term, REPLACEMENT);
    }

    return 0;
}


static void
feed_byte(struct term *term, unsigned char c)
{
    for (;;) {
        /* A byte which cancels a sequence, in every state but the ground. */
        if (term->state != TERM_GROUND && (c == 0x18 || c == 0x1a)) {
            term->state = TERM_GROUND;

            return;
        }
        switch (term->state) {
        case TERM_GROUND:
            if (ground_byte(term, c) == 0) {
                return;
            }
            break;
        case TERM_ESC:
            if (c < 0x20) {
                if (c == 0x1b) {
                    return;
                }
                execute(term, c);

                return;
            }
            if (c >= 0x80) {
                term->state = TERM_GROUND;
                break;
            }
            if (c == '[') {
                csi_start(term);
            } else if (c == ']') {
                term->state = TERM_OSC;
                term->osc_length = 0;
                term->string_escape = 0;
            } else if (c == 'P' || c == 'X' || c == '^' || c == '_') {
                term->state = TERM_STRING;
                term->string_escape = 0;
            } else if (c == '(' || c == ')' || c == '*' || c == '+') {
                term->state = TERM_CHARSET;
                term->charset_slot = c == '(' ? 0 : c == ')' ? 1 : 2;
            } else if (c == '#') {
                term->state = TERM_HASH;
            } else if (c >= 0x20 && c <= 0x2f) {
                term->state = TERM_ESC_INTERMEDIATE;
            } else if (c == 0x7f) {
                return;
            } else {
                esc_dispatch(term, c);
            }

            return;
        case TERM_ESC_INTERMEDIATE:
            if (c < 0x20) {
                execute(term, c);

                return;
            }
            if (c >= 0x30 && c <= 0x7e) {
                term->state = TERM_GROUND;
            } else if (c >= 0x80) {
                term->state = TERM_GROUND;
                break;
            }

            return;
        case TERM_CHARSET:
            if (c < 0x20) {
                if (c == 0x1b) {
                    term->state = TERM_ESC;
                } else {
                    execute(term, c);
                }

                return;
            }
            if (c >= 0x80) {
                term->state = TERM_GROUND;
                break;
            }
            if (c >= 0x30 && c <= 0x7e) {
                if (term->charset_slot < 2) {
                    term->charset[term->charset_slot] =
                        c == '0' ? '0' : 'B';
                }
                term->state = TERM_GROUND;
            }

            return;
        case TERM_HASH:
            if (c < 0x20) {
                if (c == 0x1b) {
                    term->state = TERM_ESC;
                } else {
                    execute(term, c);
                }

                return;
            }
            if (c >= 0x80) {
                term->state = TERM_GROUND;
                break;
            }
            if (c == '8') {
                int row;

                for (row = 0; row < term->rows; row++) {
                    int column;

                    for (column = 0; column < term->columns; column++) {
                        pen_cell(term, 'E', at(term, column, row));
                    }
                }
            }
            if (c >= 0x30 && c <= 0x7e) {
                term->state = TERM_GROUND;
            }

            return;
        case TERM_CSI:
        case TERM_CSI_IGNORE:
            if (c < 0x20) {
                if (c == 0x1b) {
                    term->state = TERM_ESC;
                } else {
                    execute(term, c);
                }

                return;
            }
            if (c >= 0x80) {
                term->state = TERM_GROUND;
                break;
            }
            if (c == 0x7f) {
                return;
            }
            if (term->state == TERM_CSI_IGNORE) {
                if (c >= 0x40 && c <= 0x7e) {
                    term->state = TERM_GROUND;
                }

                return;
            }
            if (c >= '0' && c <= '9') {
                if (term->intermediate != 0) {
                    term->state = TERM_CSI_IGNORE;

                    return;
                }
                if (term->param_count < TERM_PARAMS) {
                    int value = term->params[term->param_count];

                    value = value * 10 + (c - '0');
                    term->params[term->param_count] =
                        value > PARAM_LIMIT ? PARAM_LIMIT : value;
                }
                term->param_open = 1;
            } else if (c == ';' || c == ':') {
                if (term->intermediate != 0) {
                    term->state = TERM_CSI_IGNORE;

                    return;
                }
                if (term->param_count < TERM_PARAMS) {
                    term->param_count++;
                }
                term->param_open = 1;
            } else if (c >= 0x3c && c <= 0x3f) {
                if (term->param_count > 0 || term->param_open != 0 ||
                    term->marker != 0 || term->intermediate != 0) {
                    term->state = TERM_CSI_IGNORE;

                    return;
                }
                term->marker = c;
            } else if (c >= 0x20 && c <= 0x2f) {
                if (term->intermediate == 0) {
                    term->intermediate = c;
                }
            } else {
                if (term->param_open != 0 &&
                    term->param_count < TERM_PARAMS) {
                    term->param_count++;
                }
                term->param_open = 0;
                term->state = TERM_GROUND;
                csi_dispatch(term, c);
            }

            return;
        case TERM_OSC:
            if (term->string_escape != 0) {
                term->string_escape = 0;
                if (c == '\\') {
                    osc_dispatch(term);
                    term->state = TERM_GROUND;

                    return;
                }
                term->state = TERM_ESC;
                break;
            }
            if (c == 0x07) {
                osc_dispatch(term);
                term->state = TERM_GROUND;
            } else if (c == 0x1b) {
                term->string_escape = 1;
            } else if (c >= 0x20 && term->osc_length + 1 < sizeof term->osc) {
                term->osc[term->osc_length] = conv_char(c);
                term->osc_length++;
            }

            return;
        case TERM_STRING:
            if (term->string_escape != 0) {
                term->string_escape = 0;
                if (c == '\\') {
                    term->state = TERM_GROUND;

                    return;
                }
                term->state = TERM_ESC;
                break;
            }
            if (c == 0x1b) {
                term->string_escape = 1;
            } else if (c == 0x07) {
                term->state = TERM_GROUND;
            }

            return;
        default:
            break;
        }
    }
}


void
term_feed(struct term *term, const char *data, size_t length)
{
    size_t i;

    for (i = 0; i < length; i++) {
        feed_byte(term, conv_uchar(data[i]));
    }
}


/* ---- Making, resizing, reading ---- */

static int
clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}


struct term *
term_new(int columns, int rows)
{
    struct term *term = calloc(1, sizeof *term);
    size_t count;

    if (term == NULL) {
        return NULL;
    }
    columns = clamp(columns, 1, TERM_MAX_COLUMNS);
    rows = clamp(rows, 1, TERM_MAX_ROWS);
    count = conv_size(columns) * conv_size(rows);
    term->cells = malloc(count * sizeof *term->cells);
    term->other = malloc(count * sizeof *term->other);
    term->tabs = malloc(conv_size(columns));
    if (term->cells == NULL || term->other == NULL || term->tabs == NULL) {
        free(term->cells);
        free(term->other);
        free(term->tabs);
        free(term);

        return NULL;
    }
    term->columns = columns;
    term->rows = rows;
    term->default_fg = DEFAULT_FG;
    term->default_bg = DEFAULT_BG;
    term->limit = TERM_SCROLLBACK_DEFAULT;
    soft_reset(term);
    blank_cells_plain(term->cells, count, term->default_fg,
                      term->default_bg);
    blank_cells_plain(term->other, count, term->default_fg,
                      term->default_bg);
    tabs_reset(term);
    term->last_char = ' ';

    return term;
}


void
term_free(struct term *term)
{
    if (term == NULL) {
        return;
    }
    term_scrollback_clear(term);
    free(term->ring);
    free(term->cells);
    free(term->other);
    free(term->tabs);
    free(term);
}


void
term_set_colors(struct term *term, uint8_t fg, uint8_t bg)
{
    size_t count = conv_size(term->columns) * conv_size(term->rows);
    size_t i;

    /* The cells which have the old default colors take the new ones. */
    for (i = 0; i < count; i++) {
        if (term->cells[i].fg == term->default_fg &&
            term->cells[i].bg == term->default_bg) {
            term->cells[i].fg = fg;
            term->cells[i].bg = bg;
        }
        if (term->other[i].fg == term->default_fg &&
            term->other[i].bg == term->default_bg) {
            term->other[i].fg = fg;
            term->other[i].bg = bg;
        }
    }
    if (term->fg == term->default_fg) {
        term->fg = fg;
    }
    if (term->bg == term->default_bg) {
        term->bg = bg;
    }
    term->default_fg = fg;
    term->default_bg = bg;
}


void
term_set_palette(struct term *term, const struct rgb *palette)
{
    term->palette = palette;
}


/* Copy the rows of a screen into a new one of another size.  "skip" rows at
 * the top are not copied. */
static void
copy_screen(const struct term *term, const struct cell *from,
            struct cell *to, int columns, int rows, int skip)
{
    int row;
    int width = term->columns < columns ? term->columns : columns;

    blank_cells_plain(to, conv_size(columns) * conv_size(rows),
                      term->default_fg,
                      term->default_bg);
    for (row = 0; row < rows && row + skip < term->rows; row++) {
        struct cell *line = to + row * columns;

        memcpy(line, from + (row + skip) * term->columns,
               conv_size(width) * sizeof *line);
        if (width < term->columns && width > 0 &&
            from[(row + skip) * term->columns + width].ch ==
            TERM_WIDE_TAIL) {
            line[width - 1].ch = ' ';
        }
    }
}


int
term_resize(struct term *term, int columns, int rows)
{
    struct cell *cells;
    struct cell *other;
    unsigned char *tabs;
    size_t count;
    int skip = 0;
    int i;

    columns = clamp(columns, 1, TERM_MAX_COLUMNS);
    rows = clamp(rows, 1, TERM_MAX_ROWS);
    if (columns == term->columns && rows == term->rows) {
        return 0;
    }
    count = conv_size(columns) * conv_size(rows);
    cells = malloc(count * sizeof *cells);
    other = malloc(count * sizeof *other);
    tabs = malloc(conv_size(columns));
    if (cells == NULL || other == NULL || tabs == NULL) {
        free(cells);
        free(other);
        free(tabs);

        return 1;
    }
    if (term->y >= rows) {
        skip = term->y - (rows - 1);
    }
    if (term->alternate == 0) {
        for (i = 0; i < skip; i++) {
            scrollback_push(term, at(term, 0, i));
        }
    }
    copy_screen(term, term->cells, cells, columns, rows, skip);
    copy_screen(term, term->other, other, columns, rows, 0);
    for (i = 0; i < columns; i++) {
        tabs[i] = i < term->columns ? term->tabs[i] :
            (i % TAB_WIDTH == 0 && i > 0);
    }
    free(term->cells);
    free(term->other);
    free(term->tabs);
    term->cells = cells;
    term->other = other;
    term->tabs = tabs;
    term->columns = columns;
    term->rows = rows;
    term->y -= skip;
    term->x = clamp(term->x, 0, columns - 1);
    term->y = clamp(term->y, 0, rows - 1);
    term->pending = 0;
    term->top = 0;
    term->bottom = rows - 1;
    term->saved.x = clamp(term->saved.x, 0, columns - 1);
    term->saved.y = clamp(term->saved.y, 0, rows - 1);

    return 0;
}


const struct cell *
term_cell(const struct term *term, int column, int row)
{
    if (column < 0 || column >= term->columns || row < 0 ||
        row >= term->rows) {
        return NULL;
    }

    return at(term, column, row);
}


const char *
term_title(const struct term *term)
{
    return term->title;
}


/* Write a character as UTF-8; returns the number of bytes. */
static size_t
put_utf8(uint32_t code, char *out)
{
    if (code < 0x80) {
        out[0] = conv_char(code);

        return 1;
    }
    if (code < 0x800) {
        out[0] = conv_char(0xc0 | (code >> 6));
        out[1] = conv_char(0x80 | (code & 0x3f));

        return 2;
    }
    if (code < 0x10000) {
        out[0] = conv_char(0xe0 | (code >> 12));
        out[1] = conv_char(0x80 | ((code >> 6) & 0x3f));
        out[2] = conv_char(0x80 | (code & 0x3f));

        return 3;
    }
    out[0] = conv_char(0xf0 | (code >> 18));
    out[1] = conv_char(0x80 | ((code >> 12) & 0x3f));
    out[2] = conv_char(0x80 | ((code >> 6) & 0x3f));
    out[3] = conv_char(0x80 | (code & 0x3f));

    return 4;
}


size_t
term_cells_text(const struct cell *cells, int count, char *out, size_t size)
{
    size_t length = 0;
    size_t kept = 0;
    int i;

    for (i = 0; i < count; i++) {
        char bytes[4];
        size_t n;
        uint32_t code;

        if (cells[i].ch == TERM_WIDE_TAIL) {
            continue;
        }
        code = cells[i].ch < 0x20 ? ' ' : cells[i].ch;
        n = put_utf8(code, bytes);
        if (length + n + 1 > size) {
            break;
        }
        memcpy(out + length, bytes, n);
        length += n;
        if (code != ' ') {
            kept = length;
        }
    }
    if (size > 0) {
        out[kept] = '\0';
    }

    return kept;
}
