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
 * Colors (item C175).  Every cell of the screen (struct cell in screen.h)
 * holds one 8 bit role index and the style bits; it has no color of its own.
 * A role holds the index of its foreground and the index of its background
 * in the color table of the scheme: 256 entries, all different, each of
 * which can be any RGB color.  Drawing resolves cell -> role -> table entry
 * -> RGB.  Nothing here knows of X.
 *
 * The roles.  The numbers 0 to ROLE_COUNT - 1 are the roles of the editor
 * (text, status, dialog and so on); each is set by choosing a table entry for
 * its foreground and one for its background.  The numbers from ROLE_COUNT up
 * to 255 are a pool of roles on demand: a pair of a foreground entry and a
 * background entry (and a style) which the core needs and which no role of the
 * editor has, as the terminal emulation needs for the colors of the program
 * in a buffer, or the reverse of a role.  colors_pair_role gives the role of a
 * pair, the first time it is asked for; when the pool is full the pool role
 * which was used least recently is taken over, so at most 256 - ROLE_COUNT
 * different pairs can be on the screen at once (docs/COLOR-DESIGN.txt).
 *
 * The terminal palette.  The color codes of a program in a buffer, and the
 * numbers 0 to 255 which window_color and some primitives take, name the
 * terminal palette: the numbers 0 to 15 are 16 entries of the color table
 * which the scheme sets (palette.N in a scheme file); the numbers 16 to 255
 * are the color cube and the greys of the usual 256 color palette, each
 * matched to the nearest entry of the table.  There are no DOS colors.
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

#define COLORS_ROLE_MAX ROLE_LIMIT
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

struct color_scheme {
    char name[COLORS_NAME_MAX];
    struct rgb table[COLORS_TABLE_SIZE];    /* The color table. */
    /* The table entry of each terminal palette number: the numbers 0 to 15
     * are set by the scheme, the others are worked out from the table. */
    uint8_t palette_entry[COLORS_TABLE_SIZE];
    uint8_t role_fg[COLORS_ROLE_MAX];   /* The table entry of the foreground. */
    uint8_t role_bg[COLORS_ROLE_MAX];   /* The table entry of the background. */
    uint8_t style[COLORS_ROLE_MAX];     /* The CELL_ bits of each role. */
    uint32_t pool_used[COLORS_ROLE_MAX];    /* When a pool role was used. */
    uint32_t pool_clock;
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
 * (screen.h), or zero for plain text.  A cell is drawn with the colors of its
 * role and with the attribute bits which this function gives.  The attribute
 * of a role which does not exist is zero.
 */
uint8_t
colors_role_attr(const struct color_scheme *scheme, enum color_role role);


void
colors_set_style(struct color_scheme *scheme, enum color_role role,
                 uint8_t attr);


/*
 * Add the styles of the roles to a screen: a cell gets the style bits of its
 * role.  The core draws with roles, so this one pass makes the styles of a
 * scheme show everywhere, text, menus and dialogs alike.  main.c calls it
 * before the front end draws.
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


/* The color of a number of the terminal palette (0 to 255, taken modulo 256):
 * the color of its table entry. */
struct rgb
colors_rgb(const struct color_scheme *scheme, unsigned int number);


/* The table entry of a number of the terminal palette. */
unsigned int
colors_palette_entry(const struct color_scheme *scheme, unsigned int number);


/*
 * Make a number of the terminal palette (0 to 15) name the table entry
 * which has the color: the entry which has it already, else the entry of the
 * number is set to it, so the roles which use that entry change too (a scheme
 * file does this with palette.N).  Numbers from 16 are worked out from the
 * table and cannot be set; the function then does nothing.
 */
void
colors_set_palette(struct color_scheme *scheme, unsigned int number,
                   const struct rgb *color);


/* The entry of the table which is nearest to a color. */
unsigned int
colors_nearest_entry(const struct color_scheme *scheme, int red, int green,
                     int blue);


/*
 * The color table.  The color selector offers 256 colors, all different,
 * ordered by hue and lightness; a role holds the number of one table entry
 * for its foreground and one for its background, and every entry can be set
 * to any color.
 */

/* The color of a table entry (the entry is taken modulo 256). */
struct rgb
colors_table_rgb(const struct color_scheme *scheme, unsigned int entry);


/* The table entry which a role uses for its foreground (background is zero)
 * or its background (nonzero).  The role may be a pool role (0 to 255). */
unsigned int
colors_role_entry(const struct color_scheme *scheme, unsigned int role,
                  int background);


/* The colors of any role, 0 to 255 (a pool role included). */
void
colors_role_colors(const struct color_scheme *scheme, unsigned int role,
                   struct rgb *fg, struct rgb *bg);


/* Make a role use these entries of the table.  Entries above 255 are taken
 * modulo 256. */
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


/* Work out the entries of the terminal palette numbers 16 to 255 from the
 * table (the nearest entry to each color of the usual 256 color palette). */
void
colors_resolve(struct color_scheme *scheme);


/*
 * The scheme which the core draws with: the roles of the pool are kept in it.
 * main.c and the session give the scheme which the front end shows.  When
 * none was given a built-in default scheme is used.  The scheme must stay
 * valid while it is active; colors_activate (NULL) goes back to the built-in
 * one.
 */
void
colors_activate(struct color_scheme *scheme);


struct color_scheme *
colors_active(void);


/*
 * The role of a pair of table entries and a style (some CELL_ bits): a role
 * of the editor which has exactly them, else a role of the pool, which is
 * given the pair on its first use and kept while it is used.  The role which
 * has been used least recently is taken over when the pool is full.
 */
uint8_t
colors_pair_role(unsigned int foreground, unsigned int background,
                 uint8_t style);


/* The role with the foreground (and the style) of the first role and the
 * background of the second.  A role with the same role twice is itself. */
uint8_t
colors_mix_role(uint8_t foreground_role, uint8_t background_role);


/* The role with the foreground and the background of a role turned round. */
uint8_t
colors_reverse_role(uint8_t role);


/* The role with the foreground of a role and the table entry as background. */
uint8_t
colors_role_on_entry(uint8_t role, unsigned int background);


/* The role with the table entry as foreground and the background of a role. */
uint8_t
colors_entry_on_role(unsigned int foreground, uint8_t role);


/* A number which changes whenever a role of the pool is given to another
 * pair, so that a front end knows that what it drew may be wrong. */
unsigned long
colors_epoch(void);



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
