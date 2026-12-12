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
 * Unit test of the commands of macros/colorcmd.cb and of the primitives of
 * src/macro_colors2.c: the command Color with its five questions (colors chosen
 * given as scripted keys of a dialog), the two checks and the ranges, the
 * result in the roles, in the configuration and in the file, the primitive
 * color_set_role, the styles, the list of the schemes and the scheme menu.  No
 * display is needed and nothing waits.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "config.h"
#include "editor.h"
#include "events.h"
#include "macro_colors2.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "session_helpers.h"
#include "conv.h"

#include <stdlib.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char root[PATH_MAX];
static char config_path[PATH_MAX * 2];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static int64_t result_int;
static char result_text[512];


static int
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    editor.message[0] = '\0';
    editor.message_is_error = 0;
    status = macro_execute(editor.engine, command, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    result_int = RESULT_IS_NUMBER(result) ? result.i : -999;
    snprintf(result_text, sizeof result_text, "%s",
             result.type == MACRO_STRING ? result.s : "");
    macro_value_clear(&result);

    return status;
}


static void
setup(const char *config_text)
{
    struct session_places places;

    if (config_text != NULL) {
        CHECK(helper_put(config_path, config_text, strlen(config_text)) == 0);
    }
    CHECK(editor_init(&editor, 80, 24) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.directory = root;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    macro_config_attach(env);
}


static void
teardown(void)
{
    macro_config_attach(NULL);
    session_env_free(env);
    free(env);
    env = NULL;
    macro_dialog_free(&dialogs);
    editor_free(&editor);
}


static void
key(const char *name)
{
    script_key(&script, name, "", 0);
}


/* In the grid: put the cursor on the color and press Enter, which sets the
 * field the grid names. */
static void
choose(int color)
{
    int i;

    key("Ctrl-Home");
    for (i = 0; i < color / 16; i++) {
        key("Down");
    }
    for (i = 0; i < color % 16; i++) {
        key("Right");
    }
    key("Enter");
}


/* The answers of the five questions, from the field of the background: for
 * each the space bar goes to the grid and Tab goes on to the next item.  The
 * focus ends on OK. */
static void
answers(int background, int foreground, int title, int message, int error)
{
    const int colors[5] = { background, foreground, title, message, error };
    int i;

    for (i = 0; i < 5; i++) {
        key("space");
        choose(colors[i]);
        key("Tab");
    }
}


/* The color of an entry of the color table (the numbers of the grid), and
 * the color of a number of the terminal palette (the numbers of the primitive
 * color_set_role and of the default scheme). */
static struct rgb
table_color(int entry)
{
    return env->scheme.table[entry];
}


static struct rgb
palette_color(unsigned int number)
{
    return colors_rgb(&env->scheme, number);
}


static int
role_has(enum color_role role, struct rgb fg, struct rgb bg)
{
    struct rgb a;
    struct rgb b;

    colors_get_role(&env->scheme, role, &a, &b);

    return memcmp(&a, &fg, sizeof a) == 0 && memcmp(&b, &bg, sizeof b) == 0;
}


/* The role has the colors of two entries of the table. */
static int
role_is(enum color_role role, int fg, int bg)
{
    return role_has(role, table_color(fg),
                    table_color(bg));
}


/* The role has the colors of two numbers of the terminal palette. */
static int
role_pal(enum color_role role, int fg, int bg)
{
    return role_has(role, palette_color(conv_uint(fg)),
                    palette_color(conv_uint(bg)));
}


/* A pair of colors of two table entries as the configuration writes it. */
static void
table_pair(int fg, int bg, char *text, size_t size)
{
    char first[40];
    char second[40];
    struct rgb a = table_color(fg);
    struct rgb b = table_color(bg);

    colors_format_name(&a, first, sizeof first);
    colors_format_name(&b, second, sizeof second);
    snprintf(text, size, "%s %s", first, second);
}


static void
test_problem(void)
{
    setup("");

    /* The ranges and the checks: every answer is 0 to 255. */
    CHECK(run("colorcmd::problem 0 7 15 7 12") == 0);
    CHECK_TEXT(result_text, "");
    CHECK(run("colorcmd::problem 7 0 0 0 0") == 0);
    CHECK_TEXT(result_text, "");
    CHECK(run("colorcmd::problem 8 7 15 7 12") == 0);
    CHECK_TEXT(result_text, "");
    CHECK(run("colorcmd::problem 255 200 100 16 255") == 0);
    CHECK_TEXT(result_text, "");
    CHECK(run("colorcmd::problem 256 7 15 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem -1 7 15 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 0 256 15 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 0 -1 15 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 0 7 256 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 0 7 15 256 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 0 7 15 7 256") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 0 7 15 7 -2") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    CHECK(run("colorcmd::problem 3 3 15 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: same as background");
    CHECK(run("colorcmd::problem 3 7 3 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: same as background");
    CHECK(run("colorcmd::problem 3 7 15 3 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: same as background");
    CHECK(run("colorcmd::problem 100 7 15 7 12") == 0);
    CHECK_TEXT(result_text, "");
    CHECK(run("colorcmd::problem 100 100 15 7 12") == 0);
    CHECK_TEXT(result_text, "Invalid color: same as background");

    /* The error color may be the background (BRIEF does not check it). */
    CHECK(run("colorcmd::problem 3 7 15 7 3") == 0);
    CHECK_TEXT(result_text, "");

    /* The range comes before the equality. */
    CHECK(run("colorcmd::problem 256 9 9 9 9") == 0);
    CHECK_TEXT(result_text, "Invalid color: must be 0-255");
    teardown();
}


static void
test_color_command(void)
{
    char *saved;
    size_t length = 0;
    char pair[100];
    char wanted[160];

    setup("");

    /* The answers, then Enter: the four roles have the colors, and they are
     * drawn again (the serial moves) and saved. */
    answers(1, 14, 15, 11, 12);
    key("Enter");
    {
        unsigned long serial = env->palette_serial;

        CHECK(run("colorcmd::color") == 0 && result_int == 1);
        CHECK(env->palette_serial != serial);
    }
    CHECK(role_is(ROLE_TEXT, 14, 1));
    CHECK(role_is(ROLE_TITLE, 15, 1));
    CHECK(role_is(ROLE_MESSAGE, 11, 1));
    CHECK(role_is(ROLE_ERROR, 12, 1));
    CHECK(strstr(editor.message, "Colors set") != NULL);

    /* The other roles are left alone. */
    CHECK(role_pal(ROLE_STATUS, 15, 1));
    CHECK(role_pal(ROLE_CURSOR, 0, 7));
    table_pair(14, 1, pair, sizeof pair);
    CHECK_TEXT(config_get(&env->config, "colors::role::text"), pair);
    table_pair(15, 1, pair, sizeof pair);
    CHECK_TEXT(config_get(&env->config, "colors::role::title"), pair);
    table_pair(11, 1, pair, sizeof pair);
    CHECK_TEXT(config_get(&env->config, "colors::role::message"), pair);
    table_pair(12, 1, pair, sizeof pair);
    CHECK_TEXT(config_get(&env->config, "colors::role::error"), pair);
    CHECK(config_get(&env->config, "colors::role::block") == NULL);
    saved = helper_get(config_path, &length);
    table_pair(14, 1, pair, sizeof pair);
    snprintf(wanted, sizeof wanted, "colors::role::text = %s", pair);
    CHECK(saved != NULL && strstr(saved, wanted) != NULL);
    free(saved);
    teardown();

    /* The next start reads the file, after the scheme. */
    setup("colors::scheme = dark\n");
    CHECK(run("color_set_role text 14 1") == 0 && result_int == 1);
    CHECK(run("config_save") == 0 && result_int == 1);
    teardown();
    setup(NULL);
    CHECK_TEXT(env->scheme.name, "dark");
    CHECK(config_get(&env->config, "colors::role::text") != NULL);
    CHECK(role_pal(ROLE_TEXT, 14, 1));
    teardown();

    /* The dialog shows the numbers which the roles have now. */
    setup("colors::role::text = #ffff55 #0000aa\n");
    script_reset(&script);
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(role_pal(ROLE_TEXT, 14, 1));
    teardown();
}


/* OK with nothing changed is taken in every scheme and changes nothing, and
 * in every scheme the title can be read on the background of the text. */
static void
test_unchanged(void)
{
    static const char *const schemes[] = {
        "default", "dark", "light", "contrast", "brief"
    };
    size_t i;

    for (i = 0; i < sizeof schemes / sizeof schemes[0]; i++) {
        char line[40];
        struct rgb title_fg;
        struct rgb title_bg;
        struct rgb text_fg;
        struct rgb text_bg;

        snprintf(line, sizeof line, "colors::scheme = %s\n", schemes[i]);
        setup(line);
        colors_get_role(&env->scheme, ROLE_TITLE, &title_fg, &title_bg);
        colors_get_role(&env->scheme, ROLE_TEXT, &text_fg, &text_bg);
        CHECK(colors_contrast(&title_fg, &title_bg) >= 4.5);
        CHECK(colors_contrast(&title_fg, &text_bg) >= 4.5);

        script_reset(&script);
        key("Enter");
        CHECK(run("colorcmd::color") == 0 && result_int == 0);
        CHECK(strstr(editor.message, "Colors not changed") != NULL);
        CHECK(config_get(&env->config, "colors::role::text") == NULL);
        CHECK(config_get(&env->config, "colors::role::title") == NULL);
        CHECK(config_get(&env->config, "colors::role::message") == NULL);
        CHECK(config_get(&env->config, "colors::role::error") == NULL);
        teardown();
    }

    /* Only what is changed is written: the error color alone. */
    setup("");
    script_reset(&script);
    key("Alt-e");
    key("space");
    choose(10);
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_ERROR, table_color(10), palette_color(0)));
    CHECK(config_get(&env->config, "colors::role::error") != NULL);
    CHECK(config_get(&env->config, "colors::role::title") == NULL);
    CHECK(config_get(&env->config, "colors::role::text") == NULL);
    CHECK(config_get(&env->config, "colors::role::message") == NULL);
    teardown();

    /* A pair which was equal before and is not touched is not checked. */
    setup("colors::role::title = X11::black #aaaaaa\n");
    script_reset(&script);
    key("Alt-e");
    key("space");
    choose(10);
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_pal(ROLE_TITLE, 0, 7));
    teardown();
}


static void
test_refusals(void)
{
    setup("");

    /* A foreground equal to the background is refused, the dialog stays and
     * a second try works. */
    answers(3, 3, 15, 7, 12);
    key("Enter");
    key("Esc");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "Invalid color: same as background") !=
          NULL);
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    CHECK(config_get(&env->config, "colors::role::text") == NULL);
    teardown();

    /* After a refusal the same dialog goes on, and a good second try is
     * used. */
    setup("");
    answers(3, 3, 15, 7, 12);
    key("Enter");
    key("Alt-b");
    key("space");
    choose(5);
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_is(ROLE_TEXT, 3, 5));
    CHECK(role_is(ROLE_ERROR, 12, 5));
    teardown();

    /* Cancel changes nothing. */
    setup("");
    answers(1, 14, 15, 11, 12);
    key("Esc");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    CHECK(config_get(&env->config, "colors::role::text") == NULL);
    teardown();
}


