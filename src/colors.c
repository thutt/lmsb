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
 * Color schemes.  See colors.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "colors.h"

#include "config.h"
#include "conv.h"
#include "x11colors.h"

#include <stdarg.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The first sixteen colors of the built-in palette. */
static const struct rgb text_modes[16] = {
    {0, 0, 0}, {0, 0, 170}, {0, 170, 0}, {0, 170, 170},
    {170, 0, 0}, {170, 0, 170}, {170, 85, 0}, {170, 170, 170},
    {85, 85, 85}, {85, 85, 255}, {85, 255, 85}, {85, 255, 255},
    {255, 85, 85}, {255, 85, 255}, {255, 255, 85}, {255, 255, 255}
};

static const char *const role_names[ROLE_COUNT] = {
    "text", "cursor", "status", "title", "border", "border_inactive",
    "block", "match", "message", "error", "menu", "selected", "dialog",
    "hotkey", "disabled", "comment", "string", "keyword", "number",
    "character", "preprocessor", "scrollbar", "scrollthumb", "button",
    "button_edge", "button_default", "button_focus", "button_pressed",
    "button_disabled"
};

/* The default of each role: the numbers of the text mode colors of its
 * foreground and background. */
static const unsigned char role_defaults[ROLE_COUNT][2] = {
    {7, 0},     /* The role text. */
    {0, 7},     /* The role cursor. */
    {15, 1},    /* The role status. */
    {15, 8},    /* The role title: it is read on black too. */
    {7, 0},     /* The role border. */
    {8, 0},     /* The role border_inactive. */
    {0, 3},     /* The role block. */
    {0, 7},     /* The role match: the text turned round. */
    {15, 1},    /* The role message. */
    {14, 1},    /* The role error. */
    {0, 7},     /* The role menu. */
    {15, 1},    /* The role selected. */
    {0, 7},     /* The role dialog. */
    {4, 7},     /* The role hotkey. */
    {8, 7},     /* The role disabled. */
    {2, 0},     /* The role comment. */
    {3, 0},     /* The role string. */
    {14, 0},    /* The role keyword. */
    {13, 0},    /* The role number. */
    {11, 0},    /* The role character. */
    {10, 0},    /* The role preprocessor. */
    {8, 0},     /* The role scrollbar: the track. */
    {7, 0},     /* The role scrollthumb. */
    {0, 7},     /* The role button (worked out below). */
    {15, 8},    /* The role button_edge. */
    {0, 7},     /* The role button_default. */
    {15, 1},    /* The role button_focus. */
    {0, 7},     /* The role button_pressed. */
    {8, 7}      /* The role button_disabled. */
};


const char *
colors_role_name(enum color_role role)
{
    return role < ROLE_COUNT ? role_names[role] : "";
}


int
colors_role_find(const char *name)
{
    int i;

    for (i = 0; i < ROLE_COUNT; i++) {
        if (strcmp(role_names[i], name) == 0) {
            return i;
        }
    }

    return -1;
}


/* The linear value of a color part (0 to 1).  The curve of the standard is
 * x to the power 2.4; the square is close enough for choosing colors, and
 * needs no math library. */
static double
linear_part(uint8_t value)
{
    double c = value / 255.0;

    return c * c * (0.35 + 0.65 * c);
}


/* The relative luminance of a color (0 to 1). */
static double
luminance(const struct rgb *color)
{
    return 0.2126 * linear_part(color->red) +
           0.7152 * linear_part(color->green) +
           0.0722 * linear_part(color->blue);
}


double
colors_contrast(const struct rgb *first, const struct rgb *second)
{
    double a = luminance(first);
    double b = luminance(second);

    if (a < b) {
        double t = a;

        a = b;
        b = t;
    }

    return (a + 0.05) / (b + 0.05);
}


/* The color part of the way from "from" to "to" (0 to 100 per cent). */
static struct rgb
mix(const struct rgb *from, const struct rgb *to, int percent)
{
    struct rgb result;

    result.red = conv_uchar((from->red * (100 - percent) +
                             to->red * percent) / 100);
    result.green = conv_uchar((from->green * (100 - percent) +
                               to->green * percent) / 100);
    result.blue = conv_uchar((from->blue * (100 - percent) +
                              to->blue * percent) / 100);

    return result;
}


/* The label color for a face: the preferred one if it reads well (contrast of
 * 7 or more), else black or white, whichever reads better. */
static struct rgb
label_for(const struct rgb *face, const struct rgb *preferred)
{
    static const struct rgb black = {0, 0, 0};
    static const struct rgb white = {255, 255, 255};

    if (colors_contrast(face, preferred) >= 7.0) {
        return *preferred;
    }

    return colors_contrast(face, &black) >= colors_contrast(face, &white) ?
           black : white;
}


