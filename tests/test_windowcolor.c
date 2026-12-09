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
 * Unit test of the window colors and of the marked block and the search
 * match in a screen (src/colordraw.c): the primitives window_color and
 * inq_window_color, the background of a window in its cells, a window which
 * a split makes, the save and restore of the color in the layout of the state
 * file (also a file with none and a file with bad lines), and the show of the
 * block of every kind and of the match.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colordraw.h"
#include "colors.h"
#include "editor.h"
#include "macro_config.h"
#include "session_helpers.h"
#include "windraw.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define COLUMNS 80
#define ROWS 25

#define TEXT_BG (colors_active()->role_bg[ROLE_TEXT])
#define TEXT_FG (colors_active()->role_fg[ROLE_TEXT])

/* The table entry of a number of the terminal palette. */
#define PAL(number) (colors_palette_entry(colors_active(), (number)))

static char root[PATH_MAX];
static char file_path[PATH_MAX * 2];
static char message[512];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct screen *screen;
static int64_t result_int;

static const char probe_source[] =
    "module probe {\n"
    "    int find(string pattern)\n"
    "    {\n"
    "        int length;\n"
    "        return search_fwd(pattern, 0, 1, length, 0);\n"
    "    }\n"
    "}\n";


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
    result_int = result.type == MACRO_INT ? result.i : -999;
    macro_value_clear(&result);

    return status;
}