static void
test_color_set_role_primitive(void)
{
    setup("");
    CHECK(run("color_set_role text 14 1") == 0 && result_int == 1);
    CHECK(role_pal(ROLE_TEXT, 14, 1));
    CHECK_TEXT(config_get(&env->config, "colors::role::text"),
               "#ffff55 #0000aa");
    CHECK(run("color_set_role border_inactive 0 15") == 0 && result_int == 1);
    CHECK(role_pal(ROLE_BORDER_INACTIVE, 0, 15));
    CHECK_TEXT(config_get(&env->config, "colors::role::border_inactive"),
               "X11::black X11::white");

    /* Refusals. */
    CHECK(run("color_set_role text 256 1") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "Invalid color: must be 0-255") != NULL);
    CHECK(run("color_set_role text 1 -1") == 0 && result_int == 0);
    CHECK(run("color_set_role text 1 256") == 0 && result_int == 0);
    CHECK(run("color_set_role text -1 1") == 0 && result_int == 0);
    CHECK(run("color_set_role nothing 1 2") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "not a color role") != NULL);
    CHECK(role_pal(ROLE_TEXT, 14, 1));
    CHECK_TEXT(config_get(&env->config, "colors::role::text"),
               "#ffff55 #0000aa");

    /* It follows a palette which a scheme changes. */
    CHECK(run("color_scheme dark") == 0 && result_int == 1);
    CHECK_TEXT(config_get(&env->config, "colors::role::text"), "none");
    CHECK(run("color_set_role text 15 0") == 0 && result_int == 1);
    CHECK(role_pal(ROLE_TEXT, 15, 0));
    CHECK(palette_color(15).red == 0xff);
    CHECK(palette_color(0).red == 0x10);
    teardown();
}