void
colors_derive_buttons(struct color_scheme *scheme,
                      const struct color_scheme *keep)
{
    static const struct rgb black = {0, 0, 0};
    static const struct rgb white = {255, 255, 255};
    struct color_scheme fresh = *scheme;
    struct rgb dialog_fg;
    struct rgb dialog_bg;
    struct rgb select_fg;
    struct rgb select_bg;
    struct rgb off_fg;
    struct rgb face;
    struct rgb label;
    struct rgb light;
    struct rgb shade;
    struct rgb tint;
    struct rgb pressed;
    struct rgb focus_label;
    struct rgb off_label;
    struct rgb pressed_label;
    double bright;
    int role;

    colors_get_role(scheme, ROLE_DIALOG, &dialog_fg, &dialog_bg);
    colors_get_role(scheme, ROLE_SELECTED, &select_fg, &select_bg);
    colors_get_role(scheme, ROLE_DISABLED, &off_fg, &off_label);
    bright = luminance(&dialog_bg);
    if (bright > 0.75) {
        face = mix(&dialog_bg, &black, 9);
    } else if (bright > 0.6) {
        face = mix(&dialog_bg, &white, 60);
    } else if (bright > 0.2) {
        face = mix(&dialog_bg, &white, 62);
    } else {
        face = mix(&dialog_bg, &white, 16);
    }
    label = label_for(&face, &dialog_fg);
    light = mix(&face, &white, 75);
    shade = mix(&face, &black, 58);
    tint = mix(&face, &select_bg, 18);
    pressed = mix(&dialog_bg, &black, 20);
    pressed_label = label_for(&pressed, &label);
    focus_label = label_for(&select_bg, &select_fg);
    off_label = mix(&face, &dialog_fg, 38);
    colors_set_role(&fresh, ROLE_BUTTON, &label, &face);
    colors_set_role(&fresh, ROLE_BUTTON_EDGE, &light, &shade);
    colors_set_role(&fresh, ROLE_BUTTON_DEFAULT, &select_bg,
                    &tint);
    colors_set_role(&fresh, ROLE_BUTTON_FOCUS, &focus_label, &select_bg);
    colors_set_role(&fresh, ROLE_BUTTON_PRESSED, &pressed_label, &pressed);
    colors_set_role(&fresh, ROLE_BUTTON_DISABLED, &off_label, &face);
    for (role = ROLE_BUTTON; role < ROLE_COUNT; role++) {
        struct rgb kept_fg;
        struct rgb kept_bg;
        struct rgb now_fg;
        struct rgb now_bg;

        if (keep != NULL) {
            colors_get_role(keep, colors_role_of(role), &kept_fg, &kept_bg);
            colors_get_role(scheme, colors_role_of(role), &now_fg, &now_bg);
        }
        if (keep == NULL ||
            (memcmp(&kept_fg, &now_fg, sizeof now_fg) == 0 &&
             memcmp(&kept_bg, &now_bg, sizeof now_bg) == 0)) {
            struct rgb new_fg;
            struct rgb new_bg;

            colors_get_role(&fresh, colors_role_of(role), &new_fg, &new_bg);
            colors_set_role(scheme, colors_role_of(role), &new_fg, &new_bg);
        }
    }
}


/* The color of an hsl value, in integers: the hue in degrees (0 to 359), the
 * saturation and the lightness in thousandths. */
static struct rgb
hsl_color(int hue, int saturation, int lightness)
{
    int twice = 2 * lightness - 1000;
    int chroma = (1000 - (twice < 0 ? -twice : twice)) * saturation / 1000;
    int within = hue % 120;
    int distance = within < 60 ? 60 - within : within - 60;
    int second = chroma * (60 - distance) / 60;
    int base = lightness - chroma / 2;
    int red = 0;
    int green = 0;
    int blue = 0;
    struct rgb color;

    switch (hue / 60) {
    case 0:
        red = chroma;
        green = second;
        break;
    case 1:
        red = second;
        green = chroma;
        break;
    case 2:
        green = chroma;
        blue = second;
        break;
    case 3:
        green = second;
        blue = chroma;
        break;
    case 4:
        red = second;
        blue = chroma;
        break;
    default:
        red = chroma;
        blue = second;
        break;
    }
    color.red = conv_uchar(((red + base) * 255 + 500) / 1000);
    color.green = conv_uchar(((green + base) * 255 + 500) / 1000);
    color.blue = conv_uchar(((blue + base) * 255 + 500) / 1000);

    return color;
}


/* Whether the first "count" entries of the table have the color. */
static int
table_has(const struct rgb *table, unsigned int count, const struct rgb *color)
{
    unsigned int i;

    for (i = 0; i < count; i++) {
        if (memcmp(&table[i], color, sizeof *color) == 0) {
            return 1;
        }
    }

    return 0;
}


/*
 * Fill the color table: the first row of the grid of the selector has 16
 * greys from black to white, and each of the 15 rows after it has one hue
 * (24 degrees apart, from red) in 16 lightnesses from dark to light, so a
 * person finds a color by its hue and its lightness.  A color which an earlier
 * entry has is moved one step of blue (never the case with these numbers, the
 * test checks it).
 */
