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
 * Unit test of the drawing of windows (src/windraw.c) into a screen: the
 * title rows, the text with UTF-8, tabs, control characters and invalid
 * bytes, the border columns, the cursor cell, the colors of the current and
 * the other windows, a zoomed window, and that no window draws outside its
 * rectangle.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "colors.h"
#include "editor.h"
#include "highlight.h"
#include "windraw.h"

#include <stdlib.h>
#include <string.h>

#define COLUMNS 80
#define ROWS 25

static struct editor editor;
static struct screen *screen;


static void
start(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];

    CHECK(editor_init(&editor, COLUMNS, ROWS - 1) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    screen = screen_new(COLUMNS, ROWS);
    CHECK(screen != NULL);
}


static void
stop(void)
{
    screen_free(screen);
    editor_free(&editor);
}


static void
load(const char *text)
{
    buffer_load_bytes(editor.buffer, text, strlen(text));
    view_goto(&editor.view, 0, 0);
}


/* The characters of a row of the screen as ASCII (other characters as ?). */
static void
row_text(int row, char *out, size_t size)
{
    int column;
    size_t used = 0;

    for (column = 0; column < screen->columns && used + 1 < size; column++) {
        uint32_t ch = screen_cell(screen, column, row)->ch;

        snprintf(out + used, 2, "%c", ch < 0x7f &&
                 ch >= 0x20 ? conv_int(ch) : '?');
        used++;
    }
    out[used] = '\0';
}


/* Whether a row starts with the text. */
static int
row_starts(int row, const char *text)
{
    char line[COLUMNS + 8];

    row_text(row, line, sizeof line);

    return strncmp(line, text, strlen(text)) == 0;
}


static uint32_t
glyph(int column, int row)
{
    return screen_cell(screen, column, row)->ch;
}


static void
draw(void)
{
    screen_fill(screen, 0, 0, COLUMNS, ROWS, 'Z', 1, 1);
    windraw_draw(&editor.windows, screen);
}


/* Wide and combining characters in a window: the cells, the cursor and the
 * edges. */
static void
test_wide_characters(void)
{
    const struct cell *first;

    start();
    load("a\xe4\xb8\x96" "e\xcc\x81" "b\n");
    draw();
    CHECK(glyph(0, 1) == 'a');
    CHECK(glyph(1, 1) == 0x4e16);
    CHECK(glyph(2, 1) == (0x4e16 | SCREEN_TAIL));
    CHECK(glyph(3, 1) == 'e');
    CHECK(screen_cell(screen, 3, 1)->mark[0] == 0x301);
    CHECK(glyph(4, 1) == 'b');

    /* The cursor covers both cells, from either of them. */
    view_goto(&editor.view, 0, 1);
    draw();
    first = screen_cell(screen, 1, 1);
    CHECK(first->fg == COLOR_FG(ROLE_CURSOR));
    CHECK(first->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 2, 1)->bg == COLOR_BG(ROLE_CURSOR));
    view_goto(&editor.view, 0, 2);
    draw();
    CHECK(screen_cell(screen, 1, 1)->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 2, 1)->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 3, 1)->bg == COLOR_BG(ROLE_TEXT));

    /* A character which the left edge cuts is blank. */
    view_goto(&editor.view, 0, 0);
    editor.view.left = 2;
    editor.view.column = 3;
    draw();
    CHECK(glyph(0, 1) == ' ');
    CHECK(glyph(1, 1) == 'e');

    stop();
}


static int
no_leftover(void)
{
    int column;
    int row;

    for (row = 0; row < ROWS; row++) {
        for (column = 0; column < COLUMNS; column++) {
            if (glyph(column, row) == 'Z') {
                return 0;
            }
        }
    }

    return 1;
}


static void
test_glyph(void)
{
    CHECK(windraw_glyph('a', 1) == 'a');
    CHECK(windraw_glyph(0xe9, 1) == 0xe9);
    CHECK(windraw_glyph(0x1f600, 1) == 0x1f600);
    CHECK(windraw_glyph(0x00, 1) == 0xb7);
    CHECK(windraw_glyph(0x1f, 1) == 0xb7);
    CHECK(windraw_glyph(0x7f, 1) == 0xb7);
    CHECK(windraw_glyph(0x20, 1) == 0x20);
    CHECK(windraw_glyph('a', 0) == 0xfffd);
}