static void
setup(void)
{
    struct macro_error error;
    struct session_places places;
    char state_path[PATH_MAX * 2];
    char config_path[PATH_MAX * 2];

    CHECK(editor_init(&editor, COLUMNS, ROWS - 1) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(macro_load_string(editor.engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    helper_path(root, "state-file", state_path, sizeof state_path);
    helper_path(root, "config-file", config_path, sizeof config_path);
    places.config_override = config_path;
    places.state_override = state_path;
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
    editor_free(&editor);
}


static void
load(const char *text)
{
    buffer_load_bytes(editor.buffer, text, strlen(text));
    view_goto(&editor.view, 0, 0);
}


static void
draw(void)
{
    screen_fill(screen, 0, 0, COLUMNS, ROWS, 0x5a, ROLE_STATUS);
    windraw_draw(&editor.windows, screen);
    colordraw_marks(&editor, screen);
}


static const struct cell *
cell_at(int column, int row)
{
    const struct cell *cell = screen_cell(screen, column, row);

    CHECK(cell != NULL);

    return cell;
}


/* Whether a cell of the text of a window (column and row from the top left
 * of its text rectangle) has the colors. */
static int
text_cell_is(int index, int column, int row, unsigned int fg,
             unsigned int bg)
{
    struct window *window = windows_at(&editor.windows, conv_size(index));
    int x;
    int y;
    int width;
    int height;
    const struct cell *cell;

    windows_text_rect(&editor.windows, window, &x, &y, &width, &height);
    cell = cell_at(x + column, y + row);

    return colors_active()->role_fg[cell->role] == fg &&
        colors_active()->role_bg[cell->role] == bg;
}


/* Whether a cell of the text rectangle of a window has the role. */
static int
text_cell_role(int index, int column, int row, uint8_t role)
{
    struct window *window = windows_at(&editor.windows, conv_size(index));
    int x;
    int y;
    int width;
    int height;

    windows_text_rect(&editor.windows, window, &x, &y, &width, &height);

    return cell_at(x + column, y + row)->role == role;
}


/* The column of the first cell of the title row of a window. */
static int
second_title_x(int index)
{
    return windows_at(&editor.windows, conv_size(index))->x;
}


static void
test_primitives(void)
{
    setup();
    CHECK(run("inq_window_color") == 0 && result_int == -1);
    CHECK(run("window_color 5") == 0 && result_int == -1);
    CHECK(run("inq_window_color") == 0 && result_int == 5);
    CHECK(run("window_color 0") == 0 && result_int == 5);
    CHECK(run("inq_window_color") == 0 && result_int == 0);
    CHECK(run("window_color 7") == 0 && result_int == 0);
    CHECK(run("inq_window_color") == 0 && result_int == 7);

    /* A number above 7 is refused with a message and changes nothing. */
    CHECK(run("window_color 8") == 0 && result_int == 7);
    CHECK(strstr(editor.message, "0 to 7") != NULL);
    CHECK(editor.message_is_error != 0);
    CHECK(run("inq_window_color") == 0 && result_int == 7);

    /* A negative number takes the color away. */
    CHECK(run("window_color -3") == 0 && result_int == 7);
    CHECK(run("inq_window_color") == 0 && result_int == -1);
    CHECK(editor.windows.root->color == WINDOW_NO_COLOR);
    teardown();
}


static void
test_draw(void)
{
    struct window *second;
    int x;
    int y;
    int width;
    int height;

    setup();
    load("hello\nworld\n");
    CHECK(run("split_window 0") == 0);
    CHECK(windows_count(&editor.windows) == 2);
    CHECK(run("set_window 1") == 0);
    CHECK(run("window_color 3") == 0);
    draw();

    /* The title of the current window is bold, the other title is not. */
    CHECK((cell_at(second_title_x(0), windows_at(&editor.windows, 0)->y)->attr
           & CELL_BOLD) != 0);
    CHECK(cell_at(second_title_x(1), windows_at(&editor.windows, 1)->y)->attr
          == 0);

    /* The first window has the color 3 as the background of its text cells,
     * where there is text and where there is none; the second has the
     * background of the scheme. */
    CHECK(text_cell_is(0, 1, 0, TEXT_FG, PAL(3)));
    CHECK(text_cell_is(0, 10, 5, TEXT_FG, PAL(3)));
    CHECK(text_cell_is(1, 1, 0, TEXT_FG, TEXT_BG));
    CHECK(text_cell_is(1, 10, 5, TEXT_FG, TEXT_BG));
    CHECK(cell_at(1, 1)->ch == 'e');

    /* The title row and the border column are not changed. */
    second = windows_at(&editor.windows, 0);
    windows_text_rect(&editor.windows, second, &x, &y, &width, &height);
    CHECK(cell_at(x, second->y)->role == ROLE_TITLE);
    CHECK(second->border != 0);
    CHECK(cell_at(x + width, y)->role == ROLE_BORDER ||
          cell_at(x + width, y)->role == ROLE_BORDER_INACTIVE);

    /* The cell of the cursor keeps the cursor colors. */
    CHECK(cell_at(x, y)->role == ROLE_CURSOR);

    /* The color of a window which is made by a split is the color of the one
     * it came from. */
    CHECK(run("window_color 6") == 0);
    CHECK(run("split_window 1") == 0);
    CHECK(windows_count(&editor.windows) == 3);
    CHECK(windows_at(&editor.windows, 0)->color == 6);
    CHECK(windows_at(&editor.windows, 1)->color == 6);
    CHECK(windows_at(&editor.windows, 2)->color == WINDOW_NO_COLOR);
    draw();
    CHECK(text_cell_is(1, 3, 1, TEXT_FG, PAL(6)));

    /* The colors 0 and 7 are drawn too. */
    CHECK(run("window_color 0") == 0);
    draw();
    CHECK(text_cell_is(1, 2, 1, TEXT_FG, PAL(0)));
    CHECK(run("window_color 7") == 0);
    draw();
    CHECK(text_cell_is(1, 2, 1, TEXT_FG, PAL(7)));
    CHECK(run("window_color 6") == 0);

    /* The color of a scheme which changes follows: the number 6 is a palette
     * number, so a window with no color has the background of the scheme. */
    CHECK(run("window_color -1") == 0);
    draw();
    CHECK(text_cell_is(0, 3, 1, TEXT_FG, PAL(6)));
    CHECK(text_cell_is(1, 3, 1, TEXT_FG, TEXT_BG));
    teardown();
}


static void
test_background_test(void)
{
    uint8_t other;

    CHECK(colordraw_is_text_role(ROLE_TEXT) != 0);
    CHECK(colordraw_is_text_role(ROLE_COMMENT) != 0);
    CHECK(colordraw_is_text_role(ROLE_NUMBER) != 0);
    CHECK(colordraw_is_text_role(ROLE_SCROLLTHUMB) != 0);
    CHECK(colordraw_is_text_role(ROLE_CURSOR) == 0);
    CHECK(colordraw_is_text_role(ROLE_BLOCK) == 0);
    CHECK(colordraw_is_text_role(ROLE_MATCH) == 0);
    CHECK(colordraw_is_text_role(ROLE_TITLE) == 0);
    CHECK(colordraw_is_text_role(ROLE_BUTTON) == 0);

    /* A role of the pool with the background of the text is a text role. */
    other = colors_pair_role(PAL(5), TEXT_BG, 0);
    CHECK(other >= ROLE_COUNT);
    CHECK(colordraw_is_text_role(other) != 0);
    other = colors_pair_role(PAL(5), PAL(6), 0);
    CHECK(other >= ROLE_COUNT);
    CHECK(colordraw_is_text_role(other) == 0);
}


/* Whether the cell of the first window at the column of the text and the row
 * (from zero) has the colors of the block. */
static int
is_block(int column, int row)
{
    return text_cell_role(0, column, row, ROLE_BLOCK);
}


static int
is_text(int column, int row)
{
    return text_cell_is(0, column, row, TEXT_FG, TEXT_BG);
}


static void
test_block(void)
{
    setup();
    load("abcdef\nghijkl\nmnopqr\n");

    /* Inclusive from the start of the text: the first line is all block,
     * the second up to the cursor, whose cell has the cursor colors. */
    CHECK(run("drop_anchor 1") == 0);
    view_goto(&editor.view, 1, 2);
    draw();
    CHECK(is_block(0, 0));
    CHECK(is_block(5, 0));
    CHECK(is_block(30, 0));
    CHECK(is_block(0, 1));
    CHECK(is_block(1, 1));
    CHECK(text_cell_role(0, 2, 1, ROLE_CURSOR));
    CHECK(is_text(3, 1));
    CHECK(is_text(0, 2));
    teardown();

    setup();
    load("abcdef\nghijkl\nmnopqr\n");
    view_goto(&editor.view, 0, 2);
    CHECK(run("drop_anchor 1") == 0);
    view_goto(&editor.view, 1, 3);
    draw();
    CHECK(is_text(1, 0));
    CHECK(is_block(2, 0));
    CHECK(is_block(3, 0));
    CHECK(is_block(5, 0));
    CHECK(is_block(0, 1));
    CHECK(is_block(2, 1));
    CHECK(text_cell_role(0, 3, 1, ROLE_CURSOR));
    CHECK(is_text(4, 1));
    CHECK(is_text(0, 2));
    teardown();

    /* The block is drawn in every window which shows the buffer. */
    setup();
    load("abcdef\nghijkl\nmnopqr\n");
    CHECK(run("split_window 0") == 0);
    view_goto(&editor.view, 0, 1);
    CHECK(run("drop_anchor 3") == 0);
    view_goto(&editor.view, 1, 1);
    draw();
    CHECK(is_block(0, 0));
    CHECK(is_block(5, 0));
    CHECK(is_block(40, 0));
    CHECK(text_cell_role(1, 0, 0, ROLE_BLOCK));
    CHECK(text_cell_is(1, 2, 2, TEXT_FG, TEXT_BG));
    teardown();

    /* Column kind: a rectangle. */
    setup();
    load("abcdef\nghijkl\nmnopqr\n");
    view_goto(&editor.view, 0, 1);
    CHECK(run("drop_anchor 2") == 0);
    view_goto(&editor.view, 1, 3);
    draw();
    CHECK(is_text(0, 0));
    CHECK(is_block(1, 0));
    CHECK(is_block(3, 0));
    CHECK(is_text(4, 0));
    CHECK(is_block(2, 1));
    CHECK(is_text(1, 2));
    teardown();

    /* Inclusive with the anchor after the cursor: the anchor cell is in. */
    setup();
    load("abcdef\nghijkl\nmnopqr\n");
    view_goto(&editor.view, 0, 3);
    CHECK(run("drop_anchor 1") == 0);
    view_goto(&editor.view, 0, 1);
    draw();
    CHECK(is_text(0, 0));
    CHECK(text_cell_role(0, 1, 0, ROLE_CURSOR));
    CHECK(is_block(2, 0));
    CHECK(is_block(3, 0));
    CHECK(is_text(4, 0));
    teardown();

    /* Non-inclusive with the anchor after the cursor: the anchor is out. */
    setup();
    load("abcdef\nghijkl\nmnopqr\n");
    view_goto(&editor.view, 0, 3);
    CHECK(run("drop_anchor 4") == 0);
    view_goto(&editor.view, 0, 1);
    draw();
    CHECK(is_block(2, 0));
    CHECK(is_text(3, 0));
    CHECK(is_text(4, 0));
    teardown();

    /* Non-inclusive: the cell of the cursor is not in the block. */
    setup();
    load("abcdef\nghijkl\nmnopqr\n");
    view_goto(&editor.view, 0, 1);
    CHECK(run("drop_anchor 4") == 0);
    view_goto(&editor.view, 0, 3);
    draw();
    CHECK(is_text(0, 0));
    CHECK(is_block(1, 0));
    CHECK(is_block(2, 0));
    CHECK(text_cell_role(0, 3, 0, ROLE_CURSOR));
    CHECK(is_text(4, 0));
    teardown();
}


static void
test_match(void)
{
    setup();
    load("hello world\nsecond line\n");
    CHECK(run("probe::find \"world\"") == 0 && result_int > 0);
    draw();

    /* The match has the colors of the role match while the cursor is at its
     * start; the cursor cell keeps its colors. */
    CHECK(text_cell_role(0, 6, 0, ROLE_CURSOR));
    CHECK(text_cell_role(0, 7, 0, ROLE_MATCH));
    CHECK(text_cell_role(0, 10, 0, ROLE_MATCH));
    CHECK(is_text(11, 0));
    CHECK(is_text(5, 0));

    /* A move of the cursor ends the show. */
    view_goto(&editor.view, 1, 0);
    draw();
    CHECK(is_text(7, 0));
    CHECK(is_text(10, 0));

    /* The match wins over the block. */
    view_goto(&editor.view, 0, 0);
    CHECK(run("drop_anchor 3") == 0);
    CHECK(run("probe::find \"world\"") == 0 && result_int > 0);
    draw();
    CHECK(text_cell_role(0, 8, 0, ROLE_MATCH));
    CHECK(is_block(2, 0));
    CHECK(is_block(2, 1) == 0);
    teardown();
}


/* The layout lines which the state holds, as a text. */
static const char *
layout_line(size_t index)
{
    const struct state_section *section =
        state_section_get(&env->state, "windows");

    if (section == NULL || index >= section->lines.count) {
        return "";
    }

    return section->lines.items[index];
}


static void
test_state(void)
{
    const char *old_layout[] = {
        "size 80 24", "zoom 0", "S side 32768", "W 1 1 1 1 1 -",
        "W 0 1 1 1 1 -"
    };
    const char *bad_layout[] = {
        "size 80 24", "zoom 0", "S side 32768", "W 1 1 1 1 1 -", "B 9",
        "W 0 1 1 1 1 -", "B x"
    };
    const char *good_layout[] = {
        "size 80 24", "zoom 0", "S side 32768", "W 1 1 1 1 1 -", "B 4",
        "W 0 1 1 1 1 -", "B 0"
    };
    size_t i;
    int found = 0;

    /* A layout is saved with the colors. */
    setup();
    CHECK(editor_open(&editor, file_path, message, sizeof message) ==
          FILES_OK);
    CHECK(run("window_color 2") == 0);
    CHECK(run("split_window 0") == 0);
    CHECK(run("set_window 2") == 0);
    CHECK(run("window_color -1") == 0);
    CHECK(run("split_window 1") == 0);
    CHECK(run("set_window 3") == 0);
    CHECK(run("window_color 0") == 0);
    CHECK(run("state_save") == 0 && result_int == 1);
    for (i = 0; layout_line(i)[0] != '\0'; i++) {
        if (strcmp(layout_line(i), "B 2") == 0 ||
            strcmp(layout_line(i), "B 0") == 0) {
            found++;
        }
        CHECK(strcmp(layout_line(i), "B -1") != 0);
    }
    CHECK(found == 2);
    teardown();

    /* The next session has them again. */
    setup();
    CHECK(run("state_restore") == 0 && result_int == 1);
    CHECK(windows_count(&editor.windows) == 3);
    CHECK(windows_at(&editor.windows, 0)->color == 2);
    CHECK(windows_at(&editor.windows, 1)->color == WINDOW_NO_COLOR);
    CHECK(windows_at(&editor.windows, 2)->color == 0);
    teardown();

    /* Even one window keeps its color. */
    setup();
    CHECK(editor_open(&editor, file_path, message, sizeof message) ==
          FILES_OK);
    CHECK(run("window_color 5") == 0);
    CHECK(run("state_save") == 0 && result_int == 1);
    CHECK(state_section_get(&env->state, "windows") != NULL);
    teardown();
    setup();
    CHECK(run("state_restore") == 0 && result_int == 1);
    CHECK(editor.windows.root->color == 5);
    teardown();

    /* A file without colors, a file with bad lines, a good file. */
    setup();
    CHECK(state_section_set(&env->state, "windows", old_layout, 5) == 0);
    CHECK(state_file_note(&env->state, file_path, 1, 1, 1, 1) == 0);
    CHECK(run("state_restore") == 0);
    CHECK(windows_count(&editor.windows) == 2);
    CHECK(windows_at(&editor.windows, 0)->color == WINDOW_NO_COLOR);
    CHECK(windows_at(&editor.windows, 1)->color == WINDOW_NO_COLOR);
    teardown();
    setup();
    CHECK(state_section_set(&env->state, "windows", bad_layout, 7) == 0);
    CHECK(state_file_note(&env->state, file_path, 1, 1, 1, 1) == 0);
    CHECK(run("state_restore") == 0);
    CHECK(windows_count(&editor.windows) == 2);
    CHECK(windows_at(&editor.windows, 0)->color == WINDOW_NO_COLOR);
    CHECK(windows_at(&editor.windows, 1)->color == WINDOW_NO_COLOR);
    teardown();
    setup();
    CHECK(state_section_set(&env->state, "windows", good_layout, 7) == 0);
    CHECK(state_file_note(&env->state, file_path, 1, 1, 1, 1) == 0);
    CHECK(run("state_restore") == 0);
    CHECK(windows_at(&editor.windows, 0)->color == 4);
    CHECK(windows_at(&editor.windows, 1)->color == 0);
    teardown();
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bwcol") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "a.txt", file_path, sizeof file_path);
    CHECK(helper_put(file_path, "hello\n", 6) == 0);
    test_primitives();
    test_draw();
    test_background_test();
    test_block();
    test_match();
    test_state();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_windowcolor: %d checks failed\n", failures);

        return 1;
    }
    printf("test_windowcolor: all checks passed\n");

    return 0;
}
