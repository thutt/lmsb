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
 * Unit test of the text attributes and of the color pieces of the command
 * Color which need no editor: the attribute field of a cell and the styled
 * functions of the screen, the styles of the roles (read from a scheme text,
 * errors, the one function which gives the attribute), the styles on a screen,
 * the overrides of the configuration (the form, the check of the value of the
 * key, the round trip through a file, bad values skipped at the start), the
 * list of the schemes, the schemes which are shipped, and the choice of the
 * bold face of the front end.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "config.h"
#include "fontface.h"
#include "layer.h"
#include "macro_colors2.h"
#include "macro_config.h"
#include "screen.h"
#include "session_helpers.h"

#include <stdlib.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char root[PATH_MAX];


static int
rgb_is(struct rgb color, int red, int green, int blue)
{
    return color.red == red && color.green == green && color.blue == blue;
}


static void
test_cells(void)
{
    struct screen *screen = screen_new(10, 3);
    const struct cell *cell;

    CHECK(screen != NULL);
    CHECK(CELL_BOLD != CELL_ITALIC && CELL_ITALIC != CELL_UNDERLINE &&
          CELL_BOLD != CELL_UNDERLINE);
    CHECK((CELL_BOLD & CELL_ITALIC) == 0 && (CELL_BOLD & CELL_UNDERLINE) == 0 &&
          (CELL_ITALIC & CELL_UNDERLINE) == 0);

    /* A new cell is plain. */
    CHECK(screen_cell(screen, 0, 0)->attr == 0);

    /* The old functions make plain cells, also over a styled one. */
    screen_put_styled(screen, 1, 0, 'a', 3, 4, CELL_BOLD | CELL_UNDERLINE);
    cell = screen_cell(screen, 1, 0);
    CHECK(cell->ch == 'a' && cell->fg == 3 && cell->bg == 4 &&
          cell->attr == (CELL_BOLD | CELL_UNDERLINE));
    screen_put(screen, 1, 0, 'b', 5, 6);
    CHECK(cell->ch == 'b' && cell->fg == 5 && cell->bg == 6 &&
          cell->attr == 0);

    /* Styled text and fill. */
    CHECK(screen_text_styled(screen, 2, 1, "xyz", 1, 2, CELL_BOLD) == 3);
    CHECK(screen_cell(screen, 2, 1)->attr == CELL_BOLD);
    CHECK(screen_cell(screen, 4, 1)->ch == 'z' &&
          screen_cell(screen, 4, 1)->attr == CELL_BOLD);
    CHECK(screen_cell(screen, 5, 1)->attr == 0);
    CHECK(screen_text(screen, 2, 1, "q", 1, 2) == 1);
    CHECK(screen_cell(screen, 2, 1)->attr == 0);
    CHECK(screen_cell(screen, 3, 1)->attr == CELL_BOLD);
    screen_fill_styled(screen, 0, 2, 4, 1, '-', 7, 0, CELL_ITALIC);
    CHECK(screen_cell(screen, 3, 2)->attr == CELL_ITALIC);
    CHECK(screen_cell(screen, 4, 2)->attr == 0);
    screen_fill(screen, 0, 2, 4, 1, '=', 7, 0);
    CHECK(screen_cell(screen, 3, 2)->attr == 0);

    /* Text which does not fit is cut off, as before. */
    CHECK(screen_text_styled(screen, 8, 0, "abcdef", 1, 2, CELL_BOLD) == 2);

    /* A resize keeps the attributes, and new cells are plain. */
    screen_put_styled(screen, 9, 2, 'k', 1, 2, CELL_UNDERLINE);
    CHECK(screen_resize(screen, 12, 4) == 0);
    CHECK(screen_cell(screen, 9, 2)->attr == CELL_UNDERLINE);
    CHECK(screen_cell(screen, 11, 3)->attr == 0);
    screen_free(screen);
}


