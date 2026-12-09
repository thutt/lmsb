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
 * Colors: a scheme maps the palette numbers of the cells of the screen
 * (struct cell in screen.h: fg and bg, 8 bits each, so 256 numbers) to RGB
 * values, and names the roles of the editor.  Nothing here knows of X.
 *
 * The palette.  Numbers 0 to 15 are the sixteen colors of the DOS text
 * modes.  Numbers 16 to 16 + 2 * ROLE_COUNT - 1 belong to the roles: the role
 * R has its foreground in number COLOR_FG(R) and its background in number
 * COLOR_BG(R), so that the core draws a cell with the numbers of its role and
 * a scheme changes what the role looks like without the core knowing.  The
 * numbers after those are the 6 by 6 by 6 color cube and the 24 greys of the
 * usual 256 color palette.  The cell needs no more than 256 colors, so it was
 * not widened.
 *
 * A scheme is a plain text file NAME.scheme in the directory "schemes" of one
 * of the macro directories (the first found wins); docs/CONFIG-FORMAT.txt
 * describes it.  A scheme file is read tolerantly: a bad line is reported and
 * the rest is used.
 */

#ifndef COLORS_H
#define COLORS_H

#include "screen.h"

#include <limits.h>
#include <stddef.h>

/* A file which includes this header (through layer.h) may be compiled with no
 * feature macro, where limits.h has no PATH_MAX; the value of Linux is the
 * one used everywhere else. */
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define COLORS_ROLE_BASE 16
#define COLORS_TABLE_SIZE 256
#define COLORS_NAME_MAX 48
#define COLORS_REPORT_TEXT 120

enum color_role {
    ROLE_TEXT,
    ROLE_CURSOR,
    ROLE_STATUS,
    ROLE_TITLE,
    ROLE_BORDER,
    ROLE_BORDER_INACTIVE,
    ROLE_BLOCK,
    ROLE_MATCH,
    ROLE_MESSAGE,
    ROLE_ERROR,
    ROLE_MENU,
    ROLE_SELECTED,
    ROLE_DIALOG,
    ROLE_HOTKEY,
    ROLE_DISABLED,
    ROLE_COMMENT,
    ROLE_STRING,
    ROLE_KEYWORD,
    ROLE_NUMBER,
    ROLE_CHARACTER,
    ROLE_PREPROCESSOR,
    ROLE_SCROLLBAR,
    ROLE_SCROLLTHUMB,
    ROLE_BUTTON,
    ROLE_BUTTON_EDGE,
    ROLE_BUTTON_DEFAULT,
    ROLE_BUTTON_FOCUS,
    ROLE_BUTTON_PRESSED,
    ROLE_BUTTON_DISABLED,
    ROLE_COUNT
};

/* The palette numbers of a role.  The argument must be a constant of the enum
 * where the result is used for a cell (a number of 8 bits). */
#define COLOR_FG(role) (COLORS_ROLE_BASE + 2 * (role))
#define COLOR_BG(role) (COLORS_ROLE_BASE + 2 * (role) + 1)

struct color_scheme {
    char name[COLORS_NAME_MAX];
    struct rgb palette[PALETTE_COUNT];  /* The colors which cells name. */
    struct rgb table[COLORS_TABLE_SIZE];    /* The color table of C175. */
    uint8_t role_fg[ROLE_COUNT];    /* The table entry of the foreground. */
    uint8_t role_bg[ROLE_COUNT];    /* The table entry of the background. */
    uint8_t style[ROLE_COUNT];  /* The CELL_ bits of each role (screen.h). */
};

/* What a read of a scheme found wrong: how many lines, and the first. */
struct colors_report {
    size_t count;
    int first_line;
    char first_text[COLORS_REPORT_TEXT];
};

enum colors_status {
    COLORS_OK,          /* Read, with no problem. */
    COLORS_PROBLEMS,    /* Read; some lines were bad (see the report). */
    COLORS_NOT_FOUND,   /* No file of that name in the directories. */
    COLORS_ERROR        /* The name is bad or the file cannot be read. */
};


