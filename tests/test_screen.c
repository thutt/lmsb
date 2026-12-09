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
 * Unit test of the screen of cells.
  */

#include "colors.h"
#include "check.h"
#include "screen.h"

/* A wide character takes two cells and a combining mark none. */
static void
test_wide(struct screen *screen)
{
    /* U+4E16, then a with two acute accents and one more, then b. */
    CHECK(screen_text(screen, 0, 2,
                      "\xe4\xb8\x96" "a\xcc\x81\xcc\x82\xcc\x83" "b",
                      ROLE_TEXT) == 4);
    CHECK(screen_cell(screen, 0, 2)->ch == 0x4e16);
    CHECK(screen_cell(screen, 1, 2)->ch == (0x4e16 | SCREEN_TAIL));
    CHECK(screen_cell(screen, 2, 2)->ch == 'a');
    CHECK(screen_cell(screen, 2, 2)->mark[0] == 0x301);
    CHECK(screen_cell(screen, 2, 2)->mark[1] == 0x302);
    CHECK(screen_cell(screen, 3, 2)->ch == 'b');
    CHECK(screen_cell(screen, 3, 2)->mark[0] == 0);

    /* A mark on a wide character is on both of its cells. */
    screen_add_mark(screen, 0, 2, 0x301);
    CHECK(screen_cell(screen, 0, 2)->mark[0] == 0x301);
    CHECK(screen_cell(screen, 1, 2)->mark[0] == 0x301);

    /* Writing a cell takes its marks away. */
    screen_put(screen, 2, 2, 'q', ROLE_TEXT);
    CHECK(screen_cell(screen, 2, 2)->mark[0] == 0);

    /* A half whose other half was covered is blanked. */
    screen_put(screen, 1, 2, 'x', ROLE_TEXT);
    screen_repair_wide(screen);
    CHECK(screen_cell(screen, 0, 2)->ch == ' ');
    CHECK(screen_cell(screen, 0, 2)->mark[0] == 0);
    CHECK(screen_cell(screen, 1, 2)->ch == 'x');
    CHECK(screen_text(screen, 0, 2, "\xe4\xb8\x96", ROLE_TEXT) == 2);
    screen_put(screen, 0, 2, 'y', ROLE_TEXT);
    screen_repair_wide(screen);
    CHECK(screen_cell(screen, 1, 2)->ch == ' ');

    /* A wide character which does not fit in the last cell is left out. */
    CHECK(screen_text(screen, 8, 2, "z\xe4\xb8\x96", ROLE_TEXT) == 1);
    CHECK(screen_cell(screen, 9, 2)->ch == ' ');
}


/* The list of the controls of a screen (worklist C94). */
static void
test_controls(void)
{
    struct screen *screen = screen_new(10, 4);
    struct screen_control control;
    int i;

    CHECK(screen != NULL);
    CHECK(screen->control_count == 0);
    control.kind = SCREEN_CTL_BUTTON;
    control.column = 1;
    control.row = 2;
    control.width = 6;
    control.height = 1;
    control.flags = SCREEN_CTL_DEFAULT | SCREEN_CTL_FOCUS;
    control.start = 0;
    control.length = 0;
    CHECK(screen_control_add(screen, &control) == 0);
    CHECK(screen->control_count == 1);
    CHECK(screen->controls[0].column == 1 && screen->controls[0].row == 2);
    CHECK(screen->controls[0].flags ==
          (SCREEN_CTL_DEFAULT | SCREEN_CTL_FOCUS));

    /* The list grows (many more than it starts with) and keeps the order. */
    for (i = 0; i < 100; i++) {
        control.column = i;
        CHECK(screen_control_add(screen, &control) == 0);
    }
    CHECK(screen->control_count == 101);
    CHECK(screen->controls[0].column == 1 &&
          screen->controls[100].column == 99);

    /* Clearing forgets them all and keeps the room. */
    screen_controls_clear(screen);
    CHECK(screen->control_count == 0);
    CHECK(screen_control_add(screen, &control) == 0);
    CHECK(screen->control_count == 1);

    /* A resize does not touch the list. */
    CHECK(screen_resize(screen, 20, 8) == 0);
    CHECK(screen->control_count == 1);
    screen_free(screen);
}


int
main(void)
{
    struct screen *screen = screen_new(10, 4);
    const struct cell *cell;

    CHECK(screen != NULL);
    CHECK(screen->columns == 10);
    CHECK(screen->rows == 4);
    CHECK(screen_cell(screen, 0, 0) != NULL);
    CHECK(screen_cell(screen, 9, 3) != NULL);
    CHECK(screen_cell(screen, 10, 0) == NULL);
    CHECK(screen_cell(screen, 0, 4) == NULL);
    CHECK(screen_cell(screen, -1, 0) == NULL);
    CHECK(screen_cell(screen, 0, 0)->ch == ' ');

    /* Plain and UTF-8 text. */
    CHECK(screen_text(screen, 0, 0, "ab", ROLE_TITLE) == 2);
    CHECK(screen_cell(screen, 1, 0)->ch == 'b');
    CHECK(screen_cell(screen, 1, 0)->role == ROLE_TITLE);
    CHECK(screen_text(screen, 0, 1, "\xc3\xa9\xe2\x95\x94\xf0\x9f\x98\x80",
                      ROLE_TEXT) == 4);
    CHECK(screen_cell(screen, 0, 1)->ch == 0xe9);
    CHECK(screen_cell(screen, 1, 1)->ch == 0x2554);
    CHECK(screen_cell(screen, 2, 1)->ch == 0x1f600);
    CHECK(screen_cell(screen, 3, 1)->ch == (0x1f600 | SCREEN_TAIL));
    test_wide(screen);

    /* A byte which is not UTF-8 becomes the replacement character. */
    CHECK(screen_text(screen, 0, 2, "\xff" "x", ROLE_TEXT) == 2);
    CHECK(screen_cell(screen, 0, 2)->ch == 0xfffd);
    CHECK(screen_cell(screen, 1, 2)->ch == 'x');

    /* Text which does not fit is cut off. */
    CHECK(screen_text(screen, 8, 3, "wxyz", ROLE_TEXT) == 2);

    /* A larger screen keeps what was there, and the new cells are blank. */
    CHECK(screen_resize(screen, 20, 8) == 0);
    CHECK(screen_cell(screen, 1, 0)->ch == 'b');
    CHECK(screen_cell(screen, 1, 1)->ch == 0x2554);
    CHECK(screen_cell(screen, 19, 7)->ch == ' ');

    /* A smaller screen keeps the part which is left. */
    CHECK(screen_resize(screen, 2, 1) == 0);
    cell = screen_cell(screen, 1, 0);
    CHECK(cell != NULL && cell->ch == 'b');
    CHECK(screen_resize(screen, 0, 5) != 0);
    CHECK(screen->columns == 2);

    screen_fill(screen, 0, 0, 2, 1, 'z', ROLE_CURSOR);
    CHECK(screen_cell(screen, 0, 0)->ch == 'z');

    screen_free(screen);
    test_controls();
    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
