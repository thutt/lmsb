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
 * Unit test of the terminal emulator (src/term.c, src/termkeys.c): exact
 * grids for hand written byte streams (the common sequences, the odd cases,
 * and recordings of the kind of output which vi, less, top, ls --color and
 * claude make), the colors, UTF-8 and wide characters, the alternate screen,
 * scroll regions, the scrollback, a resize, the replies, the keys and the
 * paste; a model test which feeds a random stream in random pieces and in one
 * piece and compares the whole state; and a fuzz loop of random bytes.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "keynames.h"
#include "term.h"
#include "conv.h"

#include <stdlib.h>

#define FUZZ_BYTES 200000


/* The color scheme which the terminals of the tests use (the active one). */
static struct color_scheme the_scheme;


/* The table entry of a number of the terminal palette. */
static uint8_t
pal(unsigned int number)
{
    return conv_uchar(colors_palette_entry(&the_scheme, number));
}


/* The entries of the foreground and the background of the role text. */
static uint8_t
text_fg(void)
{
    return the_scheme.role_fg[ROLE_TEXT];
}


static uint8_t
text_bg(void)
{
    return the_scheme.role_bg[ROLE_TEXT];
}


/* The text of a row of the grid, as UTF-8 without trailing blanks. */
static void
row_text(const struct term *term, int row, char *out, size_t size)
{
    term_cells_text(term_cell(term, 0, row), term->columns, out, size);
}


