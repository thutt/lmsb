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
 * Unit test of the view and the cursor.  The cases that came from the
 * original editor are marked "probe"; they are from the probe notes.
 */

#include "check.h"
#include "cursor.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOAD(buffer, literal) \
    buffer_load_bytes((buffer), (literal), sizeof (literal) - 1)

#define AT(view, wanted_line, wanted_column)                              \
    do {                                                                  \
        if ((view)->line != (wanted_line) ||                              \
            (view)->column != (wanted_column)) {                          \
            printf("FAILED %s:%d: cursor at line %zu column %zu, wanted " \
                   "line %zu column %zu\n", __FILE__, __LINE__,           \
                   (view)->line, (view)->column,                          \
                   (size_t) (wanted_line), (size_t) (wanted_column));     \
            failures++;                                                   \
        }                                                                 \
    } while (0)


/* A text of 60 lines of seven characters, like the sample of the probe. */
static void
load_sixty(struct buffer *buffer, int final_end)
{
    char text[60 * 8 + 1];
    size_t used = 0;
    int i;

    for (i = 1; i <= 60; i++) {
        used += conv_size(snprintf(text + used, sizeof text - used,
                                  "line %02d%s", i,
                                  i < 60 || final_end != 0 ? "\n" : ""));
    }
    CHECK(buffer_load_bytes(buffer, text, used) == 0);
}


static void
test_left_right(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;
    size_t i;

    view_init(&view, buffer, 40, 10);
    LOAD(buffer, "\tab\ncd\n");

    /* Right moves one screen column, also inside a tab (probe). */
    view_right(&view);
    AT(&view, 0, 1);
    view_right(&view);
    AT(&view, 0, 2);
    for (i = 0; i < 6; i++) {
        view_right(&view);
    }
    AT(&view, 0, 8);
    view_left(&view);
    AT(&view, 0, 7);

    /* At the first column left does nothing, unless the view wraps. */
    view_init(&view, buffer, 40, 10);
    view_left(&view);
    AT(&view, 0, 0);
    view_down(&view);
    view_left(&view);
    AT(&view, 1, 0);
    view_set_wrap(&view, 1);
    view_left(&view);
    AT(&view, 0, 10);
    view_left(&view);
    AT(&view, 0, 9);

    /* Right goes on into virtual space, up to the limit. */
    view_init(&view, buffer, 40, 10);
    view_down(&view);
    for (i = 0; i < VIEW_VIRTUAL_LIMIT + 50; i++) {
        view_right(&view);
    }
    AT(&view, 1, 2 + VIEW_VIRTUAL_LIMIT);
    buffer_free(buffer);
}


/* A wide character is one step of two columns, and a character with its
 * combining marks one step of one. */
static void
test_wide_and_combining(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;

    view_init(&view, buffer, 40, 10);
    LOAD(buffer, "a\xe4\xb8\x96" "b\ne\xcc\x81" "b\n");
    view_right(&view);
    AT(&view, 0, 1);
    view_right(&view);
    AT(&view, 0, 3);
    view_left(&view);
    AT(&view, 0, 1);

    /* Down and Up keep the column, also the second of a wide character; Right
     * and Left leave it for the ends of the character. */
    view_goto(&view, 1, 2);
    view_up(&view);
    AT(&view, 0, 2);
    view_right(&view);
    AT(&view, 0, 3);
    view_goto(&view, 0, 2);
    view_left(&view);
    AT(&view, 0, 1);

    /* The mark adds no column. */
    view_goto(&view, 1, 0);
    view_right(&view);
    AT(&view, 1, 1);
    view_end_of_line(&view);
    AT(&view, 1, 2);

    /* Delete and Backspace take the character with its marks. */
    view_goto(&view, 1, 0);
    CHECK(view_delete(&view) == 0);
    CHECK(buffer_end_column(buffer, 1) == 1);
    view_goto(&view, 0, 3);
    CHECK(view_backspace(&view) == 0);
    AT(&view, 0, 1);
    CHECK(buffer_end_column(buffer, 0) == 2);

    /* A typed combining mark does not move the cursor. */
    view_goto(&view, 0, 1);
    CHECK(view_insert(&view, "\xcc\x81", 2) == 0);
    AT(&view, 0, 1);

    /* The window scrolls so that both columns of the character show. */
    LOAD(buffer, "abc\xe4\xb8\x96\n");
    view_init(&view, buffer, 4, 10);
    view_goto(&view, 0, 3);
    CHECK(view.left == 1);
    buffer_free(buffer);
}