static void
test_style_words(void)
{
    uint8_t attr = 99;
    char text[64];

    CHECK(colors_parse_style("bold", &attr) == 0 && attr == CELL_BOLD);
    CHECK(colors_parse_style("Underline  ITALIC", &attr) == 0 &&
          attr == (CELL_UNDERLINE | CELL_ITALIC));
    CHECK(colors_parse_style("bold underline italic", &attr) == 0 &&
          attr == (CELL_BOLD | CELL_UNDERLINE | CELL_ITALIC));
    CHECK(colors_parse_style("plain", &attr) == 0 && attr == 0);
    CHECK(colors_parse_style("", &attr) == 0 && attr == 0);
    attr = 99;
    CHECK(colors_parse_style("bold blink", &attr) != 0);
    CHECK(colors_parse_style("boldly", &attr) != 0);
    CHECK(colors_parse_style("bol", &attr) != 0);
    colors_format_style(0, text, sizeof text);
    CHECK_TEXT(text, "plain");
    colors_format_style(CELL_BOLD, text, sizeof text);
    CHECK_TEXT(text, "bold");
    colors_format_style(CELL_BOLD | CELL_ITALIC | CELL_UNDERLINE, text,
                        sizeof text);
    CHECK_TEXT(text, "bold italic underline");
    colors_format_style(CELL_UNDERLINE, text, sizeof text);
    CHECK_TEXT(text, "underline");
}


static void
test_role_styles(void)
{
    struct color_scheme scheme;
    struct colors_report report;
    struct rgb fg;
    struct rgb bg;
    const char text[] =
        "keyword = #aa0000 on #0000aa bold\n"
        "comment = #aaaaaa on #000000 italic underline\n"
        "string = #123456\n"
        "number = bold\n"
        "title = #ffffff on #000000 Bold\n"
        "error = #ff5555 on #000000 plain\n"
        "menu = #000000 on #aaaaaa bold underline\n";
    const char bad[] =
        "keyword = #aa0000 on #0000aa bold blink\n"
        "string = #aa0000 on #0000aa bold bold\n"
        "match = bold on bold\n"
        "block =\n"
        "hotkey = underline #aa0000 on #0000aa\n";

    colors_default(&scheme);
    CHECK(colors_role_attr(&scheme, ROLE_KEYWORD) == CELL_BOLD);
    CHECK(colors_parse(&scheme, text, sizeof text - 1, &report) == 0);
    CHECK(colors_role_attr(&scheme, ROLE_KEYWORD) == CELL_BOLD);
    colors_get_role(&scheme, ROLE_KEYWORD, &fg, &bg);
    CHECK(rgb_is(fg, 170, 0, 0) && rgb_is(bg, 0, 0, 170));
    CHECK(colors_role_attr(&scheme, ROLE_COMMENT) ==
          (CELL_ITALIC | CELL_UNDERLINE));
    colors_get_role(&scheme, ROLE_COMMENT, &fg, &bg);
    CHECK(rgb_is(fg, 170, 170, 170) && rgb_is(bg, 0, 0, 0));

    /* A line with a color only, a style only, and a case which differs. */
    CHECK(colors_role_attr(&scheme, ROLE_STRING) == 0);
    colors_get_role(&scheme, ROLE_STRING, &fg, &bg);
    CHECK(rgb_is(fg, 0x12, 0x34, 0x56));
    CHECK(colors_role_attr(&scheme, ROLE_NUMBER) == CELL_BOLD);
    colors_get_role(&scheme, ROLE_NUMBER, &fg, &bg);
    CHECK(rgb_is(fg, 255, 85, 255));
    CHECK(colors_role_attr(&scheme, ROLE_TITLE) == CELL_BOLD);
    CHECK(colors_role_attr(&scheme, ROLE_ERROR) == 0);
    CHECK(colors_role_attr(&scheme, ROLE_MENU) ==
          (CELL_BOLD | CELL_UNDERLINE));

    /* A line without a style keeps the style which the role has. */
    {
        const char again[] = "keyword = #00aa00 on #000000\n";

        CHECK(colors_parse(&scheme, again, sizeof again - 1, NULL) == 0);
        CHECK(colors_role_attr(&scheme, ROLE_KEYWORD) == CELL_BOLD);
        CHECK(colors_parse(&scheme, "keyword = plain\n", 16, NULL) == 0);
        CHECK(colors_role_attr(&scheme, ROLE_KEYWORD) == 0);
    }

    /* Bad lines: reported, the rest is used. */
    colors_default(&scheme);
    CHECK(colors_parse(&scheme, bad, sizeof bad - 1, &report) == 4);
    CHECK(report.first_line == 1);
    CHECK(colors_role_attr(&scheme, ROLE_KEYWORD) == CELL_BOLD);
    colors_get_role(&scheme, ROLE_KEYWORD, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 85));
    CHECK(colors_role_attr(&scheme, ROLE_STRING) == CELL_BOLD);
    CHECK(colors_role_attr(&scheme, ROLE_HOTKEY) == 0);

    /* The one function is safe for a role which does not exist. */
    CHECK(colors_role_attr(&scheme, ROLE_COUNT) == 0);
    CHECK(colors_role_attr(&scheme, (enum color_role) -1) == 0);
    colors_set_style(&scheme, ROLE_COUNT, CELL_BOLD);
    colors_set_style(&scheme, ROLE_TEXT, 0xff);
    CHECK(colors_role_attr(&scheme, ROLE_TEXT) ==
          (CELL_BOLD | CELL_ITALIC | CELL_UNDERLINE));
}


