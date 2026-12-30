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
 * Unit test of the syntax colors which follow the command Color (worklist
 * item C39): the choice of the macro module rolepick (macros/rolepick.cb) for
 * every pair of background and text color (the six roles are different from
 * each other, from the background and from the text, and can be read on the
 * background), the same choice for all 256 pairs as the table of the C
 * chooser which was removed (choice_table), the macro rolepick::syntax_roles
 * and the primitive color_syntax_role which sets a role, the old names
 * color_syntax_roles and color_syntax_table which are aliases of the macros,
 * the command Color which calls it, the text of a C file in a window (at
 * least four colors for comment, string, keyword and number, none the color
 * of the background), and the pass
 * colordraw_fix_roles which never draws a role in the color of the
 * background of its cell.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colordraw.h"
#include "colors.h"
#include "config.h"
#include "editor.h"
#include "events.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "rolepick.h"
#include "session_helpers.h"
#include "windraw.h"

#include <stdlib.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define COLUMNS 80
#define ROWS 25

static char root[PATH_MAX];
static char config_path[PATH_MAX * 2];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static struct screen *screen;
static int64_t result_int;

static const enum color_role roles[ROLEPICK_COUNT] = {
    ROLE_COMMENT, ROLE_STRING, ROLE_KEYWORD, ROLE_NUMBER, ROLE_CHARACTER,
    ROLE_PREPROCESSOR
};


static int
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    editor.message[0] = '\0';
    status = macro_execute(editor.engine, command, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    result_int = RESULT_IS_NUMBER(result) ? result.i : -999;
    macro_value_clear(&result);

    return status;
}


/* The DOS color (0 to 15) of a role for a background and a text color, from
 * the macro module rolepick, or -1 when there is no choice. */
static int
choice(int background, int text, int role)
{
    char command[96];

    snprintf(command, sizeof command, "rolepick::choice %d %d %d",
             background, text, role);
    CHECK(run(command) == 0);

    return conv_int(result_int);
}


/* The colors of all six roles for a background and a text color. */
static void
choose_all(int background, int text, int chosen[ROLEPICK_COUNT])
{
    int role;

    for (role = 0; role < ROLEPICK_COUNT; role++) {
        chosen[role] = choice(background, text, role);
    }
}


/* The choice of the C chooser for each pair of DOS colors (background * 16 +
 * text), before it was moved to the macro module: the six roles in order. */
static const int choice_table[256][ROLEPICK_COUNT] = {
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 15 },
    { 11, 14, 15, 13, 12, 9 },
    { 10, 14, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 15, 9 },
    { 10, 14, 11, 12, 15, 9 },
    { 10, 11, 15, 13, 12, 9 },
    { 10, 14, 11, 13, 12, 9 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 3, 5, 4, 0 },
    { 3, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 4, 0 },
    { 2, 6, 1, 5, 3, 0 },
    { 2, 6, 1, 4, 3, 0 },
    { 2, 4, 1, 5, 3, 0 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 },
    { 2, 6, 1, 5, 3, 4 }
};


static void
setup(void)
{
    struct session_places places;
    static const char text[] = "autosave = false\n";

    CHECK(helper_put(config_path, text, sizeof text - 1) == 0);
    CHECK(editor_init(&editor, COLUMNS, ROWS - 1) == 0);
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
    screen = screen_new(COLUMNS, ROWS);
    CHECK(screen != NULL);
}


static void
teardown(void)
{
    screen_free(screen);
    macro_config_attach(NULL);
    session_env_free(env);
    free(env);
    env = NULL;
    macro_dialog_free(&dialogs);
    editor_free(&editor);
}


static int
same_color(struct rgb a, struct rgb b)
{
    return a.red == b.red && a.green == b.green && a.blue == b.blue;
}


/* The color of the foreground of the cell. */
static struct rgb
fg_of(int column, int row)
{
    return env->scheme.table[env->scheme.role_fg[
        screen_cell(screen, column, row)->role]];
}


static struct rgb
bg_of(int column, int row)
{
    return env->scheme.table[env->scheme.role_bg[
        screen_cell(screen, column, row)->role]];
}


/* ---- The choice, for every pair ---- */