/*
 * The roles of the push buttons (worklist C94).  A button is drawn by the front
 * end from the screen's list of controls (screen.h), with these colors:
 *   button           the label (foreground) on the face (background);
 *   button_edge      the lit edge (foreground) and the shaded edge
 *                    (background) of the bevel;
 *   button_default   the outline of the default button (foreground) and its
 *                    face (background);
 *   button_focus     the label and the face of the button which has the focus;
 *   button_pressed   the label and the face while the mouse holds it;
 *   button_disabled  the label and the face of a button which cannot be used.
 * A scheme which does not name them gets colors worked out from its roles
 * dialog and selected, so that a button always stands out from the dialog and
 * its label can be read (colors_derive_buttons).
 */

/*
 * Work out the roles button, button_edge, button_default, button_focus,
 * button_pressed and button_disabled from the roles dialog, selected and
 * disabled.  A role whose colors differ from those in "keep" (a scheme as it
 * was before its file was read) is left alone, so that colors which a scheme
 * names win; "keep" may be NULL, and then all six are worked out.
 */
void
colors_derive_buttons(struct color_scheme *scheme,
                      const struct color_scheme *keep);


/* The contrast ratio (1 to 21) of two colors, as the web content rules
 * (WCAG) work it out from the relative luminance. */
double
colors_contrast(const struct rgb *first, const struct rgb *second);


/* The built-in scheme, named "default": the look of the text modes. */
void
colors_default(struct color_scheme *scheme);


/* The name of a role as the scheme files and primitives write it. */
const char *
colors_role_name(enum color_role role);


/* The role of a name, or -1. */
int
colors_role_find(const char *name);


/*
 * Read a color: "#rrggbb", "#rgb" (each digit doubled), or "X11::name" with
 * the name of a color of the X Window System (x11colors.h; any case, no
 * blanks, for example X11::salmon or X11::lightsalmon).  Returns nonzero if
 * the text is none of them.
 */
int
colors_parse_color(const char *text, struct rgb *color);


/* Write a color as "#rrggbb" (eight bytes with the NUL). */
void
colors_format_color(const struct rgb *color, char *text);


/* The prefix of the name of a color of X11 in a configuration or a scheme. */
#define X11_PREFIX "X11::"

/*
 * Write a color as "X11::name" when X11 gives it a name (the shortest one),
 * else as "#rrggbb".  "size" is at least 32.
 */
void
colors_format_name(const struct rgb *color, char *text, size_t size);


/* Set a role.  Both colors are given. */
void
colors_set_role(struct color_scheme *scheme, enum color_role role,
                const struct rgb *fg, const struct rgb *bg);


void
colors_get_role(const struct color_scheme *scheme, enum color_role role,
                struct rgb *fg, struct rgb *bg);


/*
 * The style of a role: some of CELL_BOLD, CELL_ITALIC and CELL_UNDERLINE
 * (screen.h), or zero for plain text.  A cell is drawn with the palette
 * numbers COLOR_FG and COLOR_BG of its role and with the attribute bits which
 * this function gives.  The attribute of a role which does not exist is zero.
 */
uint8_t
colors_role_attr(const struct color_scheme *scheme, enum color_role role);


void
colors_set_style(struct color_scheme *scheme, enum color_role role,
                 uint8_t attr);


/*
 * Add the styles of the roles to a screen: a cell whose foreground is the
 * palette number of a role (COLOR_FG) gets the style bits of the role.  The
 * core draws with role numbers, so this one pass makes the styles of a scheme
 * show everywhere, text, menus and dialogs alike.  main.c calls it before the
 * front end draws.
 */
void
colors_style_screen(const struct color_scheme *scheme, struct screen *screen);


/*
 * Read style words: bold, italic, underline and plain (zero), in any case,
 * separated by blanks.  Returns nonzero if a word is none of them.
 */
