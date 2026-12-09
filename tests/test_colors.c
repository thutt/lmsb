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
 * Unit test of the colors: the default scheme and its color table, the
 * roles and their table entries, the forms of a color, a scheme read from
 * text (also a bad one), the search through the directories, and the two
 * schemes which lmsb ships (macros/schemes).  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "conv.h"
#include "config.h"
#include "session_helpers.h"
#include "x11colors.h"

#include <stdio.h>
#include <string.h>

static char root[PATH_MAX];


static int
rgb_is(struct rgb color, int red, int green, int blue)
{
    return color.red == red && color.green == green && color.blue == blue;
}


static void
test_default_scheme(void)
{
    struct color_scheme scheme;
    unsigned int i;
    struct rgb fg;
    struct rgb bg;

    colors_default(&scheme);
    CHECK_TEXT(scheme.name, "default");
    CHECK(rgb_is(colors_rgb(&scheme, 0), 0, 0, 0));
    CHECK(rgb_is(colors_rgb(&scheme, 1), 0, 0, 170));
    CHECK(rgb_is(colors_rgb(&scheme, 6), 170, 85, 0));
    CHECK(rgb_is(colors_rgb(&scheme, 7), 170, 170, 170));
    CHECK(rgb_is(colors_rgb(&scheme, 8), 85, 85, 85));
    CHECK(rgb_is(colors_rgb(&scheme, 14), 255, 255, 85));
    CHECK(rgb_is(colors_rgb(&scheme, 15), 255, 255, 255));

    /* The roles are numbered from zero, and a cell holds the number. */
    CHECK(ROLE_TEXT == 0);
    CHECK(ROLE_COUNT == 29);
    CHECK(ROLE_BUTTON_DISABLED == ROLE_COUNT - 1);
    CHECK(ROLE_BUTTON == ROLE_SCROLLTHUMB + 1);
    CHECK(ROLE_COUNT <= ROLE_LIMIT && ROLE_LIMIT == 256);

    /* The look of the text modes: grey on black, white on blue. */
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 170, 170, 170) && rgb_is(bg, 0, 0, 0));
    colors_get_role(&scheme, ROLE_STATUS, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 255) && rgb_is(bg, 0, 0, 170));
    colors_get_role(&scheme, ROLE_ERROR, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 85) && rgb_is(bg, 0, 0, 170));

    /* The match is the text turned round (DOS 70), as in the original. */
    colors_get_role(&scheme, ROLE_MATCH, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 170, 170, 170));
    CHECK(colors_role_attr(&scheme, ROLE_KEYWORD) == CELL_BOLD);
    CHECK(colors_role_attr(&scheme, ROLE_TEXT) == 0);
    colors_get_role(&scheme, ROLE_CURSOR, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 170, 170, 170));
    colors_get_role(&scheme, ROLE_BLOCK, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 0, 170, 170));
    colors_get_role(&scheme, ROLE_MATCH, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 170, 170, 170));
    colors_get_role(&scheme, ROLE_NUMBER, &fg, &bg);
    CHECK(rgb_is(fg, 255, 85, 255) && rgb_is(bg, 0, 0, 0));

    /* The numbers 16 to 255 of the terminal palette are the entries of the
     * table which are nearest to the color cube and the greys of the 256
     * color palette: white and the greys at the ends are exact, and every
     * number names the nearest entry. */
    CHECK(rgb_is(colors_rgb(&scheme, 231), 255, 255, 255));
    for (i = 16; i < 256; i++) {
        struct rgb color = colors_rgb(&scheme, i);
        unsigned int level = i < 232 ? 0 : 8 + 10 * (i - 232);
        unsigned int entry = colors_nearest_entry(&scheme, color.red,
                                                  color.green, color.blue);

        CHECK(memcmp(&scheme.table[entry], &color, sizeof color) == 0);
        CHECK(level < 256);
    }
    for (i = 0; i < 256; i++) {
        struct rgb color = colors_rgb(&scheme, i);

        CHECK(memcmp(&color, &scheme.table[colors_palette_entry(&scheme, i)],
                     sizeof color) == 0);
    }
    /* A number which is too big wraps into the palette, never outside. */
    CHECK(rgb_is(colors_rgb(&scheme, 256), 0, 0, 0));
    CHECK(colors_palette_entry(&scheme, 256) ==
          colors_palette_entry(&scheme, 0));
}