static void
fill_table(struct rgb *table)
{
    unsigned int i;

    for (i = 0; i < 16; i++) {
        table[i].red = conv_uchar(17 * i);
        table[i].green = conv_uchar(17 * i);
        table[i].blue = conv_uchar(17 * i);
    }
    for (i = 16; i < COLORS_TABLE_SIZE; i++) {
        unsigned int hue = (i - 16) / 16;
        unsigned int shade = (i - 16) % 16;
        struct rgb color = hsl_color(conv_int(24 * hue), 850,
                                     conv_int(60 + 55 * shade));

        while (table_has(table, i, &color) != 0) {
            color.blue = conv_uchar(color.blue + 1);
        }
        table[i] = color;
    }
}


unsigned int
colors_role_entry(const struct color_scheme *scheme, unsigned int role,
                  int background)
{
    if (role >= COLORS_ROLE_MAX) {
        return 0;
    }

    return background != 0 ? scheme->role_bg[role] : scheme->role_fg[role];
}


void
colors_role_colors(const struct color_scheme *scheme, unsigned int role,
                   struct rgb *fg, struct rgb *bg)
{
    *fg = scheme->table[colors_role_entry(scheme, role, 0)];
    *bg = scheme->table[colors_role_entry(scheme, role, 1)];
}


struct rgb
colors_table_rgb(const struct color_scheme *scheme, unsigned int entry)
{
    return scheme->table[entry % COLORS_TABLE_SIZE];
}


int
colors_table_find(const struct color_scheme *scheme, const struct rgb *color)
{
    unsigned int i;

    for (i = 0; i < COLORS_TABLE_SIZE; i++) {
        if (memcmp(&scheme->table[i], color, sizeof *color) == 0) {
            return conv_uint_to_int(i);
        }
    }

    return -1;
}


/* The levels of the color cube of the 256 color palette of xterm, and its
 * 24 greys. */
static const uint8_t cube_levels[6] = { 0, 95, 135, 175, 215, 255 };


/* The color of number n (16 to 255) of the usual 256 color palette. */
static struct rgb
xterm_color(unsigned int n)
{
    struct rgb color;

    if (n < 232) {
        unsigned int index = n - 16;

        color.red = cube_levels[index / 36];
        color.green = cube_levels[(index / 6) % 6];
        color.blue = cube_levels[index % 6];

        return color;
    }
    color.red = conv_uchar(8 + 10 * (n - 232));
    color.green = color.red;
    color.blue = color.red;

    return color;
}


void
colors_resolve(struct color_scheme *scheme)
{
    unsigned int number;

    for (number = 16; number < COLORS_TABLE_SIZE; number++) {
        struct rgb color = xterm_color(number);

        scheme->palette_entry[number] =
            conv_uchar(colors_nearest_entry(scheme, color.red, color.green,
                                            color.blue));
    }
}


unsigned int
colors_palette_entry(const struct color_scheme *scheme, unsigned int number)
{
    return scheme->palette_entry[number % COLORS_TABLE_SIZE];
}


struct rgb
colors_rgb(const struct color_scheme *scheme, unsigned int number)
{
    return scheme->table[colors_palette_entry(scheme, number)];
}


void
colors_set_role_entries(struct color_scheme *scheme, enum color_role role,
                        unsigned int foreground, unsigned int background)
{
    if (role >= ROLE_COUNT) {
        return;
    }
    scheme->role_fg[role] = conv_uchar(foreground % COLORS_TABLE_SIZE);
    scheme->role_bg[role] = conv_uchar(background % COLORS_TABLE_SIZE);
}


int
colors_table_set(struct color_scheme *scheme, unsigned int entry,
                 const struct rgb *color)
{
    unsigned int i;

    entry %= COLORS_TABLE_SIZE;
    for (i = 0; i < COLORS_TABLE_SIZE; i++) {
        if (i != entry &&
            memcmp(&scheme->table[i], color, sizeof *color) == 0) {
            return 1;
        }
    }
    scheme->table[entry] = *color;
    colors_resolve(scheme);

    return 0;
}


/* The squared distance of two colors, weighted like the eye. */
static long
color_distance(const struct rgb *a, const struct rgb *b)
{
    long dr = a->red - b->red;
    long dg = a->green - b->green;
    long db = a->blue - b->blue;

    return 2 * dr * dr + 4 * dg * dg + 3 * db * db;
}


unsigned int
colors_nearest_entry(const struct color_scheme *scheme, int red, int green,
                     int blue)
{
    struct rgb wanted;
    long best = -1;
    unsigned int found = 0;
    unsigned int i;

    wanted.red = conv_uchar(red);
    wanted.green = conv_uchar(green);
    wanted.blue = conv_uchar(blue);
    for (i = 0; i < COLORS_TABLE_SIZE; i++) {
        long distance = color_distance(&scheme->table[i], &wanted);

        if (best < 0 || distance < best) {
            best = distance;
            found = i;
        }
    }

    return found;
}