static void
test_style_screen(void)
{
    struct color_scheme scheme;
    struct screen *screen = screen_new(6, 2);
    int i;

    CHECK(screen != NULL);
    colors_default(&scheme);
    colors_set_style(&scheme, ROLE_KEYWORD, CELL_BOLD);
    colors_set_style(&scheme, ROLE_MENU, CELL_UNDERLINE);
    screen_put(screen, 0, 0, 'a', COLOR_FG(ROLE_KEYWORD),
               COLOR_BG(ROLE_KEYWORD));
    screen_put(screen, 1, 0, 'b', COLOR_BG(ROLE_KEYWORD),
               COLOR_FG(ROLE_KEYWORD));
    screen_put(screen, 2, 0, 'c', COLOR_FG(ROLE_MENU), COLOR_BG(ROLE_MENU));
    screen_put(screen, 3, 0, 'd', COLOR_FG(ROLE_TEXT), COLOR_BG(ROLE_TEXT));
    screen_put(screen, 4, 0, 'e', 3, 4);
    screen_put_styled(screen, 5, 0, 'f', COLOR_FG(ROLE_KEYWORD), 0,
                      CELL_UNDERLINE);
    colors_style_screen(&scheme, screen);
    CHECK(screen_cell(screen, 0, 0)->attr == CELL_BOLD);
    CHECK(screen_cell(screen, 1, 0)->attr == 0);
    CHECK(screen_cell(screen, 2, 0)->attr == CELL_UNDERLINE);
    CHECK(screen_cell(screen, 3, 0)->attr == 0);
    CHECK(screen_cell(screen, 4, 0)->attr == 0);
    CHECK(screen_cell(screen, 5, 0)->attr == (CELL_BOLD | CELL_UNDERLINE));

    /* The last role is reached and nothing beyond it. */
    screen_put(screen, 0, 1, 'g', COLOR_FG(ROLE_COUNT - 1), 0);
    screen_put(screen, 1, 1, 'h', COLOR_FG(ROLE_COUNT), 0);
    colors_set_style(&scheme, ROLE_COUNT - 1, CELL_ITALIC);
    colors_style_screen(&scheme, screen);
    CHECK(screen_cell(screen, 0, 1)->attr == CELL_ITALIC);
    CHECK(screen_cell(screen, 1, 1)->attr == 0);
    for (i = 0; i < 6; i++) {
        CHECK(screen_cell(screen, i, 0)->ch != 0);
    }
    screen_free(screen);
}


static void
test_overrides_parse(void)
{
    struct rgb fg;
    struct rgb bg;

    CHECK(colors_parse_override("X11::yellow X11::blue", &fg, &bg) ==
          COLORS_OVERRIDE_OK);
    CHECK(rgb_is(fg, 255, 255, 0) && rgb_is(bg, 0, 0, 255));
    CHECK(colors_parse_override("  #102030   X11::Salmon ", &fg, &bg) ==
          COLORS_OVERRIDE_OK);
    CHECK(rgb_is(fg, 0x10, 0x20, 0x30) && rgb_is(bg, 250, 128, 114));
    CHECK(colors_parse_override("x11::black #fff", &fg, &bg) ==
          COLORS_OVERRIDE_OK);
    CHECK(rgb_is(fg, 0, 0, 0) && rgb_is(bg, 255, 255, 255));
    CHECK(colors_parse_override("none", &fg, &bg) == COLORS_OVERRIDE_NONE);
    CHECK(colors_parse_override("NONE", &fg, &bg) == COLORS_OVERRIDE_NONE);

    /* Bad forms: the form dos:N and a bare name are not colors. */
    CHECK(colors_parse_override("", &fg, &bg) == COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("X11::red", &fg, &bg) == COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("X11::red X11::blue X11::green", &fg, &bg) ==
          COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("dos:14 dos:1", &fg, &bg) ==
          COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("red blue", &fg, &bg) == COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("X11::nosuch #000000", &fg, &bg) ==
          COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("X11:: #000000", &fg, &bg) ==
          COLORS_OVERRIDE_BAD);
    CHECK(colors_parse_override("none none", &fg, &bg) == COLORS_OVERRIDE_BAD);
}


