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
 * Unit test of the pop-up menus: the text of a menu (every error with its
 * line number), menus of plain labels, the keys (cursor keys, Home, End, Page
 * Up, Page Down, Enter, Esc, hot keys, Right and Left for sub-menus), the
 * mouse (a click, a click outside, a click on a disabled entry, the wheel,
 * the movement), the drawing, the place of a menu and of its sub-menus, and
 * the menus which are run through a host.  No display is needed.
 */

#include "check.h"
#include "events.h"
#include "colors.h"
#include "menu.h"
#include "mouse.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int done_calls;
static int done_result;


static void
on_done(void *context, struct menu *menu)
{
    LMSB_UNUSED(context);
    done_calls++;
    done_result = menu_result(menu);
}


static void
key(struct layer_stack *stack, const char *name, const char *text)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "%s", name);
    snprintf(event.text, sizeof event.text, "%s", text);
    layer_stack_event(stack, &event);
}


static void
mouse(struct layer_stack *stack, enum layer_mouse_action action, int button,
      int column, int row)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_MOUSE;
    event.action = action;
    event.button = button;
    event.column = column;
    event.row = row;
    layer_stack_event(stack, &event);
}


static void
click(struct layer_stack *stack, int column, int row)
{
    mouse(stack, LAYER_PRESS, 1, column, row);
    mouse(stack, LAYER_RELEASE, 1, column, row);
}


/* A menu with a stack of its own, for the keys and the mouse. */
struct fixture {
    struct menu_def def;
    struct menu *menu;
    struct layer_stack stack;
};


static void
start(struct fixture *fx, const char *text, const char *title, int x, int y)
{
    char error[100];

    memset(fx, 0, sizeof *fx);
    layer_stack_init(&fx->stack);
    CHECK(menu_parse(text, &fx->def, error, sizeof error) == 0);
    fx->menu = menu_new(&fx->def, title, SCREEN_COLUMNS, SCREEN_ROWS, x, y);
    CHECK(fx->menu != NULL);
    CHECK(layer_stack_push(&fx->stack, menu_layer(fx->menu)) == 0);
    done_calls = 0;
    done_result = -1;
    menu_set_done(fx->menu, on_done, NULL);
}


static void
stop(struct fixture *fx)
{
    menu_free(fx->menu);
    menu_def_free(&fx->def);
}


static const char *const parse_errors[][2] = {
    { "", "line 1: the menu has no entries" },
    { "a\n\nb", "line 2: empty entry" },
    { "a\n   \nb", "line 2: empty entry" },
    { "a\n b", "line 2: indentation is not a multiple of two blanks" },
    { "  a", "line 1: the first entry must not be indented" },
    { "a\n    b", "line 2: indented by more than one level" },
    { "a\n  b\n      c", "line 3: indented by more than one level" },
    { "a\n-\n  b", "line 2: a separator has no sub-menu" },
    { "a\n~\nb", "line 2: the label is empty or too long" },
    { "a\nb\tc", "line 2: a tab is not allowed" },
    { "a\n0123456789012345678901234567890123456789012345678901234567890123\n",
      "line 2: the label is empty or too long" },
    { "a\n\t b", "line 2: a tab is not allowed" }
};


static void
test_parse_errors(void)
{
    struct menu_def def;
    char error[100];
    size_t i;
    char *big;
    size_t n;

    for (i = 0; i < sizeof parse_errors / sizeof parse_errors[0]; i++) {
        error[0] = '\0';
        CHECK(menu_parse(parse_errors[i][0], &def, error, sizeof error) != 0);
        CHECK_TEXT(error, parse_errors[i][1]);
        CHECK(def.items == NULL && def.count == 0);
    }

    /* Too many entries. */
    big = malloc(MENU_ITEMS_MAX * 4 + 100);
    CHECK(big != NULL);
    big[0] = '\0';
    for (n = 0; n < MENU_ITEMS_MAX; n++) {
        strcat(big, "e\n");
    }
    CHECK(menu_parse(big, &def, error, sizeof error) == 0);
    CHECK(def.count == MENU_ITEMS_MAX);
    menu_def_free(&def);
    strcat(big, "e\n");
    CHECK(menu_parse(big, &def, error, sizeof error) != 0);
    CHECK_TEXT(error, "line 257: too many entries");
    free(big);

    /* A label which is just short enough. */
    CHECK(menu_parse("012345678901234567890123456789012345678901234567890"
                     "123456789012\n", &def, error, sizeof error) == 0);
    CHECK(strlen(def.items[0].label) == MENU_LABEL - 1);
    menu_def_free(&def);
}