/*
 * The table entry which has the color.  When no entry has it, the entry which
 * no other role uses and which is nearest to the color is set to the color,
 * so the role has exactly the color asked for and the table keeps 256
 * different colors.  "used" marks the entries which the other roles use.
 */
static unsigned int
entry_for(struct color_scheme *scheme, const struct rgb *color,
          unsigned char *used)
{
    long best = -1;
    unsigned int found = 0;
    unsigned int i;
    int exact = colors_table_find(scheme, color);

    if (exact >= 0) {
        used[conv_uint(exact)] = 1;

        return conv_uint(exact);
    }
    for (i = 0; i < COLORS_TABLE_SIZE; i++) {
        long distance;

        if (used[i] != 0) {
            continue;
        }
        distance = color_distance(&scheme->table[i], color);
        if (best < 0 || distance < best) {
            best = distance;
            found = i;
        }
    }
    scheme->table[found] = *color;
    used[found] = 1;

    return found;
}


void
colors_set_role(struct color_scheme *scheme, enum color_role role,
                const struct rgb *fg, const struct rgb *bg)
{
    unsigned char used[COLORS_TABLE_SIZE];
    unsigned int other;
    unsigned int foreground;
    unsigned int background;

    if (role >= ROLE_COUNT) {
        return;
    }
    memset(used, 0, sizeof used);
    for (other = 0; other < ROLE_COUNT; other++) {
        if (other != role) {
            used[scheme->role_fg[other]] = 1;
            used[scheme->role_bg[other]] = 1;
        }
    }
    for (other = 0; other < 16; other++) {
        used[scheme->palette_entry[other]] = 1;
    }
    foreground = entry_for(scheme, fg, used);
    background = entry_for(scheme, bg, used);
    colors_set_role_entries(scheme, role, foreground, background);
}


void
colors_set_palette(struct color_scheme *scheme, unsigned int number,
                   const struct rgb *color)
{
    int found;

    if (number >= 16) {
        return;
    }
    found = colors_table_find(scheme, color);
    if (found >= 0) {
        scheme->palette_entry[number] = conv_uchar(found);
    } else if (colors_table_set(scheme, scheme->palette_entry[number],
                                color) != 0) {
        /* No other entry has the color (it was looked for above), so the
         * table accepts it; this branch cannot be taken. */
        return;
    }
    colors_resolve(scheme);
}


void
colors_default(struct color_scheme *scheme)
{
    unsigned char used[COLORS_TABLE_SIZE];
    unsigned int i;

    memset(scheme, 0, sizeof *scheme);
    snprintf(scheme->name, sizeof scheme->name, "default");
    fill_table(scheme->table);
    memset(used, 0, sizeof used);
    for (i = 0; i < 16; i++) {
        scheme->palette_entry[i] = conv_uchar(entry_for(scheme, &text_modes[i],
                                                        used));
    }
    colors_resolve(scheme);
    for (i = 0; i < ROLE_COUNT; i++) {
        colors_set_role_entries(scheme, colors_role_of(conv_int(i)),
                                scheme->palette_entry[role_defaults[i][0]],
                                scheme->palette_entry[role_defaults[i][1]]);
    }
    scheme->style[ROLE_KEYWORD] = CELL_BOLD;
    colors_derive_buttons(scheme, NULL);
}


static int
hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}


int
x11_color_find(const char *name, struct rgb *color)
{
    char lower[X11_NAME_MAX];
    unsigned low = 0;
    unsigned high = x11_color_count;
    size_t length = strlen(name);
    size_t i;

    if (length == 0 || length >= sizeof lower) {
        return 1;
    }
    for (i = 0; i < length; i++) {
        lower[i] = conv_char(tolower(conv_uchar(name[i])));
    }
    lower[length] = '\0';
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        int order = strcmp(lower, x11_colors[middle].name);

        if (order == 0) {
            color->red = x11_colors[middle].red;
            color->green = x11_colors[middle].green;
            color->blue = x11_colors[middle].blue;

            return 0;
        }
        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }

    return 1;
}


const char *
x11_color_name(const struct rgb *color)
{
    unsigned i;

    for (i = 0; i < x11_color_count; i++) {
        const struct x11_color *entry = &x11_colors[i];

        if (entry->shown != 0 && entry->red == color->red &&
            entry->green == color->green && entry->blue == color->blue) {
            return entry->name;
        }
    }

    return NULL;
}