static void
test_styles(void)
{
    setup("");
    CHECK(run("color_style keyword \"bold underline\"") == 0 &&
          result_int == 1);
    CHECK(colors_role_attr(&env->scheme, ROLE_KEYWORD) ==
          (CELL_BOLD | CELL_UNDERLINE));
    CHECK(run("color_style keyword plain") == 0 && result_int == 1);
    CHECK(colors_role_attr(&env->scheme, ROLE_KEYWORD) == 0);
    CHECK(run("color_style keyword blink") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "bold, italic, underline") != NULL);
    CHECK(run("color_style nothing bold") == 0 && result_int == 0);
    CHECK(colors_role_attr(&env->scheme, ROLE_KEYWORD) == 0);
    teardown();

    setup("");
    CHECK(run("color_scheme contrast") == 0 && result_int == 1);
    CHECK(colors_role_attr(&env->scheme, ROLE_TITLE) == CELL_BOLD);
    CHECK(colors_role_attr(&env->scheme, ROLE_TEXT) == 0);
    teardown();
}


static void
test_scheme_menu(void)
{
    /* The menu lists default first, and the files in order; the choice is
     * used and kept, and the overrides of the command Color are forgotten. */
    setup("colors::role::text = #ffff55 #0000aa\n");
    CHECK(role_pal(ROLE_TEXT, 14, 1));
    key("Down");
    key("Down");
    key("Enter");
    CHECK(run("colorcmd::scheme") == 0 && result_int == 1);
    CHECK_TEXT(env->scheme.name, "contrast");
    CHECK_TEXT(config_get(&env->config, "colors::scheme"), "contrast");
    CHECK_TEXT(config_get(&env->config, "colors::role::text"), "none");
    CHECK(strstr(editor.message, "Color scheme contrast") != NULL);
    CHECK(table_color(env->scheme.role_bg[ROLE_TEXT]).red == 0);
    CHECK(table_color(env->scheme.role_fg[ROLE_TEXT]).red == 255);

    /* The file has the choice. */
    {
        size_t length = 0;
        char *saved = helper_get(config_path, &length);

        CHECK(saved != NULL && strstr(saved, "colors::scheme = contrast") !=
              NULL);
        CHECK(saved != NULL && strstr(saved, "colors::role::text = none") !=
              NULL);
        free(saved);
    }
    teardown();

    /* Cancel keeps everything; the first item is the scheme in use. */
    setup("colors::scheme = light\n");
    script_reset(&script);
    key("Esc");
    CHECK(run("colorcmd::scheme") == 0 && result_int == 0);
    CHECK_TEXT(env->scheme.name, "light");
    teardown();

    setup("colors::scheme = light\n");
    script_reset(&script);
    key("Enter");
    CHECK(run("colorcmd::scheme") == 0 && result_int == 1);
    CHECK_TEXT(env->scheme.name, "light");
    teardown();

    /* The first item chosen is "default". */
    setup("colors::scheme = dark\n");
    script_reset(&script);
    key("Up");
    key("Up");
    key("Up");
    key("Up");
    key("Up");
    key("Enter");
    CHECK(run("colorcmd::scheme") == 0 && result_int == 1);
    CHECK_TEXT(env->scheme.name, "default");
    CHECK_TEXT(config_get(&env->config, "colors::scheme"), "default");
    teardown();
}



/* ---- The roles dialog and the colors taken from a role (item C175) ---- */

/* The dialog of the roles has one place for each of the 29 roles; a color of
 * the grid is set for the foreground and the background of the chosen role,
 * and the role has the two entries. */