static void
test_up_down(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;
    size_t i;

    view_init(&view, buffer, 40, 10);
    LOAD(buffer, "abcdef\nab\nabcdef\n");

    /* Down keeps the column, in virtual space too (probe). */
    for (i = 0; i < 5; i++) {
        view_right(&view);
    }
    view_down(&view);
    AT(&view, 1, 5);
    view_down(&view);
    AT(&view, 2, 5);
    view_up(&view);
    view_up(&view);
    AT(&view, 0, 5);
    view_up(&view);
    AT(&view, 0, 5);

    /* A move to the left sets the wanted column. */
    view_down(&view);
    view_left(&view);
    AT(&view, 1, 4);
    view_down(&view);
    AT(&view, 2, 4);

    /* The cursor can go to the line after the last when that has an end. */
    view_down(&view);
    AT(&view, 3, 4);
    view_down(&view);
    AT(&view, 3, 4);
    LOAD(buffer, "a\nb");
    view_init(&view, buffer, 40, 10);
    view_down(&view);
    view_down(&view);
    view_down(&view);
    AT(&view, 1, 0);
    LOAD(buffer, "");
    view_init(&view, buffer, 40, 10);
    view_down(&view);
    AT(&view, 0, 0);
    buffer_free(buffer);
}


static void
test_home_end(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;

    view_init(&view, buffer, 78, 22);
    load_sixty(buffer, 0);

    /* End goes after the last character, End End to the end of the last line
     * shown, End End End to the end of the buffer (probe: line 60 column 8
     * for the sample of sixty lines; here counted from zero). */
    view_end(&view);
    AT(&view, 0, 7);
    view_end(&view);
    AT(&view, 21, 7);
    view_end(&view);
    AT(&view, 59, 7);
    view_end(&view);
    AT(&view, 59, 7);

    /* Home Home Home returns to the first line (probe). */
    view_home(&view);
    AT(&view, 59, 0);
    view_home(&view);
    AT(&view, view.top, 0);
    CHECK(view.line == view.top && view.top == 38);
    view_home(&view);
    AT(&view, 0, 0);
    CHECK(view.top == 0);

    /* Another command between breaks the row. */
    view_goto(&view, 10, 3);
    view_end(&view);
    AT(&view, 10, 7);
    view_up(&view);
    view_end(&view);
    AT(&view, 9, 7);
    view_end(&view);
    AT(&view, 21, 7);
    view_other_command(&view);
    view_end(&view);
    AT(&view, 21, 7);
    view_end(&view);
    AT(&view, 21, 7);
    view_end(&view);
    AT(&view, 59, 7);

    /* The row is counted for each key: End after Home starts again. */
    view_home(&view);
    view_end(&view);
    AT(&view, 59, 7);
    view_home(&view);
    AT(&view, 59, 0);

    /* End and Home reset the wanted column. */
    view_goto(&view, 5, 3);
    view_end(&view);
    view_down(&view);
    AT(&view, 6, 7);
    view_home(&view);
    view_down(&view);
    AT(&view, 7, 0);

    /* Virtual space and the line after the last. */
    LOAD(buffer, "abc\n");
    view_init(&view, buffer, 78, 22);
    view_goto(&view, 1, 9);
    view_end(&view);
    AT(&view, 1, 0);
    view_end(&view);
    view_end(&view);
    AT(&view, 0, 3);
    LOAD(buffer, "");
    view_init(&view, buffer, 78, 22);
    view_end(&view);
    view_end(&view);
    view_end(&view);
    AT(&view, 0, 0);
    buffer_free(buffer);
}