int
colors_parse_color(const char *text, struct rgb *color)
{
    size_t length = strlen(text);
    unsigned int digits[6];
    size_t i;

    if (text[0] == '#') {
        if (length != 4 && length != 7) {
            return 1;
        }
        for (i = 1; i < length; i++) {
            if (hex_digit(text[i]) < 0) {
                return 1;
            }
            digits[i - 1] = hex_digit(text[i]) & 15;
        }
        if (length == 4) {
            color->red = (digits[0] * 17) & 0xff;
            color->green = (digits[1] * 17) & 0xff;
            color->blue = (digits[2] * 17) & 0xff;
        } else {
            color->red = (digits[0] * 16 + digits[1]) & 0xff;
            color->green = (digits[2] * 16 + digits[3]) & 0xff;
            color->blue = (digits[4] * 16 + digits[5]) & 0xff;
        }

        return 0;
    }
    if (strncasecmp(text, X11_PREFIX, sizeof X11_PREFIX - 1) == 0) {
        return x11_color_find(text + sizeof X11_PREFIX - 1, color);
    }

    return 1;
}


void
colors_format_color(const struct rgb *color, char *text)
{
    static const char digits[] = "0123456789abcdef";

    text[0] = '#';
    text[1] = digits[color->red >> 4];
    text[2] = digits[color->red & 15];
    text[3] = digits[color->green >> 4];
    text[4] = digits[color->green & 15];
    text[5] = digits[color->blue >> 4];
    text[6] = digits[color->blue & 15];
    text[7] = '\0';
}


void
colors_format_name(const struct rgb *color, char *text, size_t size)
{
    const char *name = x11_color_name(color);
    char hex[8];

    if (name != NULL) {
        snprintf(text, size, "%s%s", X11_PREFIX, name);
    } else {
        colors_format_color(color, hex);
        snprintf(text, size, "%s", hex);
    }
}


void
colors_get_role(const struct color_scheme *scheme, enum color_role role,
                struct rgb *fg, struct rgb *bg)
{
    colors_role_colors(scheme, role, fg, bg);
}


static int
is_blank(char c)
{
    return c == ' ' || c == '\t';
}


/* One color of an override: "#rrggbb" or "X11::name"; returns nonzero if
 * bad. */
static int
override_color(const char *word, size_t length, struct rgb *color)
{
    char text[COLORS_NAME_MAX];

    if (length == 0 || length >= sizeof text) {
        return 1;
    }
    memcpy(text, word, length);
    text[length] = '\0';

    return colors_parse_color(text, color);
}


enum colors_override
colors_parse_override(const char *text, struct rgb *fg, struct rgb *bg)
{
    const char *second;
    size_t first_length;
    size_t second_length;
    size_t trailing = 0;

    while (is_blank(*text) != 0) {
        text++;
    }
    if (strcasecmp(text, "none") == 0) {
        return COLORS_OVERRIDE_NONE;
    }
    first_length = strcspn(text, " \t");
    second = text + first_length;
    while (is_blank(*second) != 0) {
        second++;
    }
    second_length = strcspn(second, " \t");
    trailing = second_length;
    while (is_blank(second[trailing]) != 0) {
        trailing++;
    }
    if (second[trailing] != '\0' ||
        override_color(text, first_length, fg) != 0 ||
        override_color(second, second_length, bg) != 0) {
        return COLORS_OVERRIDE_BAD;
    }

    return COLORS_OVERRIDE_OK;
}


uint8_t
colors_role_attr(const struct color_scheme *scheme, enum color_role role)
{
    return role < ROLE_COUNT ? scheme->style[role] : 0;
}


void
colors_set_style(struct color_scheme *scheme, enum color_role role,
                 uint8_t attr)
{
    if (role < ROLE_COUNT) {
        scheme->style[role] = attr & (CELL_BOLD | CELL_ITALIC | CELL_UNDERLINE);
    }
}


void
colors_style_screen(const struct color_scheme *scheme, struct screen *screen)
{
    int count = screen->columns * screen->rows;
    int i;

    for (i = 0; i < count; i++) {
        struct cell *cell = &screen->cells[i];

        cell->attr |= scheme->style[cell->role];
    }
}


/* The bit of a style word, or -1 when it is not one; "plain" gives zero. */
static int
style_word(const char *word, size_t length)
{
    static const struct {
        const char *name;
        int bit;
    } words[] = {
        { "bold", CELL_BOLD },
        { "italic", CELL_ITALIC },
        { "underline", CELL_UNDERLINE },
        { "plain", 0 }
    };
    size_t i;

    for (i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (strlen(words[i].name) == length &&
            strncasecmp(words[i].name, word, length) == 0) {
            return words[i].bit;
        }
    }

    return -1;
}


int
colors_parse_style(const char *text, uint8_t *attr)
{
    unsigned int bits = 0;

    while (*text != '\0') {
        size_t length;
        int bit;

        while (*text == ' ' || *text == '\t') {
            text++;
        }
        length = strcspn(text, " \t");
        if (length == 0) {
            break;
        }
        bit = style_word(text, length);
        if (bit < 0) {
            return 1;
        }
        bits |= conv_uint(bit);
        text += length;
    }
    *attr = conv_uchar(bits);

    return 0;
}