static void
test_config_key(void)
{
    struct config config;
    char message[200];
    char path[PATH_MAX];
    char directory[PATH_MAX * 2];
    const char *value;

    CHECK(config_key_known("colors::role::text") != 0);
    CHECK(config_key_known("colors::role::") == 0);
    CHECK(config_key_known("colors.rol.text") == 0);
    CHECK(config_value_good("colors::role::text", "X11::gray #000000") != 0);
    CHECK(config_value_good("colors::role::text", "none") != 0);
    CHECK(config_value_good("colors::role::text", "X11::gray") == 0);
    CHECK(config_value_good("colors::role::text", "dos:7 dos:0") == 0);
    CHECK(config_value_good("colors::role::text", "X11::nosuch #000") == 0);

    config_init(&config);
    CHECK(config_set(&config, "colors::role::title", "X11::white #0000aa") ==
          CONFIG_SET_OK);
    CHECK(config_set(&config, "colors::role::title", "X11::white") ==
          CONFIG_SET_BAD_VALUE);
    CHECK(config_set(&config, "colors::role::error", "#ff0000 X11::black") ==
          CONFIG_SET_OK);
    CHECK_TEXT(config_get(&config, "colors::role::title"),
               "X11::white #0000aa");
    helper_path(root, "overrides", directory, sizeof directory);
    CHECK(config_make_path(directory) == 0);
    helper_path(root, "overrides/config", path, sizeof path);
    snprintf(config.path, sizeof config.path, "%s", path);
    CHECK(config_save(&config, message, sizeof message) == CONFIG_OK);
    config_free(&config);

    config_init(&config);
    CHECK(config_load(&config, path, message, sizeof message) == CONFIG_OK);
    value = config_get(&config, "colors::role::error");
    CHECK(value != NULL && strcmp(value, "#ff0000 X11::black") == 0);
    value = config_get(&config, "colors::role::title");
    CHECK(value != NULL && strcmp(value, "X11::white #0000aa") == 0);
    CHECK(config_problem_count(&config) == 0);
    CHECK(config_unknown_count(&config) == 0);
    config_free(&config);
}


static void
start_env(struct session_env *env, char (*dirs)[PATH_MAX],
          const char *config_text)
{
    struct session_places places;
    char config_path[PATH_MAX * 2];

    helper_path(root, "start-config", config_path, sizeof config_path);
    CHECK(helper_put(config_path, config_text, strlen(config_text)) == 0);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.directory = root;
    session_env_load_config(env, &places);
    session_env_start(env, &places, dirs, 2);
}


static void
test_apply_at_start(void)
{
    static char dirs[2][PATH_MAX];
    struct session_env *env = malloc(sizeof *env);
    struct rgb fg;
    struct rgb bg;
    char message[300];

    CHECK(env != NULL);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);

    /* An override is applied after the scheme, a bad one is skipped with a
     * note, and the rest still applies. */
    start_env(env, dirs,
              "colors::scheme = dark\n"
              "colors::role::text = #102030 X11::salmon\n"
              "colors::role::bogus = #000001 #000002\n"
              "colors::role::error = #ff0000 #00ff00\n"
              "colors::role::title = none\n"
              "colors::role::message = X11::red\n");
    colors_get_role(&env->scheme, ROLE_TEXT, &fg, &bg);
    CHECK(rgb_is(fg, 0x10, 0x20, 0x30));
    CHECK(rgb_is(bg, 250, 128, 114));
    colors_get_role(&env->scheme, ROLE_ERROR, &fg, &bg);
    CHECK(rgb_is(fg, 255, 0, 0) && rgb_is(bg, 0, 255, 0));
    colors_get_role(&env->scheme, ROLE_TITLE, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 255) && rgb_is(bg, 0x3a, 0x44, 0x50));
    colors_get_role(&env->scheme, ROLE_MESSAGE, &fg, &bg);
    CHECK(rgb_is(fg, 255, 255, 255));
    CHECK_TEXT(env->scheme.name, "dark");
    CHECK(strstr(env->notes, "colors::role::bogus") != NULL);
    CHECK(strstr(env->notes, "colors::role::message") != NULL ||
          strstr(env->notes, "colors:") != NULL);

    /* The message says the first bad key; the count is all of them. */
    CHECK(macro_colors2_apply(env, message, sizeof message) == 2);
    CHECK(strstr(message, "colors::role::bogus") != NULL);

    /* A clear sets the keys to none and counts those which were not. */
    CHECK(macro_colors2_clear(env) == 4);
    CHECK_TEXT(config_get(&env->config, "colors::role::text"), "none");
    CHECK_TEXT(config_get(&env->config, "colors::role::error"), "none");
    CHECK(macro_colors2_clear(env) == 0);
    CHECK(macro_colors2_apply(env, message, sizeof message) == 1);
    session_env_free(env);
    free(env);
}


