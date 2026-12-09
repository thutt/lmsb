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

#include "screen.h"
#include "charwidth.h"
#include "conv.h"

#include <stdlib.h>

#define BLANK 0x20
#define REPLACEMENT 0xfffd


struct screen *
screen_new(int columns, int rows)
{
    struct screen *screen = malloc(sizeof *screen);

    if (screen == NULL) {
        return NULL;
    }
    screen->columns = 0;
    screen->rows = 0;
    screen->cells = NULL;
    screen->controls = NULL;
    screen->control_count = 0;
    screen->control_capacity = 0;
    screen->grid_table = NULL;
    if (screen_resize(screen, columns, rows) != 0) {
        free(screen);

        return NULL;
    }

    return screen;
}


void
screen_free(struct screen *screen)
{
    if (screen != NULL) {
        free(screen->cells);
        free(screen->controls);
        free(screen);
    }
}


void
screen_controls_clear(struct screen *screen)
{
    screen->control_count = 0;
    screen->grid_table = NULL;
}


int
screen_control_add(struct screen *screen, const struct screen_control *control)
{
    if (screen->control_count == screen->control_capacity) {
        int capacity = screen->control_capacity == 0 ? 32 :
                       2 * screen->control_capacity;
        struct screen_control *grown = realloc(screen->controls,
            sizeof *grown * conv_size(capacity));

        if (grown == NULL) {
            return 1;
        }
        screen->controls = grown;
        screen->control_capacity = capacity;
    }
    screen->controls[screen->control_count] = *control;
    screen->control_count++;

    return 0;
}


int
screen_resize(struct screen *screen, int columns, int rows)
{
    struct cell *cells;
    int column;
    int row;

    if (columns < 1 || rows < 1) {
        return -1;
    }
    cells = malloc(sizeof *cells * conv_size(columns) * conv_size(rows));
    if (cells == NULL) {
        return -1;
    }

    for (row = 0; row < rows; row++) {
        for (column = 0; column < columns; column++) {
            struct cell *new_cell = &cells[row * columns + column];
            const struct cell *old_cell = screen_cell(screen, column, row);

            if (old_cell != NULL) {
                *new_cell = *old_cell;
            } else {
                new_cell->ch = BLANK;
                new_cell->fg = DEFAULT_FG;
                new_cell->bg = DEFAULT_BG;
                new_cell->attr = 0;
                screen_clear_marks(new_cell);
            }
        }
    }

    free(screen->cells);
    screen->cells = cells;
    screen->columns = columns;
    screen->rows = rows;

    return 0;
}


void
screen_clear_marks(struct cell *cell)
{
    int i;

    for (i = 0; i < SCREEN_MARKS; i++) {
        cell->mark[i] = 0;
    }
}


struct cell *
screen_cell(const struct screen *screen, int column, int row)
{
    if (screen->cells == NULL || column < 0 || row < 0 ||
        column >= screen->columns || row >= screen->rows) {
        return NULL;
    }

    return &screen->cells[row * screen->columns + column];
}


void
screen_put_styled(struct screen *screen, int column, int row, uint32_t ch,
                  uint8_t fg, uint8_t bg, uint8_t attr)
{
    struct cell *cell = screen_cell(screen, column, row);

    if (cell != NULL) {
        cell->ch = ch;
        cell->fg = fg;
        cell->bg = bg;
        cell->attr = attr;
        screen_clear_marks(cell);
    }
}


void
screen_put(struct screen *screen, int column, int row, uint32_t ch,
           uint8_t fg, uint8_t bg)
{
    screen_put_styled(screen, column, row, ch, fg, bg, 0);
}


void
screen_fill_styled(struct screen *screen, int column, int row, int width,
                   int height, uint32_t ch, uint8_t fg, uint8_t bg,
                   uint8_t attr)
{
    int x;
    int y;

    for (y = row; y < row + height; y++) {
        for (x = column; x < column + width; x++) {
            screen_put_styled(screen, x, y, ch, fg, bg, attr);
        }
    }
}


void
screen_fill(struct screen *screen, int column, int row, int width, int height,
            uint32_t ch, uint8_t fg, uint8_t bg)
{
    int x;
    int y;

    for (y = row; y < row + height; y++) {
        for (x = column; x < column + width; x++) {
            screen_put(screen, x, y, ch, fg, bg);
        }
    }
}


int
screen_put_char(struct screen *screen, int column, int row, uint32_t ch,
                uint8_t fg, uint8_t bg, uint8_t attr)
{
    screen_put_styled(screen, column, row, ch, fg, bg, attr);
    if (char_width(ch) != 2) {
        return 1;
    }
    screen_put_styled(screen, column + 1, row, ch | SCREEN_TAIL, fg, bg,
                      attr);

    return 2;
}