void
colors_format_style(uint8_t attr, char *text, size_t size)
{
    snprintf(text, size, "%s%s%s%s", (attr & CELL_BOLD) != 0 ? "bold " : "",
             (attr & CELL_ITALIC) != 0 ? "italic " : "",
             (attr & CELL_UNDERLINE) != 0 ? "underline " : "",
             attr == 0 ? "plain" : "");
    if (attr != 0 && size > 0 && text[strlen(text) - 1] == ' ') {
        text[strlen(text) - 1] = '\0';
    }
}


int
colors_name_good(const char *name)
{
    size_t i;

    if (name[0] == '\0' || strlen(name) >= COLORS_NAME_MAX) {
        return 0;
    }
    for (i = 0; name[i] != '\0'; i++) {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) {
            return 0;
        }
    }

    return 1;
}


static void
note_problem(struct colors_report *report, int line, const char *format, ...)
    __attribute__((format(printf, 3, 4)));


static void
note_problem(struct colors_report *report, int line, const char *format, ...)
{
    va_list arguments;

    if (report == NULL) {
        return;
    }
    if (report->count == 0) {
        report->first_line = line;
        va_start(arguments, format);
        vsnprintf(report->first_text, sizeof report->first_text, format,
                  arguments);
        va_end(arguments);
    }
    report->count++;
}


/*
 * Take the style words off the end of the value ("red on black bold").  The
 * bits go to "attr", which is left alone when there are none.  Returns the
 * number of words taken.
 */
static int
strip_style(char *value, uint8_t *attr)
{
    unsigned int bits = 0;
    int count = 0;

    for (;;) {
        size_t length = strlen(value);
        size_t start = length;
        int bit;

        while (length > 0 && is_blank(value[length - 1]) != 0) {
            length--;
        }
        start = length;
        while (start > 0 && is_blank(value[start - 1]) == 0) {
            start--;
        }
        if (start == length) {
            break;
        }
        bit = style_word(value + start, length - start);
        if (bit < 0) {
            break;
        }
        bits |= conv_uint(bit);
        count++;
        value[start] = '\0';
    }
    if (count > 0) {
        size_t end = strlen(value);

        while (end > 0 && is_blank(value[end - 1]) != 0) {
            end--;
            value[end] = '\0';
        }
        *attr = conv_uchar(bits);
    }

    return count;
}


/* Read "FG on BG" or "FG" into the role, with style words at the end; returns
 * nonzero if bad. */
static int
set_role_from_value(struct color_scheme *scheme, enum color_role role,
                    char *value)
{
    struct rgb fg;
    struct rgb bg;
    char *on = NULL;
    char *p;
    uint8_t attr = colors_role_attr(scheme, role);
    int styled = 0;

    colors_get_role(scheme, role, &fg, &bg);
    styled = strip_style(value, &attr);
    if (styled < 0) {
        return 1;
    }
    if (styled > 0 && value[0] == '\0') {
        colors_set_style(scheme, role, attr);

        return 0;
    }
    for (p = value; *p != '\0'; p++) {
        if (is_blank(p[0]) != 0 && p[1] == 'o' && p[2] == 'n' &&
            is_blank(p[3]) != 0) {
            on = p;
            break;
        }
    }
    if (on != NULL) {
        char *background = on + 4;

        *on = '\0';
        while (on > value && is_blank(on[-1]) != 0) {
            on--;
            *on = '\0';
        }
        while (is_blank(*background) != 0) {
            background++;
        }
        if (colors_parse_color(background, &bg) != 0) {
            return 1;
        }
    }
    if (colors_parse_color(value, &fg) != 0) {
        return 1;
    }
    colors_set_role(scheme, role, &fg, &bg);
    if (styled > 0) {
        colors_set_style(scheme, role, attr);
    }

    return 0;
}


static void
parse_line(struct color_scheme *scheme, char *line, int number,
           struct colors_report *report)
{
    char *equal;
    char *key = line;
    char *value;
    size_t length;
    int role;

    while (is_blank(*key) != 0) {
        key++;
    }
    if (*key == '\0' || *key == '#') {
        return;
    }
    equal = strchr(key, '=');
    if (equal == NULL) {
        note_problem(report, number, "the line has no '='");

        return;
    }
    value = equal + 1;
    while (equal > key && is_blank(equal[-1]) != 0) {
        equal--;
    }
    *equal = '\0';
    while (is_blank(*value) != 0) {
        value++;
    }
    length = strlen(value);
    while (length > 0 && is_blank(value[length - 1]) != 0) {
        length--;
    }
    value[length] = '\0';