static void
test_single_window(void)
{
    char line[COLUMNS + 8];
    char message[256];
    uint8_t title_fg = COLOR_FG(ROLE_TITLE);
    uint8_t title_bg = COLOR_BG(ROLE_TITLE);

    start();
    load("first line\nsecond\n\nfourth\n");
    draw();
    CHECK(no_leftover());
    CHECK(row_starts(0, " lmsb - (new)"));
    CHECK(row_starts(1, "first line"));
    CHECK(row_starts(2, "second"));
    CHECK(row_starts(3, "                    "));
    CHECK(row_starts(4, "fourth"));
    row_text(0, line, sizeof line);
    CHECK(strlen(line) == COLUMNS);
    CHECK(screen_cell(screen, 70, 0)->fg == title_fg);
    CHECK(screen_cell(screen, 70, 0)->bg == title_bg);
    CHECK(screen_cell(screen, 5, 2)->fg == COLOR_FG(ROLE_TEXT));
    CHECK(screen_cell(screen, 5, 2)->bg == COLOR_BG(ROLE_TEXT));

    /* The cursor is the cell with the colors of the cursor. */
    CHECK(screen_cell(screen, 0, 1)->fg == COLOR_FG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 0, 1)->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 1, 1)->bg == COLOR_BG(ROLE_TEXT));
    view_goto(&editor.view, 3, 2);
    draw();
    CHECK(screen_cell(screen, 2, 4)->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 0, 1)->bg == COLOR_BG(ROLE_TEXT));

    /* The name of the file, and the mark of changes. */
    file_set_path(&editor.file, "/tmp/some/name.txt", message, sizeof message);
    draw();
    CHECK(row_starts(0, " lmsb - /tmp/some/name.txt"));
    CHECK(strstr(line, "[modified]") == NULL);
    CHECK(editor_command(&editor, "insert \"x\"") == 0);
    draw();
    row_text(0, line, sizeof line);
    CHECK(strncmp(line, " lmsb - /tmp/some/name.txt  [modified]", 37) == 0);

    /* A read only buffer says so instead of the mark of changes. */
    buffer_set_read_only(editor.buffer, 1);
    draw();
    row_text(0, line, sizeof line);
    CHECK(strncmp(line, " lmsb - /tmp/some/name.txt  [read only]", 38) == 0);
    CHECK(strstr(line, "[modified]") == NULL);
    buffer_set_read_only(editor.buffer, 0);
    stop();
}


static void
test_characters(void)
{
    start();
    load("h\xc3\xa9llo \xe2\x82\xac\n"
         "a\tb\n"
         "c\x01" "d\n"
         "e\xff" "f\n"
         "\xf0\x9f\x98\x80x\n");
    draw();
    CHECK(glyph(0, 1) == 'h' && glyph(1, 1) == 0xe9 && glyph(2, 1) == 'l');
    CHECK(glyph(6, 1) == 0x20ac);

    /* A tab goes to the next tab stop, and the cells it covers are blank. */
    CHECK(glyph(0, 2) == 'a' && glyph(1, 2) == ' ');
    CHECK(glyph(8, 2) == 'b' || glyph(4, 2) == 'b' || glyph(3, 2) == 'b');
    CHECK(glyph(0, 3) == 'c' && glyph(1, 3) == 0xb7 && glyph(2, 3) == 'd');
    CHECK(glyph(0, 4) == 'e' && glyph(1, 4) == 0xfffd && glyph(2, 4) == 'f');
    CHECK(glyph(0, 5) == 0x1f600 && glyph(1, 5) == (0x1f600 | SCREEN_TAIL));
    CHECK(glyph(2, 5) == 'x');
    CHECK(no_leftover());

    /* Scrolled to the right: the columns before "left" are not drawn. */
    editor.view.left = 2;
    editor.view.line = 1;
    editor.view.column = 3;
    draw();
    CHECK(glyph(0, 1) == 'l' && glyph(1, 1) == 'l');
    stop();
}


/* Append a line with a number to the text; the only conversion of the test. */
static size_t
append_line(char *text, size_t used, size_t size, int number)
{
    int length = snprintf(text + used, size - used, "line %d\n", number);

    return used + (length > 0 ? conv_size(length) : 0);
}