static void
test_roles_dialog(void)
{
    struct rgb fg;
    struct rgb bg;
    char name[COLORS_NAME_MAX * 4];

    setup("");
    script_reset(&script);

    /* The names of the roles are those of the enumeration. */
    snprintf(name, sizeof name, "%s", colors_role_name(ROLE_BUTTON_DISABLED));
    CHECK_TEXT(name, "button_disabled");
    CHECK(run("color_role_entry \"text\" 0") == 0 &&
          result_int == env->scheme.role_fg[ROLE_TEXT]);
    CHECK(run("color_role_entry \"text\" 1") == 0 &&
          result_int == env->scheme.role_bg[ROLE_TEXT]);
    CHECK(run("color_role_entry \"nothing\" 0") == 0 && result_int == -1);

    /* The first role is chosen: the foreground field gets the entry 5 and
     * the background field the entry 9; Set role gives them to the role. */
    key("Alt-f");
    key("space");
    choose(5);
    key("Alt-b");
    key("space");
    choose(9);
    key("Alt-r");
    key("Esc");
    CHECK(run("colorcmd::roles") == 0 && result_int == 1);
    CHECK(role_is(ROLE_TEXT, 5, 9));
    CHECK(strstr(editor.message, "Role text set.") != NULL);
    table_pair(5, 9, name, sizeof name);
    CHECK(config_get(&env->config, "colors::role::text") != NULL);
    if (config_get(&env->config, "colors::role::text") != NULL) {
        CHECK_TEXT(config_get(&env->config, "colors::role::text"), name);
    }
    CHECK(role_pal(ROLE_STATUS, 15, 1));
    teardown();

    /* Done with nothing set changes nothing. */
    setup("");
    script_reset(&script);
    key("Esc");
    CHECK(run("colorcmd::roles") == 0 && result_int == 0);
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    colors_get_role(&env->scheme, ROLE_TEXT, &fg, &bg);
    CHECK(config_get(&env->config, "colors::role::text") == NULL);
    teardown();
}


/* The five colors of the command Color can be taken from any role: the
 * button From role asks for the color, the role and its foreground or its
 * background. */
static void
test_from_role(void)
{
    int comment_foreground;

    setup("");
    script_reset(&script);
    comment_foreground = env->scheme.role_fg[ROLE_COMMENT];

    /* Alt-L: the foreground color, the role comment (the 16th), its
     * foreground; then OK, which sets the text color to that entry. */
    key("Alt-l");
    key("Down");
    key("Enter");
    {
        int i;

        for (i = 0; i < 15; i++) {
            key("Down");
        }
    }
    key("Enter");
    key("Enter");
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_TEXT, table_color(comment_foreground),
                   palette_color(0)));
    teardown();
}


/* The paths of the commands which the other tests do not take (item C212):
 * the color of a role which does not exist, the button Set box (no color
 * typed, a bad color, a good one), the five fields filled from a role, a
 * choice which is cancelled at each of the three questions, the button Done
 * of the roles, the roles without a screen, and a scheme which is listed but
 * cannot be read. */
static void
type(const char *text)
{
    char name[2];

    for (; *text != '\0'; text++) {
        name[0] = *text;
        name[1] = '\0';
        script_key(&script, name, name, 0);
    }
}


/* The dialog Color: Alt-l (From role) with a field, the role comment and
 * its foreground, then OK. */
static void
take_from_comment(int field)
{
    int i;

    key("Alt-l");
    for (i = 1; i < field; i++) {
        key("Down");
    }
    key("Enter");
    for (i = 0; i < 15; i++) {
        key("Down");
    }
    key("Enter");
    key("Enter");
    key("Tab");
    key("Enter");
}


static void
test_edges(void)
{
    char path[PATH_MAX * 2];
    int comment_foreground;
    int saved_entry;

    setup("");
    script_reset(&script);
    CHECK(run("colorcmd::dos_of \"nosuchrole\" 0 9") == 0 && result_int == 9);

    /* Set box with no color typed says so and keeps the dialog; a color
     * which is bad changes nothing; a good one is the color of the box which
     * the grid names (the first), and it is kept in the file. */
    saved_entry = conv_int(table_color(0).red);
    key("Alt-c");
    key("Tab");
    key("Enter");
    key("Esc");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "Type a color first") != NULL);
    script_reset(&script);
    key("Alt-c");
    type("nonsense");
    key("Tab");
    key("Enter");
    key("Esc");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(conv_int(table_color(0).red) == saved_entry);
    script_reset(&script);
    key("Alt-c");
    type("#123456");
    key("Tab");
    key("Enter");
    key("Esc");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(table_color(0).red == 0x12 && table_color(0).green == 0x34 &&
          table_color(0).blue == 0x56);
    teardown();

    /* Each of the five fields can be taken from a role. */
    setup("");
    script_reset(&script);
    comment_foreground = env->scheme.role_fg[ROLE_COMMENT];
    take_from_comment(1);
    CHECK(run("colorcmd::color") == 0);
    CHECK(role_is(ROLE_TEXT, env->scheme.role_fg[ROLE_TEXT],
                  comment_foreground));
    teardown();
    setup("");
    script_reset(&script);
    take_from_comment(3);
    CHECK(run("colorcmd::color") == 0);
    CHECK(role_has(ROLE_TITLE, table_color(comment_foreground),
                   palette_color(0)));
    teardown();
    setup("");
    script_reset(&script);
    take_from_comment(4);
    CHECK(run("colorcmd::color") == 0);
    CHECK(role_has(ROLE_MESSAGE, table_color(comment_foreground),
                   palette_color(0)));
    teardown();
    setup("");
    script_reset(&script);
    take_from_comment(5);
    CHECK(run("colorcmd::color") == 0);
    CHECK(role_has(ROLE_ERROR, table_color(comment_foreground),
                   palette_color(0)));
    teardown();

    /* A choice which is cancelled at the first, second and third question
     * changes nothing. */
    setup("");
    script_reset(&script);
    key("Alt-l");
    key("Esc");
    key("Alt-l");
    key("Enter");
    key("Esc");
    key("Alt-l");
    key("Enter");
    key("Enter");
    key("Esc");
    key("Esc");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    teardown();

    /* The button Done of the roles ends the dialog, and the roles need a
     * screen. */
    setup("");
    script_reset(&script);
    key("Enter");
    CHECK(run("colorcmd::roles") == 0 && result_int == 0);
    windows_resize(&editor.windows, 60, 20);
    CHECK(run("colorcmd::roles") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "Roles need a 72 by 24 window.") != NULL);
    windows_resize(&editor.windows, 80, 24);
    editor.macros.windows = NULL;
    CHECK(run("colorcmd::roles") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "The roles need a screen.") != NULL);
    teardown();

    /* A scheme which is listed but cannot be read is not used. */
    snprintf(path, sizeof path, "%s/schemes", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof path, "%s/schemes/aaa.scheme", root);
    CHECK(mkdir(path, 0700) == 0);
    setup("");
    script_reset(&script);
    key("Down");
    key("Enter");
    CHECK(run("colorcmd::scheme") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "There is no color scheme 'aaa'") != NULL);
    CHECK_TEXT(env->scheme.name, "default");
    teardown();
    CHECK(rmdir(path) == 0);
    snprintf(path, sizeof path, "%s/schemes", root);
    CHECK(rmdir(path) == 0);
}