static void
test_parse(void)
{
    struct menu_def def;
    char error[100];

    CHECK(menu_parse("&Open\n"
                     "~&Save\n"
                     "-\n"
                     "Sa&ve as\n"
                     "More\n"
                     "  &One\n"
                     "  Two && three\n"
                     "    Deep\n"
                     "Last", &def, error, sizeof error) == 0);
    CHECK(def.count == 9);
    CHECK_TEXT(def.items[0].label, "Open");
    CHECK(def.items[0].hot == 'o' && def.items[0].hot_offset == 0);
    CHECK(def.items[0].disabled == 0 && def.items[0].separator == 0);
    CHECK(def.items[0].depth == 0 && def.items[0].line == 1);
    CHECK(def.items[0].has_children == 0);
    CHECK_TEXT(def.items[1].label, "Save");
    CHECK(def.items[1].disabled == 1 && def.items[1].hot == 's');
    CHECK(def.items[2].separator == 1 && def.items[2].line == 3);
    CHECK(def.items[2].hot == 0);
    CHECK_TEXT(def.items[3].label, "Save as");
    CHECK(def.items[3].hot == 'v' && def.items[3].hot_offset == 2);
    CHECK(def.items[4].has_children == 1 && def.items[4].depth == 0);
    CHECK_TEXT(def.items[5].label, "One");
    CHECK(def.items[5].depth == 1 && def.items[5].hot == 'o');
    CHECK_TEXT(def.items[6].label, "Two & three");
    CHECK(def.items[6].has_children == 1 && def.items[6].hot == 0);
    CHECK(def.items[7].depth == 2 && def.items[7].line == 8);
    CHECK(def.items[8].depth == 0 && def.items[8].line == 9);
    CHECK_TEXT(def.items[8].label, "Last");
    menu_def_free(&def);
    CHECK(def.items == NULL && def.count == 0);

    /* A trailing line break does not make an entry. */
    CHECK(menu_parse("a\nb\n", &def, error, sizeof error) == 0);
    CHECK(def.count == 2);
    menu_def_free(&def);

    /* Upper case hot keys are kept in lower case. */
    CHECK(menu_parse("&Alpha\n&\xc3\xa9t\xc3\xa9", &def, error,
                     sizeof error) == 0);
    CHECK(def.items[0].hot == 'a' && def.items[1].hot == 0xe9);
    menu_def_free(&def);
}


static void
test_from_strings(void)
{
    struct menu_def def;
    char first[] = "&plain";
    char second[] = "~also";
    char third[] = "0123456789012345678901234567890123456789012345678901"
                   "2345678901234567890";
    char *labels[] = { first, second, third };
    char **many;
    size_t i;

    CHECK(menu_def_from_strings(labels, 3, &def) == 0);
    CHECK(def.count == 3);
    CHECK_TEXT(def.items[0].label, "&plain");
    CHECK(def.items[0].hot == 0 && def.items[0].hot_offset == -1);
    CHECK_TEXT(def.items[1].label, "~also");
    CHECK(def.items[1].disabled == 0 && def.items[1].separator == 0);
    CHECK(strlen(def.items[2].label) == MENU_LABEL - 1);
    CHECK(def.items[0].line == 1 && def.items[2].line == 3);
    CHECK(def.items[0].has_children == 0 && def.items[0].depth == 0);
    menu_def_free(&def);

    CHECK(menu_def_from_strings(labels, 0, &def) != 0);
    CHECK(def.items == NULL && def.count == 0);

    /* More strings than entries are cut. */
    many = malloc(300 * sizeof *many);
    CHECK(many != NULL);
    for (i = 0; i < 300; i++) {
        many[i] = first;
    }
    CHECK(menu_def_from_strings(many, 300, &def) == 0);
    CHECK(def.count == MENU_ITEMS_MAX);
    CHECK(def.items[MENU_ITEMS_MAX - 1].line == MENU_ITEMS_MAX);
    menu_def_free(&def);
    free(many);

    /* A multibyte character is not cut in the middle. */
    {
        char text[100];
        char *one[1];

        memset(text, 'a', 61);
        text[61] = '\0';
        strcat(text, "\xc3\xa9\xc3\xa9");
        one[0] = text;
        CHECK(menu_def_from_strings(one, 1, &def) == 0);
        CHECK(strlen(def.items[0].label) == 63);
        CHECK((def.items[0].label[62] & 0xff) == 0xa9);
        menu_def_free(&def);
    }
}