static void
test_scheme_list(void)
{
    static char dirs[2][PATH_MAX];
    struct session_env *env = malloc(sizeof *env);
    char names[COLORS2_SCHEMES_MAX][COLORS_NAME_MAX];
    char path[PATH_MAX * 2];
    size_t count;
    size_t i;

    CHECK(env != NULL);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    helper_path(root, "schemes", path, sizeof path);
    CHECK(config_make_path(path) == 0);
    helper_path(root, "schemes/mine.scheme", path, sizeof path);
    CHECK(helper_put(path, "name = mine\n", 12) == 0);
    helper_path(root, "schemes/dark.scheme", path, sizeof path);
    CHECK(helper_put(path, "name = dark\n", 12) == 0);
    helper_path(root, "schemes/not a scheme.scheme", path, sizeof path);
    CHECK(helper_put(path, "x\n", 2) == 0);
    helper_path(root, "schemes/readme.txt", path, sizeof path);
    CHECK(helper_put(path, "x\n", 2) == 0);
    start_env(env, dirs, "");
    count = macro_colors2_schemes(env, names);

    /* default first, then the names in order, each once. */
    CHECK(count >= 6);
    CHECK_TEXT(names[0], "default");
    for (i = 2; i < count; i++) {
        CHECK(strcmp(names[i - 1], names[i]) < 0 || i == 1);
    }
    CHECK_TEXT(names[1], "brief");
    for (i = 0; i < count; i++) {
        size_t j;

        CHECK(colors_name_good(names[i]) != 0);
        for (j = i + 1; j < count; j++) {
            CHECK(strcmp(names[i], names[j]) != 0);
        }
    }
    {
        int have_mine = 0;
        int have_dark = 0;
        int have_contrast = 0;
        int have_light = 0;

        for (i = 0; i < count; i++) {
            have_mine += strcmp(names[i], "mine") == 0;
            have_dark += strcmp(names[i], "dark") == 0;
            have_contrast += strcmp(names[i], "contrast") == 0;
            have_light += strcmp(names[i], "light") == 0;
        }
        CHECK(have_mine == 1 && have_dark == 1 && have_contrast == 1 &&
              have_light == 1);
    }
    session_env_free(env);
    free(env);
}


/* The schemes which lmsb ships: every file parses with no bad line, sets every
 * role, and the three new rules of the owner hold. */
static void
test_shipped(void)
{
    static const char *const names[] = {
        "dark", "light", "brief", "contrast"
    };
    char dirs[1][PATH_MAX];
    size_t n;

    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    for (n = 0; n < sizeof names / sizeof names[0]; n++) {
        struct color_scheme scheme;
        struct color_scheme builtin;
        struct colors_report report;
        char message[300];
        enum color_role role;
        int changed = 0;

        colors_default(&builtin);
        CHECK(colors_load(&scheme, dirs, 1, names[n], &report, message,
                          sizeof message) == COLORS_OK);
        CHECK(report.count == 0);
        CHECK_TEXT(scheme.name, names[n]);
        for (role = 0; role < ROLE_COUNT; role++) {
            struct rgb fg;
            struct rgb bg;
            struct rgb builtin_fg;
            struct rgb builtin_bg;

            colors_get_role(&scheme, role, &fg, &bg);
            colors_get_role(&builtin, role, &builtin_fg,
                            &builtin_bg);
            CHECK(memcmp(&fg, &bg, sizeof fg) != 0);
            if (memcmp(&fg, &builtin_fg, sizeof fg) != 0 ||
                memcmp(&bg, &builtin_bg, sizeof bg) != 0) {
                changed++;
            }
        }
        CHECK(changed > 0 || strcmp(names[n], "brief") == 0);
    }
}