static void
test_pages(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;

    view_init(&view, buffer, 78, 22);
    load_sixty(buffer, 1);

    /* PgDn from the first line goes to the line 22 lines on (probe: line 23
     * counted from one). */
    view_goto(&view, 0, 4);
    view_page_down(&view);
    AT(&view, 22, 4);
    CHECK(view.top == 22);
    view_page_down(&view);
    AT(&view, 44, 4);
    view_page_down(&view);
    AT(&view, 60, 4);
    CHECK(view.line >= view.top && view.line < view.top + 22);
    view_page_down(&view);
    AT(&view, 60, 4);

    view_page_up(&view);
    AT(&view, 38, 4);
    view_page_up(&view);
    view_page_up(&view);
    AT(&view, 0, 4);
    CHECK(view.top == 0);
    view_page_up(&view);
    AT(&view, 0, 4);

    /* A window of one line, and of none. */
    view_set_size(&view, 78, 1);
    view_page_down(&view);
    AT(&view, 1, 4);
    view_set_size(&view, 78, 0);
    view_page_down(&view);
    AT(&view, 2, 4);
    buffer_free(buffer);
}


static void
test_words(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;

    view_init(&view, buffer, 78, 22);

    /* Probe: on "alpha bravo charlie", Ctrl-Right gives the columns 7 and 13
     * counted from one: here 6 and 12. */
    LOAD(buffer, "alpha bravo charlie");
    view_word_right(&view);
    AT(&view, 0, 6);
    view_word_right(&view);
    AT(&view, 0, 12);
    view_word_right(&view);
    AT(&view, 0, 19);
    view_word_right(&view);
    AT(&view, 0, 19);
    view_word_left(&view);
    AT(&view, 0, 12);
    view_word_left(&view);
    AT(&view, 0, 6);
    view_word_left(&view);
    AT(&view, 0, 0);
    view_word_left(&view);
    AT(&view, 0, 0);

    /* In the middle of a word, left goes to its start, right to the next. */
    view_goto(&view, 0, 8);
    view_word_left(&view);
    AT(&view, 0, 6);
    view_goto(&view, 0, 8);
    view_word_right(&view);
    AT(&view, 0, 12);

    /* Several lines: the end of a line separates words. */
    LOAD(buffer, "ab cd\n  ef\n");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 0, 3);
    view_word_right(&view);
    AT(&view, 1, 2);
    view_word_right(&view);
    AT(&view, 1, 4);
    view_word_left(&view);
    AT(&view, 1, 2);
    view_word_left(&view);
    AT(&view, 0, 3);
    view_word_left(&view);
    AT(&view, 0, 0);

    /* Digits and underscores belong to words. */
    LOAD(buffer, "foo_bar9 baz");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 0, 9);

    /* UTF-8 letters are word characters, arrows and invalid bytes are not. */
    LOAD(buffer, "caf\xc3\xa9 \xe2\x86\x92 x");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 0, 7);
    LOAD(buffer, "ab\xff" "cd");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 0, 3);
    LOAD(buffer, "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82 mir");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 0, 7);

    /* A tab separates words and takes its columns. */
    LOAD(buffer, "a\tb");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 0, 8);
    view_word_left(&view);
    AT(&view, 0, 0);

    /* From virtual space, right goes on to the next line, left to the word
     * before the end. */
    LOAD(buffer, "ab cd\nef");
    view_init(&view, buffer, 78, 22);
    view_goto(&view, 0, 40);
    view_word_right(&view);
    AT(&view, 1, 0);
    view_goto(&view, 0, 40);
    view_word_left(&view);
    AT(&view, 0, 3);

    /* An empty buffer and a buffer of one empty line. */
    LOAD(buffer, "");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    view_word_left(&view);
    AT(&view, 0, 0);
    LOAD(buffer, "\n\n");
    view_init(&view, buffer, 78, 22);
    view_word_right(&view);
    AT(&view, 1, 0);
    view_word_left(&view);
    AT(&view, 0, 0);
    buffer_free(buffer);
}


