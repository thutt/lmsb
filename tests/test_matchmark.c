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
 * Unit test of the match of the last search (src/matchmark.c): the place of
 * the match, the cells which are painted (tabs, UTF-8, a scrolled window, a
 * window which is not the current one), when the match goes away (a key which
 * is not a search key, the cursor, a change of the text), and the whole way
 * through an editor: a search key finds a match, windraw_draw shows it in the
 * colors of the role match, and the next key which is not a search key takes
 * it away.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "editor.h"
#include "events.h"
#include "macro_dialog.h"
#include "matchmark.h"
#include "windraw.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>


static struct re_pos
at(size_t line, size_t offset)
{
    struct re_pos pos;

    pos.line = line;
    pos.offset = offset;

    return pos;
}


/* Whether the cell of the screen has the colors of the match. */
static int
is_match(const struct screen *screen, int column, int row)
{
    const struct cell *cell = screen_cell(screen, column, row);

    return cell->role == ROLE_MATCH;
}


/* How many cells of the row, from column "from" to "to", are match cells. */
static int
count_match(const struct screen *screen, int row, int from, int to)
{
    int column;
    int count = 0;

    for (column = from; column < to; column++) {
        if (is_match(screen, column, row) != 0) {
            count++;
        }
    }

    return count;
}


static void
fill_screen(struct screen *screen)
{
    screen_fill(screen, 0, 0, screen->columns, screen->rows, 'x', ROLE_TEXT);
}


static void
test_paint(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;
    struct matchmark mark;
    struct screen *screen = screen_new(40, 6);
    const char *text = "one two three\n\tfour\ncaf\xc3\xa9 five\nlast line\n";

    CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);
    view_init(&view, buffer, 40, 6);
    matchmark_clear(&mark);
    view_goto(&view, 0, 4);

    /* "two" in the first line is drawn, and nothing else. */
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    CHECK(matchmark_shown(&mark, buffer, &view) != 0);
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 1);
    CHECK(count_match(screen, 0, 0, 40) == 3);
    CHECK(is_match(screen, 4, 0) != 0);
    CHECK(is_match(screen, 6, 0) != 0);
    CHECK(is_match(screen, 3, 0) == 0);
    CHECK(is_match(screen, 7, 0) == 0);
    CHECK(count_match(screen, 1, 0, 40) == 0);

    /* The window is at an offset of the screen. */
    fill_screen(screen);
    matchmark_paint(&mark, screen, 5, 2, 30, 4, &view, buffer, 1);
    CHECK(count_match(screen, 2, 0, 40) == 3);
    CHECK(is_match(screen, 9, 2) != 0);
    CHECK(is_match(screen, 11, 2) != 0);
    CHECK(count_match(screen, 0, 0, 40) == 0);

    /* Not the current window: nothing. */
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 0);
    CHECK(count_match(screen, 0, 0, 40) == 0);

    /* After a tab the columns are those of the screen: "four" starts at the
     * column 8. */
    view_goto(&view, 1, 8);
    matchmark_set(&mark, buffer, at(1, 1), at(1, 5), 1, 8);
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 1);
    CHECK(count_match(screen, 1, 0, 40) == 4);
    CHECK(is_match(screen, 8, 1) != 0);
    CHECK(is_match(screen, 11, 1) != 0);
    CHECK(is_match(screen, 7, 1) == 0);

    /* UTF-8: a character is one column. */
    view_goto(&view, 2, 0);
    matchmark_set(&mark, buffer, at(2, 0), at(2, 5), 2, 0);
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 1);
    CHECK(count_match(screen, 2, 0, 40) == 4);
    CHECK(is_match(screen, 3, 2) != 0);
    CHECK(is_match(screen, 4, 2) == 0);

    /* A match which reaches into the next line is cut at the end of its
     * first line. */
    view_goto(&view, 0, 8);
    matchmark_set(&mark, buffer, at(0, 8), at(1, 2), 0, 8);
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 1);
    CHECK(count_match(screen, 0, 0, 40) == 5);
    CHECK(count_match(screen, 1, 0, 40) == 0);

    /* A window scrolled to the right shows the part of the match which is
     * in it; a match which is left of the window is not drawn. */
    view_goto(&view, 0, 4);
    view.left = 5;
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 1);
    CHECK(count_match(screen, 0, 0, 40) == 2);
    CHECK(is_match(screen, 0, 0) != 0);
    CHECK(is_match(screen, 1, 0) != 0);
    CHECK(is_match(screen, 2, 0) == 0);
    view.left = 8;
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 6, &view, buffer, 1);
    CHECK(count_match(screen, 0, 0, 40) == 0);
    view.left = 0;

    /* A window which is narrower than the match cuts it. */
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 6, 6, &view, buffer, 1);
    CHECK(count_match(screen, 0, 0, 40) == 2);
    CHECK(is_match(screen, 6, 0) == 0);

    /* A line which is not in the window. */
    view_goto(&view, 3, 0);
    matchmark_set(&mark, buffer, at(3, 0), at(3, 4), 3, 0);
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 3, &view, buffer, 1);
    CHECK(count_match(screen, 3, 0, 40) == 0);
    view.top = 1;
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 3, &view, buffer, 1);
    CHECK(count_match(screen, 2, 0, 40) == 4);
    view.top = 4;
    fill_screen(screen);
    matchmark_paint(&mark, screen, 0, 0, 40, 3, &view, buffer, 1);
    CHECK(count_match(screen, 0, 0, 40) == 0);

    screen_free(screen);
    buffer_free(buffer);
}