    if (strcmp(key, "name") == 0) {
        if (colors_name_good(value) == 0) {
            note_problem(report, number, "the scheme name '%s' is not good",
                         value);

            return;
        }
        snprintf(scheme->name, sizeof scheme->name, "%s", value);

        return;
    }
    if (strncmp(key, "palette.", 8) == 0 || strncmp(key, "table.", 6) == 0) {
        int is_table = key[0] == 't';
        const char *digits = key + (is_table != 0 ? 6 : 8);
        char *end = NULL;
        unsigned long index = strtoul(digits, &end, 10);
        struct rgb color;

        if (digits[0] < '0' || digits[0] > '9' || *end != '\0' ||
            index >= COLORS_TABLE_SIZE) {
            note_problem(report, number, "'%s' is not a number from 0 to %d",
                         key, COLORS_TABLE_SIZE - 1);

            return;
        }
        if (colors_parse_color(value, &color) != 0) {
            note_problem(report, number, "'%s' is not a color", value);

            return;
        }
        if (is_table != 0) {
            /* An entry which would repeat a color is refused. */
            if (colors_table_set(scheme, conv_uint(conv_i64(index)),
                                 &color) != 0) {
                note_problem(report, number, "'%s' is a color which another "
                             "entry of the table has", value);
            }
        } else {
            /* The numbers 0 to 15 of the terminal palette are set; the
             * others are worked out from the table. */
            colors_set_palette(scheme, conv_uint(conv_i64(index)), &color);
        }

        return;
    }
    role = colors_role_find(key);
    if (role < 0) {
        note_problem(report, number, "'%s' is not a role", key);

        return;
    }
    if (set_role_from_value(scheme, colors_role_of(role), value) != 0) {
        note_problem(report, number, "the colors of '%s' are not good (use "
                     "'COLOR on COLOR')", key);
    }
}


size_t
colors_parse(struct color_scheme *scheme, const char *text, size_t length,
             struct colors_report *report)
{
    size_t start = 0;
    int number = 1;
    struct color_scheme before = *scheme;

    if (report != NULL) {
        report->count = 0;
        report->first_line = 0;
        report->first_text[0] = '\0';
    }
    while (start < length) {
        size_t end = start;
        size_t next;
        size_t line_length;
        char *line;

        while (end < length && text[end] != '\n') {
            end++;
        }
        next = end < length ? end + 1 : end;
        line_length = end - start;
        if (line_length > 0 && text[end - 1] == '\r') {
            line_length--;
        }
        line = malloc(line_length + 1);
        if (line == NULL) {
            note_problem(report, number, "out of memory");
            break;
        }
        memcpy(line, text + start, line_length);
        line[line_length] = '\0';
        if (strlen(line) != line_length) {
            note_problem(report, number, "the line holds a NUL byte");
        } else {
            parse_line(scheme, line, number, report);
        }
        free(line);
        number++;
        start = next;
    }
    colors_derive_buttons(scheme, &before);

    return report != NULL ? report->count : 0;
}


int
colors_find(char (*dirs)[PATH_MAX], size_t count, const char *name,
            char *path, size_t size)
{
    size_t i;

    if (colors_name_good(name) == 0) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        char candidate[PATH_MAX * 2];
        char *bytes = NULL;
        size_t length = 0;
        int result;

        if (snprintf(candidate, sizeof candidate, "%s/schemes/%s.scheme",
                     dirs[i], name) >= conv_int(sizeof candidate)) {
            continue;
        }
        result = config_read_file(candidate, &bytes, &length);
        if (result == 0) {
            free(bytes);
            if (strlen(candidate) >= size) {
                return 1;
            }
            memcpy(path, candidate, strlen(candidate) + 1);

            return 0;
        }
    }

    return 1;
}


/* Give a new scheme the roles of the pool of the one which it replaces, so
 * that the cells which are on the screen keep their colors. */
static void
keep_pool(struct color_scheme *fresh, const struct color_scheme *old)
{
    memcpy(&fresh->role_fg[ROLE_COUNT], &old->role_fg[ROLE_COUNT],
           sizeof old->role_fg - ROLE_COUNT);
    memcpy(&fresh->role_bg[ROLE_COUNT], &old->role_bg[ROLE_COUNT],
           sizeof old->role_bg - ROLE_COUNT);
    memcpy(&fresh->style[ROLE_COUNT], &old->style[ROLE_COUNT],
           sizeof old->style - ROLE_COUNT);
    memcpy(&fresh->pool_used[ROLE_COUNT], &old->pool_used[ROLE_COUNT],
           sizeof old->pool_used - ROLE_COUNT * sizeof old->pool_used[0]);
    fresh->pool_clock = old->pool_clock;
}