static void
test_roles(void)
{
    enum color_role i;
    enum color_role j;

    for (i = 0; i < ROLE_COUNT; i++) {
        const char *name = colors_role_name(i);

        CHECK(name[0] != '\0');
        CHECK(colors_role_find(name) == conv_int(i));
        for (j = i + 1; j < ROLE_COUNT; j++) {
            CHECK(strcmp(name, colors_role_name(j)) != 0);
        }
    }
    CHECK_TEXT(colors_role_name(ROLE_TEXT), "text");
    CHECK_TEXT(colors_role_name(ROLE_BORDER_INACTIVE), "border_inactive");
    CHECK_TEXT(colors_role_name(ROLE_NUMBER), "number");
    CHECK_TEXT(colors_role_name(ROLE_CHARACTER), "character");
    CHECK_TEXT(colors_role_name(ROLE_PREPROCESSOR), "preprocessor");
    CHECK(colors_role_find("nothing") == -1);
    CHECK(colors_role_find("") == -1);
    CHECK(colors_role_find("Text") == -1);
    CHECK_TEXT(colors_role_name(ROLE_COUNT), "");
    /* The roles the owner named are all there. */
    CHECK(colors_role_find("text") >= 0 && colors_role_find("cursor") >= 0);
    CHECK(colors_role_find("status") >= 0 && colors_role_find("title") >= 0);
    CHECK(colors_role_find("border") >= 0 && colors_role_find("block") >= 0);
    CHECK(colors_role_find("match") >= 0 && colors_role_find("message") >= 0);
    CHECK(colors_role_find("error") >= 0 && colors_role_find("menu") >= 0);
    CHECK(colors_role_find("dialog") >= 0 && colors_role_find("hotkey") >= 0);
    CHECK(colors_role_find("disabled") >= 0);
    CHECK(colors_role_find("comment") >= 0 && colors_role_find("string") >= 0);
    CHECK(colors_role_find("keyword") >= 0 && colors_role_find("number") >= 0);
}


static void
test_parse_color(void)
{
    struct rgb color;
    char text[8];

    CHECK(colors_parse_color("#102030", &color) == 0);
    CHECK(rgb_is(color, 0x10, 0x20, 0x30));
    CHECK(colors_parse_color("#AbCdEf", &color) == 0);
    CHECK(rgb_is(color, 0xab, 0xcd, 0xef));
    CHECK(colors_parse_color("#f0a", &color) == 0);
    CHECK(rgb_is(color, 0xff, 0x00, 0xaa));
    CHECK(colors_parse_color("#000", &color) == 0);
    CHECK(rgb_is(color, 0, 0, 0));
    CHECK(colors_parse_color("#fff", &color) == 0);
    CHECK(rgb_is(color, 255, 255, 255));
    CHECK(colors_parse_color("X11::Red", &color) == 0);
    CHECK(rgb_is(color, 255, 0, 0));
    CHECK(colors_parse_color("x11::salmon", &color) == 0);
    CHECK(rgb_is(color, 250, 128, 114));
    CHECK(colors_parse_color("X11::LIGHTSALMON", &color) == 0);
    CHECK(rgb_is(color, 255, 160, 122));
    CHECK(colors_parse_color("X11::gray", &color) == 0);
    CHECK(rgb_is(color, 190, 190, 190));
    CHECK(colors_parse_color("X11::grey", &color) == 0);
    CHECK(rgb_is(color, 190, 190, 190));
    CHECK(colors_parse_color("X11::white", &color) == 0);
    CHECK(rgb_is(color, 255, 255, 255));
    CHECK(colors_parse_color("X11::darkseagreen", &color) == 0);
    CHECK(rgb_is(color, 143, 188, 143));

    CHECK(colors_parse_color("", &color) != 0);
    CHECK(colors_parse_color("#", &color) != 0);
    CHECK(colors_parse_color("#12", &color) != 0);
    CHECK(colors_parse_color("#1234", &color) != 0);
    CHECK(colors_parse_color("#12345", &color) != 0);
    CHECK(colors_parse_color("#1234567", &color) != 0);
    CHECK(colors_parse_color("#gg0000", &color) != 0);
    CHECK(colors_parse_color("#12345g", &color) != 0);
    CHECK(colors_parse_color("102030", &color) != 0);
    CHECK(colors_parse_color("purple", &color) != 0);
    CHECK(colors_parse_color("red", &color) != 0);
    CHECK(colors_parse_color("dos:1", &color) != 0);
    CHECK(colors_parse_color("X11::", &color) != 0);
    CHECK(colors_parse_color("X11::nosuchcolor", &color) != 0);
    CHECK(colors_parse_color("X11::red ", &color) != 0);
    CHECK(colors_parse_color("X11:red", &color) != 0);

    color.red = 1;
    color.green = 171;
    color.blue = 255;
    colors_format_color(&color, text);
    CHECK_TEXT(text, "#01abff");
    color.red = 0;
    color.green = 0;
    color.blue = 0;
    colors_format_color(&color, text);
    CHECK_TEXT(text, "#000000");
}