/* The language dialog (macros/langcfg.cb, item C212): a buffer with no
 * language, an indent and a tab stop out of range, a line of the example
 * with a backquote, a tab stop and the use of tabs which change (and change
 * back), nothing changed, a language with no example, and no room for the
 * buffer of the example. */
static const char fill_source[] =
    "module lf {\n"
    "    int fill(void)\n"
    "    {\n"
    "        int n;\n"
    "        n = 0;\n"
    "        while (create_buffer(\"filler\", \"\", 1) != 0) {\n"
    "            n++;\n"
    "        }\n"
    "        return n;\n"
    "    }\n"
    "}\n";


/* Whether a key of the configuration has a value. */
static int
config_is(const char *key, const char *value)
{
    const char *got = config_get(&env->config, key);

    if (got == NULL || strcmp(got, value) != 0) {
        printf("FAILED: %s is \"%s\", wanted \"%s\"\n", key,
               got != NULL ? got : "(none)", value);
    }

    return got != NULL && strcmp(got, value) == 0;
}


static void
test_langcfg(void)
{
    struct macro_error error;

    setup("");
    CHECK(macro_load_file(editor.engine, "langcfg.cb", &error) == 0);
    CHECK(macro_load_string(editor.engine, "lf.cb", fill_source,
                            strlen(fill_source), &error) == 0);
    {
        char note[PATH_MAX];

        /* The language is found by the name of the file. */
        CHECK(file_set_path(&editor.file, "x.c", note, sizeof note) ==
              FILES_OK);
    }

    /* Nothing is changed. */
    script_reset(&script);
    key("Enter");
    CHECK(run("langcfg::edit") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "The language c is not changed.") != NULL);

    /* A line of the example with a backquote (batch files have one). */
    {
        char note[PATH_MAX];

        CHECK(file_set_path(&editor.file, "x.bat", note, sizeof note) ==
              FILES_OK);
        CHECK(run("inq_language") == 0);
        CHECK_TEXT(result_text, "batch");
        script_reset(&script);
        key("Esc");
        CHECK(run("langcfg::edit") == 0 && result_int == 0);
        CHECK(file_set_path(&editor.file, "x.c", note, sizeof note) ==
              FILES_OK);
    }

    /* An indent and a tab stop out of range are refused, and the dialog
     * goes on until Cancel. */
    script_reset(&script);
    key("Alt-i");
    type("99");
    key("Enter");
    key("Esc");
    CHECK(run("langcfg::edit") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "The indent must be from 1 to 32.") != NULL);
    script_reset(&script);
    key("Alt-b");
    type("40");
    key("Enter");
    key("Esc");
    CHECK(run("langcfg::edit") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "The tab stop must be from 1 to 32.") !=
          NULL);
    CHECK(config_get(&env->config, "lang::c::tabs") == NULL);

    /* A tab stop and the use of tabs change, and are kept. */
    script_reset(&script);
    key("Alt-b");
    key("Ctrl-u");
    type("4");
    key("Alt-u");
    key("Enter");
    CHECK(run("langcfg::edit") == 0 && result_int == 1);
    CHECK(config_get(&env->config, "lang::c::tabs") != NULL);
    CHECK(config_is("lang::c::tabs", "4"));
    CHECK(config_is("lang::c::use-tabs", "true"));
    CHECK(strstr(editor.message, "The language c is configured.") != NULL);
    script_reset(&script);
    key("Alt-u");
    key("Enter");
    CHECK(run("langcfg::edit") == 0 && result_int == 1);
    CHECK(config_is("lang::c::use-tabs", "false"));

    /* A language with no example has a line of text for it. */
    {
        char note[PATH_MAX];
        char path[PATH_MAX * 2];
        const char *data = "language zzbare\nextensions zzbare\n";

        snprintf(path, sizeof path, "%s/lang", root);
        CHECK(mkdir(path, 0700) == 0);
        snprintf(path, sizeof path, "%s/lang/zzbare.lang", root);
        CHECK(helper_put(path, data, strlen(data)) == 0);
        editor_set_dirs(&editor, dirs, 2);
        CHECK(file_set_path(&editor.file, "x.zzbare", note, sizeof note) ==
              FILES_OK);
        CHECK(run("inq_language") == 0);
        CHECK_TEXT(result_text, "zzbare");
        script_reset(&script);
        key("Esc");
        CHECK(run("langcfg::edit") == 0 && result_int == 0);
        CHECK(file_set_path(&editor.file, "x.c", note, sizeof note) ==
              FILES_OK);
        CHECK(unlink(path) == 0);
        snprintf(path, sizeof path, "%s/lang", root);
        CHECK(rmdir(path) == 0);
        editor_set_dirs(&editor, dirs, 2);
    }

    /* No room for the buffer of the example: the line of text again. */
    CHECK(run("set_language \"\"") == 0);
    CHECK(run("lf::fill") == 0 && result_int > 100);
    script_reset(&script);
    key("Esc");
    CHECK(run("langcfg::edit") == 0 && result_int == 0);

    /* A buffer with no language at all. */
    {
        char only[1][PATH_MAX];

        snprintf(only[0], PATH_MAX, "%s", root);
        editor_set_dirs(&editor, only, 1);
    }
    CHECK(run("langcfg::edit") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "The buffer has no language.") != NULL);
    teardown();
}