int
colors_parse_style(const char *text, uint8_t *attr);


/* Write the bits as words ("bold underline"); "plain" for zero.  The text is
 * cut to fit "size". */
void
colors_format_style(uint8_t attr, char *text, size_t size);


/* What colors_parse_override found. */
enum colors_override {
    COLORS_OVERRIDE_OK,     /* Two colors were read. */
    COLORS_OVERRIDE_BAD,    /* The text is not two colors, or "none". */
    COLORS_OVERRIDE_NONE    /* The text is "none": there is no override. */
};

/*
 * Read the value of a key colors::role::NAME of the configuration: two colors
 * separated by blanks, the foreground and the background, each a color of
 * colors_parse_color ("#rrggbb" or "X11::name"); or the word "none".
 */
enum colors_override
colors_parse_override(const char *text, struct rgb *fg, struct rgb *bg);


/* The color of a palette number. */
struct rgb
colors_rgb(const struct color_scheme *scheme, unsigned int number);


/*
 * The color table (item C175).  The color selector offers 256 colors, all
 * different, ordered by hue and lightness; a role holds the number of one
 * table entry for its foreground and one for its background, and every entry
 * can be set to any color.  The palette (the colors which the numbers of the
 * cells name) holds, in the slots of the roles, the colors of the entries
 * which the roles use; colors_resolve copies them.
 */

/* The color of a table entry (the entry is taken modulo 256). */
struct rgb
colors_table_rgb(const struct color_scheme *scheme, unsigned int entry);


/* The table entry which a role uses for its foreground (background is zero)
 * or its background (nonzero). */
unsigned int
colors_role_entry(const struct color_scheme *scheme, enum color_role role,
                  int background);


/*
 * Make a role use these entries of the table, and copy their colors to the
 * slots of the role in the palette.  Entries above 255 are taken modulo 256.
 */
void
colors_set_role_entries(struct color_scheme *scheme, enum color_role role,
                        unsigned int foreground, unsigned int background);


/*
 * Set an entry of the table to a color.  Returns nonzero, and changes
 * nothing, when another entry already has the color, so that the table keeps
 * 256 different colors.  The roles which use the entry get the new color.
 */
int
colors_table_set(struct color_scheme *scheme, unsigned int entry,
                 const struct rgb *color);


/* The number of the entry of the table which has the color, or -1. */
int
colors_table_find(const struct color_scheme *scheme, const struct rgb *color);


/* Copy the colors of the entries which the roles use to the palette. */
void
colors_resolve(struct color_scheme *scheme);



/*
 * Read a scheme from text (see docs/CONFIG-FORMAT.txt).  The scheme should
 * hold the default scheme before: a line sets one thing and the rest stays.
 * "report" may be NULL.  Returns the number of bad lines.
 */
size_t
colors_parse(struct color_scheme *scheme, const char *text, size_t length,
             struct colors_report *report);


/* Whether the name is a good scheme name: letters, digits, dash, underscore. */
int
colors_name_good(const char *name);


/* The path of the file of a scheme in the directories (the first which has
 * it), or nonzero if there is none or the name is bad. */
int
colors_find(char (*dirs)[PATH_MAX], size_t count, const char *name,
            char *path, size_t size);


/*
 * Make "scheme" the scheme of that name: start from the default, read the file
 * which colors_find gives.  The scheme is changed only when the result is
 * COLORS_OK or COLORS_PROBLEMS; the name "default" is the built-in scheme and
 * needs no file.  "message" gets a sentence for a result other than COLORS_OK.
 */
enum colors_status
colors_load(struct color_scheme *scheme, char (*dirs)[PATH_MAX], size_t count,
            const char *name, struct colors_report *report, char *message,
            size_t size);

/* The role which has the number, as a value of the enumeration, for a number
 * which colors_role_find found.  A number which is no role gives a value
 * which the functions of the colors take to be no role. */
enum color_role
colors_role_of(int index);

#endif