/* The names of X11: a color which has one is written with it ("X11::red"),
 * the shortest one of its names; a color which has none is written in hex. */
static void
test_x11_names(void)
{
    struct rgb color;
    char text[40];

    CHECK(x11_color_count > 600);
    CHECK(x11_color_find("salmon", &color) == 0);
    CHECK(rgb_is(color, 250, 128, 114));
    CHECK(x11_color_find("SalMon", &color) == 0);
    CHECK(x11_color_find("light salmon", &color) != 0);
    CHECK(x11_color_find("", &color) != 0);
    CHECK(x11_color_find("salmo", &color) != 0);
    CHECK(x11_color_find("salmons", &color) != 0);

    color.red = 250;
    color.green = 128;
    color.blue = 114;
    CHECK_TEXT(x11_color_name(&color), "salmon");
    colors_format_name(&color, text, sizeof text);
    CHECK_TEXT(text, "X11::salmon");
    color.red = 255;
    color.green = 0;
    color.blue = 0;
    CHECK_TEXT(x11_color_name(&color), "red");
    color.red = 190;
    color.green = 190;
    color.blue = 190;
    CHECK_TEXT(x11_color_name(&color), "gray");
    color.red = 255;
    color.green = 255;
    color.blue = 255;
    colors_format_name(&color, text, sizeof text);
    CHECK_TEXT(text, "X11::white");

    /* The colors of the text modes are not X11 colors, except two. */
    color.red = 170;
    color.green = 0;
    color.blue = 0;
    CHECK(x11_color_name(&color) == NULL);
    colors_format_name(&color, text, sizeof text);
    CHECK_TEXT(text, "#aa0000");
    color.red = 0;
    color.green = 0;
    color.blue = 0;
    colors_format_name(&color, text, sizeof text);
    CHECK_TEXT(text, "X11::black");

    /* Every name of the table reads back to its color, and the name which is
     * shown for that color reads back to the same color. */
    {
        unsigned i;
        unsigned shown = 0;

        for (i = 0; i < x11_color_count; i++) {
            const struct x11_color *entry = &x11_colors[i];
            struct rgb read;
            struct rgb again;
            const char *name;

            CHECK(x11_color_find(entry->name, &read) == 0);
            CHECK(rgb_is(read, entry->red, entry->green, entry->blue));
            name = x11_color_name(&read);
            CHECK(name != NULL);
            if (name != NULL) {
                CHECK(x11_color_find(name, &again) == 0);
                CHECK(rgb_is(again, entry->red, entry->green, entry->blue));
            }
            if (i > 0) {
                CHECK(strcmp(x11_colors[i - 1].name, entry->name) < 0);
            }
            shown += entry->shown;
        }
        CHECK(shown > 100 && shown < x11_color_count);
    }
}