static void
test_keys(void)
{
    struct fixture fx;

    /* The first entry which can be chosen is highlighted. */
    start(&fx, "~Zero\n-\nOne\nTwo\n~Three\nFour", "Menu", 5, 3);
    CHECK(menu_selected_line(fx.menu) == 3);
    key(&fx.stack, "Down", "");
    CHECK(menu_selected_line(fx.menu) == 4);
    key(&fx.stack, "Down", "");
    CHECK(menu_selected_line(fx.menu) == 6);
    key(&fx.stack, "Down", "");
    CHECK(menu_selected_line(fx.menu) == 3);
    key(&fx.stack, "Up", "");
    CHECK(menu_selected_line(fx.menu) == 6);
    key(&fx.stack, "Keypad-Up", "");
    CHECK(menu_selected_line(fx.menu) == 4);
    key(&fx.stack, "Keypad-Down", "");
    CHECK(menu_selected_line(fx.menu) == 6);
    key(&fx.stack, "Home", "");
    CHECK(menu_selected_line(fx.menu) == 3);
    key(&fx.stack, "End", "");
    CHECK(menu_selected_line(fx.menu) == 6);
    key(&fx.stack, "PgUp", "");
    CHECK(menu_selected_line(fx.menu) == 3);
    key(&fx.stack, "PgDn", "");
    CHECK(menu_selected_line(fx.menu) == 6);
    key(&fx.stack, "Left", "");
    CHECK(menu_done(fx.menu) == 0);
    key(&fx.stack, "Right", "");
    CHECK(menu_done(fx.menu) == 0);
    key(&fx.stack, "x", "x");
    CHECK(menu_done(fx.menu) == 0);
    key(&fx.stack, "Alt-o", "o");
    key(&fx.stack, "Home", "");
    key(&fx.stack, "Down", "");
    CHECK(menu_done(fx.menu) == 0 && done_calls == 0);
    key(&fx.stack, "Enter", "\r");
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 4);
    CHECK(done_calls == 1 && done_result == 4);
    CHECK(fx.stack.count == 0);
    key(&fx.stack, "Down", "");
    stop(&fx);

    /* Keypad-Enter chooses, Esc gives up. */
    start(&fx, "A\nB", "", 5, 3);
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Keypad-Enter", "\r");
    CHECK(menu_result(fx.menu) == 2 && done_calls == 1);
    stop(&fx);
    start(&fx, "A\nB", "", 5, 3);
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Esc", "\033");
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 0);
    CHECK(done_calls == 1 && done_result == 0 && fx.stack.count == 0);
    stop(&fx);

    /* A menu with nothing which can be chosen: the keys do nothing. */
    start(&fx, "~A\n-\n~B", "", 5, 3);
    CHECK(menu_selected_line(fx.menu) == 0);
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Up", "");
    key(&fx.stack, "End", "");
    key(&fx.stack, "PgDn", "");
    key(&fx.stack, "Enter", "\r");
    CHECK(menu_done(fx.menu) == 0 && menu_selected_line(fx.menu) == 0);
    key(&fx.stack, "Esc", "\033");
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 0);
    stop(&fx);
}


static void
test_hot_keys(void)
{
    struct fixture fx;

    start(&fx, "&Open\n~&Save\nSa&ve as\n&\xc3\xa9t\xc3\xa9\n-\nNo hot",
          "", 5, 3);
    key(&fx.stack, "o", "o");
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 1);
    stop(&fx);

    /* Upper case is the same key. */
    start(&fx, "&Open\n~&Save\nSa&ve as", "", 5, 3);
    key(&fx.stack, "O", "O");
    CHECK(menu_result(fx.menu) == 1);
    stop(&fx);

    /* A disabled entry does not answer its key. */
    start(&fx, "&Open\n~&Save\nSa&ve as", "", 5, 3);
    key(&fx.stack, "s", "s");
    CHECK(menu_done(fx.menu) == 0);
    key(&fx.stack, "v", "v");
    CHECK(menu_result(fx.menu) == 3);
    stop(&fx);

    /* A key with Alt or Ctrl is not a hot key. */
    start(&fx, "&Open\nSa&ve as", "", 5, 3);
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_KEY;
        snprintf(event.name, sizeof event.name, "Alt-o");
        snprintf(event.text, sizeof event.text, "o");
        event.mods = MOD_ALT;
        layer_stack_event(&fx.stack, &event);
        CHECK(menu_done(fx.menu) == 0);
        event.mods = MOD_CTRL;
        layer_stack_event(&fx.stack, &event);
        CHECK(menu_done(fx.menu) == 0);
        event.mods = 0;
        layer_stack_event(&fx.stack, &event);
        CHECK(menu_result(fx.menu) == 1);
    }
    stop(&fx);

    /* A hot key which is not ASCII. */
    start(&fx, "A\n&\xc3\xa9t\xc3\xa9", "", 5, 3);
    key(&fx.stack, "\xc3\x89", "\xc3\x89");
    CHECK(menu_done(fx.menu) == 0);
    key(&fx.stack, "\xc3\xa9", "\xc3\xa9");
    CHECK(menu_result(fx.menu) == 2);
    stop(&fx);

    /* The first of two entries with the same key answers. */
    start(&fx, "&Same\n&Sail", "", 5, 3);
    key(&fx.stack, "s", "s");
    CHECK(menu_result(fx.menu) == 1);
    stop(&fx);

    /* A key without text is no hot key. */
    start(&fx, "&Same", "", 5, 3);
    key(&fx.stack, "F5", "");
    CHECK(menu_done(fx.menu) == 0);
    stop(&fx);
}