static void
test_validity(void)
{
    struct buffer *buffer = buffer_new();
    struct buffer *other = buffer_new();
    struct view view;
    struct matchmark mark;

    CHECK(buffer_load_bytes(buffer, "one two\nthree\n", 14) == 0);
    view_init(&view, buffer, 40, 6);
    matchmark_clear(&mark);
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    view_goto(&view, 0, 4);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    CHECK(matchmark_shown(&mark, buffer, &view) != 0);

    /* The cursor moves: the match is no longer shown. */
    view_goto(&view, 0, 5);
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    view_goto(&view, 1, 4);
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    view_goto(&view, 0, 4);
    CHECK(matchmark_shown(&mark, buffer, &view) != 0);

    /* The text changes. */
    CHECK(buffer_insert(buffer, 1, 0, "x", 1) == 0);
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    CHECK(matchmark_shown(&mark, buffer, &view) != 0);

    /* Another buffer. */
    CHECK(matchmark_shown(&mark, other, &view) == 0);

    /* A match with no text is nothing. */
    matchmark_set(&mark, buffer, at(0, 4), at(0, 4), 0, 4);
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);

    /* The keys. */
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, "search::forward");
    CHECK(matchmark_shown(&mark, buffer, &view) != 0);
    matchmark_key(&mark, "search::again");
    CHECK(matchmark_shown(&mark, buffer, &view) != 0);
    matchmark_key(&mark, "words::delete_next");
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, "lmsb::end_key");
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, NULL);
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, "search");
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, "searching::x");
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, "wordsearch::x");
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);
    matchmark_set(&mark, buffer, at(0, 4), at(0, 7), 0, 4);
    matchmark_key(&mark, "words::search_word");
    CHECK(matchmark_shown(&mark, buffer, &view) == 0);

    buffer_free(other);
    buffer_free(buffer);
}


/* The number of match cells in the text rows of the screen. */
static int
match_cells(const struct screen *screen)
{
    int row;
    int total = 0;

    for (row = 0; row < screen->rows - 1; row++) {
        total += count_match(screen, row, 0, screen->columns);
    }

    return total;
}


/* The row and column of the first match cell, or minus one. */
static int
first_match(const struct screen *screen, int *column, int *row)
{
    for (*row = 0; *row < screen->rows - 1; (*row)++) {
        for (*column = 0; *column < screen->columns; (*column)++) {
            if (is_match(screen, *column, *row) != 0) {
                return 1;
            }
        }
    }

    return 0;
}