static void
test_jumps(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;
    size_t i;
    char text[1200];
    size_t used = 0;

    for (i = 0; i < 100; i++) {
        used += conv_size(snprintf(text + used, sizeof text - used,
                                  "row %zu\n", i));
    }
    CHECK(buffer_load_bytes(buffer, text, used) == 0);
    view_init(&view, buffer, 78, 20);

    /* Going to a line in the window does not scroll; a far line is centred. */
    view_goto_line(&view, 10);
    AT(&view, 10, 0);
    CHECK(view.top == 0);
    view_goto_line(&view, 50);
    AT(&view, 50, 0);
    CHECK(view.top == 40);
    view_goto_line(&view, 5);
    CHECK(view.top == 0);
    CHECK(view.line == 5);

    /* A line past the last goes to the last (decision of lmsb, not the odd
     * result of the probe). */
    view_goto_line(&view, 999);
    AT(&view, 100, 0);
    CHECK(view.line >= view.top && view.line < view.top + 20);

    /* The column stays, and view_goto sets it. */
    view_goto(&view, 3, 7);
    AT(&view, 3, 7);
    view_goto_line(&view, 8);
    AT(&view, 8, 7);
    view_down(&view);
    AT(&view, 9, 7);

    view_end_of_buffer(&view);
    AT(&view, 99, 6);
    view_top_of_buffer(&view);
    AT(&view, 0, 0);
    CHECK(view.top == 0);

    /* Scrolling moves the window; the cursor stays unless it must move. */
    view_goto(&view, 5, 2);
    view_scroll_down(&view, 3);
    CHECK(view.top == 3);
    AT(&view, 5, 2);
    view_scroll_down(&view, 10);
    CHECK(view.top == 13);
    AT(&view, 13, 2);
    view_scroll_up(&view, 100);
    CHECK(view.top == 0);
    AT(&view, 13, 2);
    view_scroll_up(&view, 1);
    view_scroll_down(&view, 1000);
    CHECK(view.top == 100);
    AT(&view, 100, 2);
    buffer_free(buffer);
}


static void
test_visible(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;

    LOAD(buffer, "0123456789abcdefghijklmnopqrstuvwxyz\n");
    view_init(&view, buffer, 10, 3);

    /* Horizontal scrolling follows the cursor. */
    view_goto(&view, 0, 15);
    CHECK(view.left == 6);
    view_goto(&view, 0, 3);
    CHECK(view.left == 3);
    view_goto(&view, 0, 9);
    CHECK(view.left == 3);
    view_home(&view);
    CHECK(view.left == 0);
    view_end(&view);
    CHECK(view.column == 36 && view.left == 27);

    /* A new size keeps the cursor in view. */
    view_set_size(&view, 5, 3);
    CHECK(view.column >= view.left && view.column < view.left + 5);
    view_set_size(&view, 100, 3);
    CHECK(view.left == 0 || view.column < view.left + 100);

    /* After the buffer changed behind the view, validate puts it right. */
    view_goto(&view, 1, 0);
    LOAD(buffer, "x");
    view_validate(&view);
    AT(&view, 0, 0);
    buffer_free(buffer);
}


static int
buffer_is(struct buffer *buffer, const char *bytes, size_t length)
{
    size_t got_length = 0;
    char *got = buffer_to_bytes(buffer, &got_length);
    int same = got != NULL && got_length == length &&
        memcmp(got, bytes, length) == 0;

    free(got);

    return same;
}


#define TEXT_IS(buffer, literal) \
    CHECK(buffer_is((buffer), (literal), sizeof (literal) - 1))