static void
test_scrolled_lines(void)
{
    int line;
    char text[4000];
    size_t used = 0;
    char expected[16];

    start();
    for (line = 1; line <= 100; line++) {
        used = append_line(text, used, sizeof text, line);
    }
    load(text);
    view_goto(&editor.view, 60, 0);
    draw();
    snprintf(expected, sizeof expected, "line %zu", editor.view.top + 1);
    CHECK(row_starts(1, expected));
    snprintf(expected, sizeof expected, "line %zu", editor.view.top + 24);
    CHECK(row_starts(24, expected));
    CHECK(editor.view.top > 0);
    CHECK(no_leftover());
    stop();
}


static void
test_two_windows(void)
{
    char line[COLUMNS + 8];
    struct window *right;
    int row;

    start();
    load("left window text which is much longer than the half of the screen "
         "of eighty columns, so it must be cut\nsecond\n");
    right = windows_split(&editor.windows, editor.windows.root,
                          WINDOW_SIDE_BY_SIDE);
    CHECK(right != NULL);
    windows_layout(&editor.windows);
    draw();
    CHECK(no_leftover());

    /* The border column of the left window. */
    for (row = 0; row < ROWS; row++) {
        CHECK(glyph(39, row) == 0x2502);
        CHECK(glyph(40, row) != 0x2502);
    }
    CHECK(screen_cell(screen, 39, 5)->fg == COLOR_FG(ROLE_BORDER));

    /* Each window has a title row with the name and the cursor place. */
    row_text(0, line, sizeof line);
    CHECK(strncmp(line, " untitled", 9) == 0);
    CHECK(strncmp(line + 40, " untitled", 9) == 0);
    CHECK(strncmp(line + 35, "1:1", 3) == 0);
    CHECK(strncmp(line + 76, "1:1", 3) == 0);

    /* The text of the left window stops at its border. */
    CHECK(glyph(38, 1) != ' ');
    CHECK(glyph(39, 1) == 0x2502);
    CHECK(glyph(40, 1) == 'l');
    CHECK(glyph(41, 1) == 'e');
    CHECK(row_starts(2, "second"));

    /* The current window has the title colors, the other the inactive ones. */
    CHECK(screen_cell(screen, 1, 0)->bg == COLOR_BG(ROLE_TITLE));
    CHECK(screen_cell(screen, 41, 0)->bg == COLOR_BG(ROLE_BORDER_INACTIVE));
    CHECK(screen_cell(screen, 41, 0)->fg == COLOR_FG(ROLE_BORDER_INACTIVE));

    /* Only the cursor of the current window is shown. */
    CHECK(screen_cell(screen, 0, 1)->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 40, 1)->bg == COLOR_BG(ROLE_TEXT));
    windows_focus(&editor.windows, right);
    draw();
    CHECK(screen_cell(screen, 0, 1)->bg == COLOR_BG(ROLE_TEXT));
    CHECK(screen_cell(screen, 40, 1)->bg == COLOR_BG(ROLE_CURSOR));
    CHECK(screen_cell(screen, 41, 0)->bg == COLOR_BG(ROLE_TITLE));
    CHECK(screen_cell(screen, 1, 0)->bg == COLOR_BG(ROLE_BORDER_INACTIVE));
    stop();
}


static void
test_stacked_windows(void)
{
    struct window *lower;

    start();
    load("upper text\nline two\n");
    lower = windows_split(&editor.windows, editor.windows.root,
                          WINDOW_STACKED);
    CHECK(lower != NULL);
    windows_layout(&editor.windows);
    draw();
    CHECK(no_leftover());
    CHECK(lower->y == 13);
    CHECK(row_starts(0, " untitled"));
    CHECK(row_starts(13, " untitled"));
    CHECK(row_starts(1, "upper text"));
    CHECK(row_starts(14, "upper text"));
    CHECK(row_starts(15, "line two"));
    CHECK(row_starts(12, "          "));
    CHECK(glyph(79, 5) != 0x2502);
    stop();
}