/* ---- The Color dialog with the mouse (worklist C38) ---- */

/* The dialog is 66 by 19 inside, so its layer is 70 by 22 cells in the middle
 * of the 80 by 24 screen of the script: the inside starts at column 7, row 2.
 * The places below are those of macros/colorcmd.cb: the grid of the 256
 * colors is at the inside column 34, 16 cells of two columns by 16 rows. */
#define INSIDE_COLUMN 7
#define INSIDE_ROW 2
#define GRID_COLUMN 34

#define PROBES_MAX 4

static struct screen *probes[PROBES_MAX];
static int probe_at[PROBES_MAX];
static int probe_count;


/* The first screen column of the cell of a color in the grid. */
static int
patch_column(int color)
{
    return INSIDE_COLUMN + GRID_COLUMN + (color % 16) * 2;
}


static int
color_row(int color)
{
    return INSIDE_ROW + color / 16;
}


/* A click on the label of the field in the row, which chooses the field. */
static void
click_label(int row)
{
    script_click(&script, INSIDE_COLUMN + 1, INSIDE_ROW + row);
}


/* Gives the events of the script, and takes a picture of the screen (the
 * layers composed over a blank screen) before the event with the numbers in
 * probe_at; a number equal to the count of events is the end of the script,
 * with the dialog still open. */
static int
probing_next(void *context, struct layer_event *event)
{
    struct script *current = context;
    int i;

    for (i = 0; i < probe_count; i++) {
        if (probe_at[i] == current->next) {
            screen_fill(probes[i], 0, 0, SCREEN_COLUMNS, SCREEN_ROWS, ' ',
                        ROLE_TEXT);
            layer_stack_compose(&stack, probes[i]);
        }
    }

    return script_next(context, event);
}


static void
start_probes(int first, int second)
{
    int i;

    probe_count = second < 0 ? 1 : 2;
    probe_at[0] = first;
    probe_at[1] = second;
    for (i = 0; i < probe_count; i++) {
        probes[i] = screen_new(SCREEN_COLUMNS, SCREEN_ROWS);
        CHECK(probes[i] != NULL);
    }
    host.next_event = probing_next;
}


static void
stop_probes(void)
{
    int i;

    for (i = 0; i < probe_count; i++) {
        screen_free(probes[i]);
        probes[i] = NULL;
    }
    probe_count = 0;
}


static const struct cell *
shot(int which, int column, int row)
{
    return screen_cell(probes[which], column, row);
}


/* The entries of the color table which a cell of a picture is drawn with. */
static unsigned int
shot_fg(int which, int column, int row)
{
    return env->scheme.role_fg[shot(which, column, row)->role];
}


static unsigned int
shot_bg(int which, int column, int row)
{
    return env->scheme.role_bg[shot(which, column, row)->role];
}


/* A click on a field or on its label chooses it, and a click on a color
 * sets it; the dialog does not go on to another field by itself. */
static void
test_dialog_mouse(void)
{
    setup("");
    script_reset(&script);

    /* The focus is on the background at the start; the labels choose the
     * other fields. */
    script_click(&script, INSIDE_COLUMN + 20, INSIDE_ROW);
    script_click(&script, patch_column(1), color_row(1));
    click_label(1);
    script_click(&script, patch_column(14), color_row(14));
    click_label(2);
    script_click(&script, patch_column(15), color_row(15));
    click_label(3);
    script_click(&script, patch_column(11), color_row(11));
    click_label(4);
    script_click(&script, patch_column(12) + 1, color_row(12));
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_is(ROLE_TEXT, 14, 1));
    CHECK(role_is(ROLE_TITLE, 15, 1));
    CHECK(role_is(ROLE_MESSAGE, 11, 1));
    CHECK(role_is(ROLE_ERROR, 12, 1));
    CHECK(strstr(editor.message, "Colors set") != NULL);
    teardown();

    /* A second color replaces the first: the field stays chosen. */
    setup("colors::role::title = X11::white X11::black\n");
    script_reset(&script);
    click_label(1);
    script_click(&script, patch_column(14), color_row(14));
    script_click(&script, patch_column(9), color_row(9));
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_TEXT, table_color(9), palette_color(0)));
    CHECK(role_pal(ROLE_TITLE, 15, 0));
    teardown();

    /* A field is chosen with the mouse too: a click on the foreground field
     * and a color sets the foreground, not the background.  The roles start
     * with a title which is not the background (the built-in title is black,
     * and the check of BRIEF would refuse it on black). */
    setup("colors::role::title = X11::white X11::black\n");
    script_reset(&script);
    script_click(&script, INSIDE_COLUMN + 20, INSIDE_ROW + 1);
    script_click(&script, patch_column(9), color_row(9));
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_TEXT, table_color(9), palette_color(0)));
    teardown();

    /* A color which is clicked while the focus is on a button changes
     * nothing, and the dialog stays. */
    setup("colors::role::title = X11::white X11::black\n"
          "colors::role::error = #ff5555 X11::black\n");
    script_reset(&script);
    key("Tab");
    key("Tab");
    key("Tab");
    key("Tab");
    key("Tab");
    script_click(&script, patch_column(5), color_row(5));
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    CHECK(role_pal(ROLE_ERROR, 12, 0));
    teardown();

    /* The background takes every color, and the colors above 15 are in the
     * grid too. */
    setup("");
    script_reset(&script);
    script_click(&script, patch_column(255), color_row(255));
    click_label(1);
    script_click(&script, patch_column(16), color_row(16));
    click_label(2);
    script_click(&script, patch_column(136), color_row(136));
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_is(ROLE_TEXT, 16, 255));
    CHECK(role_is(ROLE_TITLE, 136, 255));
    teardown();

    /* The keyboard and the mouse work together in the same dialog: a label
     * chooses the field even while the grid has the focus. */
    setup("");
    script_reset(&script);
    key("space");
    choose(3);
    click_label(1);
    script_click(&script, patch_column(14), color_row(14));
    click_label(2);
    script_click(&script, patch_column(13), color_row(13));
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_TEXT, table_color(14), table_color(3)));
    CHECK(role_has(ROLE_TITLE, table_color(13), table_color(3)));
    teardown();

    /* The arrow keys move between the fields, and every color up to 255 can
     * be chosen, also for the background. */
    setup("");
    script_reset(&script);
    key("Down");
    key("space");
    choose(200);
    key("Alt-b");
    key("space");
    choose(100);
    key("Alt-t");
    key("space");
    choose(9);
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_is(ROLE_TEXT, 200, 100));
    CHECK(role_is(ROLE_TITLE, 9, 100));
    teardown();
}