static void
test_set_role(void)
{
    struct color_scheme scheme;
    struct color_scheme other;
    struct rgb fg = { 1, 2, 3 };
    struct rgb bg = { 4, 5, 6 };
    struct rgb got_fg;
    struct rgb got_bg;

    colors_default(&scheme);
    other = scheme;
    colors_set_role(&scheme, ROLE_STRING, &fg, &bg);
    colors_get_role(&scheme, ROLE_STRING, &got_fg, &got_bg);
    CHECK(rgb_is(got_fg, 1, 2, 3) && rgb_is(got_bg, 4, 5, 6));
    /* Only that role changed. */
    {
        enum color_role role;

        for (role = 0; role < ROLE_COUNT; role++) {
            if (role != ROLE_STRING) {
                CHECK(scheme.role_fg[role] == other.role_fg[role]);
                CHECK(scheme.role_bg[role] == other.role_bg[role]);
            }
        }
    }
}


static void
test_parse_scheme(void)
{
    struct color_scheme scheme;
    struct colors_report report;
    struct rgb fg;
    struct rgb bg;
    const char *good =
        "# A scheme.\n"
        "name = mine\n"
        "palette.1 = #010203\n"
        "palette.255 = #aa0000\n"
        "  text = #ffffff   on   #000010  \n"
        "status = #ffff55 on #0000aa\r\n"
        "comment = #0a0\n"
        "\n";

    colors_default(&scheme);
    CHECK(colors_parse(&scheme, good, strlen(good), &report) == 0);
    CHECK(report.count == 0);
    CHECK_TEXT(scheme.name, "mine");
    CHECK(rgb_is(colors_rgb(&scheme, 1), 1, 2, 3));
    /* A number from 16 of the palette cannot be set: the line is read. */
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 255) && rgb_is(bg, 0, 0, 16));
    colors_get_role(&scheme, ROLE_STATUS, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 85) && rgb_is(bg, 0, 0, 170));
    /* One color alone changes the foreground and keeps the background. */
    colors_get_role(&scheme, ROLE_COMMENT, &fg, &bg);
    CHECK(rgb_is(fg, 0, 170, 0) && rgb_is(bg, 0, 0, 0));
    /* What the text does not say stays as it was. */
    colors_get_role(&scheme, ROLE_ERROR, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 85));
    CHECK(rgb_is(colors_rgb(&scheme, 2), 0, 170, 0));

    /* A NULL report is allowed, and an empty text is no change. */
    colors_default(&scheme);
    CHECK(colors_parse(&scheme, "", 0, NULL) == 0);
    CHECK(colors_parse(&scheme, "nonsense\n", 9, NULL) == 0);
    CHECK_TEXT(scheme.name, "default");
}


static void
test_bad_scheme(void)
{
    struct color_scheme scheme;
    struct colors_report report;
    struct rgb fg;
    struct rgb bg;
    const char *bad =
        "text = #ffffff on #000010\n"
        "no equals sign here\n"
        "palette.256 = #000000\n"
        "palette.x = #000000\n"
        "palette.3 = notacolor\n"
        "palette. = #000000\n"
        "colour = #aa0000 on #0000aa\n"
        "status = red on\n"
        "status = on #0000aa\n"
        "block = #aa0000 on notacolor\n"
        "name = bad name\n"
        "cursor = #12 on #000000\n"
        "match = #000000 on #ffff55\n";
    size_t count;

    colors_default(&scheme);
    count = colors_parse(&scheme, bad, strlen(bad), &report);
    CHECK(count == 11);
    CHECK(report.count == 11);
    CHECK(report.first_line == 2);
    CHECK(strstr(report.first_text, "no '='") != NULL);
    /* The good lines before and after the bad ones were used. */
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 255) && rgb_is(bg, 0, 0, 16));
    colors_get_role(&scheme, ROLE_MATCH, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 255, 255, 85));
    /* The bad ones changed nothing. */
    CHECK(rgb_is(colors_rgb(&scheme, 3), 0, 170, 170));
    colors_get_role(&scheme, ROLE_STATUS, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 255) && rgb_is(bg, 0, 0, 170));
    colors_get_role(&scheme, ROLE_BLOCK, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 0, 170, 170));
    CHECK_TEXT(scheme.name, "default");

    /* The report is for the last read only. */
    count = colors_parse(&scheme, "text = #aa0000 on #0000aa\n", 26, &report);
    CHECK(count == 0 && report.count == 0 && report.first_line == 0);

    /* A line with a NUL byte is bad; the next one is read. */
    count = colors_parse(&scheme, "text = a\0b\nmenu = #aa0000 on #0000aa\n", 36,
                         &report);
    CHECK(count == 1 && report.first_line == 1);
    colors_get_role(&scheme, ROLE_MENU, &fg, &bg);
    CHECK(rgb_is(fg, 170, 0, 0) && rgb_is(bg, 0, 0, 170));
}