static void
test_choice(void)
{
    int background;
    int text;
    int pairs = 0;

    setup();
    for (background = 0; background < 16; background++) {
        for (text = 0; text < 16; text++) {
            int chosen[ROLEPICK_COUNT];
            int a;
            int b;

            if (text == background) {
                continue;
            }
            pairs++;
            choose_all(background, text, chosen);
            for (a = 0; a < ROLEPICK_COUNT; a++) {
                CHECK(chosen[a] >= 0 && chosen[a] < 16);
                CHECK(chosen[a] != background);
                CHECK(chosen[a] != text);
                CHECK(rolepick_contrast(chosen[a], background) != 0);
                for (b = a + 1; b < ROLEPICK_COUNT; b++) {
                    CHECK(chosen[a] != chosen[b]);
                }
            }
        }
    }
    CHECK(pairs == 16 * 15);

    /* Not a DOS color: nothing is chosen. */
    CHECK(choice(-1, 7, 0) == -1);
    CHECK(choice(16, 7, 0) == -1);
    CHECK(choice(0, -1, 0) == -1);
    CHECK(choice(0, 16, 0) == -1);
    teardown();
}


/* The macro gives the choice of the C chooser for all 256 pairs of DOS
 * colors, role by role. */
static void
test_table(void)
{
    int background;
    int text;

    setup();
    for (background = 0; background < 16; background++) {
        for (text = 0; text < 16; text++) {
            int chosen[ROLEPICK_COUNT];
            int role;

            choose_all(background, text, chosen);
            for (role = 0; role < ROLEPICK_COUNT; role++) {
                CHECK(chosen[role] ==
                      choice_table[background * 16 + text][role]);
            }
        }
    }
    teardown();
}


static void
test_preferences(void)
{
    int chosen[ROLEPICK_COUNT];

    setup();
    /* Light text on a black background: the first choices where they have
     * contrast (green is dark on a dark background, so the bright form). */
    choose_all(0, 7, chosen);
    CHECK(chosen[ROLEPICK_COMMENT] == 10);
    CHECK(chosen[ROLEPICK_STRING] == 14);
    CHECK(chosen[ROLEPICK_KEYWORD] == 11);
    CHECK(chosen[ROLEPICK_NUMBER] == 13);
    CHECK(chosen[ROLEPICK_CHARACTER] == 12);
    CHECK(chosen[ROLEPICK_PREPROCESSOR] == 9);

    /* Dark text on a white background: comments are green, strings brown. */
    choose_all(7, 0, chosen);
    CHECK(chosen[ROLEPICK_COMMENT] == 2);
    CHECK(chosen[ROLEPICK_STRING] == 6);
    CHECK(chosen[ROLEPICK_KEYWORD] == 1);
    CHECK(chosen[ROLEPICK_NUMBER] == 5);
    CHECK(chosen[ROLEPICK_CHARACTER] == 3);
    CHECK(chosen[ROLEPICK_PREPROCESSOR] == 4);

    /* The case of the owner: yellow on blue. */
    choose_all(1, 14, chosen);
    CHECK(chosen[ROLEPICK_COMMENT] == 10);
    CHECK(chosen[ROLEPICK_STRING] != 14);
    CHECK(chosen[ROLEPICK_STRING] != 1);

    CHECK(rolepick_is_light(7) != 0);
    CHECK(rolepick_is_light(8) == 0);
    CHECK(rolepick_is_light(0) == 0);
    CHECK(rolepick_is_light(6) == 0);
    CHECK(rolepick_is_light(9) != 0);
    CHECK(rolepick_is_light(15) != 0);
    CHECK(rolepick_contrast(0, 0) == 0);
    CHECK(rolepick_contrast(15, 7) == 0);
    CHECK(rolepick_contrast(1, 2) == 0);
    CHECK(rolepick_contrast(14, 1) != 0);
    CHECK(rolepick_contrast(1, 14) != 0);
    CHECK_TEXT(rolepick_name(ROLEPICK_COMMENT), "comment");
    CHECK_TEXT(rolepick_name(ROLEPICK_PREPROCESSOR), "preprocessor");
    CHECK_TEXT(rolepick_name(-1), "");
    CHECK_TEXT(rolepick_name(ROLEPICK_COUNT), "");
    teardown();
}


/* ---- The primitive, the command and the window ---- */