static void
test_submenus(void)
{
    struct fixture fx;
    const char *text = "&File\n"
                       "&Edit\n"
                       "  &Copy\n"
                       "  Cut\n"
                       "  More\n"
                       "    Deep one\n"
                       "    Deep two\n"
                       "  &Paste\n"
                       "Quit";

    start(&fx, text, "Top", 5, 3);
    key(&fx.stack, "Down", "");
    CHECK(menu_selected_line(fx.menu) == 2);
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 2);
    CHECK(menu_done(fx.menu) == 0);

    /* Left closes the sub-menu only. */
    key(&fx.stack, "Left", "");
    CHECK(fx.stack.count == 1 && menu_done(fx.menu) == 0);
    CHECK(done_calls == 0);

    /* Esc in a sub-menu closes it only; Esc again closes the menu. */
    key(&fx.stack, "Enter", "\r");
    CHECK(fx.stack.count == 2);
    key(&fx.stack, "Esc", "");
    CHECK(fx.stack.count == 1 && menu_done(fx.menu) == 0);
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 2);

    /* A choice in the sub-menu ends all the menus. */
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Enter", "\r");
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 4);
    CHECK(fx.stack.count == 0);
    CHECK(done_calls == 1 && done_result == 4);
    stop(&fx);

    /* A second level, the hot key of the level, and Left in the first
     * menu which does nothing. */
    start(&fx, text, "Top", 5, 3);
    key(&fx.stack, "e", "e");
    CHECK(fx.stack.count == 2 && menu_done(fx.menu) == 0);
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Down", "");
    CHECK(menu_selected_line(fx.menu) == 2);
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 3);
    key(&fx.stack, "f", "f");
    CHECK(fx.stack.count == 3);
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 3);
    key(&fx.stack, "Keypad-Enter", "");
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 7);
    CHECK(fx.stack.count == 0);
    stop(&fx);

    /* The hot key of the sub-menu, and Esc from a deep level which closes
     * the deepest menu only. */
    start(&fx, text, "Top", 5, 3);
    key(&fx.stack, "e", "e");
    key(&fx.stack, "p", "p");
    CHECK(menu_result(fx.menu) == 8 && fx.stack.count == 0);
    stop(&fx);
    start(&fx, text, "Top", 5, 3);
    key(&fx.stack, "e", "e");
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Down", "");
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 3);
    key(&fx.stack, "Esc", "");
    CHECK(fx.stack.count == 2 && menu_done(fx.menu) == 0);
    key(&fx.stack, "Esc", "");
    CHECK(fx.stack.count == 1);
    key(&fx.stack, "Esc", "");
    CHECK(menu_done(fx.menu) == 1 && fx.stack.count == 0);
    CHECK(done_calls == 1);
    stop(&fx);

    /* Cancelling the whole menu from a sub-menu by closing the window. */
    start(&fx, text, "Top", 5, 3);
    key(&fx.stack, "e", "e");
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_CLOSE;
        layer_stack_event(&fx.stack, &event);
    }
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 0);
    CHECK(fx.stack.count == 0 && done_calls == 1);
    stop(&fx);

    /* A disabled entry with a sub-menu does not open. */
    start(&fx, "~Off\n  Inner\nOn", "", 5, 3);
    key(&fx.stack, "Home", "");
    CHECK(menu_selected_line(fx.menu) == 3);
    key(&fx.stack, "Up", "");
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 1);
    stop(&fx);
}


/* Where the entry of a menu is on the screen. */
static int
entry_row(const struct menu *menu, int position)
{
    return menu_layer(menu)->y + 1 + position;
}


static void
test_mouse(void)
{
    struct fixture fx;
    const struct layer *layer;
    int x;

    start(&fx, "One\n~Two\n-\nThree\nFour", "Pick", 10, 4);
    layer = menu_layer(fx.menu);
    x = layer->x + 3;
    CHECK(layer->x == 10 && layer->y == 4);

    /* Moving over an entry highlights it; a disabled entry and a separator
     * are skipped. */
    mouse(&fx.stack, LAYER_MOVE, 0, x, entry_row(fx.menu, 3));
    CHECK(menu_selected_line(fx.menu) == 4);
    mouse(&fx.stack, LAYER_MOVE, 0, x, entry_row(fx.menu, 1));
    CHECK(menu_selected_line(fx.menu) == 4);
    mouse(&fx.stack, LAYER_MOVE, 0, x, entry_row(fx.menu, 2));
    CHECK(menu_selected_line(fx.menu) == 4);
    mouse(&fx.stack, LAYER_MOVE, 0, x, entry_row(fx.menu, 0));
    CHECK(menu_selected_line(fx.menu) == 1);
    mouse(&fx.stack, LAYER_MOVE, 0, 0, 0);
    CHECK(menu_selected_line(fx.menu) == 1);
    CHECK(menu_done(fx.menu) == 0);

    /* A click on a disabled entry, a separator or the border does nothing. */
    click(&fx.stack, x, entry_row(fx.menu, 1));
    click(&fx.stack, x, entry_row(fx.menu, 2));
    click(&fx.stack, layer->x, entry_row(fx.menu, 0));
    click(&fx.stack, layer->x + layer->surface->columns - 1,
          entry_row(fx.menu, 0));
    click(&fx.stack, x, layer->y);
    click(&fx.stack, x, layer->y + layer->surface->rows - 1);
    CHECK(menu_done(fx.menu) == 0);

    /* The right button and the middle button inside do nothing. */
    mouse(&fx.stack, LAYER_PRESS, 3, x, entry_row(fx.menu, 0));
    mouse(&fx.stack, LAYER_PRESS, 2, x, entry_row(fx.menu, 0));
    CHECK(menu_done(fx.menu) == 0);

    /* The release alone does not choose. */
    mouse(&fx.stack, LAYER_RELEASE, 1, x, entry_row(fx.menu, 3));
    CHECK(menu_done(fx.menu) == 0);

    /* A click chooses. */
    click(&fx.stack, x, entry_row(fx.menu, 4));
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 5);
    CHECK(done_calls == 1 && fx.stack.count == 0);
    stop(&fx);

    /* A click outside closes the menu. */
    start(&fx, "One\nTwo", "", 10, 4);
    click(&fx.stack, 2, 2);
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 0);
    CHECK(done_calls == 1 && done_result == 0);
    stop(&fx);

    /* The right button outside closes it too. */
    start(&fx, "One\nTwo", "", 10, 4);
    mouse(&fx.stack, LAYER_PRESS, 3, 70, 20);
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 0);
    stop(&fx);
}