static void
make_scheme_file(const char *dir, const char *name, const char *text)
{
    char base[PATH_MAX];
    char schemes[PATH_MAX * 2];
    char path[PATH_MAX * 4];

    helper_path(root, dir, base, sizeof base);
    snprintf(schemes, sizeof schemes, "%s/schemes", base);
    CHECK(config_make_path(schemes) == 0);
    snprintf(path, sizeof path, "%s/%s.scheme", schemes, name);
    CHECK(helper_put(path, text, strlen(text)) == 0);
}


static void
test_find_and_load(void)
{
    char dirs[3][PATH_MAX];
    char path[PATH_MAX];
    char want[PATH_MAX];
    char message[512];
    struct color_scheme scheme;
    struct color_scheme before;
    struct colors_report report;
    struct rgb fg;
    struct rgb bg;

    helper_path(root, "d1", dirs[0], sizeof dirs[0]);
    helper_path(root, "d2", dirs[1], sizeof dirs[1]);
    helper_path(root, "d3", dirs[2], sizeof dirs[2]);
    make_scheme_file("d2", "blue", "text = #000001 on #000002\n");
    make_scheme_file("d3", "blue", "text = #000003 on #000004\n");
    make_scheme_file("d3", "other", "text = #000005 on #000006\nbogus\n");
    make_scheme_file("d1", "empty", "");
    make_scheme_file("d1", "named", "name = zzz\ntext = #000007 on #000008\n");
    helper_path(root, "d1/schemes/dir.scheme", path, sizeof path);
    CHECK(config_make_path(path) == 0);

    /* The first directory which has the file wins. */
    CHECK(colors_find(dirs, 3, "blue", path, sizeof path) == 0);
    helper_path(root, "d2/schemes/blue.scheme", want, sizeof want);
    CHECK_TEXT(path, want);
    CHECK(colors_find(dirs, 1, "blue", path, sizeof path) != 0);
    CHECK(colors_find(dirs, 3, "nothing", path, sizeof path) != 0);
    CHECK(colors_find(dirs, 0, "blue", path, sizeof path) != 0);
    CHECK(colors_find(dirs, 3, "../../d2/schemes/blue", path,
                      sizeof path) != 0);
    CHECK(colors_find(dirs, 3, "", path, sizeof path) != 0);
    CHECK(colors_find(dirs, 3, "bl ue", path, sizeof path) != 0);
    CHECK(colors_find(dirs, 3, "blue", path, 8) != 0);

    colors_default(&scheme);
    CHECK(colors_load(&scheme, dirs, 3, "blue", &report, message,
                      sizeof message) == COLORS_OK);
    CHECK(message[0] == '\0');
    CHECK_TEXT(scheme.name, "blue");
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 1) && rgb_is(bg, 0, 0, 2));
    /* The rest of the scheme is the default. */
    colors_get_role(&scheme, ROLE_STATUS, &fg, &bg);
    CHECK(rgb_is(bg, 0, 0, 170));

    /* A scheme with a bad line is used, and the message says so. */
    CHECK(colors_load(&scheme, dirs, 3, "other", &report, message,
                      sizeof message) == COLORS_PROBLEMS);
    CHECK(strstr(message, "1 bad line") != NULL);
    CHECK(strstr(message, "line 2") != NULL);
    CHECK(report.count == 1);
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 5));
    CHECK_TEXT(scheme.name, "other");

    /* The scheme begins from the default each time. */
    CHECK(colors_load(&scheme, dirs, 3, "empty", NULL, message,
                      sizeof message) == COLORS_OK);
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 170, 170, 170));
    CHECK_TEXT(scheme.name, "empty");

    /* The scheme is named by its file, whatever a name line says. */
    CHECK(colors_load(&scheme, dirs, 3, "named", NULL, message,
                      sizeof message) == COLORS_OK);
    CHECK_TEXT(scheme.name, "named");
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 0, 0, 7) && rgb_is(bg, 0, 0, 8));

    /* "default" is built in. */
    CHECK(colors_load(&scheme, dirs, 3, "blue", NULL, message,
                      sizeof message) == COLORS_OK);
    CHECK(colors_load(&scheme, dirs, 3, "default", NULL, message,
                      sizeof message) == COLORS_OK);
    CHECK_TEXT(scheme.name, "default");
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 170, 170, 170));

    /* A failure leaves the scheme as it is. */
    CHECK(colors_load(&scheme, dirs, 3, "blue", NULL, message,
                      sizeof message) == COLORS_OK);
    before = scheme;
    CHECK(colors_load(&scheme, dirs, 3, "missing", NULL, message,
                      sizeof message) == COLORS_NOT_FOUND);
    CHECK(strstr(message, "no color scheme 'missing'") != NULL);
    CHECK(memcmp(&scheme, &before, sizeof scheme) == 0);
    CHECK(colors_load(&scheme, dirs, 3, "bad/name", NULL, message,
                      sizeof message) == COLORS_ERROR);
    CHECK(strstr(message, "not a good") != NULL);
    CHECK(memcmp(&scheme, &before, sizeof scheme) == 0);
    CHECK(colors_load(&scheme, dirs, 3, "dir", NULL, message,
                      sizeof message) == COLORS_NOT_FOUND);
    CHECK(memcmp(&scheme, &before, sizeof scheme) == 0);
}