static void
load_c_text(void)
{
    static const char text[] =
        "int x = 42; // c\n\"s\" 'c' \"t\"\n#define A 1\n";

    buffer_load_bytes(editor.buffer, text, strlen(text));
    view_goto(&editor.view, 3, 0);
    CHECK(editor_command(&editor, "set_language \"c\"") == 0);
}


/* Whether four cells of the drawn window (a keyword, a number, a comment and
 * a string) have four different colors, none the color of the background. */
static void
check_window(int background, int text)
{
    struct rgb keyword;
    struct rgb number;
    struct rgb comment;
    struct rgb string;
    struct rgb back;

    screen_fill(screen, 0, 0, COLUMNS, ROWS, 0x5a, ROLE_STATUS);
    windraw_draw(&editor.windows, screen);
    colordraw_fix_roles(&env->scheme, screen);

    /* Row 1 is the first line of the text (row 0 is the title). */
    keyword = fg_of(0, 1);
    number = fg_of(8, 1);
    comment = fg_of(12, 1);
    string = fg_of(0, 2);
    back = bg_of(0, 1);
    if (!same_color(back, colors_rgb(&env->scheme, conv_uint(background)))) {
        printf("bg %d text %d: cell bg %d\n", background, text,
               env->scheme.role_bg[screen_cell(screen, 0, 1)->role]);
    }
    CHECK(same_color(back, colors_rgb(&env->scheme, conv_uint(background))));
    CHECK(!same_color(keyword, back));
    CHECK(!same_color(number, back));
    CHECK(!same_color(comment, back));
    CHECK(!same_color(string, back));
    CHECK(!same_color(keyword, number));
    CHECK(!same_color(keyword, comment));
    CHECK(!same_color(keyword, string));
    CHECK(!same_color(number, comment));
    CHECK(!same_color(number, string));
    CHECK(!same_color(comment, string));
    CHECK(!same_color(keyword, colors_rgb(&env->scheme, conv_uint(text))));
    CHECK(!same_color(number, colors_rgb(&env->scheme, conv_uint(text))));
    CHECK(!same_color(comment, colors_rgb(&env->scheme, conv_uint(text))));
    CHECK(!same_color(string, colors_rgb(&env->scheme, conv_uint(text))));

    /* The plain text keeps the text color. */
    CHECK(same_color(fg_of(4, 1), colors_rgb(&env->scheme, conv_uint(text))));
}


static void
test_every_pair(void)
{
    int background;
    int text;

    setup();
    load_c_text();
    for (background = 0; background < 8; background++) {
        for (text = 0; text < 16; text++) {
            char command[96];
            int i;

            if (text == background) {
                continue;
            }
            snprintf(command, sizeof command,
                     "colorcmd::apply %u %u 15 7 12",
                     colors_palette_entry(&env->scheme, conv_uint(background)),
                     colors_palette_entry(&env->scheme, conv_uint(text)));
            CHECK(run(command) == 0 && result_int == 1);

            /* The roles are pairwise different, differ from the text and
             * from the background. */
            for (i = 0; i < ROLEPICK_COUNT; i++) {
                struct rgb fg;
                struct rgb bg;
                struct rgb back_color = colors_rgb(&env->scheme,
                                                   conv_uint(background));
                struct rgb text_color = colors_rgb(&env->scheme,
                                                   conv_uint(text));
                int j;

                colors_get_role(&env->scheme, roles[i], &fg, &bg);
                CHECK(same_color(bg, back_color));
                CHECK(!same_color(fg, back_color));
                CHECK(!same_color(fg, text_color));
                for (j = i + 1; j < ROLEPICK_COUNT; j++) {
                    struct rgb other;
                    struct rgb ignored;

                    colors_get_role(&env->scheme, roles[j], &other,
                                    &ignored);
                    CHECK(!same_color(fg, other));
                }
            }
            check_window(background, text);
        }
    }
    teardown();
}