/* Send a key to the layers, as the front end does. */
static void
send_key(struct layer_stack *stack, struct editor *editor, const char *name,
         const char *text)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "%s", name);
    snprintf(event.text, sizeof event.text, "%s", text);
    layer_stack_event(stack, &event);
    macro_layers_poll(&editor->core);
}


/* Answer the next prompt for the pattern "needle" with the scripted keys. */
static void
answer_needle(struct script *script)
{
    script_reset(script);
    script_type(script, "needle");
    script_key(script, "Enter", "\r", 0);
}


static void
test_editor_flow(void)
{
    struct editor editor;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct macro_dialog dialogs;
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct screen *screen;
    const char *text = "alpha needle beta\nsecond line\ngamma needle\n";
    int column;
    int row;

    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
    view_goto(&editor.view, 0, 0);
    screen = screen_new(80, 11);
    CHECK(screen != NULL);

    /* No search yet: nothing is drawn in the colors of the match. */
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    /* F5 searches forward: the match is drawn at its place, in the row of
     * the text which follows the title row.  The cell of the cursor, the
     * first of the match, has the colors of the cursor, so five of the six
     * cells are in the colors of the match. */
    answer_needle(&script);
    editor_key(&editor, "F5", "", 0);
    CHECK(editor.view.line == 0 && editor.view.column == 6);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 5);
    CHECK(first_match(screen, &column, &row) != 0);
    CHECK(row == 1 && column == 7);

    /* Search again (Shift-F5): the next match is drawn, the old one is
     * not. */
    editor_key(&editor, "Shift-F5", "", MOD_SHIFT);
    CHECK(editor.view.line == 2 && editor.view.column == 6);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 5);
    CHECK(first_match(screen, &column, &row) != 0);
    CHECK(row == 3 && column == 7);

    /* A key which is not a search key takes the match away. */
    editor_key(&editor, "Left", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    /* A search key which does not move the cursor keeps the match, one
     * which is not a search key does not. */
    view_goto(&editor.view, 0, 0);
    answer_needle(&script);
    editor_key(&editor, "F5", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 5);
    editor_key(&editor, "Ctrl-F5", "", MOD_CTRL);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 5);
    editor_key(&editor, "Right", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    /* A key which is not a search key takes the match away although it does
     * not move the cursor (F12 has no command). */
    view_goto(&editor.view, 0, 0);
    answer_needle(&script);
    editor_key(&editor, "F5", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 5);
    editor_key(&editor, "F12", "", 0);
    CHECK(editor.view.line == 0 && editor.view.column == 6);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    /* The text changes: the match is gone at once. */
    view_goto(&editor.view, 0, 0);
    answer_needle(&script);
    editor_key(&editor, "F5", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 5);
    CHECK(buffer_insert(editor.buffer, 0, 0, "ZZ", 2) == 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    /* The incremental search (Alt-i): the match of what was typed. */
    view_goto(&editor.view, 0, 0);
    macro_core_set_layers(&editor.core, &stack);
    editor_key(&editor, "Alt-i", "", MOD_ALT);
    send_key(&stack, &editor, "n", "n");
    send_key(&stack, &editor, "e", "e");
    send_key(&stack, &editor, "e", "e");
    send_key(&stack, &editor, "d", "d");
    send_key(&stack, &editor, "Enter", "\r");
    CHECK(editor.view.line == 0 && editor.view.column == 8);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 3);
    editor_key(&editor, "Down", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    /* A search which finds nothing draws nothing. */
    view_goto(&editor.view, 0, 0);
    script_reset(&script);
    script_type(&script, "absent");
    script_key(&script, "Enter", "\r", 0);
    editor_key(&editor, "F5", "", 0);
    windraw_draw(&editor.windows, screen);
    CHECK(match_cells(screen) == 0);

    screen_free(screen);
    macro_dialog_free(&dialogs);
    editor_free(&editor);
}


int
main(void)
{
    test_paint();
    test_validity();
    test_editor_flow();
    if (failures != 0) {
        printf("test_matchmark: %d checks failed\n", failures);

        return 1;
    }
    printf("test_matchmark: all checks passed\n");

    return 0;
}
