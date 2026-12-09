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
 * Unit test of the status row (src/statusrow.c): the file name and the
 * modified mark, the position at the right end, the message with the colors
 * of its role, the error mark in the first column, a long message which is
 * cut where the position starts, UTF-8 text cut at a whole character, and
 * very narrow screens.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "statusrow.h"
#include "conv.h"

#include <stdio.h>
#include <string.h>

/* The entries of the table which a cell is drawn with. */
static unsigned int
cell_fg(const struct cell *cell)
{
    return colors_active()->role_fg[cell->role];
}


static unsigned int
cell_bg(const struct cell *cell)
{
    return colors_active()->role_bg[cell->role];
}


#define COLUMNS 60
#define ROWS 3

#define STATUS_FG (colors_active()->role_fg[ROLE_STATUS])
#define STATUS_BG (colors_active()->role_bg[ROLE_STATUS])
#define MESSAGE_FG (colors_active()->role_fg[ROLE_MESSAGE])
#define MESSAGE_BG (colors_active()->role_bg[ROLE_MESSAGE])
#define ERROR_FG (colors_active()->role_fg[ROLE_ERROR])
#define ERROR_BG (colors_active()->role_bg[ROLE_ERROR])


/* The characters of the row as ASCII (any other character as a question
 * mark). */
static void
row_text(const struct screen *screen, int row, char *out, size_t size)
{
    int column;
    size_t used = 0;

    for (column = 0; column < screen->columns && used + 1 < size; column++) {
        uint32_t ch = screen_cell(screen, column, row)->ch;

        out[used] = ch >= 0x20 && ch < 0x7f ? conv_char(ch) : '?';
        used++;
    }
    out[used] = '\0';
}


static struct message_line
make_message(int is_error, const char *text)
{
    struct message_line message;

    message_line_set(&message, is_error, text);

    return message;
}


static void
test_plain(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    char text[128];
    int column;

    CHECK(screen != NULL);
    statusrow_draw(screen, 2, "main.c", 0, 7, 12, NULL);
    row_text(screen, 2, text, sizeof text);
    CHECK_TEXT(text, " main.c                                    "
               "Line: 7  Col: 12 ");
    for (column = 0; column < COLUMNS; column++) {
        CHECK(cell_fg(screen_cell(screen, column, 2)) == STATUS_FG);
        CHECK(cell_bg(screen_cell(screen, column, 2)) == STATUS_BG);
    }
    screen_free(screen);
}


static void
test_modified_and_position(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    char text[128];

    statusrow_draw(screen, 1, "a.txt", 1, 123456, 78, NULL);
    row_text(screen, 1, text, sizeof text);
    CHECK(strncmp(text, " a.txt* ", 8) == 0);
    CHECK_TEXT(text + COLUMNS - 22, "Line: 123456  Col: 78 ");
    CHECK(statusrow_position_width(7, 12) == 16 + 2);
    CHECK(statusrow_position_width(123456, 78) == 21 + 2);
    screen_free(screen);
}


/* A read only buffer has a percent sign before its name; the star after the
 * name is for changes, and the two marks do not hide each other. */
static void
test_read_only_mark(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    char text[128];

    statusrow_draw(screen, 0, "keys", STATUS_READ_ONLY, 3, 4, NULL);
    row_text(screen, 0, text, sizeof text);
    CHECK(strncmp(text, " %keys  ", 8) == 0);
    CHECK(strstr(text, "*") == NULL);
    CHECK_TEXT(text + COLUMNS - 16, "Line: 3  Col: 4 ");
    statusrow_draw(screen, 1, "keys", STATUS_READ_ONLY | STATUS_MODIFIED, 1,
                   1, NULL);
    row_text(screen, 1, text, sizeof text);
    CHECK(strncmp(text, " %keys* ", 8) == 0);
    statusrow_draw(screen, 2, "keys", STATUS_MODIFIED, 1, 1, NULL);
    row_text(screen, 2, text, sizeof text);
    CHECK(strncmp(text, " keys* ", 7) == 0);
    CHECK(strchr(text, '%') == NULL);
    statusrow_draw(screen, 2, "keys", 0, 1, 1, NULL);
    row_text(screen, 2, text, sizeof text);
    CHECK(strncmp(text, " keys  ", 7) == 0);
    screen_free(screen);
}


static void
test_message(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct message_line message = make_message(0, "Pattern not found.");
    char text[128];

    statusrow_draw(screen, 0, "x", 1, 1, 1, &message);
    row_text(screen, 0, text, sizeof text);
    CHECK(strncmp(text, " x*  Pattern not found.  ", 25) == 0);
    CHECK(screen_cell(screen, 0, 0)->ch == ' ');
    CHECK(cell_fg(screen_cell(screen, 1, 0)) == STATUS_FG);
    CHECK(screen_cell(screen, 5, 0)->ch == 'P');
    CHECK(cell_fg(screen_cell(screen, 5, 0)) == MESSAGE_FG);
    CHECK(cell_bg(screen_cell(screen, 5, 0)) == MESSAGE_BG);
    CHECK(cell_fg(screen_cell(screen, 22, 0)) == MESSAGE_FG);
    CHECK(cell_fg(screen_cell(screen, 23, 0)) == STATUS_FG);
    screen_free(screen);
}


