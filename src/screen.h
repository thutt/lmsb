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
 * The screen of lmsb is a grid of character cells.  The editor core writes into
 * the grid, and a front end draws it.  The core knows nothing about fonts,
 * windows or pixels.
  */

#ifndef SCREEN_H
#define SCREEN_H

#include <stdint.h>

/* The number of roles: a cell holds one 8 bit role index.  The role holds the
 * index of its foreground and of its background in the color table of the
 * color scheme (colors.h), 256 entries.  A cell has no color of its own. */
#define ROLE_LIMIT 256

/* The role of a blank cell and of the cells of a new screen: the role text
 * of the color scheme (colors.h, ROLE_TEXT is the number 0). */
#define SCREEN_BLANK_ROLE 0

/* The number of entries of the color table. */
#define TABLE_COUNT 256

struct rgb {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
};

/*
 * What a front end needs to turn the role of a cell into colors: the color
 * table (TABLE_COUNT entries) and, for each role, the table entry of its
 * foreground and of its background (ROLE_LIMIT entries each).  The arrays
 * belong to the color scheme (colors.h); the front end keeps the pointers and
 * reads the roles whenever it draws, so that a role of the pool which is given
 * a new pair is seen at once.
 */
struct screen_colors {
    const struct rgb *table;
    const uint8_t *role_fg;
    const uint8_t *role_bg;
};

/* The bits of the attribute field of a cell (the style of the text).  The
 * front end draws bold and underline; italic is kept in the cell and in the
 * scheme files but is not drawn yet (docs/COLOR-DESIGN.txt). */
#define CELL_BOLD 0x01
#define CELL_ITALIC 0x02
#define CELL_UNDERLINE 0x04

/* The most combining marks which a cell keeps; the marks after them are not
 * shown (the text keeps them). */
#define SCREEN_MARKS 2

/*
 * A character of East Asian width takes two cells.  The first has the code of
 * the character, the second the same code with this bit set, so that each of
 * the two cells says alone what is drawn in it (the left or the right half).
 */
#define SCREEN_TAIL 0x80000000u

struct cell {
    uint32_t ch;
    uint8_t role;       /* The role of the cell: its colors (colors.h). */
    uint8_t attr;       /* Zero or some of the CELL_ bits. */
    uint32_t mark[SCREEN_MARKS];    /* Combining marks, or zeros. */
};

/*
 * The controls of the screen (worklist C94).  The core fills the cells of a
 * control (the label of a button, the text beside a check box) as before, and
 * ALSO tells the screen where the control is and in which state, so that a
 * front end which can draw better than characters may draw the control itself
 * over its cells: a button with a face and a bevel, a check box with a box and
 * a mark, a scroll bar with arrows and a thumb, the color grid with a cursor
 * ring.  A front end which does not know controls draws the cells only, and
 * the screen is still readable (the cells of a button carry its label).  The
 * core knows nothing of pixels: a control is a rectangle of cells, a kind and
 * state bits.  The list belongs to the screen; the owner of the screen empties
 * it (screen_controls_clear) before it draws a frame, and a layer's controls
 * are copied to the screen when the layer is composed (layer.h).
 */
enum screen_control_kind {
    SCREEN_CTL_BUTTON,      /* A push button; its label is in the cells. */
    SCREEN_CTL_CHECK,       /* A check box: one square, 3 cells wide. */
    SCREEN_CTL_RADIO,       /* A radio button: one circle, 3 cells wide. */
    SCREEN_CTL_BAR,         /* A vertical scroll bar. */
    SCREEN_CTL_GRID,        /* The grid of palette colors. */
    SCREEN_CTL_PATCH        /* A patch of one color, which gets an outline. */
};

/* The state bits of a control (screen_control.flags). */
#define SCREEN_CTL_FOCUS 0x01       /* The control has the focus. */
#define SCREEN_CTL_DEFAULT 0x02     /* The default button of the dialog. */
#define SCREEN_CTL_PRESSED 0x04     /* The mouse holds the button down. */
#define SCREEN_CTL_DISABLED 0x08    /* The control cannot be used. */
#define SCREEN_CTL_CHECKED 0x10     /* Check box or radio button is on. */
#define SCREEN_CTL_PLAIN 0x20       /* A bar whose whole text is shown. */
#define SCREEN_CTL_WINDOW 0x40      /* A bar of an edit window (colors). */
#define SCREEN_CTL_TABLE 0x80       /* A patch takes the color of the entry
                                       "start" of the table of the screen. */