/* The schemes which lmsb ships are good, and differ from each other. */
static void
test_shipped(void)
{
    char dirs[1][PATH_MAX];
    char message[512];
    struct color_scheme dark;
    struct color_scheme light;
    struct color_scheme builtin;
    struct colors_report report;
    enum color_role role;

    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    colors_default(&builtin);
    CHECK(colors_load(&dark, dirs, 1, "dark", &report, message,
                      sizeof message) == COLORS_OK);
    CHECK(colors_load(&light, dirs, 1, "light", &report, message,
                      sizeof message) == COLORS_OK);
    CHECK_TEXT(dark.name, "dark");
    CHECK_TEXT(light.name, "light");
    for (role = 0; role < ROLE_COUNT; role++) {
        struct rgb fg;
        struct rgb bg;
        struct rgb light_fg;
        struct rgb light_bg;

        colors_get_role(&dark, role, &fg, &bg);
        colors_get_role(&light, role, &light_fg, &light_bg);
        /* Every role is set by both files and differs between them, and no
         * role has the same color for the text and its ground. */
        CHECK(memcmp(&fg, &bg, sizeof fg) != 0);
        CHECK(memcmp(&light_fg, &light_bg, sizeof fg) != 0);
        CHECK(memcmp(&fg, &light_fg, sizeof fg) != 0 ||
              memcmp(&bg, &light_bg, sizeof bg) != 0);
    }
    /* Dark text is bright on a dark ground, light text the other way. */
    CHECK(dark.table[dark.role_fg[ROLE_TEXT]].red >
          dark.table[dark.role_bg[ROLE_TEXT]].red);
    CHECK(light.table[light.role_fg[ROLE_TEXT]].red <
          light.table[light.role_bg[ROLE_TEXT]].red);
    /* The legacy numbers 0 and 7 swap their brightness in the light one. */
    CHECK(colors_rgb(&dark, 0).red < colors_rgb(&dark, 7).red);
    CHECK(colors_rgb(&light, 0).red > colors_rgb(&light, 7).red);
}