static void
test_mouse_submenus(void)
{
    struct fixture fx;
    const struct layer *parent;
    const struct layer *child;

    start(&fx, "First\nSecond\n  Inner one\n  Inner two\nThird", "", 10, 4);
    parent = menu_layer(fx.menu);

    /* A click on an entry with a sub-menu opens it. */
    click(&fx.stack, parent->x + 3, entry_row(fx.menu, 1));
    CHECK(fx.stack.count == 2 && menu_done(fx.menu) == 0);
    child = layer_stack_top(&fx.stack);
    CHECK(child != parent);
    CHECK(child->x == parent->x + parent->surface->columns - 1);
    CHECK(child->y == entry_row(fx.menu, 1) - 1);

    /* A click on the other entry of the parent closes the sub-menu and
     * works on the parent. */
    click(&fx.stack, parent->x + 3, entry_row(fx.menu, 2));
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 5);
    CHECK(fx.stack.count == 0);
    stop(&fx);

    /* The same click on an entry of the sub-menu chooses it. */
    start(&fx, "First\nSecond\n  Inner one\n  Inner two\nThird", "", 10, 4);
    parent = menu_layer(fx.menu);
    click(&fx.stack, parent->x + 3, entry_row(fx.menu, 1));
    child = layer_stack_top(&fx.stack);
    click(&fx.stack, child->x + 3, child->y + 2);
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 4);
    CHECK(done_calls == 1 && done_result == 4);
    stop(&fx);

    /* A click on the parent which opens another sub-menu. */
    start(&fx, "A\n  A1\nB\n  B1", "", 10, 4);
    parent = menu_layer(fx.menu);
    click(&fx.stack, parent->x + 2, entry_row(fx.menu, 0));
    CHECK(fx.stack.count == 2);
    click(&fx.stack, parent->x + 2, entry_row(fx.menu, 1));
    CHECK(fx.stack.count == 2 && menu_done(fx.menu) == 0);
    child = layer_stack_top(&fx.stack);
    click(&fx.stack, child->x + 2, child->y + 1);
    CHECK(menu_result(fx.menu) == 4);
    stop(&fx);

    /* A click outside both menus closes both. */
    start(&fx, "A\n  A1\nB", "", 10, 4);
    parent = menu_layer(fx.menu);
    click(&fx.stack, parent->x + 2, entry_row(fx.menu, 0));
    CHECK(fx.stack.count == 2);
    click(&fx.stack, 1, 1);
    CHECK(menu_done(fx.menu) == 1 && menu_result(fx.menu) == 0);
    CHECK(fx.stack.count == 0 && done_calls == 1);
    stop(&fx);

    /* A sub-menu which does not fit on the right opens on the left. */
    start(&fx, "A\n  A1 is a long entry\nB", "", 75, 4);
    parent = menu_layer(fx.menu);
    key(&fx.stack, "Right", "");
    CHECK(fx.stack.count == 2);
    child = layer_stack_top(&fx.stack);
    CHECK(child->x + child->surface->columns <= SCREEN_COLUMNS);
    CHECK(child->x < parent->x);
    CHECK(child->x == parent->x - child->surface->columns + 1);
    stop(&fx);
}