/*
 * A button covers its cells (column, row, width, height).  A check box or
 * radio button covers the cells of its mark only (3 by 1).  A bar covers one
 * column of "height" cells: the first and last are the arrows, the cells
 * between are the track, and the thumb is "length" cells of it from the cell
 * "start" of the track.  A grid covers its cells, 2 columns each, 16 by 16; the
 * cell of the cursor is at the column "start" and the row "length" of the grid.
 * A patch covers its cells; the outline shows it where its color is the color
 * around it.  A grid draws its tile i with the color grid_table[i] of the
 * screen when it has one.
 */
struct screen_control {
    enum screen_control_kind kind;
    int column;
    int row;
    int width;
    int height;
    unsigned int flags;
    int start;
    int length;
};

struct screen {
    int columns;
    int rows;
    struct cell *cells;
    struct screen_control *controls;
    int control_count;
    int control_capacity;
    /* The 256 colors of the color table (item C175) which the grid of the
     * color selector and the patches with SCREEN_CTL_TABLE show exactly; the
     * cells under them hold a role which looks about the same.  NULL when the
     * screen has none. */
    const struct rgb *grid_table;
};


/* Make a screen of blank cells.  Returns NULL when memory is short. */
struct screen *
screen_new(int columns, int rows);


void
screen_free(struct screen *screen);


/* Change the size, keeping the cells which are still inside.  New cells are
 * blank.  Returns zero on success. */
int
screen_resize(struct screen *screen, int columns, int rows);


/* Forget all controls of the screen. */
void
screen_controls_clear(struct screen *screen);


/* Add a control.  Returns zero, or nonzero when memory is short (the control
 * is then not drawn as a control, but its cells are still there). */
int
screen_control_add(struct screen *screen, const struct screen_control *control);


/* The cell at the given place, or NULL when the place is outside. */
struct cell *
screen_cell(const struct screen *screen, int column, int row);


void
screen_fill(struct screen *screen, int column, int row, int width, int height,
            uint32_t ch, uint8_t role);


void
screen_put(struct screen *screen, int column, int row, uint32_t ch,
           uint8_t role);


/* Like screen_put, with the attribute bits of the cell.  screen_put clears
 * them. */
void
screen_put_styled(struct screen *screen, int column, int row, uint32_t ch,
                  uint8_t role, uint8_t attr);


/* Take the combining marks away from a cell. */
void
screen_clear_marks(struct cell *cell);


/*
 * Put a character at the place: one cell, or for a character of two cells
 * (charwidth.h) the cell and the one after it.  The caller sees to it that
 * both are inside its area.  Returns the number of cells of the character.
 */
int
screen_put_char(struct screen *screen, int column, int row, uint32_t ch,
                uint8_t role, uint8_t attr);


/* Put a combining mark on the character which starts at the place (on both
 * of its cells if it has two). */
void
screen_add_mark(struct screen *screen, int column, int row, uint32_t mark);


/* Blank every half of a wide character whose other half is gone (something
 * was put over it). */
void
screen_repair_wide(struct screen *screen);


/* Like screen_fill, with the attribute bits for every cell. */
void
screen_fill_styled(struct screen *screen, int column, int row, int width,
                   int height, uint32_t ch, uint8_t role,
                   uint8_t attr);


/* The room which the window manager takes from the display around a window
 * (borders, the title bar and a panel). */
#define SCREEN_FRAME_WIDTH 16
#define SCREEN_FRAME_HEIGHT 64

/*
 * Make a size in cells fit a display of the given size in pixels: a size
 * larger than the display, less the room of the frame, is reduced to what
 * fits, and a size below the minimum is raised to it (the minimum wins on a
 * very small display).  The cells are cell_width by cell_height pixels.
 */
void
screen_fit_size(int *columns, int *rows, int cell_width, int cell_height,
                int display_width, int display_height, int minimum_columns,
                int minimum_rows);


/* Write UTF-8 text from the given place.  A character of East Asian width
 * takes two cells and a combining mark goes on the character before it.  Text
 * which does not fit is cut off.  Returns the number of cells written. */
int
screen_text(struct screen *screen, int column, int row, const char *text,
            uint8_t role);


/* Like screen_text, with the attribute bits for every cell written. */
int
screen_text_styled(struct screen *screen, int column, int row,
                   const char *text, uint8_t role, uint8_t attr);

#endif