static void
test_buffers_in_windows(void)
{
    struct bufent *other;
    struct window *right;
    char line[COLUMNS + 8];

    start();
    load("in the first buffer\n");
    other = bufferlist_add(&editor.buffers, "second.c", 0);
    right = windows_split(&editor.windows, editor.windows.root,
                          WINDOW_SIDE_BY_SIDE);
    CHECK(right != NULL);
    windows_attach(&editor.windows, right, other);
    windows_focus(&editor.windows, right);
    CHECK(editor_command(&editor, "insert \"edited text\"") == 0);
    windows_focus(&editor.windows, windows_at(&editor.windows, 0));
    draw();
    row_text(0, line, sizeof line);
    CHECK(strncmp(line, " untitled ", 10) == 0);
    CHECK(strncmp(line + 40, " second.c*", 10) == 0);
    CHECK(row_starts(1, "in the first buffer"));
    CHECK(glyph(40, 1) == 'e' && glyph(41, 1) == 'd');
    stop();
}


static void
test_zoom_and_display(void)
{
    struct window *right;
    char line[COLUMNS + 8];

    start();
    load("zoomed text\n");
    right = windows_split(&editor.windows, editor.windows.root,
                          WINDOW_SIDE_BY_SIDE);
    CHECK(right != NULL);
    CHECK(windows_zoom(&editor.windows, 1) == 0);
    draw();
    CHECK(no_leftover());
    CHECK(row_starts(0, " lmsb - (new)"));
    CHECK(row_starts(1, "zoomed text"));
    CHECK(glyph(39, 1) != 0x2502);
    CHECK(glyph(39, 5) != 0x2502);
    windows_zoom(&editor.windows, 0);

    /* With display_windows 0 nothing is drawn but the plain background. */
    editor.windows.display = 0;
    draw();
    row_text(1, line, sizeof line);
    CHECK(strspn(line, " ") == COLUMNS);
    editor.windows.display = 1;
    draw();
    CHECK(glyph(39, 1) == 0x2502);
    stop();
}


static void
test_small_window(void)
{
    struct window *a;
    struct window *b;
    char line[COLUMNS + 8];

    start();
    load("abcdefghijklmnopqrstuvwxyz\n");
    a = editor.windows.root;
    b = windows_split(&editor.windows, a, WINDOW_SIDE_BY_SIDE);
    CHECK(b != NULL);
    windows_move_edge(&editor.windows, a, WINDOW_RIGHT, -100);
    CHECK(a->width == WINDOW_MIN_WIDTH);
    draw();
    CHECK(no_leftover());
    row_text(1, line, sizeof line);

    /* Seven cells of text, then the border, then the other window. */
    CHECK(strncmp(line, "abcdefg", 7) == 0);
    CHECK(glyph(7, 1) == 0x2502);
    CHECK(glyph(8, 1) == 'a');
    stop();
}


static void
test_title_text(void)
{
    char title[512];
    char message[256];
    struct window *b;

    start();
    windraw_title(&editor.windows, editor.windows.root, title, sizeof title);
    CHECK(strcmp(title, " lmsb - (new)") == 0);
    file_set_path(&editor.file, "name.c", message, sizeof message);
    bufferlist_sync_name(&editor.buffers);
    windraw_title(&editor.windows, editor.windows.root, title, sizeof title);
    CHECK(strcmp(title, " lmsb - name.c") == 0);
    b = windows_split(&editor.windows, editor.windows.root,
                      WINDOW_STACKED);
    CHECK(b != NULL);
    windraw_title(&editor.windows, windows_at(&editor.windows, 0), title,
                  sizeof title);
    CHECK(strcmp(title, " name.c") == 0);
    CHECK(editor_command(&editor, "insert \"x\"") == 0);
    windraw_title(&editor.windows, b, title, sizeof title);
    CHECK(strcmp(title, " name.c*") == 0);

    /* A read only buffer has a percent sign in front, and no star. */
    buffer_set_read_only(editor.buffer, 1);
    windraw_title(&editor.windows, b, title, sizeof title);
    CHECK(strcmp(title, " %name.c") == 0);
    buffer_set_read_only(editor.buffer, 0);
    stop();
}


/* A buffer which was given a name and has no file shows its name. */
static void
test_title_named_buffer(void)
{
    char title[512];
    struct bufent *other;

    start();
    other = bufferlist_add(&editor.buffers, "Key bindings", 1);
    CHECK(other != NULL);
    if (other == NULL) {
        stop();

        return;
    }
    windows_attach(&editor.windows, editor.windows.root, other);
    windraw_title(&editor.windows, editor.windows.root, title, sizeof title);
    CHECK(strcmp(title, " lmsb - Key bindings") == 0);
    stop();
}


#define FG_ROLE(role) COLOR_FG(role)