/* The grid with the keyboard (C54): Alt-G goes to it, the arrows move the
 * cursor and Enter sets the field which had the focus last, which stays the
 * one which is set; Tab and Shift-Tab go to the items next to it (C106). */
static void
test_dialog_grid_keys(void)
{
    struct rgb yellow_color = { 255, 255, 85 };
    struct rgb grey_color = { 170, 170, 170 };
    int yellow;
    int grey;

    /* The error color: Alt-E, then the grid (its cursor starts on the color
     * of the field), two to the left and Enter; the dialog stays, and
     * Shift-Tab twice goes from the grid back to OK. */
    setup("colors::role::title = X11::white X11::black\n");
    yellow = colors_table_find(&env->scheme, &yellow_color);
    grey = colors_table_find(&env->scheme, &grey_color);
    CHECK(yellow > 2 && grey >= 0);
    script_reset(&script);
    key("Alt-e");
    key("Alt-g");
    key("Left");
    key("Left");
    key("Enter");
    key("Shift-Tab");
    key("Shift-Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    /* The cursor starts on the entry which has the yellow of the error
     * role; two to the left is the entry before the entry before it. */
    CHECK(role_has(ROLE_ERROR, table_color(yellow - 2), palette_color(0)));
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    teardown();

    /* The background, the foreground and the title by the keys only: Tab
     * leaves the grid for the next item. */
    setup("");
    script_reset(&script);
    key("Alt-b");
    key("Alt-g");
    key("Ctrl-End");
    key("Enter");
    key("Tab");
    key("space");
    key("Ctrl-Home");
    key("Enter");
    key("Tab");
    key("space");
    key("Ctrl-Home");
    key("Down");
    key("Down");
    key("Enter");
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_is(ROLE_TEXT, 0, 255));
    CHECK(role_is(ROLE_TITLE, 32, 255));
    teardown();

    /* Two answers in a row go to the same field. */
    setup("colors::role::title = X11::white X11::black\n");
    script_reset(&script);
    key("Alt-f");
    key("Alt-g");
    key("Right");
    key("Enter");
    key("Right");
    key("Enter");
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_TEXT, table_color(grey + 2), palette_color(0)));
    CHECK(role_pal(ROLE_TITLE, 15, 0));
    teardown();

    /* The space bar goes from a field to the grid, whose cursor is on the
     * color of the field (7), and sets there as Enter does. */
    setup("colors::role::title = X11::white X11::black\n");
    script_reset(&script);
    key("Alt-f");
    key("space");
    key("Right");
    key("space");
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 1);
    CHECK(role_has(ROLE_TEXT, table_color(grey + 1), palette_color(0)));
    teardown();

    /* Typing digits in a color field changes nothing. */
    setup("colors::role::title = X11::white X11::black\n");
    script_reset(&script);
    key("Alt-f");
    script_type(&script, "200");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(role_pal(ROLE_TEXT, 7, 0));
    teardown();

    /* The same checks of BRIEF as before: a foreground which is the color
     * of the background is refused, and the dialog stays open. */
    setup("");
    script_reset(&script);
    key("Alt-f");
    key("Alt-g");
    key("Ctrl-Home");
    key("Enter");
    key("Tab");
    key("Enter");
    CHECK(run("colorcmd::color") == 0 && result_int == 0);
    CHECK(strstr(dialogs.last_message, "same as background") != NULL ||
          editor.message_is_error != 0);
    teardown();
}


/* All 256 colors are in the dialog at once (no color is left out, no
 * scrolling), each as a cell of its own color; the sample follows the
 * fields; the dialog fits 80 by 24. */