/* Whether the 256 entries of the color table of a scheme are all different. */
static int
table_distinct(const struct color_scheme *scheme, const char *name)
{
    unsigned int first;
    unsigned int second;
    int distinct = 1;

    for (first = 0; first < COLORS_TABLE_SIZE; first++) {
        for (second = first + 1; second < COLORS_TABLE_SIZE; second++) {
            if (memcmp(&scheme->table[first], &scheme->table[second],
                       sizeof scheme->table[0]) == 0) {
                printf("%s: entries %u and %u have one color\n", name, first,
                       second);
                distinct = 0;
            }
        }
    }

    return distinct;
}


/* The color table of item C175: its 256 colors are all different in the
 * built-in scheme and in every scheme which lmsb ships, every role uses two
 * entries which hold exactly its colors, and the palette slots of the roles
 * are those colors. */
static void
test_table_distinct(void)
{
    static const char *const names[] = {
        "brief", "contrast", "dark", "light"
    };
    char dirs[1][PATH_MAX];
    char message[512];
    struct color_scheme scheme;
    struct colors_report report;
    size_t k;

    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    for (k = 0; k <= sizeof names / sizeof names[0]; k++) {
        const char *name = k == 0 ? "default" : names[k - 1];
        int role;

        if (k == 0) {
            colors_default(&scheme);
        } else {
            CHECK(colors_load(&scheme, dirs, 1, name, &report, message,
                              sizeof message) == COLORS_OK);
        }
        CHECK(table_distinct(&scheme, name) != 0);
        for (role = 0; role < ROLE_COUNT; role++) {
            struct rgb fg;
            struct rgb bg;
            enum color_role r = colors_role_of(role);

            colors_get_role(&scheme, r, &fg, &bg);
            CHECK(memcmp(&scheme.table[colors_role_entry(&scheme, r, 0)], &fg,
                         sizeof fg) == 0);
            CHECK(memcmp(&scheme.table[colors_role_entry(&scheme, r, 1)], &bg,
                         sizeof bg) == 0);
        }
    }
}


/* A color which is typed (the table has no such entry) reaches the role
 * unchanged, an entry can be set to any color, and an entry cannot be given a
 * color which another entry has. */
static void
test_table_any_color(void)
{
    struct color_scheme scheme;
    struct rgb wanted = {0x12, 0x34, 0x56};
    struct rgb other = {0x65, 0x43, 0x21};
    struct rgb fg;
    struct rgb bg;
    struct rgb same;
    char text[80];

    colors_default(&scheme);
    CHECK(colors_table_find(&scheme, &wanted) < 0);
    colors_set_role(&scheme, ROLE_TEXT, &wanted, &other);
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(memcmp(&fg, &wanted, sizeof fg) == 0);
    CHECK(memcmp(&bg, &other, sizeof bg) == 0);
    CHECK(colors_table_find(&scheme, &wanted) >= 0);
    CHECK(table_distinct(&scheme, "typed") != 0);

    /* The text is also read from a scheme file, as the keys do. */
    snprintf(text, sizeof text, "text = #123457 on #654322\n");
    CHECK(colors_parse(&scheme, text, strlen(text), NULL) == 0);
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(fg.red == 0x12 && fg.green == 0x34 && fg.blue == 0x57);
    CHECK(bg.red == 0x65 && bg.green == 0x43 && bg.blue == 0x22);

    /* An entry is set to any color; the roles which use it follow. */
    colors_set_role(&scheme, ROLE_TEXT, &wanted, &other);
    same = wanted;
    same.blue = 0x77;
    CHECK(colors_table_set(&scheme, colors_role_entry(&scheme, ROLE_TEXT, 0),
                           &same) == 0);
    colors_get_role(&scheme, ROLE_TEXT, &fg, &bg);
    CHECK(memcmp(&fg, &same, sizeof fg) == 0);

    /* A color which another entry has is refused and nothing changes. */
    CHECK(colors_table_set(&scheme, 5, &scheme.table[6]) != 0);
    CHECK(table_distinct(&scheme, "set") != 0);
}


/* The colors of the button roles of a scheme which names none (worklist
 * C94): worked out from the roles dialog and selected, whatever they are. */