static void
test_editing(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;

    view_init(&view, buffer, 40, 10);

    /* Typing in an empty buffer. */
    CHECK(view_insert(&view, "h", 1) == 0);
    CHECK(view_insert(&view, "i", 1) == 0);
    AT(&view, 0, 2);
    TEXT_IS(buffer, "hi");
    CHECK(view_enter(&view) == 0);
    AT(&view, 1, 0);
    TEXT_IS(buffer, "hi\n");
    CHECK(view_insert(&view, "yo", 2) == 0);
    TEXT_IS(buffer, "hi\nyo");
    AT(&view, 1, 2);

    /* Backspace: in the text, at the first column, and in virtual space. */
    CHECK(view_backspace(&view) == 0);
    TEXT_IS(buffer, "hi\ny");
    AT(&view, 1, 1);
    CHECK(view_backspace(&view) == 0);
    CHECK(view_backspace(&view) == 0);
    TEXT_IS(buffer, "hi");
    AT(&view, 0, 2);
    CHECK(view_backspace(&view) == 0);
    CHECK(view_backspace(&view) == 0);
    CHECK(view_backspace(&view) == 0);
    TEXT_IS(buffer, "");
    AT(&view, 0, 0);
    LOAD(buffer, "ab\n");
    view_init(&view, buffer, 40, 10);
    view_goto(&view, 0, 9);
    CHECK(view_backspace(&view) == 0);
    AT(&view, 0, 8);
    TEXT_IS(buffer, "ab\n");

    /* Backspace and delete take a tab whole, and the cursor goes to its
     * start. */
    LOAD(buffer, "a\tb\n");
    view_init(&view, buffer, 40, 10);
    view_goto(&view, 0, 8);
    CHECK(view_backspace(&view) == 0);
    TEXT_IS(buffer, "ab\n");
    AT(&view, 0, 1);
    LOAD(buffer, "a\tb\n");
    view_goto(&view, 0, 4);
    CHECK(view_delete(&view) == 0);
    TEXT_IS(buffer, "ab\n");
    AT(&view, 0, 1);

    /* Delete: in the text, at the end (joins), in virtual space (nothing). */
    LOAD(buffer, "ab\ncd\n");
    view_init(&view, buffer, 40, 10);
    CHECK(view_delete(&view) == 0);
    TEXT_IS(buffer, "b\ncd\n");
    view_end(&view);
    CHECK(view_delete(&view) == 0);
    TEXT_IS(buffer, "bcd\n");
    AT(&view, 0, 1);
    view_goto(&view, 0, 9);
    CHECK(view_delete(&view) == 0);
    TEXT_IS(buffer, "bcd\n");

    /* Delete at the end of the last line does nothing and is not an error
     * (C118). */
    LOAD(buffer, "ab\ncd");
    view_init(&view, buffer, 40, 10);
    view_goto(&view, 1, 2);
    view_end(&view);
    CHECK(view_delete(&view) == 0);
    TEXT_IS(buffer, "ab\ncd");
    AT(&view, 1, 2);

    /* Typing in virtual space pads the line. */
    LOAD(buffer, "ab\n");
    view_init(&view, buffer, 40, 10);
    view_goto(&view, 0, 12);
    CHECK(view_insert(&view, "Z", 1) == 0);
    TEXT_IS(buffer, "ab\t    Z\n");
    AT(&view, 0, 13);

    /* The wanted column is the one after typing. */
    LOAD(buffer, "abcdef\nabcdef\n");
    view_init(&view, buffer, 40, 10);
    CHECK(view_insert(&view, "XY", 2) == 0);
    view_down(&view);
    AT(&view, 1, 2);

    /* Enter in virtual space breaks at the end; Enter on the line after the
     * last makes a line and moves on. */
    LOAD(buffer, "ab\n");
    view_init(&view, buffer, 40, 10);
    view_goto(&view, 0, 6);
    CHECK(view_enter(&view) == 0);
    TEXT_IS(buffer, "ab\n\n");
    AT(&view, 1, 0);
    view_goto(&view, 2, 0);
    CHECK(view_enter(&view) == 0);
    TEXT_IS(buffer, "ab\n\n\n");
    AT(&view, 3, 0);

    /* Text with a line end moves the cursor to the end of what was typed. */
    LOAD(buffer, "ab\n");
    view_init(&view, buffer, 40, 10);
    view_goto(&view, 0, 1);
    CHECK(view_insert(&view, "X\nYY", 4) == 0);
    TEXT_IS(buffer, "aX\nYYb\n");
    AT(&view, 1, 2);

    /* Editing breaks a row of Home and End. */
    LOAD(buffer, "abc\ndef\n");
    view_init(&view, buffer, 40, 10);
    view_end(&view);
    CHECK(view_insert(&view, "x", 1) == 0);
    view_end(&view);
    AT(&view, 0, 4);
    buffer_free(buffer);
}


int
main(void)
{
    test_left_right();
    test_wide_and_combining();
    test_up_down();
    test_home_end();
    test_pages();
    test_words();
    test_jumps();
    test_visible();
    test_editing();

    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