static void
test_dialog_look(void)
{
    int color;
    int column;
    int row;
    int top;
    int bottom;
    int left;
    int right;

    setup("");
    script_reset(&script);

    /* The picture at the start, and at the end after five colors were
     * chosen. */
    script_click(&script, patch_column(1), color_row(1));
    click_label(1);
    script_click(&script, patch_column(14), color_row(14));
    click_label(2);
    script_click(&script, patch_column(15), color_row(15));
    click_label(3);
    script_click(&script, patch_column(11), color_row(11));
    click_label(4);
    script_click(&script, patch_column(12), color_row(12));
    start_probes(0, script.count);
    CHECK(run("colorcmd::color") == 0 && result_int == 0);

    /* The dialog is inside the screen, with no scrolling: the corners of
     * its frame are all there, and the frame is at most 80 by 24. */
    top = -1;
    bottom = -1;
    left = -1;
    right = -1;
    for (row = 0; row < SCREEN_ROWS; row++) {
        for (column = 0; column < SCREEN_COLUMNS; column++) {
            uint32_t ch = shot(0, column, row)->ch;

            if (ch == 0x2554u) {
                top = row;
                left = column;
            } else if (ch == 0x255du) {
                bottom = row;
                right = column;
            }
        }
    }
    CHECK(top >= 0 && left >= 0 && bottom > top && right > left);
    CHECK(shot(0, right, top)->ch == 0x2557u);
    CHECK(shot(0, left, bottom)->ch == 0x255au);
    CHECK(bottom - top + 1 <= SCREEN_ROWS);
    CHECK(right - left + 1 <= SCREEN_COLUMNS);
    CHECK(left == INSIDE_COLUMN - 2 && top == INSIDE_ROW - 1);

    /* Every color of the table is a tile of two columns; the front end
     * paints its color from the table, so the cells hold the marks only. */
    for (color = 0; color < 256; color++) {
        row = color_row(color);
        column = patch_column(color);
        CHECK(shot(0, column, row)->ch == (color == 0 ? '[' : ' '));
        CHECK(shot(0, column + 1, row)->ch == (color == 0 ? ']' : ' '));
    }

    /* The cursor is on the color of the field which sets (the background,
     * 0): the mark at the left of the first row, and the caption. */
    CHECK(shot(0, patch_column(0) - 1, color_row(0))->ch == '>');
    CHECK(shot(0, patch_column(0), INSIDE_ROW + 16)->ch == '^');
    {
        char text[40];

        screen_row_text(probes[0], INSIDE_ROW + 17, patch_column(0), 20, text,
                        sizeof text);
        /* No number is shown, only the name of the color under the cursor
         * (entry 0 is black). */
        CHECK(strncmp(text, "X11::black", 10) == 0);
        screen_row_text(probes[0], INSIDE_ROW + 18, patch_column(0), 30, text,
                        sizeof text);
        CHECK(strncmp(text, "Enter sets: Background color", 28) == 0);
    }

    /* The sample at the start: the colors of the fields (background 0, text
     * 7, title 0, message 15, error 14 are what the roles have). */
    CHECK(memcmp(&env->scheme.table[shot_bg(0, INSIDE_COLUMN, INSIDE_ROW + 11)],
                 &(struct rgb){0, 0, 0}, sizeof (struct rgb)) == 0);
    CHECK(memcmp(&env->scheme.table[shot_fg(0, INSIDE_COLUMN, INSIDE_ROW + 11)],
                 &(struct rgb){170, 170, 170}, sizeof (struct rgb)) == 0);

    /* Each field shows its color between brackets, and no number. */
    {
        static const int chosen[5] = { 1, 14, 15, 11, 12 };
        int field;

        for (field = 0; field < 5; field++) {
            row = INSIDE_ROW + field;
            CHECK(shot(1, INSIDE_COLUMN + 20, row)->ch == '[');
            CHECK(shot(1, INSIDE_COLUMN + 27, row)->ch == ']');
            for (column = INSIDE_COLUMN + 21; column < INSIDE_COLUMN + 27;
                 column++) {
                CHECK(shot(1, column, row)->ch == ' ');
                CHECK(shot_bg(1, column, row) == conv_uint(chosen[field]));
            }
        }
    }

    /* At the end the fields are 1, 14, 15, 11 and 12, and the sample has
     * them: every cell of the line, not only the letters. */
    for (column = INSIDE_COLUMN; column < INSIDE_COLUMN + 31; column++) {
        CHECK(shot_bg(1, column, INSIDE_ROW + 11) == 1);
        CHECK(shot_fg(1, column, INSIDE_ROW + 11) == 14);
        CHECK(shot_bg(1, column, INSIDE_ROW + 12) == 1);
        CHECK(shot_fg(1, column, INSIDE_ROW + 12) == 15);
        CHECK(shot_bg(1, column, INSIDE_ROW + 13) == 1);
        CHECK(shot_fg(1, column, INSIDE_ROW + 13) == 11);
        CHECK(shot_bg(1, column, INSIDE_ROW + 14) == 1);
        CHECK(shot_fg(1, column, INSIDE_ROW + 14) == 12);
    }
    {
        char text[40];

        screen_row_text(probes[1], INSIDE_ROW + 11, INSIDE_COLUMN, 31, text,
                        sizeof text);
        CHECK(strncmp(text, " Text: ", 7) == 0);
        screen_row_text(probes[1], INSIDE_ROW + 12, INSIDE_COLUMN, 31, text,
                        sizeof text);
        CHECK(strncmp(text, " Title: ", 8) == 0);
        screen_row_text(probes[1], INSIDE_ROW + 13, INSIDE_COLUMN, 31, text,
                        sizeof text);
        CHECK(strncmp(text, " Message: ", 10) == 0);
        screen_row_text(probes[1], INSIDE_ROW + 14, INSIDE_COLUMN, 31, text,
                        sizeof text);
        CHECK(strncmp(text, " Error: ", 8) == 0);
    }
    stop_probes();
    host.next_event = script_next;
    teardown();
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bccmd") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "config", config_path, sizeof config_path);
    test_problem();
    test_color_command();
    test_unchanged();
    test_refusals();
    test_color_set_role_primitive();
    test_styles();
    test_scheme_menu();
    test_roles_dialog();
    test_from_role();
    test_edges();
    test_langcfg();
    test_dialog_mouse();
    test_dialog_grid_keys();
    test_dialog_look();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_colorcmd: %d checks failed\n", failures);

        return 1;
    }
    printf("test_colorcmd: all checks passed\n");

    return 0;
}