static void
test_brief_and_contrast(void)
{
    char dirs[1][PATH_MAX];
    struct color_scheme brief;
    struct color_scheme contrast;
    struct color_scheme builtin;
    struct rgb fg;
    struct rgb bg;
    struct rgb text_fg;
    struct rgb text_bg;
    char message[300];

    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    colors_default(&builtin);
    CHECK(colors_load(&brief, dirs, 1, "brief", NULL, message,
                      sizeof message) == COLORS_OK);
    CHECK(colors_load(&contrast, dirs, 1, "contrast", NULL, message,
                      sizeof message) == COLORS_OK);

    /* The sixteen DOS colors are the palette of the scheme "brief". */
    CHECK(memcmp(brief.palette, builtin.palette, 16 * sizeof brief.palette[0])
          == 0);

    /* Text 07, title 0F, block and match 70. */
    colors_get_role(&brief, ROLE_TEXT, &fg, &bg);
    CHECK(memcmp(&fg, &brief.palette[7], sizeof fg) == 0 &&
          memcmp(&bg, &brief.palette[0], sizeof bg) == 0);
    colors_get_role(&brief, ROLE_TITLE, &fg, &bg);
    CHECK(memcmp(&fg, &brief.palette[15], sizeof fg) == 0 &&
          memcmp(&bg, &brief.palette[0], sizeof bg) == 0);
    colors_get_role(&brief, ROLE_TEXT, &text_fg, &text_bg);
    colors_get_role(&brief, ROLE_BLOCK, &fg, &bg);
    CHECK(memcmp(&fg, &text_bg, sizeof fg) == 0 &&
          memcmp(&bg, &text_fg, sizeof bg) == 0);
    colors_get_role(&brief, ROLE_MATCH, &fg, &bg);
    CHECK(memcmp(&fg, &text_bg, sizeof fg) == 0 &&
          memcmp(&bg, &text_fg, sizeof bg) == 0);
    CHECK(colors_role_attr(&brief, ROLE_KEYWORD) == CELL_BOLD);
    CHECK(colors_role_attr(&brief, ROLE_TITLE) == CELL_BOLD);
    CHECK(colors_role_attr(&brief, ROLE_TEXT) == 0);

    /* High contrast: every pair of text and ground differs by a lot (a sum
     * of the three channels of at least 400 in 765) and the styles are
     * there. */
    {
        enum color_role role;

        for (role = 0; role < ROLE_COUNT; role++) {
            int difference;

            colors_get_role(&contrast, role, &fg, &bg);
            difference = abs(fg.red - bg.red) + abs(fg.green - bg.green) +
                abs(fg.blue - bg.blue);
            if (difference < 400) {
                printf("  role %s: difference %d\n",
                       colors_role_name(role), difference);
            }
            CHECK(difference >= 400);
        }
    }
    CHECK(colors_role_attr(&contrast, ROLE_TITLE) == CELL_BOLD);
    CHECK(colors_role_attr(&contrast, ROLE_ERROR) == CELL_BOLD);
    CHECK(colors_role_attr(&contrast, ROLE_KEYWORD) == CELL_BOLD);

    /* The match of the built-in scheme is black on light grey (DOS 70), like
     * the scheme brief, and the keyword is bold in every scheme which
     * colors a language (the key bindings list shows its keys as keywords). */
    colors_get_role(&builtin, ROLE_MATCH, &fg, &bg);
    CHECK(memcmp(&fg, &builtin.palette[0], sizeof fg) == 0 &&
          memcmp(&bg, &builtin.palette[7], sizeof bg) == 0);
    CHECK(colors_role_attr(&builtin, ROLE_KEYWORD) == CELL_BOLD);
    {
        static const char *const names[] = {
            "dark", "light", "brief", "contrast"
        };
        size_t n;

        for (n = 0; n < 4; n++) {
            struct color_scheme other;
            struct color_scheme plain;
            char file[PATH_MAX * 2];
            char data[8192];
            FILE *in;
            size_t got;

            CHECK(colors_load(&other, dirs, 1, names[n], NULL, message,
                              sizeof message) == COLORS_OK);
            CHECK(colors_role_attr(&other, ROLE_KEYWORD) == CELL_BOLD);
            CHECK(colors_role_attr(&other, ROLE_TEXT) == 0);

            /* The file itself says bold: parse it over a scheme which has
             * no style, so that the default does not hide a missing word. */
            snprintf(file, sizeof file, "%s/schemes/%s.scheme", dirs[0],
                     names[n]);
            in = fopen(file, "r");
            CHECK(in != NULL);
            if (in == NULL) {
                continue;
            }
            got = fread(data, 1, sizeof data, in);
            fclose(in);
            colors_default(&plain);
            colors_set_style(&plain, ROLE_KEYWORD, 0);
            CHECK(colors_parse(&plain, data, got, NULL) == 0);
            CHECK(colors_role_attr(&plain, ROLE_KEYWORD) == CELL_BOLD);
        }
    }
}