/* Check one row of the grid against the text. */
#define ROW(term, row, expected)                                          \
    do {                                                                  \
        char text_[2048];                                                 \
                                                                          \
        row_text((term), (row), text_, sizeof text_);                     \
        if (strcmp(text_, (expected)) != 0) {                             \
            printf("FAILED %s:%d: row %d is \"%s\", wanted \"%s\"\n",     \
                   __FILE__, __LINE__, (row), text_, (expected));         \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define CURSOR(term, column, row)                                         \
    do {                                                                  \
        if ((term)->x != (column) || (term)->y != (row)) {                \
            printf("FAILED %s:%d: cursor at %d,%d, wanted %d,%d\n",       \
                   __FILE__, __LINE__, (term)->x, (term)->y, (column),    \
                   (row));                                                \
            failures++;                                                   \
        }                                                                 \
    } while (0)


static struct term *
make(int columns, int rows)
{
    struct term *term = term_new(columns, rows);

    if (term == NULL) {
        printf("FAILED: term_new\n");
        exit(1);
    }

    return term;
}


static void
feed(struct term *term, const char *text)
{
    term_feed(term, text, strlen(text));
}


/* ---- The basics ---- */

static void
test_text_and_wrap(void)
{
    struct term *t = make(10, 4);

    feed(t, "hello\r\nworld");
    ROW(t, 0, "hello");
    ROW(t, 1, "world");
    CURSOR(t, 5, 1);

    /* A line which is exactly as long as the row waits for the next
     * character before it wraps. */
    feed(t, "\r\n0123456789");
    CURSOR(t, 9, 2);
    CHECK(t->pending == 1);
    feed(t, "AB");
    ROW(t, 2, "0123456789");
    ROW(t, 3, "AB");
    CURSOR(t, 2, 3);

    /* A line feed at the bottom scrolls. */
    feed(t, "\n");
    ROW(t, 0, "world");
    ROW(t, 1, "0123456789");
    ROW(t, 2, "AB");
    ROW(t, 3, "");
    CHECK(term_scrollback_count(t) == 1);
    term_free(t);
}


static void
test_no_autowrap(void)
{
    struct term *t = make(5, 2);

    feed(t, "\033[?7l0123456789");
    ROW(t, 0, "01239");
    CURSOR(t, 4, 0);
    feed(t, "\033[?7h");
    feed(t, "\rabcdefg");
    ROW(t, 0, "abcde");
    ROW(t, 1, "fg");
    term_free(t);
}


static void
test_control_characters(void)
{
    struct term *t = make(20, 3);

    feed(t, "ab\bX\a\r\n\tT");
    ROW(t, 0, "aX");
    ROW(t, 1, "        T");
    feed(t, "\033[20h\n1");
    ROW(t, 2, "1");
    feed(t, "\033[20l");
    term_free(t);
}


static void
test_cursor_moves(void)
{
    struct term *t = make(20, 10);

    feed(t, "\033[5;7H");
    CURSOR(t, 6, 4);
    feed(t, "\033[2A");
    CURSOR(t, 6, 2);
    feed(t, "\033[3B");
    CURSOR(t, 6, 5);
    feed(t, "\033[4C");
    CURSOR(t, 10, 5);
    feed(t, "\033[100D");
    CURSOR(t, 0, 5);
    feed(t, "\033[100;100H");
    CURSOR(t, 19, 9);
    feed(t, "\033[H");
    CURSOR(t, 0, 0);
    feed(t, "\033[3;4f");
    CURSOR(t, 3, 2);
    feed(t, "\033[2E");
    CURSOR(t, 0, 4);
    feed(t, "\033[F");
    CURSOR(t, 0, 3);
    feed(t, "\033[8G");
    CURSOR(t, 7, 3);
    feed(t, "\033[6d");
    CURSOR(t, 7, 5);
    feed(t, "\033[9;9H\033[0A\033[0C");
    CURSOR(t, 9, 7);
    feed(t, "\033[1;1H\033[A\033[D");
    CURSOR(t, 0, 0);
    feed(t, "\033[2;3H\0337\033[8;8H\0338");
    CURSOR(t, 2, 1);
    feed(t, "\033[5;5H\033[s\033[1;1H\033[u");
    CURSOR(t, 4, 4);

    /* The save keeps the origin mode, the pen and the pending wrap. */
    feed(t, "\033[?6h\0337\033[?6l");
    CHECK(t->origin == 0);
    feed(t, "\0338");
    CHECK(t->origin == 1);
    feed(t, "\033[?6l\033[31m\0337\033[0m\0338");
    CHECK(t->fg == pal(4));
    term_free(t);
}


static void
test_erasing(void)
{
    struct term *t = make(10, 4);

    feed(t, "aaaaaaaaaa\r\nbbbbbbbbbb\r\ncccccccccc\r\ndddddddddd");
    feed(t, "\033[2;5H\033[K");
    ROW(t, 1, "bbbb");
    feed(t, "\033[3;5H\033[1K");
    ROW(t, 2, "     ccccc");
    feed(t, "\033[4;1H\033[2K");
    ROW(t, 3, "");
    feed(t, "\033[1;3H\033[3X");
    ROW(t, 0, "aa   aaaaa");
    feed(t, "\033[2;3H\033[0J");
    ROW(t, 1, "bb");
    ROW(t, 2, "");
    ROW(t, 3, "");
    feed(t, "\033[1;1Hxxxxxxxxxx\033[1;4H\033[1J");
    ROW(t, 0, "    xxxxxx");
    ROW(t, 1, "bb");
    feed(t, "\033[2J");
    ROW(t, 0, "");
    ROW(t, 1, "");
    term_free(t);
}


static void
test_insert_delete(void)
{
    struct term *t = make(10, 5);

    feed(t, "abcdefghij\033[1;3H\033[2@");
    ROW(t, 0, "ab  cdefgh");
    feed(t, "\033[3P");
    ROW(t, 0, "abdefgh");
    feed(t, "\033[1;1H\033[100P");
    ROW(t, 0, "");
    feed(t, "\033[1;1Hline1\r\nline2\r\nline3\r\nline4\r\nline5");
    feed(t, "\033[2;1H\033[L");
    ROW(t, 0, "line1");
    ROW(t, 1, "");
    ROW(t, 2, "line2");
    ROW(t, 4, "line4");
    feed(t, "\033[2;4H\033[2M");
    CURSOR(t, 0, 1);
    ROW(t, 1, "line3");
    ROW(t, 2, "line4");
    ROW(t, 3, "");
    feed(t, "\033[4h\033[1;1HXY");
    ROW(t, 0, "XYline1");
    feed(t, "\033[4l");
    term_free(t);
}


static void
test_tabs(void)
{
    struct term *t = make(30, 2);

    feed(t, "a\tb\t\tc");
    ROW(t, 0, "a       b               c");
    feed(t, "\033[1;1H\033[3g\033[1;5H\033H\033[1;1H\t");
    CURSOR(t, 4, 0);
    feed(t, "\t");
    CURSOR(t, 29, 0);
    feed(t, "\033[2I");
    CURSOR(t, 29, 0);
    feed(t, "\033[1;20H\033[Z");
    CURSOR(t, 4, 0);
    feed(t, "\033[Z");
    CURSOR(t, 0, 0);
    term_free(t);
}


static void
test_scroll_regions(void)
{
    struct term *t = make(10, 6);

    feed(t, "1\r\n2\r\n3\r\n4\r\n5\r\n6");
    feed(t, "\033[2;4r");
    CURSOR(t, 0, 0);
    feed(t, "\033[4;1H\n");
    ROW(t, 0, "1");
    ROW(t, 1, "3");
    ROW(t, 2, "4");
    ROW(t, 3, "");
    ROW(t, 4, "5");
    CHECK(term_scrollback_count(t) == 0);
    feed(t, "\033[2;1H\033M");
    ROW(t, 1, "");
    ROW(t, 2, "3");
    ROW(t, 3, "4");
    ROW(t, 4, "5");
    feed(t, "\033[1S");
    ROW(t, 1, "3");
    ROW(t, 2, "4");
    ROW(t, 3, "");
    feed(t, "\033[1T");
    ROW(t, 1, "");
    ROW(t, 2, "3");
    ROW(t, 3, "4");
    feed(t, "\033[6;1H\n");
    ROW(t, 5, "6");
    ROW(t, 4, "5");
    CURSOR(t, 0, 5);
    feed(t, "\033[r");
    CURSOR(t, 0, 0);
    feed(t, "\033[2;4r\033[?6h");
    CURSOR(t, 0, 1);
    feed(t, "\033[2;3H");
    CURSOR(t, 2, 2);
    feed(t, "\033[100;1H");
    CURSOR(t, 0, 3);
    feed(t, "\033[6n");
    {
        char reply[64];
        size_t n = term_reply(t, reply, sizeof reply);

        reply[n] = '\0';
        CHECK_TEXT(reply, "\033[3;1R");
    }
    feed(t, "\033[?6l");
    CURSOR(t, 0, 0);
    /* A region of one row, or a bad one, is ignored. */
    feed(t, "\033[1;99r\033[3;3r");
    CHECK(t->top == 0);
    CHECK(t->bottom == 5);
    feed(t, "\033[5;2r");
    CHECK(t->top == 0);
    CHECK(t->bottom == 5);
    term_free(t);
}


static void
test_scrollback(void)
{
    struct term *t = make(6, 3);
    int i;
    char text[64];

    term_set_limit(t, 5);
    for (i = 0; i < 12; i++) {
        snprintf(text, sizeof text, "l%d\r\n", i);
        feed(t, text);
    }
    CHECK(term_scrollback_count(t) == 5);
    {
        char out[64];
        const struct term_row *row = term_scrollback_row(t, 0);

        CHECK(row != NULL);
        term_cells_text(row->cells, row->length, out, sizeof out);
        CHECK_TEXT(out, "l5");
        CHECK(row->length == 2);
        row = term_scrollback_row(t, 4);
        term_cells_text(row->cells, row->length, out, sizeof out);
        CHECK_TEXT(out, "l9");
        CHECK(term_scrollback_row(t, 5) == NULL);
    }
    ROW(t, 0, "l10");
    ROW(t, 1, "l11");
    term_set_limit(t, 2);
    CHECK(term_scrollback_count(t) == 2);
    {
        char out[64];
        const struct term_row *row = term_scrollback_row(t, 0);

        term_cells_text(row->cells, row->length, out, sizeof out);
        CHECK_TEXT(out, "l8");
    }
    term_set_limit(t, 0);
    CHECK(term_scrollback_count(t) == 0);
    feed(t, "x\r\ny\r\nz\r\n");
    CHECK(term_scrollback_count(t) == 0);
    term_set_limit(t, 10);
    feed(t, "\033[3J");
    CHECK(term_scrollback_count(t) == 0);
    feed(t, "a\r\nb\r\nc\r\nd\r\n");
    CHECK(term_scrollback_count(t) > 0);
    feed(t, "\033[3J");
    CHECK(term_scrollback_count(t) == 0);
    term_free(t);

    /* The default limit is 10000 lines. */
    t = make(4, 2);
    CHECK(t->limit == TERM_SCROLLBACK_DEFAULT);
    for (i = 0; i < TERM_SCROLLBACK_DEFAULT + 50; i++) {
        feed(t, "x\r\n");
    }
    CHECK(term_scrollback_count(t) == TERM_SCROLLBACK_DEFAULT);
    term_free(t);
}


static void
test_alternate_screen(void)
{
    struct term *t = make(10, 4);

    feed(t, "main1\r\nmain2");
    feed(t, "\033[?1049h");
    CHECK(t->alternate == 1);
    ROW(t, 0, "");
    ROW(t, 1, "");
    feed(t, "\033[4;1H\n\n\n\n\033[1;1Halt text");
    CHECK(term_scrollback_count(t) == 0);
    ROW(t, 0, "alt text");
    feed(t, "\033[?1049l");
    CHECK(t->alternate == 0);
    ROW(t, 0, "main1");
    ROW(t, 1, "main2");
    CURSOR(t, 5, 1);
    feed(t, "\033[?47h");
    ROW(t, 0, "alt text");
    feed(t, "\033[?47l");
    ROW(t, 0, "main1");
    feed(t, "\033[?1047h");
    ROW(t, 0, "");
    feed(t, "\033[?1047l");
    ROW(t, 0, "main1");
    feed(t, "\033[2;3H\033[?1048h\033[1;1H\033[?1048l");
    CURSOR(t, 2, 1);
    term_free(t);
}


static void
test_modes(void)
{
    struct term *t = make(10, 4);

    CHECK(t->cursor_visible == 1);
    feed(t, "\033[?25l");
    CHECK(t->cursor_visible == 0);
    feed(t, "\033[?25h");
    CHECK(t->cursor_visible == 1);
    feed(t, "\033[?1h");
    CHECK(t->application_cursor == 1);
    feed(t, "\033[?1l");
    CHECK(t->application_cursor == 0);
    feed(t, "\033[?2004h");
    CHECK(t->bracketed_paste == 1);
    feed(t, "\033[?2004l");
    CHECK(t->bracketed_paste == 0);
    feed(t, "\033[?1;2004h");
    CHECK(t->application_cursor == 1);
    CHECK(t->bracketed_paste == 1);
    feed(t, "\033[!p");
    CHECK(t->application_cursor == 0);
    CHECK(t->bracketed_paste == 0);
    feed(t, "\033[?9999h\033[?1000h\033[?1006h\033[?12l");
    CHECK(t->cursor_visible == 1);
    feed(t, "abc\033c");
    ROW(t, 0, "");
    CURSOR(t, 0, 0);
    term_free(t);
}


static void
test_replies(void)
{
    struct term *t = make(80, 24);
    char reply[64];
    size_t n;

    feed(t, "\033[5n");
    n = term_reply(t, reply, sizeof reply);
    reply[n] = '\0';
    CHECK_TEXT(reply, "\033[0n");
    feed(t, "\033[10;20H\033[6n");
    n = term_reply(t, reply, sizeof reply);
    reply[n] = '\0';
    CHECK_TEXT(reply, "\033[10;20R");
    feed(t, "\033[c");
    n = term_reply(t, reply, sizeof reply);
    reply[n] = '\0';
    CHECK_TEXT(reply, "\033[?1;2c");
    feed(t, "\033[>c");
    n = term_reply(t, reply, sizeof reply);
    reply[n] = '\0';
    CHECK_TEXT(reply, "\033[>0;0;0c");
    feed(t, "\033[6n\033[6n");
    n = term_reply(t, reply, 4);
    CHECK(n == 4);
    n = term_reply(t, reply, sizeof reply);
    CHECK(n == 2 * strlen("\033[10;20R") - 4);
    CHECK(term_reply(t, reply, sizeof reply) == 0);
    /* A very long run of requests never overflows the queue. */
    {
        int i;

        for (i = 0; i < 1000; i++) {
            feed(t, "\033[6n");
        }
        CHECK(term_reply(t, reply, 1) == 1);
        CHECK(t->reply_length < sizeof t->reply);
    }
    term_free(t);
}


static void
test_osc_and_garbage(void)
{
    struct term *t = make(20, 3);

    feed(t, "\033]0;my title\007text");
    CHECK_TEXT(term_title(t), "my title");
    ROW(t, 0, "text");
    feed(t, "\033]2;second\033\\more");
    CHECK_TEXT(term_title(t), "second");
    ROW(t, 0, "textmore");
    feed(t, "\033]1;icon\007\033]52;c;ZGF0YQ==\007\033]8;;http://x\033\\");
    CHECK_TEXT(term_title(t), "second");
    ROW(t, 0, "textmore");
    feed(t, "\033]0;a\001b\177c\007");
    CHECK_TEXT(term_title(t), "ab?c");

    /* A string which is cut by an escape sequence ends there. */
    feed(t, "\033]0;lost\033[1;1HX");
    ROW(t, 0, "Xextmore");

    /* Sequences which are broken or not known are skipped, and the text
     * after them is the text. */
    feed(t, "\033[1;1H\033[99;99;99;99;99;99;99;99;99;99;99;99;99;99;99;99;"
         "99;99;99zOK");
    ROW(t, 0, "OKxtmore");
    feed(t, "\033[?!zZ\033[<1;2;3MY\033[1;2;3;4$yW\033P1$r0m\033\\V"
            "\033^pm\033\\U");
    ROW(t, 0, "OKZYWVUe");
    feed(t, "\033[1;1H\033[?1;2");
    feed(t, "m\033[99999999999999999999;1HQ");
    feed(t, "\033Z\033=\033>\033%G\033 FT");
    feed(t, "\030AB\032CD\033[3\030EF");
    {
        char text[64];

        row_text(t, 2, text, sizeof text);
        CHECK(strstr(text, "ABCDEF") != NULL);
    }
    /* A number which would wrap to zero in 32 bits is a very large one. */
    feed(t, "\033[1;1H\033[4294967296;1H");
    CURSOR(t, 0, 2);
    feed(t, "\033[1;1H\033[2\032Y");
    CHECK(term_cell(t, 0, 0)->ch == 'Y');
    term_free(t);
}


/* ---- Colors ---- */

static void
test_colors(void)
{
    struct term *t = make(20, 3);
    const struct term_cell *c;
    struct color_scheme scheme;

    colors_default(&scheme);
    term_set_palette(t, &scheme);
    term_set_colors(t, text_fg(), text_bg());
    feed(t, "a");
    c = term_cell(t, 0, 0);
    CHECK(c->fg == text_fg());
    CHECK(c->bg == text_bg());
    CHECK(c->attr == 0);

    /* Red is 4 in the DOS colors, blue is 1. */
    feed(t, "\033[31mb\033[44mc\033[0md");
    c = term_cell(t, 1, 0);
    CHECK(c->fg == pal(4));
    CHECK(c->bg == text_bg());
    c = term_cell(t, 2, 0);
    CHECK(c->fg == pal(4));
    CHECK(c->bg == pal(1));
    c = term_cell(t, 3, 0);
    CHECK(c->fg == text_fg());
    CHECK(c->bg == text_bg());

    feed(t, "\033[92;105me\033[39;49mf");
    c = term_cell(t, 4, 0);
    CHECK(c->fg == pal(10));
    CHECK(c->bg == pal(13));
    c = term_cell(t, 5, 0);
    CHECK(c->fg == text_fg());
    CHECK(c->bg == text_bg());

    feed(t, "\033[1;4;3mg\033[22mh\033[24mi\033[23mj");
    CHECK(term_cell(t, 6, 0)->attr == (CELL_BOLD | CELL_UNDERLINE |
                                       CELL_ITALIC));
    CHECK(term_cell(t, 7, 0)->attr == (CELL_UNDERLINE | CELL_ITALIC));
    CHECK(term_cell(t, 8, 0)->attr == CELL_ITALIC);
    CHECK(term_cell(t, 9, 0)->attr == 0);

    feed(t, "\033[7mk\033[27ml\033[32;41;7mm\033[0m");
    c = term_cell(t, 10, 0);
    CHECK(c->fg == text_bg());
    CHECK(c->bg == text_fg());
    c = term_cell(t, 11, 0);
    CHECK(c->fg == text_fg());
    c = term_cell(t, 12, 0);
    CHECK(c->fg == pal(4));
    CHECK(c->bg == pal(2));

    feed(t, "\033[2mn\033[0m");
    CHECK(term_cell(t, 13, 0)->fg == pal(TERM_DIM_COLOR));

    /* 256 colors: the cube color 196 is pure red, and so is 24 bit red. */
    feed(t, "\033[2;1H\033[38;5;196ma\033[38;2;255;0;0mb\033[48;5;21mc"
         "\033[48;2;0;0;255md\033[38;5;9me\033[38;5;232mf\033[38;5;255mg");
    c = term_cell(t, 0, 1);
    /* The table has no pure red: the nearest entry is a strong red. */
    CHECK(scheme.table[c->fg].red >= 200);
    CHECK(scheme.table[c->fg].green <= 90);
    CHECK(scheme.table[c->fg].blue <= 90);
    CHECK(term_cell(t, 1, 1)->fg == c->fg);
    c = term_cell(t, 2, 1);
    CHECK(scheme.table[c->bg].blue >= 170);
    CHECK(scheme.table[c->bg].blue > scheme.table[c->bg].red);
    CHECK(scheme.table[c->bg].blue > scheme.table[c->bg].green);
    CHECK(term_cell(t, 3, 1)->bg == c->bg);
    CHECK(term_cell(t, 4, 1)->fg == pal(12));
    c = term_cell(t, 5, 1);
    CHECK(scheme.table[c->fg].red < 40);
    c = term_cell(t, 6, 1);
    CHECK(scheme.table[c->fg].red > 230);

    /* A 24 bit color is the entry of the table nearest to it. */
    feed(t, "\033[3;1H\033[38;2;1;2;3ma\033[38;2;254;254;254mb"
         "\033[38;2;128;64;32mc");
    CHECK(term_cell(t, 0, 2)->fg == colors_nearest_entry(&scheme, 1, 2, 3));
    CHECK(term_cell(t, 1, 2)->fg ==
          colors_nearest_entry(&scheme, 254, 254, 254));
    CHECK(term_cell(t, 2, 2)->fg ==
          colors_nearest_entry(&scheme, 128, 64, 32));

    /* Missing parameters of 38 and 48 do no harm. */
    feed(t, "\033[38mx\033[38;5mx\033[38;2;1mx\033[48;9mx\033[0mz");
    ROW(t, 2, "abcxxxxz");
    term_free(t);
}


static void
test_bright_black_and_roles(void)
{
    struct term *t = make(20, 2);
    struct color_scheme scheme;
    int i;
    char text[64];

    colors_default(&scheme);
    term_set_palette(t, &scheme);
    feed(t, "\033[90;100mq\033[91;101mr\033[0m");
    CHECK(term_cell(t, 0, 0)->fg == pal(8));
    CHECK(term_cell(t, 0, 0)->bg == pal(8));
    CHECK(term_cell(t, 1, 0)->fg == pal(12));
    CHECK(term_cell(t, 1, 0)->bg == pal(12));

    /* The exact color of every role is answered with an entry which has
     * exactly that color: the table holds it. */
    for (i = 0; i < ROLE_COUNT; i++) {
        const struct term_cell *c;
        struct rgb fg;
        struct rgb bg;

        colors_get_role(&scheme, colors_role_of(i), &fg, &bg);
        snprintf(text, sizeof text, "\033[2;1H\033[38;2;%d;%d;%dmx\033[0m",
                 fg.red, fg.green, fg.blue);
        feed(t, text);
        c = term_cell(t, 0, 1);
        CHECK(memcmp(&scheme.table[c->fg], &fg, sizeof fg) == 0);
    }

    /* An entry which is set to a color of its own is the answer for it. */
    {
        struct rgb own = {1, 2, 3};

        CHECK(colors_table_set(&scheme, text_fg(), &own) == 0);
        feed(t, "\033[2;1H\033[38;2;1;2;3mx\033[0m");
        CHECK(term_cell(t, 0, 1)->fg == text_fg());
    }
    term_free(t);
}


static void
test_erase_color(void)
{
    struct term *t = make(10, 2);

    feed(t, "\033[44m\033[2J\033[1;1H\033[K");
    CHECK(term_cell(t, 5, 1)->bg == pal(1));
    CHECK(term_cell(t, 5, 0)->bg == pal(1));
    CHECK(term_cell(t, 5, 0)->ch == ' ');
    feed(t, "\033[0m\033[2K");
    CHECK(term_cell(t, 5, 0)->bg == pal(TERM_DEFAULT_BG));
    term_free(t);
}


/* ---- UTF-8 ---- */

static void
test_utf8(void)
{
    struct term *t = make(10, 3);

    feed(t, "caf\303\251 \342\202\254 \360\237\230\200");
    ROW(t, 0, "caf\303\251 \342\202\254 \360\237\230\200");
    CHECK(term_cell(t, 3, 0)->ch == 0xe9);
    CHECK(term_cell(t, 5, 0)->ch == 0x20ac);
    CHECK(term_cell(t, 7, 0)->ch == 0x1f600);
    CHECK(term_cell(t, 8, 0)->ch == TERM_WIDE_TAIL);
    CURSOR(t, 9, 0);

    feed(t, "\033[2;1H\344\270\226\347\225\214x");
    CHECK(term_cell(t, 0, 1)->ch == 0x4e16);
    CHECK(term_cell(t, 1, 1)->ch == TERM_WIDE_TAIL);
    CHECK(term_cell(t, 2, 1)->ch == 0x754c);
    CHECK(term_cell(t, 4, 1)->ch == 'x');
    ROW(t, 1, "\344\270\226\347\225\214x");

    /* A wide character does not fit in the last column: it goes to the next
     * row. */
    term_free(t);
    t = make(10, 4);
    feed(t, "\033[2;1H123456789\344\270\226");
    CHECK(term_cell(t, 9, 1)->ch == ' ');
    ROW(t, 2, "\344\270\226");
    CURSOR(t, 2, 2);
    term_free(t);

    t = make(10, 3);
    feed(t, "123456789\344\270\226");
    ROW(t, 0, "123456789");
    ROW(t, 1, "\344\270\226");

    /* Overwriting half of a wide character blanks the other half. */
    feed(t, "\033[2;1Hx");
    ROW(t, 1, "x");
    CHECK(term_cell(t, 1, 1)->ch == ' ');
    feed(t, "\033[2;1H\344\270\226\033[2;2Hy");
    CHECK(term_cell(t, 0, 1)->ch == ' ');
    CHECK(term_cell(t, 1, 1)->ch == 'y');
    feed(t, "\033[2;1H\344\270\226\033[2;1H\033[1X");
    CHECK(term_cell(t, 0, 1)->ch == ' ');
    CHECK(term_cell(t, 1, 1)->ch == ' ');
    term_free(t);

    /* Invalid bytes and cut characters. */
    t = make(20, 2);
    feed(t, "a\200b\300\200c\377d\343\201e\355\240\200f");
    {
        char text[64];

        row_text(t, 0, text, sizeof text);
        CHECK(strstr(text, "a\357\277\275b") != NULL);
        CHECK(strstr(text, "c\357\277\275d") != NULL);
        CHECK(strstr(text, "\357\277\275e") != NULL);
        CHECK(strchr(text, 'f') != NULL);
    }
    term_free(t);

    /* Surrogates and overlong forms are not characters. */
    t = make(30, 2);
    feed(t, "\355\240\200\355\277\277\340\200\200\340\237\277\360\200\200\200"
         "\364\220\200\200Z");
    {
        int column;
        int replacements = 0;

        for (column = 0; column < 30; column++) {
            uint32_t ch = term_cell(t, column, 0)->ch;

            CHECK(ch != 0 && ch != 0x7ff && ch != 0xd800 && ch != 0xdfff &&
                  ch != 0x10000 && ch != 0x110000);
            if (ch == 0xfffd) {
                replacements++;
            }
        }
        CHECK(replacements >= 6);
    }
    term_free(t);

    /* A character cut by the end of a piece. */
    t = make(10, 2);
    term_feed(t, "\342\202", 2);
    term_feed(t, "\254z", 2);
    ROW(t, 0, "\342\202\254z");
    term_free(t);

    /* A combining character takes no cell. */
    t = make(10, 2);
    feed(t, "e\314\201x");
    CURSOR(t, 2, 0);
    CHECK(term_char_width(0x0301) == 0);
    CHECK(term_char_width('a') == 1);
    CHECK(term_char_width(0x4e16) == 2);
    CHECK(term_char_width(0x1f600) == 2);
    CHECK(term_char_width(0x20ac) == 1);
    term_free(t);
}


static void
test_charsets(void)
{
    struct term *t = make(20, 2);

    feed(t, "\033(0lqqk\033(Bx");
    ROW(t, 0, "\342\224\214\342\224\200\342\224\200\342\224\220x");
    feed(t, "\033[2;1H\033)0\016x\017x\033)B");
    ROW(t, 1, "\342\224\202x");
    feed(t, "\033[1;1H\033(0\0338\033(B\033[H\033(0\033[2Jqx\033(B");
    ROW(t, 0, "\342\224\200\342\224\202");
    term_free(t);

    /* The special graphics set uses only characters which the default fonts
     * have or which lmsb draws itself. */
    t = make(40, 2);
    feed(t, "\033(0`abcdefghijklmnopqrstuvwxyz{|}~\033(B");
    {
        static const uint32_t wanted[31] = {
            0x2666, 0x2592, 'H', 'F', 'C', 'L', 0x00b0, 0x00b1,
            'N', 'V', 0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x2594,
            0x2500, 0x2500, 0x2500, 0x2581, 0x251c, 0x2524, 0x2534, 0x252c,
            0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7
        };
        int column;

        for (column = 0; column < 31; column++) {
            uint32_t ch = term_cell(t, column, 0)->ch;

            if (ch != wanted[column]) {
                printf("FAILED %s:%d: graphics %d is wrong\n", __FILE__,
                       __LINE__, column);
            }
            CHECK(ch == wanted[column]);
            CHECK(ch != 0x25c6 && (ch < 0x2409 || ch > 0x2424) &&
                  (ch < 0x23ba || ch > 0x23bd));
        }
    }
    term_free(t);
}


static void
test_repeat_and_align(void)
{
    struct term *t = make(10, 2);

    feed(t, "ab\033[3b");
    ROW(t, 0, "abbbb");
    feed(t, "\033#8");
    ROW(t, 0, "EEEEEEEEEE");
    ROW(t, 1, "EEEEEEEEEE");
    term_free(t);
}


/* ---- Recorded streams ---- */

/* What vi does: the alternate screen, the whole screen, lines of tildes, a
 * status line in reverse video, then the keys. */
static void
test_recording_vi(void)
{
    struct term *t = make(20, 6);
    const struct term_cell *c;

    feed(t, "\033[?1049h\033[22;0;0t\033[1;6r\033(B\033[m\033[4l\033[?7h"
         "\033[39;49m\033[?1h\033=\033[H\033[2J\033[6;1H\033[1m\033[7m"
         "\"f.txt\" [New]\033[0m\033[1;1H\033[34m~\033[39m\033[2;1H"
         "\033[34m~\033[39m\033[3;1H\033[34m~\033[39m\033[4;1H~\033[1;1H");
    CHECK(t->alternate == 1);
    CHECK(t->application_cursor == 1);
    ROW(t, 0, "~");
    ROW(t, 1, "~");
    ROW(t, 3, "~");
    ROW(t, 5, "\"f.txt\" [New]");
    c = term_cell(t, 0, 5);
    CHECK((c->attr & CELL_BOLD) != 0);
    CHECK(c->fg == pal(TERM_DEFAULT_BG));
    CHECK(c->bg == pal(TERM_DEFAULT_FG));
    CURSOR(t, 0, 0);

    feed(t, "\033[1;2Hhello\033[6;1H\033[K-- INSERT --\033[1;7H\033[K");
    ROW(t, 0, "~hello");
    ROW(t, 5, "-- INSERT --");
    feed(t, "\033[?1l\033>\033[?1049l\033[23;0;0t");
    CHECK(t->alternate == 0);
    ROW(t, 0, "");
    term_free(t);
}


/* What less does: the alternate screen, text, and a line with the prompt
 * in reverse video which is erased to the end of the line. */
static void
test_recording_less(void)
{
    struct term *t = make(16, 5);
    const struct term_cell *c;

    feed(t, "\033[?1049h\033[?1h\033=\033[H\033[2Jline one\r\nline two\r\n"
         "line three\r\nline four\r\n\033[7mfile.txt (END)\033[27m\033[K");
    ROW(t, 0, "line one");
    ROW(t, 3, "line four");
    ROW(t, 4, "file.txt (END)");
    c = term_cell(t, 15, 4);
    CHECK(c->bg == pal(TERM_DEFAULT_FG) || c->bg == pal(TERM_DEFAULT_BG));
    CHECK(term_cell(t, 0, 4)->bg == pal(TERM_DEFAULT_FG));
    CHECK(term_cell(t, 14, 4)->bg == pal(TERM_DEFAULT_BG));

    /* Scrolling down one line with a region and a reverse index. */
    feed(t, "\033[1;4r\033[1;1H\033M\033[Hnew\033[5;1H\033[K\033[?1049l");
    ROW(t, 0, "");
    term_free(t);
}


/* What top does: it moves with CUP and clears with EL, uses bold and
 * reverse for the headers, and repeats the same screen with changes. */
static void
test_recording_top(void)
{
    struct term *t = make(30, 6);

    feed(t, "\033[H\033[2J\033[mtop - 12:00:00 up 1 day\033[K\r\n"
         "Tasks: 100 total\033[K\r\n\033[m\033[1m\033[7m  PID USER      "
         "%CPU\033[m\033[39;49m\033[K\r\n 1234 root       0.0 init\033[K\r\n"
         " 1235 user       1.5 foo\033[K\033[H\033[K\033[1;2Htop - 12:00:01"
         "\033[K");
    ROW(t, 0, " top - 12:00:01");
    ROW(t, 1, "Tasks: 100 total");
    ROW(t, 2, "  PID USER      %CPU");
    ROW(t, 3, " 1234 root       0.0 init");
    ROW(t, 4, " 1235 user       1.5 foo");
    CHECK((term_cell(t, 2, 2)->attr & CELL_BOLD) != 0);
    CHECK(term_cell(t, 2, 2)->bg == pal(TERM_DEFAULT_FG));
    CHECK(term_cell(t, 2, 3)->bg == pal(TERM_DEFAULT_BG));
    feed(t, "\033[4;18H1.5\033[5;18H0.0");
    ROW(t, 3, " 1234 root       1.5 init");
    ROW(t, 4, " 1235 user       0.0 foo");
    term_free(t);
}


static void
test_recording_ls_color(void)
{
    struct term *t = make(30, 4);
    const struct term_cell *c;

    feed(t, "\033[0m\033[01;34mdir\033[0m  \033[01;32mrun.sh\033[0m  "
         "\033[0;31mbad\033[0m  file.txt\r\n\033[01;36mlink\033[0m -> "
         "target\033[K\r\n");
    ROW(t, 0, "dir  run.sh  bad  file.txt");
    ROW(t, 1, "link -> target");
    c = term_cell(t, 0, 0);
    CHECK(c->fg == pal(1));
    CHECK((c->attr & CELL_BOLD) != 0);
    c = term_cell(t, 3, 0);
    CHECK(c->fg == pal(TERM_DEFAULT_FG));
    CHECK(c->attr == 0);
    c = term_cell(t, 5, 0);
    CHECK(c->fg == pal(2));
    c = term_cell(t, 13, 0);
    CHECK(c->fg == pal(4));
    CHECK((c->attr & CELL_BOLD) == 0);
    c = term_cell(t, 0, 1);
    CHECK(c->fg == pal(3));
    term_free(t);
}


static void
test_recording_long_line(void)
{
    struct term *t = make(16, 4);
    char line[200];
    int i;

    for (i = 0; i < 40; i++) {
        line[i] = conv_char('a' + i % 26);
    }
    line[40] = '\0';
    feed(t, line);
    feed(t, "\r\n$ ");
    ROW(t, 0, "abcdefghijklmnop");
    ROW(t, 1, "qrstuvwxyzabcdef");
    ROW(t, 2, "ghijklmn");
    ROW(t, 3, "$");
    /* A line which fills the last row scrolls once. */
    feed(t, "\r0123456789abcdef0");
    ROW(t, 2, "0123456789abcdef");
    ROW(t, 3, "0");
    feed(t, "\r\n");
    ROW(t, 3, "");
    ROW(t, 2, "0");
    CHECK(term_scrollback_count(t) == 2);
    term_free(t);
}


/* What claude and other programs of its kind do: a box of line drawing
 * characters in 24 bit colors, a cursor which is hidden, an erase of the
 * line above with the cursor up, and a bracketed paste mode. */
static void
test_recording_claude(void)
{
    struct term *t = make(24, 6);

    feed(t, "\033[?2004h\033[?25l\033[38;2;215;119;87m\342\225\255"
         "\342\224\200\342\224\200\342\224\200\342\225\256\033[39m\r\n"
         "\342\224\202 > \342\224\202\r\n\342\225\260\342\224\200\342\224"
         "\200\342\224\200\342\225\257\r\n");
    ROW(t, 0, "\342\225\255\342\224\200\342\224\200\342\224\200\342\225\256");
    ROW(t, 1, "\342\224\202 > \342\224\202");
    CHECK(t->cursor_visible == 0);
    CHECK(t->bracketed_paste == 1);
    feed(t, "\033[2A\033[2K\033[1G\033[1Bagain\033[?25h");
    ROW(t, 0, "\342\225\255\342\224\200\342\224\200\342\224\200\342\225\256");
    ROW(t, 1, "");
    ROW(t, 2, "again");
    CHECK(t->cursor_visible == 1);
    term_free(t);
}


/* ---- Resize ---- */

static void
test_resize(void)
{
    struct term *t = make(10, 4);

    feed(t, "r1\r\nr2\r\nr3\r\nr4");
    CHECK(term_resize(t, 10, 2) == 0);
    CHECK(t->rows == 2);
    ROW(t, 0, "r3");
    ROW(t, 1, "r4");
    CURSOR(t, 2, 1);
    CHECK(term_scrollback_count(t) == 2);
    CHECK(term_resize(t, 6, 5) == 0);
    ROW(t, 0, "r3");
    ROW(t, 1, "r4");
    ROW(t, 2, "");
    CHECK(t->columns == 6);
    CHECK(t->bottom == 4);
    CHECK(term_resize(t, 6, 5) == 0);
    feed(t, "\033[?1049h");
    feed(t, "\033[Halt");
    CHECK(term_resize(t, 3, 3) == 0);
    ROW(t, 0, "alt");
    feed(t, "\033[?1049l");
    ROW(t, 0, "r3");
    CHECK(term_resize(t, 100000, 100000) == 0);
    CHECK(t->columns == TERM_MAX_COLUMNS);
    CHECK(t->rows == TERM_MAX_ROWS);
    term_free(t);

    /* The cursor stays inside after a resize; a wide character at the new
     * edge is blanked. */
    t = make(10, 3);
    feed(t, "\033[3;10H12\344\270\226");
    CHECK(term_resize(t, 3, 2) == 0);
    CHECK(t->x < 3);
    CHECK(t->y < 2);
    term_free(t);

    t = make(6, 2);
    feed(t, "ab\344\270\226");
    CHECK(term_resize(t, 3, 2) == 0);
    ROW(t, 0, "ab");
    term_free(t);

    /* A tab stop exists in the columns which were added. */
    t = make(8, 2);
    CHECK(term_resize(t, 20, 2) == 0);
    feed(t, "\t\tx");
    CHECK(term_cell(t, 16, 0)->ch == 'x');
    term_free(t);
}


static void
test_default_colors_set_later(void)
{
    struct term *t = make(4, 2);

    term_set_colors(t, 20, 21);
    CHECK(term_cell(t, 3, 1)->bg == 21);
    CHECK(term_cell(t, 3, 1)->fg == 20);
    feed(t, "\033[44m\033[1;1H\033[Kz\033[0m");
    term_set_colors(t, 22, 23);
    CHECK(term_cell(t, 3, 1)->bg == 23);
    CHECK(term_cell(t, 0, 0)->bg == pal(1));
    term_set_colors(t, 20, 21);
    feed(t, "\033[H\033[2Jxy");
    CHECK(term_cell(t, 0, 0)->bg == 21);
    CHECK(term_cell(t, 1, 0)->fg == 20);
    CHECK(term_cell(t, 1, 0)->bg == 21);
    feed(t, "\033[31mz\033[0mw");
    CHECK(term_cell(t, 3, 0)->fg == 20);
    term_free(t);
}


static void
test_cells_text(void)
{
    struct term_cell cells[6];
    char out[32];
    size_t n;
    int i;

    for (i = 0; i < 6; i++) {
        cells[i].ch = ' ';
        cells[i].fg = 7;
        cells[i].bg = 0;
        cells[i].attr = 0;
    }
    cells[0].ch = 'a';
    cells[1].ch = 0x4e16;
    cells[2].ch = TERM_WIDE_TAIL;
    cells[3].ch = 'b';
    n = term_cells_text(cells, 6, out, sizeof out);
    CHECK(n == 5);
    CHECK_TEXT(out, "a\344\270\226b");
    n = term_cells_text(cells, 6, out, 4);
    CHECK(n == 1);
    CHECK_TEXT(out, "a");
    cells[3].ch = 1;
    term_cells_text(cells, 6, out, sizeof out);
    CHECK_TEXT(out, "a\344\270\226");
}


/* ---- Keys ---- */

static void
key(const char *name, const char *text, int mods, int application,
    const char *expected)
{
    char out[32];
    size_t n = term_key_bytes(name, text, mods, application, out,
                              sizeof out);

    if (n != strlen(expected) || memcmp(out, expected, n) != 0) {
        char shown[128];
        size_t i;
        size_t used = 0;

        for (i = 0; i < n && used + 8 < sizeof shown; i++) {
            used += conv_size(snprintf(shown + used, sizeof shown - used,
                                      "%02x ", conv_uchar(out[i])));
        }
        printf("FAILED: key %s gave %zu bytes: %s\n", name, n, shown);
        failures++;
    }
}


static void
test_keys(void)
{
    char out[32];

    key("Up", "", 0, 0, "\033[A");
    key("Down", "", 0, 0, "\033[B");
    key("Right", "", 0, 0, "\033[C");
    key("Left", "", 0, 0, "\033[D");
    key("Up", "", 0, 1, "\033OA");
    key("Left", "", 0, 1, "\033OD");
    key("Home", "", 0, 0, "\033[H");
    key("End", "", 0, 0, "\033[F");
    key("Home", "", 0, 1, "\033OH");
    key("End", "", 0, 1, "\033OF");
    key("PgUp", "", 0, 0, "\033[5~");
    key("PgDn", "", 0, 1, "\033[6~");
    key("Ins", "", 0, 0, "\033[2~");
    key("Del", "", 0, 0, "\033[3~");
    key("Shift-Up", "", MOD_SHIFT, 0, "\033[1;2A");
    key("Alt-Left", "", MOD_ALT, 0, "\033[1;3D");
    key("Shift-Alt-Up", "", 0, 0, "\033[1;4A");
    key("Ctrl-Right", "", MOD_CTRL, 1, "\033[1;5C");
    key("Shift-Ctrl-Home", "", 0, 0, "\033[1;6H");
    key("Ctrl-Alt-End", "", 0, 0, "\033[1;7F");
    key("Shift-Ctrl-Alt-Del", "", 0, 0, "\033[3;8~");
    key("Ctrl-PgUp", "", 0, 0, "\033[5;5~");
    key("Keypad-Up", "", 0, 0, "\033[A");
    key("Keypad-Home", "", 0, 1, "\033OH");
    key("Keypad-Enter", "", 0, 0, "\r");
    key("Keypad-plus", "+", 0, 0, "+");
    key("Keypad-5", "5", 0, 0, "5");
    key("Keypad-slash", "/", 0, 0, "/");
    key("F1", "", 0, 0, "\033OP");
    key("F4", "", 0, 1, "\033OS");
    key("F5", "", 0, 0, "\033[15~");
    key("F6", "", 0, 0, "\033[17~");
    key("F7", "", 0, 0, "\033[18~");
    key("F8", "", 0, 0, "\033[19~");
    key("F9", "", 0, 0, "\033[20~");
    key("F10", "", 0, 0, "\033[21~");
    key("F11", "", 0, 0, "\033[23~");
    key("F12", "", 0, 0, "\033[24~");
    key("Shift-F1", "", 0, 0, "\033[1;2P");
    key("Ctrl-F5", "", 0, 0, "\033[15;5~");
    key("Alt-F12", "", 0, 0, "\033[24;3~");
    key("a", "a", 0, 0, "a");
    key("A", "A", 0, 0, "A");
    key("\303\251", "\303\251", 0, 0, "\303\251");
    key("Ctrl-a", "", 0, 0, "\001");
    key("Ctrl-z", "", 0, 0, "\032");
    key("Ctrl-c", "\003", 0, 0, "\003");
    key("Shift-Ctrl-c", "", 0, 0, "\003");
    key("Ctrl-bracketleft", "", 0, 0, "\033");
    key("Ctrl-backslash", "", 0, 0, "\034");
    key("Ctrl-bracketright", "", 0, 0, "\035");
    key("Ctrl-minus", "", 0, 0, "\037");
        key("Ctrl-6", "", 0, 0, "\036");
    key("Ctrl-8", "", 0, 0, "\177");
    key("Alt-x", "x", 0, 0, "\033x");
    key("Alt-X", "X", 0, 0, "\033X");
    key("Alt-period", ".", 0, 0, "\033.");
    key("Alt-Ctrl-a", "", 0, 0, "\033\001");
    key("Alt-Enter", "", 0, 0, "\033\r");
    key("Enter", "\n", 0, 0, "\r");
    key("Backspace", "", 0, 0, "\177");
    key("Ctrl-Backspace", "", 0, 0, "\010");
    key("Alt-Backspace", "", 0, 0, "\033\177");
    key("Tab", "\t", 0, 0, "\t");
    key("Shift-Tab", "", 0, 0, "\033[Z");
    key("Alt-Tab", "", 0, 0, "\033\t");
    key("Esc", "", 0, 0, "\033");
    key("space", " ", 0, 0, " ");
    key("Alt-space", " ", 0, 0, "\033 ");
    key("comma", ",", 0, 0, ",");
    key("slash", "/", 0, 0, "/");

    /* A control space is a zero byte. */
    CHECK(term_key_bytes("Ctrl-space", "", 0, 0, out, sizeof out) == 1);
    CHECK(out[0] == 0);
    CHECK(term_key_bytes("Ctrl-2", "", 0, 0, out, sizeof out) == 1);
    CHECK(out[0] == 0);

    /* Keys with no bytes. */
    CHECK(term_key_bytes("Pause", "", 0, 0, out, sizeof out) == 0);
    CHECK(term_key_bytes("Ctrl-F13", "", 0, 0, out, sizeof out) == 0);
    CHECK(term_key_bytes("Ctrl-comma", ",", 0, 0, out, sizeof out) == 0);
    CHECK(term_key_bytes("key-0x1234", "", 0, 0, out, sizeof out) == 0);

    /* The buffer is never overrun. */
    CHECK(term_key_bytes("Shift-Ctrl-Alt-Del", "", 0, 0, out, 3) == 0);
    CHECK(term_key_bytes("Up", "", 0, 0, out, 2) == 0);
    CHECK(term_key_bytes("Up", "", 0, 0, out, 3) == 3);
}


static void
test_paste(void)
{
    size_t length;
    char *bytes = term_paste_bytes("a\nb\033c", 5, 0, &length);

    CHECK(bytes != NULL);
    CHECK(length == 4);
    CHECK(memcmp(bytes, "a\rbc", 4) == 0);
    free(bytes);
    bytes = term_paste_bytes("x\ny", 3, 1, &length);
    CHECK(bytes != NULL);
    CHECK(length == 3 + 12);
    CHECK(memcmp(bytes, "\033[200~x\ry\033[201~", 15) == 0);
    free(bytes);
    bytes = term_paste_bytes("", 0, 1, &length);
    CHECK(length == 12);
    free(bytes);
    bytes = term_paste_bytes("", 0, 0, &length);
    CHECK(length == 0);
    free(bytes);
}


/* ---- The model test and the fuzz ---- */

static unsigned int rng_state;


static unsigned int
rng(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;

    return rng_state;
}


static const char *const pieces[] = {
    "hello", " world ", "\r\n", "\n", "\r", "\t", "\b", "\033[H", "\033[2J",
    "\033[K", "\033[1K", "\033[2K", "\033[J", "\033[1J", "\033[3J",
    "\033[1;31m", "\033[0m", "\033[7m", "\033[1;4;42m", "\033[38;5;100m",
    "\033[48;2;10;200;30m", "\033[39;49m", "\033[5A", "\033[3B", "\033[7C",
    "\033[2D", "\033[10;20H", "\033[3;5r", "\033[r", "\033[2L", "\033[3M",
    "\033[4P", "\033[2@", "\033[3X", "\033[2S", "\033[2T", "\033M",
    "\033D", "\033E", "\0337", "\0338", "\033[?1049h", "\033[?1049l",
    "\033[?47h", "\033[?47l", "\033[?25l", "\033[?25h", "\033[?7l",
    "\033[?7h", "\033[?6h", "\033[?6l", "\033[?1h", "\033[?2004h",
    "\033[4h", "\033[4l", "\033[6n", "\033[c", "\033]0;title\007",
    "\033]2;other\033\\", "\033(0lqk", "\033(B", "\016", "\017",
    "\303\251", "\342\202\254", "\344\270\226", "\360\237\230\200",
    "\033[3g", "\033H", "\033[2I", "\033[Z", "\033[3b", "\033c",
    "\033[99;99H", "\033[1;1H", "\033P1$r\033\\", "\033#8", "x", "yz"
};


/* A random stream of pieces, and some stray bytes. */
static size_t
make_stream(char *out, size_t size)
{
    size_t length = 0;

    for (;;) {
        const char *piece;
        size_t n;

        if (rng() % 17 == 0) {
            if (length + 1 >= size) {
                break;
            }
            out[length] = conv_char(rng() & 0xff);
            length++;
            continue;
        }
        piece = pieces[rng() % (sizeof pieces / sizeof pieces[0])];
        n = strlen(piece);
        if (length + n >= size) {
            break;
        }
        memcpy(out + length, piece, n);
        length += n;
    }

    return length;
}


/* Does every part of the state of two terminals agree? */

/* Whether two arrays of cells are equal, field by field: the padding of a cell
 * has no value, so the bytes of the cells must not be compared. */
static int
cells_equal(const struct term_cell *x, const struct term_cell *y, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (x[i].ch != y[i].ch || x[i].fg != y[i].fg ||
            x[i].bg != y[i].bg || x[i].attr != y[i].attr) {
            return 0;
        }
    }

    return 1;
}


static int
same_state(const struct term *a, const struct term *b)
{
    size_t i;
    int row;
    int column;

    if (a->columns != b->columns || a->rows != b->rows || a->x != b->x ||
        a->y != b->y || a->pending != b->pending ||
        a->alternate != b->alternate || a->top != b->top ||
        a->bottom != b->bottom || a->fg != b->fg || a->bg != b->bg ||
        a->flags != b->flags || a->origin != b->origin ||
        a->autowrap != b->autowrap || a->insert != b->insert ||
        a->cursor_visible != b->cursor_visible ||
        a->application_cursor != b->application_cursor ||
        a->bracketed_paste != b->bracketed_paste || a->gl != b->gl ||
        a->state != b->state || a->need != b->need ||
        a->reply_length != b->reply_length ||
        memcmp(a->reply, b->reply, a->reply_length) != 0 ||
        strcmp(a->title, b->title) != 0 ||
        term_scrollback_count(a) != term_scrollback_count(b)) {
        return 0;
    }
    for (row = 0; row < a->rows; row++) {
        for (column = 0; column < a->columns; column++) {
            const struct term_cell *x = term_cell(a, column, row);
            const struct term_cell *y = term_cell(b, column, row);

            if (x->ch != y->ch || x->fg != y->fg || x->bg != y->bg ||
                x->attr != y->attr) {
                return 0;
            }
            x = a->other + row * a->columns + column;
            y = b->other + row * b->columns + column;
            if (x->ch != y->ch || x->fg != y->fg || x->bg != y->bg ||
                x->attr != y->attr) {
                return 0;
            }
        }
    }
    for (i = 0; i < term_scrollback_count(a); i++) {
        const struct term_row *x = term_scrollback_row(a, i);
        const struct term_row *y = term_scrollback_row(b, i);

        if (x->length != y->length ||
            cells_equal(x->cells, y->cells, conv_size(x->length)) == 0) {
            return 0;
        }
    }

    return 1;
}


static void
test_model(void)
{
    static char stream[20000];
    unsigned int seed;

    for (seed = 1; seed <= 60; seed++) {
        struct term *whole = make(30, 10);
        struct term *split = make(30, 10);
        size_t length;
        size_t at = 0;

        rng_state = seed * 2654435761u;
        if (rng_state == 0) {
            rng_state = 1;
        }
        length = make_stream(stream, sizeof stream);
        term_feed(whole, stream, length);
        while (at < length) {
            size_t step = 1 + rng() % 40;

            if (step > length - at) {
                step = length - at;
            }
            term_feed(split, stream + at, step);
            at += step;
        }
        if (same_state(whole, split) == 0) {
            printf("FAILED: model: seed %u gives different states\n", seed);
            failures++;
        }
        /* One byte at a time too. */
        term_free(split);
        split = make(30, 10);
        for (at = 0; at < length; at++) {
            term_feed(split, stream + at, 1);
        }
        if (same_state(whole, split) == 0) {
            printf("FAILED: model: seed %u differs by bytes\n", seed);
            failures++;
        }
        term_free(whole);
        term_free(split);
    }
}


/* The grid is sane: every wide character has its tail and every tail a
 * head, and the cursor is inside. */
static int
grid_sane(const struct term *t)
{
    int row;
    int column;

    if (t->x < 0 || t->x >= t->columns || t->y < 0 || t->y >= t->rows ||
        t->top < 0 || t->bottom >= t->rows || t->top >= t->bottom) {
        if (!(t->rows == 1 && t->top == 0 && t->bottom == 0)) {
            return 0;
        }
    }
    for (row = 0; row < t->rows; row++) {
        for (column = 0; column < t->columns; column++) {
            const struct term_cell *c = term_cell(t, column, row);

            if (c->ch == TERM_WIDE_TAIL) {
                const struct term_cell *head = column > 0 ?
                    term_cell(t, column - 1, row) : NULL;

                if (head == NULL || term_char_width(head->ch) != 2) {
                    return 0;
                }
            } else if (term_char_width(c->ch) == 2) {
                const struct term_cell *tail = column + 1 < t->columns ?
                    term_cell(t, column + 1, row) : NULL;

                if (tail == NULL || tail->ch != TERM_WIDE_TAIL) {
                    return 0;
                }
            }
        }
    }

    return 1;
}


static void
test_fuzz(void)
{
    static char data[FUZZ_BYTES];
    unsigned int seed;

    for (seed = 1; seed <= 6; seed++) {
        struct term *t = make(40, 12);
        size_t at = 0;
        size_t i;

        rng_state = seed * 40503u + 7;
        for (i = 0; i < FUZZ_BYTES; i++) {
            data[i] = conv_char(rng() >> 11);
        }
        /* Every other seed is mostly escape sequences. */
        if (seed % 2 == 0) {
            for (i = 0; i < FUZZ_BYTES; i += 3) {
                data[i] = conv_char(rng() % 4 == 0 ? '\033' : data[i]);
            }
        }
        while (at < FUZZ_BYTES) {
            size_t step = 1 + rng() % 500;

            if (step > FUZZ_BYTES - at) {
                step = FUZZ_BYTES - at;
            }
            term_feed(t, data + at, step);
            at += step;
            if (rng() % 7 == 0) {
                char reply[64];

                while (term_reply(t, reply, sizeof reply) != 0) {
                }
            }
            if (rng() % 50 == 0) {
                CHECK(term_resize(t, 1 + conv_int(rng() % 80),
                                  1 + conv_int(rng() % 30)) == 0);
            }
        }
        CHECK(t->x >= 0 && t->x < t->columns);
        CHECK(t->y >= 0 && t->y < t->rows);
        CHECK(t->top >= 0 && t->bottom < t->rows && t->top <= t->bottom);
        term_free(t);
    }

    /* Random sequences of the pieces keep the grid sane. */
    for (seed = 100; seed < 130; seed++) {
        static char stream[20000];
        struct term *t = make(31, 9);
        size_t length;

        rng_state = seed * 69069u + 1;
        length = make_stream(stream, sizeof stream);
        term_feed(t, stream, length);
        CHECK(t->x >= 0 && t->x < t->columns);
        CHECK(t->y >= 0 && t->y < t->rows);
        CHECK(t->top >= 0 && t->bottom < t->rows && t->top <= t->bottom);
        CHECK(grid_sane(t) != 0);
        term_free(t);
    }
}


int
main(void)
{
    colors_default(&the_scheme);
    colors_activate(&the_scheme);
    test_text_and_wrap();
    test_no_autowrap();
    test_control_characters();
    test_cursor_moves();
    test_erasing();
    test_insert_delete();
    test_tabs();
    test_scroll_regions();
    test_scrollback();
    test_alternate_screen();
    test_modes();
    test_replies();
    test_osc_and_garbage();
    test_colors();
    test_bright_black_and_roles();
    test_erase_color();
    test_utf8();
    test_charsets();
    test_repeat_and_align();
    test_recording_vi();
    test_recording_less();
    test_recording_top();
    test_recording_ls_color();
    test_recording_long_line();
    test_recording_claude();
    test_resize();
    test_default_colors_set_later();
    test_cells_text();
    test_keys();
    test_paste();
    test_model();
    test_fuzz();
    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_term: all checks passed\n");

    return 0;
}