static void
test_primitive(void)
{
    char command[96];
    int chosen[ROLEPICK_COUNT];
    int i;

    setup();

    /* The roles have the colors of the choice and are kept as the other
     * four are. */
    CHECK(run("rolepick::syntax_roles 1 14") == 0 && result_int == 1);
    choose_all(1, 14, chosen);
    for (i = 0; i < ROLEPICK_COUNT; i++) {
        struct rgb fg;
        struct rgb bg;
        char key[80];
        char value[96];
        char first[40];
        char second[40];

        colors_get_role(&env->scheme, roles[i], &fg, &bg);
        CHECK(same_color(fg, colors_rgb(&env->scheme, conv_uint(chosen[i]))));
        CHECK(same_color(bg, colors_rgb(&env->scheme, conv_uint(1))));
        snprintf(key, sizeof key, "colors::role::%s", rolepick_name(i));
        {
            struct rgb text_color = colors_rgb(&env->scheme,
                                               conv_uint(chosen[i]));
            struct rgb back_color = colors_rgb(&env->scheme, 1);

            colors_format_name(&text_color, first, sizeof first);
            colors_format_name(&back_color, second, sizeof second);
        }
        snprintf(value, sizeof value, "%s %s", first, second);
        CHECK(config_get(&env->config, key) != NULL);
        CHECK_TEXT(config_get(&env->config, key), value);
    }

    /* The same with entries of the color table. */
    CHECK(run("rolepick::syntax_table 1 14") == 0 && result_int == 1);
    {
        struct rgb fg;
        struct rgb bg;

        colors_get_role(&env->scheme, ROLE_COMMENT, &fg, &bg);
        CHECK(same_color(bg, colors_table_rgb(&env->scheme, 1)));
    }

    /* A number which is no palette color changes nothing. */
    snprintf(command, sizeof command, "rolepick::syntax_roles 256 7");
    CHECK(run(command) == 0 && result_int == 0);
    CHECK(strstr(editor.message, "Invalid color: must be 0-255") != NULL);
    CHECK(run("rolepick::syntax_roles 1 -1") == 0 && result_int == 0);
    CHECK(run("rolepick::syntax_roles -1 1") == 0 && result_int == 0);
    CHECK(run("rolepick::syntax_roles 1 256") == 0 && result_int == 0);
    CHECK(strstr(editor.message, "Invalid color: must be 0-255") != NULL);
    {
        struct rgb fg;
        struct rgb bg;

        colors_get_role(&env->scheme, ROLE_COMMENT, &fg, &bg);
        CHECK(same_color(fg, colors_rgb(&env->scheme, conv_uint(chosen[0]))));
    }

    /* Choosing a scheme forgets them like the other overrides. */
    CHECK(run("color_scheme dark") == 0 && result_int == 1);
    CHECK_TEXT(config_get(&env->config, "colors::role::comment"), "none");
    CHECK_TEXT(config_get(&env->config, "colors::role::preprocessor"), "none");
    teardown();
}


/* What a call which sets the roles leaves: its result, its message and the
 * two colors of each of the six roles. */
struct roles_state {
    int64_t result;
    char message[EDITOR_MESSAGE];
    struct rgb fg[ROLEPICK_COUNT];
    struct rgb bg[ROLEPICK_COUNT];
};


/* Run "name background text" after the roles were given the colors of the
 * scheme again, and keep what it leaves. */
static void
roles_after(const char *name, int background, int text,
            struct roles_state *state)
{
    char command[96];
    int i;

    CHECK(run("color_scheme dark") == 0 && result_int == 1);
    snprintf(command, sizeof command, "%s %d %d", name, background, text);
    CHECK(run(command) == 0);
    state->result = result_int;
    snprintf(state->message, sizeof state->message, "%s", editor.message);
    for (i = 0; i < ROLEPICK_COUNT; i++) {
        colors_get_role(&env->scheme, roles[i], &state->fg[i], &state->bg[i]);
    }
}


/* Whether the old name and the new name of a call left the same. */
static int
same_roles(const struct roles_state *old, const struct roles_state *current)
{
    int i;

    if (old->result != current->result ||
        strcmp(old->message, current->message) != 0) {
        return 0;
    }
    for (i = 0; i < ROLEPICK_COUNT; i++) {
        if (!same_color(old->fg[i], current->fg[i]) ||
            !same_color(old->bg[i], current->bg[i])) {
            return 0;
        }
    }

    return 1;
}


/* The old primitive names color_syntax_roles and color_syntax_table are
 * aliases of the macros rolepick::syntax_roles and rolepick::syntax_table:
 * for each of the 256 pairs of a DOS background and a DOS text color (the
 * pairs of choice_table), and for numbers outside 0 to 255, both names give
 * the same result and message and leave the roles with the same colors. */