static void
test_error_mark(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct message_line message = make_message(1, "Cannot write.");
    char text[128];

    statusrow_draw(screen, 0, "x", 0, 1, 1, &message);
    row_text(screen, 0, text, sizeof text);
    CHECK(strncmp(text, "!x  Cannot write.  ", 19) == 0);
    CHECK(screen_cell(screen, 0, 0)->ch == '!');
    CHECK(cell_fg(screen_cell(screen, 0, 0)) == ERROR_FG);
    CHECK(screen_cell(screen, 4, 0)->ch == 'C');
    CHECK(cell_fg(screen_cell(screen, 4, 0)) == ERROR_FG);
    CHECK(cell_bg(screen_cell(screen, 4, 0)) == ERROR_BG);
    CHECK(cell_fg(screen_cell(screen, 1, 0)) == STATUS_FG);

    /* An error with no text has no mark: there is no message. */
    message = make_message(1, "");
    statusrow_draw(screen, 0, "x", 0, 1, 1, &message);
    CHECK(screen_cell(screen, 0, 0)->ch == ' ');
    screen_free(screen);
}


static void
test_long_message(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct message_line message = make_message(0, "");
    char text[128];
    char position[64];
    int start = COLUMNS - 15 - 1;
    int column;

    message_line_set(&message, 0,
                     "This message is much too long to fit in the row "
                     "of sixty columns with the place");
    statusrow_draw(screen, 0, "file", 0, 3, 4, &message);
    row_text(screen, 0, text, sizeof text);
    snprintf(position, sizeof position, "Line: 3  Col: 4");
    CHECK(strncmp(text + start, position, strlen(position)) == 0);
    CHECK(text[start - 1] == ' ');
    CHECK(strncmp(text, " file  This message is much too long", 36) == 0);

    /* The message stops one blank before the position. */
    CHECK(screen_cell(screen, start - 2, 0)->ch != ' ');
    CHECK(cell_fg(screen_cell(screen, start - 2, 0)) == MESSAGE_FG);
    for (column = start - 1; column < COLUMNS; column++) {
        CHECK(cell_fg(screen_cell(screen, column, 0)) == STATUS_FG);
    }
    screen_free(screen);
}


static void
test_error_long(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct message_line message;
    char text[128];

    message_line_set(&message, 1,
                     "Error in a macro which has a very long text that "
                     "does not fit at all");
    statusrow_draw(screen, 0, "f", 0, 10, 20, &message);
    row_text(screen, 0, text, sizeof text);
    CHECK(text[0] == '!');
    CHECK(strstr(text, "Line: 10  Col: 20") == text + COLUMNS - 18);
    screen_free(screen);
}


/* The text of a row as code points: the cells of a UTF-8 text are whole
 * characters, never a part of one. */
static void
test_utf8(void)
{
    struct screen *screen = screen_new(COLUMNS, ROWS);
    struct message_line message;
    const char *name = "caf\xc3\xa9.txt";
    int start = COLUMNS - 15 - 1;

    message_line_set(&message, 0,
                     "\xc3\xa4\xc3\xb6\xc3\xbc \xe2\x82\xac "
                     "\xc3\xa4\xc3\xb6\xc3\xbc \xe2\x82\xac "
                     "\xc3\xa4\xc3\xb6\xc3\xbc \xe2\x82\xac "
                     "\xc3\xa4\xc3\xb6\xc3\xbc \xe2\x82\xac "
                     "\xc3\xa4\xc3\xb6\xc3\xbc \xe2\x82\xac "
                     "\xc3\xa4\xc3\xb6\xc3\xbc \xe2\x82\xac "
                     "\xc3\xa4\xc3\xb6\xc3\xbc");
    statusrow_draw(screen, 0, name, 0, 1, 1, &message);
    CHECK(screen_cell(screen, 1, 0)->ch == 'c');
    CHECK(screen_cell(screen, 4, 0)->ch == 0xe9);
    CHECK(screen_cell(screen, 5, 0)->ch == '.');
    CHECK(screen_cell(screen, 11, 0)->ch == 0xe4);
    CHECK(screen_cell(screen, 12, 0)->ch == 0xf6);
    CHECK(screen_cell(screen, 14, 0)->ch == ' ');
    CHECK(screen_cell(screen, 15, 0)->ch == 0x20ac);

    /* The cut message ends on a whole character and the position stays. */
    CHECK(screen_cell(screen, start - 2, 0)->ch != ' ');
    CHECK(screen_cell(screen, start - 2, 0)->ch != 0xfffd);
    CHECK(screen_cell(screen, start - 1, 0)->ch == ' ');
    CHECK(screen_cell(screen, start, 0)->ch == 'L');
    screen_free(screen);
}


static void
test_narrow(void)
{
    int width;

    /* No width may make the drawing write outside the screen. */
    for (width = 1; width < 40; width++) {
        struct screen *screen = screen_new(width, 1);
        struct message_line message = make_message(1, "A message.");

        CHECK(screen != NULL);
        statusrow_draw(screen, 0, "a-long-file-name.c", 1, 1, 1, &message);
        statusrow_draw(screen, 0, "a", 0, 1, 1, NULL);
        screen_free(screen);
    }
}


int
main(void)
{
    test_plain();
    test_modified_and_position();
    test_read_only_mark();
    test_message();
    test_error_mark();
    test_long_message();
    test_error_long();
    test_utf8();
    test_narrow();
    if (failures != 0) {
        printf("test_statusrow: %d checks failed\n", failures);

        return 1;
    }
    printf("test_statusrow: all checks passed\n");

    return 0;
}