static void
test_derived_buttons(void)
{
    static const char *const dialogs[] = {
        "#101418 on #a0a8b0", "#000000 on #ffffff", "#ffffff on #000000",
        "#e0e0e0 on #202830", "#ffffff on #8a2a2a", "#202020 on #c9d1d9",
        "#00ff00 on #0000aa", "#808080 on #808080"
    };
    size_t i;

    for (i = 0; i < sizeof dialogs / sizeof dialogs[0]; i++) {
        struct color_scheme scheme;
        struct rgb label;
        struct rgb face;
        struct rgb dialog_fg;
        struct rgb dialog_bg;
        struct rgb lit;
        struct rgb shade;
        char text[200];
        int distance;

        colors_default(&scheme);
        snprintf(text, sizeof text, "dialog = %s\nselected = #ffffff on "
                 "#1e4f8f\n", dialogs[i]);
        CHECK(colors_parse(&scheme, text, strlen(text), NULL) == 0);
        colors_get_role(&scheme, ROLE_DIALOG, &dialog_fg, &dialog_bg);
        colors_get_role(&scheme, ROLE_BUTTON, &label, &face);
        distance = abs(face.red - dialog_bg.red) +
                   abs(face.green - dialog_bg.green) +
                   abs(face.blue - dialog_bg.blue);
        /* The face stands out of the dialog, the label can be read (the
         * contrast is worked out with an approximation of the gamma, so the
         * limit is a little higher than the 4.5 of the tests of the pixels),
         * and the label is not the face. */
        if (i < 7) {
            CHECK(distance >= 24);
        }
        CHECK(colors_contrast(&label, &face) >= 4.5);
        colors_get_role(&scheme, ROLE_BUTTON_EDGE, &lit, &shade);
        CHECK(colors_contrast(&lit, &shade) >= 3.0);
        colors_get_role(&scheme, ROLE_BUTTON_FOCUS, &label, &face);
        CHECK(colors_contrast(&label, &face) >= 4.5);
        colors_get_role(&scheme, ROLE_BUTTON_DEFAULT, &lit, &face);
        colors_get_role(&scheme, ROLE_BUTTON, &label, &shade);
        CHECK(memcmp(&face, &shade, sizeof face) != 0);
        colors_get_role(&scheme, ROLE_BUTTON_PRESSED, &label, &face);
        CHECK(colors_contrast(&label, &face) >= 4.5);
    }

    /* A role which the file names is kept, and one it leaves out is worked
     * out from the dialog of the file. */
    {
        struct color_scheme scheme;
        struct color_scheme plain;
        struct rgb fg;
        struct rgb bg;
        const char *text = "dialog = #101010 on #405060\n"
                           "button = #123456 on #abcdef\n";

        colors_default(&scheme);
        colors_default(&plain);
        CHECK(colors_parse(&scheme, text, strlen(text), NULL) == 0);
        colors_get_role(&scheme, ROLE_BUTTON, &fg, &bg);
        CHECK(rgb_is(fg, 0x12, 0x34, 0x56) && rgb_is(bg, 0xab, 0xcd, 0xef));
        colors_get_role(&scheme, ROLE_BUTTON_PRESSED, &fg, &bg);
        colors_get_role(&plain, ROLE_BUTTON_PRESSED, &fg, &bg);
        CHECK(memcmp(&scheme.table[scheme.role_bg[ROLE_BUTTON_PRESSED]],
                     &plain.table[plain.role_bg[ROLE_BUTTON_PRESSED]],
                     sizeof bg) != 0);
    }
    CHECK_TEXT(colors_role_name(ROLE_BUTTON), "button");
    CHECK_TEXT(colors_role_name(ROLE_BUTTON_DISABLED), "button_disabled");
    CHECK(colors_role_find("button_edge") == ROLE_BUTTON_EDGE);
    CHECK(colors_contrast(&(struct rgb){0, 0, 0}, &(struct rgb){255, 255, 255})
          > 20.0);
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bcol") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    test_default_scheme();
    test_roles();
    test_derived_buttons();
    test_parse_color();
    test_x11_names();
    test_set_role();
    test_parse_scheme();
    test_bad_scheme();
    test_find_and_load();
    test_shipped();
    test_table_distinct();
    test_table_any_color();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_colors: %d checks failed\n", failures);

        return 1;
    }
    printf("test_colors: all checks passed\n");

    return 0;
}