enum colors_status
colors_load(struct color_scheme *scheme, char (*dirs)[PATH_MAX], size_t count,
            const char *name, struct colors_report *report, char *message,
            size_t size)
{
    char path[PATH_MAX * 2];
    char *bytes = NULL;
    size_t length = 0;
    struct color_scheme fresh;
    struct colors_report local;
    struct colors_report *use = report != NULL ? report : &local;
    int result;

    message[0] = '\0';
    use->count = 0;
    use->first_line = 0;
    use->first_text[0] = '\0';
    if (colors_name_good(name) == 0) {
        snprintf(message, size, "'%s' is not a good color scheme name.",
                 name);

        return COLORS_ERROR;
    }
    colors_default(&fresh);
    if (strcmp(name, "default") == 0) {
        keep_pool(&fresh, scheme);
        *scheme = fresh;

        return COLORS_OK;
    }
    if (colors_find(dirs, count, name, path, sizeof path) != 0) {
        snprintf(message, size, "There is no color scheme '%s'.", name);

        return COLORS_NOT_FOUND;
    }
    result = config_read_file(path, &bytes, &length);
    if (result != 0) {
        snprintf(message, size, "%s: the file cannot be read.", path);

        return COLORS_ERROR;
    }
    snprintf(fresh.name, sizeof fresh.name, "%s", name);
    colors_parse(&fresh, bytes, length, use);
    free(bytes);
    /* The scheme is named by its file, whatever a name line says. */
    snprintf(fresh.name, sizeof fresh.name, "%s", name);
    keep_pool(&fresh, scheme);
    *scheme = fresh;
    if (use->count > 0) {
        snprintf(message, size, "Color scheme %s: %zu bad line%s (line %d: "
                 "%s).", name, use->count, use->count == 1 ? "" : "s",
                 use->first_line, use->first_text);

        return COLORS_PROBLEMS;
    }

    return COLORS_OK;
}


enum color_role
colors_role_of(int index)
{
    return conv_uint(index);
}


/* ---- The roles of the pool ---- */

static struct color_scheme *active_scheme;
static struct color_scheme builtin_scheme;
static int builtin_ready;
static unsigned long pool_epoch = 1;


void
colors_activate(struct color_scheme *scheme)
{
    if (scheme != active_scheme) {
        pool_epoch++;
    }
    active_scheme = scheme;
}


struct color_scheme *
colors_active(void)
{
    if (active_scheme != NULL) {
        return active_scheme;
    }
    if (builtin_ready == 0) {
        colors_default(&builtin_scheme);
        builtin_ready = 1;
    }

    return &builtin_scheme;
}


unsigned long
colors_epoch(void)
{
    return pool_epoch;
}


uint8_t
colors_pair_role(unsigned int foreground, unsigned int background,
                 uint8_t style)
{
    struct color_scheme *scheme = colors_active();
    unsigned int role;
    unsigned int found = COLORS_ROLE_MAX;
    unsigned int oldest = ROLE_COUNT;

    foreground %= COLORS_TABLE_SIZE;
    background %= COLORS_TABLE_SIZE;
    for (role = 0; role < COLORS_ROLE_MAX; role++) {
        int pool = role >= ROLE_COUNT;

        if (pool != 0 && scheme->pool_used[role] == 0) {
            if (found == COLORS_ROLE_MAX) {
                found = role;
            }
            continue;
        }
        if (scheme->role_fg[role] == foreground &&
            scheme->role_bg[role] == background &&
            scheme->style[role] == style) {
            if (pool != 0) {
                scheme->pool_clock++;
                scheme->pool_used[role] = scheme->pool_clock;
            }

            return conv_uchar(role);
        }
        if (pool != 0 &&
            scheme->pool_used[role] < scheme->pool_used[oldest]) {
            oldest = role;
        }
    }
    if (found == COLORS_ROLE_MAX) {
        found = oldest;
        pool_epoch++;
    }
    scheme->role_fg[found] = conv_uchar(foreground);
    scheme->role_bg[found] = conv_uchar(background);
    scheme->style[found] = style;
    scheme->pool_clock++;
    scheme->pool_used[found] = scheme->pool_clock;

    return conv_uchar(found);
}


uint8_t
colors_mix_role(uint8_t foreground_role, uint8_t background_role)
{
    const struct color_scheme *scheme = colors_active();

    if (foreground_role == background_role) {
        return foreground_role;
    }

    return colors_pair_role(scheme->role_fg[foreground_role],
                            scheme->role_bg[background_role],
                            scheme->style[foreground_role]);
}


uint8_t
colors_reverse_role(uint8_t role)
{
    const struct color_scheme *scheme = colors_active();

    return colors_pair_role(scheme->role_bg[role], scheme->role_fg[role],
                            scheme->style[role]);
}


uint8_t
colors_role_on_entry(uint8_t role, unsigned int background)
{
    const struct color_scheme *scheme = colors_active();

    return colors_pair_role(scheme->role_fg[role], background,
                            scheme->style[role]);
}


uint8_t
colors_entry_on_role(unsigned int foreground, uint8_t role)
{
    const struct color_scheme *scheme = colors_active();

    return colors_pair_role(foreground, scheme->role_bg[role], 0);
}