static void
test_aliases(void)
{
    static const char *const names[2][2] = {
        { "color_syntax_roles", "rolepick::syntax_roles" },
        { "color_syntax_table", "rolepick::syntax_table" }
    };
    static const int refused[4][2] = {
        { 256, 7 }, { 1, -1 }, { -1, 1 }, { 1, 256 }
    };
    struct roles_state old;
    struct roles_state current;
    int pair;
    int differ;
    size_t n;
    int i;

    setup();
    for (n = 0; n < 2; n++) {
        differ = 0;
        for (pair = 0; pair < 256; pair++) {
            roles_after(names[n][0], pair / 16, pair % 16, &old);
            roles_after(names[n][1], pair / 16, pair % 16, &current);
            if (old.result != 1 || !same_roles(&old, &current)) {
                printf("FAILED: %s %d %d differs from %s\n", names[n][0],
                       pair / 16, pair % 16, names[n][1]);
                differ++;
            }
        }
        CHECK(differ == 0);
        for (i = 0; i < 4; i++) {
            roles_after(names[n][0], refused[i][0], refused[i][1], &old);
            roles_after(names[n][1], refused[i][0], refused[i][1], &current);
            CHECK(old.result == 0);
            CHECK(strstr(old.message, "Invalid color: must be 0-255") !=
                  NULL);
            CHECK(same_roles(&old, &current));
        }
    }
    teardown();
}


/* ---- The pass which never draws a role in the background color ---- */

static void
test_fix_roles(void)
{
    static const uint8_t language_role[ROLEPICK_COUNT] = {
        ROLE_COMMENT, ROLE_STRING, ROLE_KEYWORD, ROLE_NUMBER, ROLE_CHARACTER,
        ROLE_PREPROCESSOR
    };
    struct color_scheme scheme;
    struct screen *small = screen_new(8, 2);
    struct rgb same = { 0x12, 0x34, 0x56 };
    struct rgb other = { 0xaa, 0xbb, 0xcc };
    int column;

    CHECK(small != NULL);
    colors_default(&scheme);
    colors_activate(&scheme);
    for (column = 0; column < ROLEPICK_COUNT; column++) {
        /* The foreground of the role is its own background, for the first
         * three roles; the others differ. */
        colors_set_role(&scheme, roles[column], column < 3 ? &same : &other,
                        &same);
        screen_put(small, column, 0, 'a', language_role[column]);
        screen_put(small, column, 1, 'b', language_role[column]);
    }
    colors_set_role(&scheme, ROLE_TEXT, &other, &same);
    colordraw_fix_roles(&scheme, small);
    for (column = 0; column < ROLEPICK_COUNT; column++) {
        int row;

        for (row = 0; row < 2; row++) {
            const struct cell *cell = screen_cell(small, column, row);

            CHECK(cell->ch == (row == 0 ? 'a' : 'b'));
            if (column < 3) {
                /* The text color on the background of the role. */
                CHECK(scheme.role_fg[cell->role] ==
                      scheme.role_fg[ROLE_TEXT]);
                CHECK(scheme.role_bg[cell->role] ==
                      scheme.role_bg[roles[column]]);
            } else {
                CHECK(cell->role == language_role[column]);
            }
        }
    }

    /* A cell which is not a role of a language is left alone, even when its
     * colors are the same. */
    colors_set_role(&scheme, ROLE_TITLE, &same, &same);
    screen_put(small, 7, 0, 'x', ROLE_TITLE);
    screen_put(small, 7, 1, 'y', ROLE_TEXT);
    colordraw_fix_roles(&scheme, small);
    CHECK(screen_cell(small, 7, 0)->role == ROLE_TITLE);
    CHECK(screen_cell(small, 7, 1)->role == ROLE_TEXT);
    colors_activate(NULL);
    screen_free(small);
}


int
main(void)
{
    CHECK(helper_make_root(root, sizeof root, "syntaxcolors") == 0);
    helper_path(root, "config", config_path, sizeof config_path);
    test_choice();
    test_table();
    test_preferences();
    test_primitive();
    test_aliases();
    test_fix_roles();
    test_every_pair();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_syntaxcolors: %d checks failed\n", failures);

        return 1;
    }
    printf("test_syntaxcolors: all checks passed\n");

    return 0;
}