/* Put the mark in the first free place of a cell; none is left, it is not
 * shown. */
static void
add_to_cell(struct cell *cell, uint32_t mark)
{
    int i;

    for (i = 0; i < SCREEN_MARKS; i++) {
        if (cell->mark[i] == 0) {
            cell->mark[i] = mark;

            return;
        }
    }
}


void
screen_add_mark(struct screen *screen, int column, int row, uint32_t mark)
{
    struct cell *cell = screen_cell(screen, column, row);
    struct cell *next = screen_cell(screen, column + 1, row);

    if (cell == NULL) {
        return;
    }
    add_to_cell(cell, mark);
    if (next != NULL && next->ch == (cell->ch | SCREEN_TAIL)) {
        add_to_cell(next, mark);
    }
}


/* Whether the code of a cell is the second half of a wide character. */
static int
is_tail(uint32_t ch)
{
    return (ch & SCREEN_TAIL) != 0;
}


void
screen_repair_wide(struct screen *screen)
{
    int column;
    int row;

    for (row = 0; row < screen->rows; row++) {
        for (column = 0; column < screen->columns; column++) {
            struct cell *cell = screen_cell(screen, column, row);
            const struct cell *other;
            int whole = 1;

            if (cell == NULL) {
                continue;
            }
            if (is_tail(cell->ch) != 0) {
                other = screen_cell(screen, column - 1, row);
                whole = other != NULL &&
                    (other->ch | SCREEN_TAIL) == cell->ch &&
                    is_tail(other->ch) == 0;
            } else if (char_width(cell->ch) == 2) {
                other = screen_cell(screen, column + 1, row);
                whole = other != NULL &&
                    other->ch == (cell->ch | SCREEN_TAIL);
            }
            if (whole == 0) {
                cell->ch = BLANK;
                screen_clear_marks(cell);
            }
        }
    }
}


/* The byte at the given place of the text, as a number from 0 to 255. */
static unsigned int
byte_at(const char *text, int index)
{
    return text[index] & 0xff;
}


/* Take one character from the UTF-8 text and move the pointer past it. */
static uint32_t
next_character(const char **text)
{
    unsigned int first = byte_at(*text, 0);
    uint32_t ch;
    int extra;
    int i;

    if (first < 0x80) {
        *text += 1;

        return first;
    }
    if (first >= 0xf0 && first < 0xf8) {
        ch = first & 0x07u;
        extra = 3;
    } else if (first >= 0xe0 && first < 0xf0) {
        ch = first & 0x0fu;
        extra = 2;
    } else if (first >= 0xc0 && first < 0xe0) {
        ch = first & 0x1fu;
        extra = 1;
    } else {
        *text += 1;

        return REPLACEMENT;
    }

    for (i = 1; i <= extra; i++) {
        if ((byte_at(*text, i) & 0xc0u) != 0x80u) {
            *text += i;

            return REPLACEMENT;
        }
        ch = (ch << 6) | (byte_at(*text, i) & 0x3fu);
    }
    *text += extra + 1;

    return ch;
}


int
screen_text_styled(struct screen *screen, int column, int row,
                   const char *text, uint8_t fg, uint8_t bg, uint8_t attr)
{
    int written = 0;
    int last = 0;

    while (*text != '\0') {
        uint32_t ch = next_character(&text);
        int width = char_width(ch);

        if (width == 0 && written > 0) {
            screen_add_mark(screen, column + last, row, ch);
            continue;
        }
        if (width == 0) {
            width = 1;
        }
        if (column + written + width > screen->columns) {
            break;
        }
        last = written;
        written += screen_put_char(screen, column + written, row, ch, fg, bg,
                                   attr);
    }

    return written;
}


int
screen_text(struct screen *screen, int column, int row, const char *text,
            uint8_t fg, uint8_t bg)
{
    return screen_text_styled(screen, column, row, text, fg, bg, 0);
}


void
screen_fit_size(int *columns, int *rows, int cell_width, int cell_height,
                int display_width, int display_height, int minimum_columns,
                int minimum_rows)
{
    int most_columns = (display_width - SCREEN_FRAME_WIDTH) / cell_width;
    int most_rows = (display_height - SCREEN_FRAME_HEIGHT) / cell_height;

    if (*columns > most_columns) {
        *columns = most_columns;
    }
    if (*rows > most_rows) {
        *rows = most_rows;
    }
    if (*columns < minimum_columns) {
        *columns = minimum_columns;
    }
    if (*rows < minimum_rows) {
        *rows = minimum_rows;
    }
}