static void
test_scroll(void)
{
    struct fixture fx;
    char text[200];
    struct menu_def def;
    struct menu *menu;
    struct layer_stack stack;
    const struct layer *layer;
    int i;
    int x;

    /* Twelve entries on a screen of eight rows: six are shown. */
    text[0] = '\0';
    for (i = 1; i <= 12; i++) {
        char entry[20];

        snprintf(entry, sizeof entry, "Entry %d\n", i);
        strcat(text, entry);
    }
    {
        char error[100];

        CHECK(menu_parse(text, &def, error, sizeof error) == 0);
    }
    layer_stack_init(&stack);
    menu = menu_new(&def, "", 40, 8, 5, 0);
    CHECK(menu != NULL);
    layer_stack_push(&stack, menu_layer(menu));
    layer = menu_layer(menu);
    x = layer->x + 3;
    CHECK(layer->surface->rows == 8);
    CHECK(menu_selected_line(menu) == 1);

    {
        char row[20];

        screen_row_text(layer->surface, 1, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 1");
        screen_row_text(layer->surface, 6, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 6");
    }
    CHECK(screen_cell(layer->surface, layer->surface->columns - 1, 6)->ch ==
          'v');
    CHECK(screen_cell(layer->surface, layer->surface->columns - 1, 1)->ch !=
          '^');

    /* The wheel scrolls without moving what is shown at the top. */
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    {
        char row[20];

        screen_row_text(layer->surface, 1, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 2");
    }
    CHECK(screen_cell(layer->surface, layer->surface->columns - 1, 1)->ch ==
          '^');
    CHECK(menu_selected_line(menu) == 2);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    {
        char row[20];

        /* The last entry is at the bottom and the end does not go on. */
        screen_row_text(layer->surface, 6, 2, 8, row, sizeof row);
        CHECK_TEXT(row, "Entry 12");
        screen_row_text(layer->surface, 1, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 7");
    }
    CHECK(screen_cell(layer->surface, layer->surface->columns - 1, 6)->ch !=
          'v');
    CHECK(menu_selected_line(menu) == 7);
    mouse(&stack, LAYER_RELEASE, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    {
        char row[20];

        screen_row_text(layer->surface, 1, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 6");
    }
    CHECK(menu_selected_line(menu) == 7);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    mouse(&stack, LAYER_PRESS, 4, x, 3);
    CHECK(menu_selected_line(menu) == 6);

    /* After a scroll a click is on the entry which is shown. */
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    mouse(&stack, LAYER_PRESS, 5, x, 3);
    click(&stack, x, 2);
    CHECK(menu_done(menu) == 1 && menu_result(menu) == 4);
    menu_free(menu);

    /* The keys scroll too: Down at the last shown entry moves the view. */
    menu = menu_new(&def, "", 40, 8, 5, 0);
    layer_stack_init(&stack);
    layer_stack_push(&stack, menu_layer(menu));
    layer = menu_layer(menu);
    for (i = 0; i < 6; i++) {
        key(&stack, "Down", "");
    }
    CHECK(menu_selected_line(menu) == 7);
    {
        char row[20];

        screen_row_text(layer->surface, 6, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 7");
    }
    key(&stack, "Up", "");
    key(&stack, "Up", "");
    key(&stack, "Up", "");
    key(&stack, "Up", "");
    key(&stack, "Up", "");
    key(&stack, "Up", "");
    key(&stack, "Up", "");
    CHECK(menu_selected_line(menu) == 12);
    {
        char row[20];

        screen_row_text(layer->surface, 6, 2, 8, row, sizeof row);
        CHECK_TEXT(row, "Entry 12");
    }
    key(&stack, "Home", "");
    CHECK(menu_selected_line(menu) == 1);
    {
        char row[20];

        screen_row_text(layer->surface, 1, 2, 7, row, sizeof row);
        CHECK_TEXT(row, "Entry 1");
    }
    key(&stack, "PgDn", "");
    CHECK(menu_selected_line(menu) == 7);
    key(&stack, "PgDn", "");
    CHECK(menu_selected_line(menu) == 12);
    key(&stack, "PgUp", "");
    CHECK(menu_selected_line(menu) == 6);
    key(&stack, "End", "");
    CHECK(menu_selected_line(menu) == 12);
    menu_free(menu);
    menu_def_free(&def);
    LMSB_UNUSED(fx);
}


/* The wheel does not scroll a menu while mouse::enable is false (C155). */
static void
test_wheel_off(void)
{
    struct menu_def def;
    struct layer_stack stack;
    struct menu *menu;
    const struct layer *layer;
    char text[200] = "";
    char error[100];
    int i;

    for (i = 1; i <= 12; i++) {
        char entry[20];

        snprintf(entry, sizeof entry, "Entry %d\n", i);
        strcat(text, entry);
    }
    CHECK(menu_parse(text, &def, error, sizeof error) == 0);
    layer_stack_init(&stack);
    menu = menu_new(&def, "", 40, 8, 5, 0);
    CHECK(menu != NULL);
    layer_stack_push(&stack, menu_layer(menu));
    layer = menu_layer(menu);
    mouse_set_wheel_enabled(0);
    mouse(&stack, LAYER_PRESS, 5, layer->x + 3, 3);
    mouse(&stack, LAYER_PRESS, 5, layer->x + 3, 3);
    CHECK(menu_selected_line(menu) == 1);
    mouse_set_wheel_enabled(1);
    mouse(&stack, LAYER_PRESS, 5, layer->x + 3, 3);
    CHECK(menu_selected_line(menu) == 2);
    menu_free(menu);
    menu_def_free(&def);
}


/* The chosen entry is seen even when the scheme gives it the background of
 * the menu (worklist C47): it is drawn with the colors of the others turned
 * round. */
/* Whether the foreground (the background) of the cell is that of the role. */
static int
fg_is(const struct cell *cell, unsigned int role)
{
    return colors_active()->role_fg[cell->role] ==
        colors_active()->role_fg[role];
}


static int
bg_is(const struct cell *cell, unsigned int role)
{
    return colors_active()->role_bg[cell->role] ==
        colors_active()->role_bg[role];
}


static void
test_highlight(void)
{
    struct fixture fx;
    struct color_scheme scheme;
    const struct screen *surface;
    const struct cell *chosen;
    const struct cell *plain;

    colors_default(&scheme);
    colors_activate(&scheme);
    scheme.role_bg[LAYER_SELECT] = scheme.role_bg[LAYER_MENU];
    start(&fx, "Open\nSave", "Title", 6, 2);
    surface = menu_layer(fx.menu)->surface;
    chosen = screen_cell(surface, 3, 1);
    plain = screen_cell(surface, 3, 2);
    /* The selection has the background of the menu: the item which is
     * chosen is drawn with the role of the others turned round. */
    CHECK(scheme.role_bg[chosen->role] == scheme.role_fg[LAYER_MENU]);
    CHECK(scheme.role_fg[chosen->role] == scheme.role_bg[LAYER_MENU]);
    CHECK(plain->role == LAYER_MENU);
    stop(&fx);
    colors_activate(NULL);
}


static void
test_drawing(void)
{
    struct fixture fx;
    const struct screen *surface;
    const struct cell *cell;
    char row[40];

    start(&fx, "&Open\n~Save\n-\nMore\n  Inner", "Title", 6, 2);
    surface = menu_layer(fx.menu)->surface;

    /* The width is the title (it is longer than the labels and the marker)
     * with a rule on each side and the border. */
    CHECK(surface->columns == 5 + 4 + 2);
    CHECK(surface->rows == 4 + 2);
    CHECK(menu_layer(fx.menu)->x == 6 && menu_layer(fx.menu)->y == 2);

    cell = screen_cell(surface, 0, 0);
    CHECK(cell->ch == 0x250c);
    cell = screen_cell(surface, surface->columns - 1, 0);
    CHECK(cell->ch == 0x2510);
    cell = screen_cell(surface, 0, surface->rows - 1);
    CHECK(cell->ch == 0x2514);
    cell = screen_cell(surface, surface->columns - 1, surface->rows - 1);
    CHECK(cell->ch == 0x2518);
    cell = screen_cell(surface, 0, 2);
    CHECK(cell->ch == 0x2502);
    cell = screen_cell(surface, 3, 0);
    CHECK(cell->ch == 0x2500 || cell->ch == ' ' || cell->ch == 'T');
    screen_row_text(surface, 0, 0, surface->columns, row, sizeof row);
    CHECK(strstr(row, " Title ") != NULL);

    /* The first entry is highlighted, with its hot key in colour. */
    screen_row_text(surface, 1, 1, surface->columns - 2, row, sizeof row);
    CHECK(strncmp(row, " Open", 5) == 0);
    cell = screen_cell(surface, 1, 1);
    CHECK(cell->role == LAYER_SELECT);
    cell = screen_cell(surface, surface->columns - 2, 1);
    CHECK(cell->role == LAYER_SELECT);
    cell = screen_cell(surface, 2, 1);
    CHECK(cell->ch == 'O' && fg_is(cell, LAYER_HOT) != 0 &&
          bg_is(cell, LAYER_SELECT) != 0);
    CHECK((cell->attr & CELL_BOLD) != 0);
    cell = screen_cell(surface, 3, 1);
    CHECK(cell->ch == 'p' && cell->role == LAYER_SELECT);

    /* A disabled entry has its colour, a separator is a line. */
    cell = screen_cell(surface, 2, 2);
    CHECK(cell->ch == 'S' && fg_is(cell, LAYER_DISABLED) != 0);
    CHECK(bg_is(cell, LAYER_MENU) != 0);
    cell = screen_cell(surface, 0, 3);
    CHECK(cell->ch == 0x251c);
    cell = screen_cell(surface, 4, 3);
    CHECK(cell->ch == 0x2500);
    cell = screen_cell(surface, surface->columns - 1, 3);
    CHECK(cell->ch == 0x2524);

    /* An entry with a sub-menu has the marker. */
    cell = screen_cell(surface, surface->columns - 3, 4);
    CHECK(cell->ch == '>');
    cell = screen_cell(surface, surface->columns - 3, 1);
    CHECK(cell->ch == ' ');

    /* The highlight follows the keys. */
    key(&fx.stack, "Down", "");
    cell = screen_cell(surface, 2, 4);
    CHECK(cell->ch == 'M' && cell->role == LAYER_SELECT);
    cell = screen_cell(surface, 2, 1);
    CHECK(bg_is(cell, LAYER_MENU) != 0);
    stop(&fx);

    /* A long title makes the menu wider than its entries. */
    start(&fx, "a\nb", "A rather long title", 6, 2);
    surface = menu_layer(fx.menu)->surface;
    CHECK(surface->columns == 19 + 4 + 2);
    screen_row_text(surface, 0, 0, surface->columns, row, sizeof row);
    CHECK(strstr(row, " A rather long title ") != NULL);
    stop(&fx);

    /* Labels with several bytes take one cell for each character. */
    start(&fx, "\xc3\xa9t\xc3\xa9\nab", "", 6, 2);
    surface = menu_layer(fx.menu)->surface;
    CHECK(surface->columns == 3 + 2 + 2);
    cell = screen_cell(surface, 2, 1);
    CHECK(cell->ch == 0xe9);
    stop(&fx);
}


static void
test_place(void)
{
    struct fixture fx;
    const struct layer *layer;

    /* In the middle. */
    start(&fx, "aaaa\nbbbb", "", -1, -1);
    layer = menu_layer(fx.menu);
    CHECK(layer->x == (SCREEN_COLUMNS - layer->surface->columns) / 2);
    CHECK(layer->y == (SCREEN_ROWS - layer->surface->rows) / 2);
    stop(&fx);

    /* Moved inside the screen. */
    start(&fx, "aaaa\nbbbb", "", 79, 23);
    layer = menu_layer(fx.menu);
    CHECK(layer->x + layer->surface->columns == SCREEN_COLUMNS);
    CHECK(layer->y + layer->surface->rows == SCREEN_ROWS);
    menu_place(fx.menu, 3, 5);
    CHECK(layer->x == 3 && layer->y == 5);
    menu_place(fx.menu, 1000, -5);
    CHECK(layer->x + layer->surface->columns == SCREEN_COLUMNS);
    CHECK(layer->y == (SCREEN_ROWS - layer->surface->rows) / 2);
    stop(&fx);

    /* A screen which is smaller than the menu. */
    {
        struct menu_def def;
        char error[100];
        struct menu *menu;

        CHECK(menu_parse("a long entry here\nb", &def, error,
                         sizeof error) == 0);
        menu = menu_new(&def, "", 10, 3, 4, 1);
        CHECK(menu != NULL);
        CHECK(menu_layer(menu)->x == 0);
        CHECK(menu_layer(menu)->surface->rows == 3);
        menu_free(menu);
        menu_def_free(&def);
    }

    /* A definition with no entries makes no menu. */
    {
        struct menu_def empty = { NULL, 0 };

        CHECK(menu_new(&empty, "", 80, 24, 0, 0) == NULL);
    }
}


static void
test_host(void)
{
    struct menu_def def;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct menu *menu;
    char error[100];

    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    CHECK(menu_parse("One\nTwo\n  Sub a\n  Sub b\nThree", &def, error,
                     sizeof error) == 0);

    script_reset(&script);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Right", "", 0);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "x", "x", 0);
    menu = menu_new(&def, "Menu", SCREEN_COLUMNS, SCREEN_ROWS, -1, -1);
    CHECK(layer_host_run(&host, menu_layer(menu)) == 0);
    CHECK(menu_result(menu) == 4 && script.next == 4);
    menu_free(menu);

    /* The events end while a sub-menu is open: the result is a cancel. */
    script_reset(&script);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Right", "", 0);
    menu = menu_new(&def, "Menu", SCREEN_COLUMNS, SCREEN_ROWS, -1, -1);
    CHECK(layer_host_run(&host, menu_layer(menu)) == 0);
    CHECK(menu_result(menu) == 0 && stack.count == 0);
    menu_free(menu);

    /* A click through the host. */
    script_reset(&script);
    menu = menu_new(&def, "Menu", SCREEN_COLUMNS, SCREEN_ROWS, 20, 5);
    script_click(&script, 22, 8);
    CHECK(layer_host_run(&host, menu_layer(menu)) == 0);
    CHECK(menu_result(menu) == 5);
    menu_free(menu);
    menu_def_free(&def);
}


static void
test_edges(void)
{
    struct menu_def def;
    struct layer_stack stack;
    struct menu *menu;
    const struct layer *layer;
    char text[400];
    char error[100];
    int i;

    /* The wheel takes the highlight out of the view when every entry which
     * is shown is disabled; Down then starts from the top and Up from the
     * bottom. */
    strcpy(text, "One\n");
    for (i = 0; i < 10; i++) {
        strcat(text, "~Off\n");
    }
    strcat(text, "Last");
    CHECK(menu_parse(text, &def, error, sizeof error) == 0);
    layer_stack_init(&stack);
    menu = menu_new(&def, "", 40, 8, 5, 0);
    layer_stack_push(&stack, menu_layer(menu));
    CHECK(menu_selected_line(menu) == 1);
    for (i = 0; i < 3; i++) {
        mouse(&stack, LAYER_PRESS, 5, 8, 3);
    }
    CHECK(menu_selected_line(menu) == 0);
    key(&stack, "Down", "");
    CHECK(menu_selected_line(menu) == 1);
    for (i = 0; i < 3; i++) {
        mouse(&stack, LAYER_PRESS, 5, 8, 3);
    }
    CHECK(menu_selected_line(menu) == 0);
    key(&stack, "Up", "");
    CHECK(menu_selected_line(menu) == 12);
    menu_free(menu);
    menu_def_free(&def);

    /* A sub-menu which just fits at the right of the screen stays there. */
    CHECK(menu_parse("A\n  A1\nB", &def, error, sizeof error) == 0);
    menu = menu_new(&def, "", SCREEN_COLUMNS, SCREEN_ROWS, 0, 0);
    layer = menu_layer(menu);
    CHECK(layer->surface->columns == 7);
    menu_place(menu, SCREEN_COLUMNS - 7 - 6, 4);
    layer_stack_init(&stack);
    layer_stack_push(&stack, menu_layer(menu));
    key(&stack, "Right", "");
    CHECK(stack.count == 2);
    layer = layer_stack_top(&stack);
    CHECK(layer->surface->columns == 7);
    CHECK(layer->x == SCREEN_COLUMNS - 7);
    menu_free(menu);
    menu_def_free(&def);
}


int
main(void)
{
    test_parse_errors();
    test_parse();
    test_from_strings();
    test_keys();
    test_hot_keys();
    test_submenus();
    test_mouse();
    test_mouse_submenus();
    test_scroll();
    test_wheel_off();
    test_edges();
    test_highlight();
    test_drawing();
    test_place();
    test_host();
    if (failures != 0) {
        printf("test_menu: %d checks failed\n", failures);

        return 1;
    }
    printf("test_menu: all checks passed\n");

    return 0;
}