static int
cell_is(int column, int row, uint8_t fg, uint8_t bg)
{
    return screen_cell(screen, column, row)->fg == fg &&
        screen_cell(screen, column, row)->bg == bg;
}


static void
test_role_colors(void)
{
    CHECK(windraw_role_color(LANG_NORMAL) == COLOR_FG(ROLE_TEXT));
    CHECK(windraw_role_color(LANG_COMMENT) == COLOR_FG(ROLE_COMMENT));
    CHECK(windraw_role_color(LANG_STRING) == COLOR_FG(ROLE_STRING));
    CHECK(windraw_role_color(LANG_CHARACTER) == COLOR_FG(ROLE_CHARACTER));
    CHECK(windraw_role_color(LANG_KEYWORD) == COLOR_FG(ROLE_KEYWORD));
    CHECK(windraw_role_color(LANG_NUMBER) == COLOR_FG(ROLE_NUMBER));
    CHECK(windraw_role_color(LANG_PREPROCESSOR) ==
          COLOR_FG(ROLE_PREPROCESSOR));
    CHECK(windraw_role_color(99) == COLOR_FG(ROLE_TEXT));
}


/* The text is in the colors of its roles. */
static void
test_syntax_colors(void)
{
    uint8_t text_bg = COLOR_BG(ROLE_TEXT);
    uint8_t text_fg = COLOR_FG(ROLE_TEXT);

    start();
    load("int x = 42; // c\n\"s\" 'c' \"\xc3\xa9\xe2\x82\xac\" /* x */\n"
         "#define A\n"
         "\tint\n/* a\nb */ x\n\n");
    CHECK(editor_command(&editor, "set_language \"c\"") == 0);
    view_goto(&editor.view, 7, 1);
    draw();

    /* Row 1: int x = 42; // c */
    CHECK(cell_is(0, 1, COLOR_FG(ROLE_KEYWORD), text_bg));
    CHECK(cell_is(2, 1, COLOR_FG(ROLE_KEYWORD), text_bg));
    CHECK(cell_is(3, 1, text_fg, text_bg));
    CHECK(cell_is(4, 1, text_fg, text_bg));
    CHECK(cell_is(8, 1, COLOR_FG(ROLE_NUMBER), text_bg));
    CHECK(cell_is(9, 1, COLOR_FG(ROLE_NUMBER), text_bg));
    CHECK(cell_is(10, 1, text_fg, text_bg));
    CHECK(cell_is(12, 1, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(15, 1, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(16, 1, text_fg, text_bg));

    /* Row 2: a string, a character, and a string of two wide characters,
     * each of which takes the role of its first byte. */
    CHECK(cell_is(0, 2, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(cell_is(2, 2, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(cell_is(4, 2, COLOR_FG(ROLE_CHARACTER), text_bg));
    CHECK(cell_is(6, 2, COLOR_FG(ROLE_CHARACTER), text_bg));
    CHECK(cell_is(8, 2, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(glyph(9, 2) == 0xe9 && glyph(10, 2) == 0x20ac);
    CHECK(cell_is(9, 2, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(cell_is(10, 2, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(cell_is(11, 2, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(cell_is(12, 2, text_fg, text_bg));
    CHECK(cell_is(13, 2, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(14, 2, COLOR_FG(ROLE_COMMENT), text_bg));

    /* Row 3: a directive; row 4: a tab and a keyword after it. */
    CHECK(cell_is(0, 3, COLOR_FG(ROLE_PREPROCESSOR), text_bg));
    CHECK(cell_is(8, 3, COLOR_FG(ROLE_PREPROCESSOR), text_bg));
    {
        int tab = conv_uint_to_int(buffer_next_tab_stop(editor.buffer, 0));

        CHECK(cell_is(tab, 4, COLOR_FG(ROLE_KEYWORD), text_bg));
        CHECK(cell_is(tab - 1, 4, text_fg, text_bg));
    }

    /* Rows 5 and 6: a comment over two lines, then text. */
    CHECK(cell_is(0, 5, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(1, 6, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(3, 6, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(5, 6, text_fg, text_bg));

    /* A window which starts inside the comment shows it as a comment. */
    view_goto(&editor.view, 6, 1);
    editor.view.top = 5;
    draw();
    CHECK(cell_is(1, 1, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(5, 1, text_fg, text_bg));

    /* Off: everything has the color of the text. */
    CHECK(editor_command(&editor, "highlight_set 0") == 0);
    draw();
    CHECK(cell_is(0, 1, text_fg, text_bg));
    CHECK(cell_is(1, 1, text_fg, text_bg));
    stop();
}


/* The language keys (the list of key bindings): the key is a bold keyword,
 * the command a string, the heading a comment. */
static void
test_keys_language(void)
{
    uint8_t text_bg = COLOR_BG(ROLE_TEXT);
    struct color_scheme scheme;

    start();
    load("Key bindings: 1 keys.\n\n<Alt-F> wp::wrap_toggle\n");
    CHECK(editor_command(&editor, "set_language \"keys\"") == 0);

    /* The cursor stands on the empty line, away from both parts. */
    view_goto(&editor.view, 2, 1);
    draw();
    colors_default(&scheme);
    colors_style_screen(&scheme, screen);

    /* The heading is a comment, in the plain font. */
    CHECK(cell_is(0, 1, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK(cell_is(20, 1, COLOR_FG(ROLE_COMMENT), text_bg));
    CHECK((screen_cell(screen, 0, 1)->attr & CELL_BOLD) == 0);

    /* The key has the keyword color and the bold attribute. */
    CHECK(glyph(0, 3) == '<' && glyph(6, 3) == '>');
    CHECK(cell_is(0, 3, COLOR_FG(ROLE_KEYWORD), text_bg));
    CHECK(cell_is(6, 3, COLOR_FG(ROLE_KEYWORD), text_bg));
    CHECK((screen_cell(screen, 0, 3)->attr & CELL_BOLD) != 0);
    CHECK((screen_cell(screen, 6, 3)->attr & CELL_BOLD) != 0);

    /* The command has another color and the plain font. */
    CHECK(glyph(8, 3) == 'w');
    CHECK(cell_is(8, 3, COLOR_FG(ROLE_STRING), text_bg));
    CHECK(cell_is(20, 3, COLOR_FG(ROLE_STRING), text_bg));
    CHECK((screen_cell(screen, 8, 3)->attr & CELL_BOLD) == 0);
    CHECK(COLOR_FG(ROLE_KEYWORD) != COLOR_FG(ROLE_STRING));

    /* With the colors off both parts have the color of the text. */
    CHECK(editor_command(&editor, "highlight_set 0") == 0);
    draw();
    CHECK(cell_is(0, 3, COLOR_FG(ROLE_TEXT), text_bg));
    CHECK(cell_is(8, 3, COLOR_FG(ROLE_TEXT), text_bg));
    stop();
}


/* The cursor and the marked block are drawn over the syntax colors. */
static void
test_block_and_cursor(void)
{
    uint8_t text_bg = COLOR_BG(ROLE_TEXT);

    start();
    load("int x = 42; // c\nint y;\nint z;\n");
    CHECK(editor_command(&editor, "set_language \"c\"") == 0);

    /* The cursor on a keyword has the colors of the cursor. */
    view_goto(&editor.view, 0, 1);
    draw();
    CHECK(cell_is(1, 1, COLOR_FG(ROLE_CURSOR), COLOR_BG(ROLE_CURSOR)));
    CHECK(cell_is(0, 1, COLOR_FG(ROLE_KEYWORD), text_bg));
    CHECK(cell_is(2, 1, COLOR_FG(ROLE_KEYWORD), text_bg));

    /* An inclusive block from the first column to the cursor. */
    view_goto(&editor.view, 0, 0);
    CHECK(editor_command(&editor, "mark 1") == 0);
    view_goto(&editor.view, 0, 6);
    draw();
    CHECK(cell_is(0, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(2, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(5, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(6, 1, COLOR_FG(ROLE_CURSOR), COLOR_BG(ROLE_CURSOR)));
    CHECK(cell_is(7, 1, COLOR_FG(ROLE_TEXT), text_bg));
    CHECK(cell_is(8, 1, COLOR_FG(ROLE_NUMBER), text_bg));
    CHECK(cell_is(0, 2, COLOR_FG(ROLE_KEYWORD), text_bg));

    /* A block over two lines: the first line from the start, the line end
     * of the first line included, the last line up to the cursor. */
    view_goto(&editor.view, 1, 2);
    draw();
    CHECK(cell_is(10, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(15, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(16, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(17, 1, COLOR_FG(ROLE_TEXT), text_bg));
    CHECK(cell_is(0, 2, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(1, 2, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(2, 2, COLOR_FG(ROLE_CURSOR), COLOR_BG(ROLE_CURSOR)));
    CHECK(cell_is(3, 2, COLOR_FG(ROLE_TEXT), text_bg));
    CHECK(cell_is(0, 3, COLOR_FG(ROLE_KEYWORD), text_bg));

    /* A line block fills the rows, beyond the text too. */
    CHECK(editor_command(&editor, "mark 3") == 0);
    draw();
    CHECK(cell_is(0, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(60, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(60, 2, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(60, 3, COLOR_FG(ROLE_TEXT), text_bg));

    /* A column block is the rectangle. */
    CHECK(editor_command(&editor, "mark 2") == 0);
    draw();
    CHECK(cell_is(0, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(1, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(2, 1, FG_ROLE(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(3, 1, COLOR_FG(ROLE_TEXT), text_bg));
    CHECK(cell_is(1, 3, COLOR_FG(ROLE_KEYWORD), text_bg));
    stop();
}


/* Each window shows the colors of its own buffer. */
static void
test_syntax_in_windows(void)
{
    struct bufent *other;
    struct window *right;
    int x;
    int y;
    int width;
    int height;

    start();
    load("int x; // c\n");
    CHECK(editor_command(&editor, "set_language \"c\"") == 0);
    other = bufferlist_add(&editor.buffers, "second.py", 0);
    CHECK(other != NULL);
    if (other == NULL) {
        stop();

        return;
    }
    CHECK(buffer_load_bytes(other->buffer, "x = 1 # c\n", 10) == 0);
    highlight_choose(&editor.highlight, other, "python");
    right = windows_split(&editor.windows, editor.windows.root,
                          WINDOW_SIDE_BY_SIDE);
    CHECK(right != NULL);
    windows_attach(&editor.windows, right, other);
    windows_text_rect(&editor.windows, right, &x, &y, &width, &height);
    view_goto(&editor.view, 0, 4);
    draw();
    CHECK(cell_is(0, 1, COLOR_FG(ROLE_KEYWORD), COLOR_BG(ROLE_TEXT)));
    CHECK(cell_is(7, 1, COLOR_FG(ROLE_COMMENT), COLOR_BG(ROLE_TEXT)));
    CHECK(cell_is(x, y, COLOR_FG(ROLE_TEXT), COLOR_BG(ROLE_TEXT)));
    CHECK(cell_is(x + 4, y, COLOR_FG(ROLE_NUMBER), COLOR_BG(ROLE_TEXT)));
    CHECK(cell_is(x + 6, y, COLOR_FG(ROLE_COMMENT), COLOR_BG(ROLE_TEXT)));

    /* The block of the current buffer is not drawn in the other window, and
     * the block of another buffer is not drawn at all. */
    CHECK(editor_command(&editor, "mark 3") == 0);
    draw();
    CHECK(cell_is(0, 1, COLOR_FG(ROLE_BLOCK), COLOR_BG(ROLE_BLOCK)));
    CHECK(cell_is(x, y, COLOR_FG(ROLE_TEXT), COLOR_BG(ROLE_TEXT)));
    CHECK(editor_command(&editor, "mark 3") == 0);
    windows_focus(&editor.windows, right);
    CHECK(editor_command(&editor, "mark 3") == 0);
    windows_focus(&editor.windows, windows_at(&editor.windows, 0));
    draw();
    CHECK(cell_is(x + 2, y, COLOR_FG(ROLE_TEXT), COLOR_BG(ROLE_TEXT)));
    CHECK(cell_is(x + 6, y, COLOR_FG(ROLE_COMMENT), COLOR_BG(ROLE_TEXT)));
    stop();
}


int
main(void)
{
    test_glyph();
    test_single_window();
    test_characters();
    test_wide_characters();
    test_scrolled_lines();
    test_two_windows();
    test_stacked_windows();
    test_buffers_in_windows();
    test_zoom_and_display();
    test_small_window();
    test_title_text();
    test_title_named_buffer();
    test_role_colors();
    test_syntax_colors();
    test_keys_language();
    test_block_and_cursor();
    test_syntax_in_windows();
    if (failures != 0) {
        printf("test_windraw: %d checks failed\n", failures);

        return 1;
    }
    printf("test_windraw: all checks passed\n");

    return 0;
}