/* The colors of menus, dialogs and the prompt are the roles of the scheme. */
static void
test_layer_roles(void)
{
    CHECK(LAYER_TEXT_FG == COLOR_FG(ROLE_DIALOG));
    CHECK(LAYER_TEXT_BG == COLOR_BG(ROLE_DIALOG));
    CHECK(LAYER_MENU_FG == COLOR_FG(ROLE_MENU));
    CHECK(LAYER_MENU_BG == COLOR_BG(ROLE_MENU));
    CHECK(LAYER_SELECT_FG == COLOR_FG(ROLE_SELECTED));
    CHECK(LAYER_SELECT_BG == COLOR_BG(ROLE_SELECTED));
    CHECK(LAYER_DISABLED_FG == COLOR_FG(ROLE_DISABLED));
    CHECK(LAYER_HOT_FG == COLOR_FG(ROLE_HOTKEY));
    CHECK(LAYER_FIELD_FG == COLOR_FG(ROLE_TEXT));
    CHECK(LAYER_FIELD_BG == COLOR_BG(ROLE_TEXT));
    CHECK(LAYER_FOCUS_FG == COLOR_FG(ROLE_SELECTED));
    CHECK(LAYER_FOCUS_BG == COLOR_BG(ROLE_SELECTED));
    CHECK(LAYER_ERROR_FG == COLOR_FG(ROLE_ERROR));
    CHECK(LAYER_PROMPT_FG == COLOR_FG(ROLE_MESSAGE));
    CHECK(LAYER_PROMPT_BG == COLOR_BG(ROLE_MESSAGE));
    CHECK(LAYER_MENU_BG < PALETTE_COUNT && LAYER_PROMPT_BG < PALETTE_COUNT);
}


static void
test_bold_face(void)
{
    /* The same family and a weight of demibold or more is a bold face. */
    CHECK(fontface_bold_usable("Liberation Mono", "Liberation Mono",
                               FONTFACE_BOLD) != 0);
    CHECK(fontface_bold_usable("Liberation Mono", "liberation mono",
                               FONTFACE_DEMIBOLD) != 0);
    CHECK(fontface_bold_usable("Liberation Mono", "Liberation Mono", 250) != 0);

    /* A regular face of the family, or another family: no, the text is then
     * drawn twice. */
    CHECK(fontface_bold_usable("Liberation Mono", "Liberation Mono", 80) == 0);
    CHECK(fontface_bold_usable("Liberation Mono", "Liberation Mono",
                               FONTFACE_DEMIBOLD - 1) == 0);
    CHECK(fontface_bold_usable("Liberation Mono", "Liberation Mono", 0) == 0);
    CHECK(fontface_bold_usable("Liberation Mono", "DejaVu Sans Mono",
                               FONTFACE_BOLD) == 0);
    CHECK(fontface_bold_usable("Liberation Mono", "", FONTFACE_BOLD) == 0);
    CHECK(FONTFACE_BOLD > FONTFACE_DEMIBOLD);
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bcatt") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    test_cells();
    test_style_words();
    test_role_styles();
    test_style_screen();
    test_overrides_parse();
    test_config_key();
    test_apply_at_start();
    test_scheme_list();
    test_shipped();
    test_brief_and_contrast();
    test_layer_roles();
    test_bold_face();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_colorattr: %d checks failed\n", failures);

        return 1;
    }
    printf("test_colorattr: all checks passed\n");

    return 0;
}
