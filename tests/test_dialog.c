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
 * Unit test of the dialog boxes: the format of the description (every error
 * with its line number), the focus (Tab, Shift-Tab, hot keys), every kind of
 * control driven by scripted key and mouse events (edit fields of every kind,
 * check boxes, radio buttons, push buttons, list boxes with their scroll
 * bar), the buttons (Enter, Esc, the check of the fields), the values (read
 * and set), the drawing, UTF-8 in fields, and a dialog run through a host.
 * The files for the completion are made in a directory which mkdtemp makes
 * inside TMPDIR, and it is removed at the end.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "dialog.h"
#include "events.h"
#include "colors.h"
#include "conv.h"
#include "mouse.h"
#include "prompt.h"
#include "prompt_services.h"
#include "rolepick.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The entries of the color table which a cell is drawn with. */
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


/* The entries of the foreground and the background of a role. */
static unsigned int
role_fg(unsigned int role)
{
    return colors_active()->role_fg[role];
}


static unsigned int
role_bg(unsigned int role)
{
    return colors_active()->role_bg[role];
}


/* The table entry of a number of the terminal palette. */
static unsigned int
pal(unsigned int number)
{
    return colors_palette_entry(colors_active(), number);
}


static const char *sample =
    "# A dialog with every control.\n"
    "dialog 40 13 \"Sample\"\n"
    "text 0 0 \"&Name:\"\n"
    "edit name 8 0 20 string \"bob\"\n"
    "text 0 1 \"&Count:\"\n"
    "edit count 8 1 6 int \"42\"\n"
    "edit file 8 2 20 file \"\"\n"
    "edit mode 8 3 12 list \"slow\" \"slow\" \"fast\" \"medium\"\n"
    "check opt 0 5 \"&Option\"\n"
    "radio color red 0 6 \"&Red\" on\n"
    "radio color green 12 6 \"&Green\"\n"
    "radio color blue 24 6 \"&Blue\"\n"
    "list items 0 8 20 4 \"one\" \"two\" \"three\" \"four\" \"five\" \"six\"\n"
    "button ok 2 12 \"OK\" default\n"
    "button cancel 14 12 \"Cancel\" cancel\n";

/* Where the dialog is: the screen is 80 by 24 and the dialog 44 by 16. */
#define ORIGIN_X 18
#define ORIGIN_Y 4
#define CELL_X(x) (ORIGIN_X + 2 + (x))
#define CELL_Y(y) (ORIGIN_Y + 1 + (y))

static char root[PATH_MAX];

struct fixture {
    struct dialog *dialog;
    struct layer *layer;
    struct layer_stack stack;
};


static void
open_text(struct fixture *fx, const char *text)
{
    char error[200];

    memset(fx, 0, sizeof *fx);
    layer_stack_init(&fx->stack);
    CHECK(dialog_parse(text, &fx->dialog, error, sizeof error) == 0);
    if (fx->dialog == NULL) {
        printf("  error: %s\n", error);

        return;
    }
    fx->layer = dialog_open(fx->dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(fx->layer != NULL);
    CHECK(layer_stack_push(&fx->stack, fx->layer) == 0);
}


static void
open_sample(struct fixture *fx)
{
    open_text(fx, sample);
}


static void
close_fixture(struct fixture *fx)
{
    dialog_free(fx->dialog);
}


static void
key_mods(struct fixture *fx, const char *name, const char *text, int mods)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "%s", name);
    snprintf(event.text, sizeof event.text, "%s", text);
    event.mods = mods;
    layer_stack_event(&fx->stack, &event);
}


static void
key(struct fixture *fx, const char *name)
{
    key_mods(fx, name, "", 0);
}


static void
type(struct fixture *fx, const char *text)
{
    size_t at = 0;

    while (text[at] != '\0') {
        char one[8];
        size_t size = 1;

        if ((text[at] & 0xc0) == 0xc0) {
            while ((text[at + size] & 0xc0) == 0x80) {
                size++;
            }
        }
        memcpy(one, text + at, size);
        one[size] = '\0';
        at += size;
        if (one[0] == ' ') {
            key_mods(fx, "space", " ", 0);
        } else {
            key_mods(fx, one, one, 0);
        }
    }
}


static void
alt(struct fixture *fx, char letter)
{
    char name[16];
    char text[2];

    snprintf(name, sizeof name, "Alt-%c", letter);
    text[0] = letter;
    text[1] = '\0';
    key_mods(fx, name, text, MOD_ALT);
}


static void
mouse(struct fixture *fx, enum layer_mouse_action action, int button,
      int column, int row)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_MOUSE;
    event.action = action;
    event.button = button;
    event.column = column;
    event.row = row;
    layer_stack_event(&fx->stack, &event);
}


static void
click(struct fixture *fx, int column, int row)
{
    mouse(fx, LAYER_PRESS, 1, column, row);
    mouse(fx, LAYER_RELEASE, 1, column, row);
}


static const char *
text_of(const struct fixture *fx, const char *name)
{
    static char text[300];

    text[0] = '\0';
    if (dialog_get_text(fx->dialog, name, text, sizeof text) != 0) {
        snprintf(text, sizeof text, "(none)");
    }

    return text;
}


static int64_t
number_of(const struct fixture *fx, const char *name)
{
    int64_t value = -12345;

    if (dialog_get_int(fx->dialog, name, &value) != 0) {
        return -99999;
    }

    return value;
}


/* The text of a row of the layer of the dialog. */
static void
row_text(const struct fixture *fx, int row, char *out, size_t size)
{
    screen_row_text(fx->layer->surface, row, 0, fx->layer->surface->columns,
                    out, size);
}


/* Whether the row of the layer contains the text. */
static int
row_has(const struct fixture *fx, int row, const char *text)
{
    char out[200];

    row_text(fx, row, out, sizeof out);

    return strstr(out, text) != NULL;
}


/* The control which has the focus, by the colours of its label or field:
 * returns the name of the first control whose cell at (x, y) of the dialog
 * has the colour of the focus. */
static int
focused_at(const struct fixture *fx, int x, int y)
{
    const struct cell *cell = screen_cell(fx->layer->surface, x + 2, y + 1);

    return cell != NULL && (cell_bg(cell) == role_bg(LAYER_FOCUS) ||
                            cell_bg(cell) == role_bg(ROLE_BUTTON_FOCUS));
}


static void
test_parse_errors(void)
{
    static const char *const cases[][2] = {
        { "", "line 1: the dialog line is missing" },
        { "# only a comment\n\n", "line 1: the dialog line is missing" },
        { "text 0 0 \"x\"", "line 1: the first line must be the dialog line" },
        { "\n\ndialog 10 3 \"t\"\ndialog 10 3 \"t\"",
          "line 4: there is only one dialog line" },
        { "dialog 10 3 \"t\"\nfrob 1 2",
          "line 2: the keyword frob is not known" },
        { "dialog 10 3 \"t\"\n\"text\" 1 2",
          "line 2: a keyword is expected" },
        { "dialog 10 3 \"t\"\ntext 0 0 \"abc",
          "line 2: a string does not end or is too long" },
        { "dialog 10 3 \"t\"\ntext x 0 \"a\"",
          "line 2: the column must be a number from 0 to 9999" },
        { "dialog 10 3 \"t\"\ntext 0 -1 \"a\"",
          "line 2: the row must be a number from 0 to 9999" },
        { "dialog 10 3 \"t\"\ntext 0 12345 \"a\"",
          "line 2: the row must be a number from 0 to 9999" },
        { "dialog 10 3 \"t\"\ntext 0 \"a\"",
          "line 2: the row is expected" },
        { "dialog 10 3 \"t\"\ntext 0 0",
          "line 2: the text is expected in double quotes" },
        { "dialog 10 3 \"t\"\ntext 0 0 abc",
          "line 2: the text is expected in double quotes" },
        { "dialog 10 3 \"t\"\ntext 0 0 \"a\" extra",
          "line 2: unexpected extra" },
        { "dialog 10 3 \"t\"\ncheck a 0 0 \"A\"\ncheck a 0 1 \"B\"",
          "line 3: the name a is used twice" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 string \"\"\n"
          "button a 0 1 \"B\"", "line 3: the name a is used twice" },
        { "dialog 10 3 \"t\"\ncheck g 0 0 \"A\"\nradio g v 0 1 \"B\"",
          "line 3: the name of the group is used by another control" },
        { "dialog 10 3 \"t\"\nradio g v 0 0 \"A\"\nradio g v 0 1 \"B\"",
          "line 3: the value is used twice in the group" },
        { "dialog 10 3 \"t\"\nradio g a 0 0 \"A\" on\nradio g b 0 1 \"B\" on",
          "line 3: two radio buttons of a group are on" },
        { "dialog 40 3 \"t\"\ncheck c 38 0 \"Long label\"",
          "line 2: the control does not fit in the dialog" },
        { "dialog 40 3 \"t\"\ntext 0 3 \"x\"",
          "line 2: the control does not fit in the dialog" },
        { "dialog 10 3 \"t\"\nedit a 5 0 6 string \"\"",
          "line 2: the control does not fit in the dialog" },
        { "dialog 10 3 \"t\"\nlist l 0 1 5 3",
          "line 2: the control does not fit in the dialog" },
        { "dialog 10 3 \"t\"\nbutton b 4 0 \"Cancel\"",
          "line 2: the control does not fit in the dialog" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 xyz \"\"",
          "line 2: the kind of the field xyz is not known (string, file, "
          "int, nonblank, list)" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 int \"abc\"",
          "line 2: the initial text is not a number" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 int \"1234567890123456789\"",
          "line 2: the initial text is not a number" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 list \"\"",
          "line 2: a list field needs choices" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 list \"x\" \"a\" \"b\"",
          "line 2: the initial text is not one of the choices" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 list \"a\" \"a\" b",
          "line 2: a choice is expected in double quotes" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 string \"\" \"x\"",
          "line 2: only a list field has choices" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 string \"\" select x",
          "line 2: only a list field has choices" },
        { "dialog 10 3 \"t\"\nedit a 0 0 0 string \"\"",
          "line 2: the width must be at least 1" },
        { "dialog 10 3 \"t\"\nedit a 0 0 5 string",
          "line 2: the initial text is expected in double quotes" },
        { "dialog 10 3 \"t\"\nlist l 0 0 2 3",
          "line 2: a list box is at least 3 wide and 3 high" },
        { "dialog 10 3 \"t\"\nlist l 0 0 5 2",
          "line 2: a list box is at least 3 wide and 3 high" },
        { "dialog 10 3 \"t\"\nlist l 0 0 5 3 one",
          "line 2: an item is expected in double quotes" },
        { "dialog 10 3 \"t\"\nbutton b 0 0 \"x\" foo",
          "line 2: unexpected foo" },
        { "dialog 10 3 \"t\"\ncheck b 0 0 \"x\" default",
          "line 2: unexpected default" },
        { "dialog 10 3 \"t\"\nradio g v 0 0 \"x\" cancel",
          "line 2: unexpected cancel" },
        { "dialog 10 3 \"t\"\nbutton b 0 0 \"x\" on",
          "line 2: unexpected on" },
        { "dialog 10 3 \"t\"\nedit a-b 0 0 5 string \"\"",
          "line 2: the name must be letters, digits and underscores, 31 "
          "at most" },
        { "dialog 10 3 \"t\"\nedit abcdefghijabcdefghijabcdefghijab 0 0 5 "
          "string \"\"",
          "line 2: the name must be letters, digits and underscores, 31 "
          "at most" },
        { "dialog 10 3 \"t\"\nradio a-b v 0 0 \"x\"",
          "line 2: the name must be letters, digits and underscores, 31 "
          "at most" },
        { "dialog 10 3 \"t\"\nbutton \"b\" 0 0 \"x\"",
          "line 2: the name is expected" },
        { "dialog 3 5 \"t\"", "line 1: the dialog is at least 4 wide and 1 "
          "high" },
        { "dialog 10 0 \"t\"", "line 1: the dialog is at least 4 wide and 1 "
          "high" },
        { "dialog 10 5", "line 1: the title is expected in double quotes" },
        { "dialog 10 5 title", "line 1: the title is expected in double "
          "quotes" },
        { "dialog 10 5 \"t\" more", "line 1: nothing may follow the title" },
        { "dialog 10", "line 1: the height is expected" },
        { "dialog 99999 5 \"t\"",
          "line 1: the width must be a number from 0 to 9999" },
        { "dialog 10 3 \"t\"\nbutton b 0 0 \"\"",
          "line 2: the label is empty or too long" }
    };
    size_t i;
    struct dialog *dialog;
    char error[200];

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        error[0] = '\0';
        dialog = NULL;
        if (dialog_parse(cases[i][0], &dialog, error, sizeof error) == 0) {
            printf("  case %zu was accepted\n", i);
            failures++;
            dialog_free(dialog);
        } else {
            CHECK(dialog == NULL);
            if (strcmp(error, cases[i][1]) != 0) {
                printf("  case %zu\n", i);
            }
            CHECK_TEXT(error, cases[i][1]);
        }
    }

    /* A line which is too long. */
    {
        char text[1000];

        memset(text, 'a', sizeof text);
        memcpy(text, "dialog 10 3 \"", 13);
        text[600] = '"';
        text[601] = '\0';
        CHECK(dialog_parse(text, &dialog, error, sizeof error) != 0);
        CHECK_TEXT(error, "line 1: the line is too long");
    }

    /* A string which is too long. */
    {
        char text[400];

        snprintf(text, sizeof text, "dialog 10 3 \"%0200d\"", 0);
        CHECK(dialog_parse(text, &dialog, error, sizeof error) != 0);
        CHECK_TEXT(error, "line 1: a string does not end or is too long");
    }

    /* Too many controls. */
    {
        char *text = malloc(DIALOG_CONTROLS * 24 + 100);
        int n;

        CHECK(text != NULL);
        strcpy(text, "dialog 10 3 \"t\"\n");
        for (n = 0; n < DIALOG_CONTROLS; n++) {
            strcat(text, "text 0 0 \"x\"\n");
        }
        CHECK(dialog_parse(text, &dialog, error, sizeof error) == 0);
        dialog_free(dialog);
        strcat(text, "text 0 0 \"x\"\n");
        CHECK(dialog_parse(text, &dialog, error, sizeof error) != 0);
        CHECK_TEXT(error, "line 130: too many controls");
        free(text);
    }
}


static void
test_parse_ok(void)
{
    struct dialog *dialog;
    char error[200];
    char text[300];
    int64_t value;

    /* Comments, blank lines, extra blanks, and a quote in a string. */
    CHECK(dialog_parse("\n# comment\n   \n  dialog   10   3   \"a \\\"b\\\" "
                       "\\\\ c\"\n  # another\n  text 0 0 \"x\"  \n"
                       "edit   e  1  1  4  string  \"q\\\"r\"\n"
                       "check c 0 2 \"&Go\" on",
                       &dialog, error, sizeof error) == 0);
    CHECK(dialog_get_text(dialog, "e", text, sizeof text) == 0);
    CHECK_TEXT(text, "q\"r");
    CHECK(dialog_get_text(dialog, "c", text, sizeof text) == 0);
    CHECK_TEXT(text, "1");
    dialog_free(dialog);

    /* A dialog with nothing in it. */
    CHECK(dialog_parse("dialog 4 1 \"\"", &dialog, error, sizeof error) == 0);
    CHECK(dialog_get_text(dialog, "x", text, sizeof text) != 0);
    dialog_free(dialog);

    /* A control which touches the edge. */
    CHECK(dialog_parse("dialog 10 3 \"t\"\nedit a 0 2 10 string \"\"\n"
                       "check c 0 0 \"123456\"\ntext 9 1 \"x\"\n"
                       "list l 0 0 10 3\nbutton b 5 2 \"x\"",
                       &dialog, error, sizeof error) == 0);
    dialog_free(dialog);

    /* The first radio button is on if none is. */
    CHECK(dialog_parse("dialog 20 3 \"t\"\nradio g a 0 0 \"A\"\n"
                       "radio g b 0 1 \"B\"\nradio h x 0 2 \"X\" on\n"
                       "radio h y 8 2 \"Y\"", &dialog, error,
                       sizeof error) == 0);
    CHECK(dialog_get_text(dialog, "g", text, sizeof text) == 0);
    CHECK_TEXT(text, "a");
    CHECK(dialog_get_int(dialog, "g", &value) == 0 && value == 1);
    CHECK(dialog_get_text(dialog, "h", text, sizeof text) == 0);
    CHECK_TEXT(text, "x");
    dialog_free(dialog);

    /* The choice of a list field is the first when the initial text is
     * empty; the radio button on may be the last of its group. */
    CHECK(dialog_parse("dialog 20 3 \"t\"\nedit m 0 0 8 list \"\" \"a\" "
                       "\"b\"\nradio g a 0 1 \"A\"\nradio g b 8 1 \"B\" on",
                       &dialog, error, sizeof error) == 0);
    CHECK(dialog_get_text(dialog, "m", text, sizeof text) == 0);
    CHECK_TEXT(text, "a");
    CHECK(dialog_get_text(dialog, "g", text, sizeof text) == 0);
    CHECK_TEXT(text, "b");
    dialog_free(dialog);

    /* An integer field may start empty and may hold 18 digits and a sign. */
    CHECK(dialog_parse("dialog 30 2 \"t\"\nedit a 0 0 5 int \"\"\n"
                       "edit b 0 1 5 int \"-123456789012345678\"", &dialog,
                       error, sizeof error) == 0);
    CHECK(dialog_get_int(dialog, "a", &value) == 0 && value == 0);
    CHECK(dialog_get_int(dialog, "b", &value) == 0);
    CHECK(value == -123456789012345678LL);
    dialog_free(dialog);

    /* A list box with no items has no selection. */
    CHECK(dialog_parse("dialog 20 4 \"t\"\nlist l 0 0 8 3", &dialog, error,
                       sizeof error) == 0);
    CHECK(dialog_get_int(dialog, "l", &value) == 0 && value == 0);
    CHECK(dialog_get_text(dialog, "l", text, sizeof text) == 0);
    CHECK_TEXT(text, "");
    dialog_free(dialog);
    dialog_free(NULL);
}


static void
test_initial_values(void)
{
    struct fixture fx;

    open_sample(&fx);
    CHECK_TEXT(text_of(&fx, "name"), "bob");
    CHECK_TEXT(text_of(&fx, "count"), "42");
    CHECK(number_of(&fx, "count") == 42);
    CHECK_TEXT(text_of(&fx, "file"), "");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    CHECK(number_of(&fx, "mode") == 1);
    CHECK_TEXT(text_of(&fx, "opt"), "0");
    CHECK(number_of(&fx, "opt") == 0);
    CHECK_TEXT(text_of(&fx, "color"), "red");
    CHECK(number_of(&fx, "color") == 1);
    CHECK_TEXT(text_of(&fx, "items"), "one");
    CHECK(number_of(&fx, "items") == 1);

    /* Things which have no value, or do not exist. */
    CHECK_TEXT(text_of(&fx, "ok"), "(none)");
    CHECK(number_of(&fx, "ok") == -99999);
    CHECK_TEXT(text_of(&fx, "nothing"), "(none)");
    CHECK_TEXT(text_of(&fx, ""), "(none)");
    CHECK(number_of(&fx, "nothing") == -99999);
    CHECK(dialog_done(fx.dialog) == 0 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "");
    close_fixture(&fx);
}


static void
test_focus(void)
{
    struct fixture fx;

    open_sample(&fx);

    /* The focus is on the first field. */
    type(&fx, "X");
    CHECK_TEXT(text_of(&fx, "name"), "bobX");

    /* Tab goes through the controls which take the focus. */
    key(&fx, "Tab");
    type(&fx, "7");
    CHECK_TEXT(text_of(&fx, "count"), "427");
    key(&fx, "Tab");
    type(&fx, "f");
    CHECK_TEXT(text_of(&fx, "file"), "f");
    key(&fx, "Tab");
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "mode"), "fast");
    key(&fx, "Tab");
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    key(&fx, "Tab");
    CHECK(focused_at(&fx, 0, 6));
    key(&fx, "Tab");
    key(&fx, "Down");
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "items"), "three");
    key(&fx, "Tab");
    CHECK(focused_at(&fx, 2, 12));
    key(&fx, "Tab");
    CHECK(focused_at(&fx, 14, 12));
    key(&fx, "Tab");
    key(&fx, "Tab");
    type(&fx, "Y");
    CHECK_TEXT(text_of(&fx, "count"), "427");
    CHECK_TEXT(text_of(&fx, "name"), "bobX");

    /* Shift-Tab goes back, and wraps. */
    key(&fx, "Shift-Tab");
    type(&fx, "Z");
    CHECK_TEXT(text_of(&fx, "name"), "bobXZ");
    key(&fx, "Shift-Tab");
    CHECK(focused_at(&fx, 14, 12));
    key(&fx, "Shift-Tab");
    CHECK(focused_at(&fx, 2, 12));
    key(&fx, "Shift-Tab");
    key(&fx, "Up");
    CHECK_TEXT(text_of(&fx, "items"), "two");
    key(&fx, "Shift-Tab");
    CHECK(focused_at(&fx, 0, 6));
    close_fixture(&fx);
}


static void
test_hot_keys(void)
{
    struct fixture fx;

    open_sample(&fx);

    /* The hot key of a text goes to the field after it. */
    alt(&fx, 'c');
    type(&fx, "9");
    CHECK_TEXT(text_of(&fx, "count"), "429");
    alt(&fx, 'N');
    type(&fx, "k");
    CHECK_TEXT(text_of(&fx, "name"), "bobk");

    /* A check box is switched and has the focus. */
    alt(&fx, 'o');
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    CHECK(focused_at(&fx, 0, 5));
    alt(&fx, 'o');
    CHECK_TEXT(text_of(&fx, "opt"), "0");

    /* A radio button is chosen. */
    alt(&fx, 'b');
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    CHECK(number_of(&fx, "color") == 3);
    CHECK(focused_at(&fx, 24, 6));
    alt(&fx, 'g');
    CHECK_TEXT(text_of(&fx, "color"), "green");
    alt(&fx, 'r');
    CHECK_TEXT(text_of(&fx, "color"), "red");

    /* A key which nothing wants does nothing. */
    alt(&fx, 'q');
    alt(&fx, 'o');
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    CHECK(dialog_done(fx.dialog) == 0);
    close_fixture(&fx);

    /* The hot key of a button presses it. */
    open_text(&fx, "dialog 20 3 \"t\"\nedit a 0 0 5 string \"v\"\n"
              "button go 0 2 \"&Go\" default\n"
              "button no 8 2 \"&No\" cancel");
    alt(&fx, 'g');
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(dialog_button(fx.dialog), "go");
    close_fixture(&fx);
    open_text(&fx, "dialog 20 3 \"t\"\nedit a 0 0 5 string \"v\"\n"
              "button go 0 2 \"&Go\" default\n"
              "button no 8 2 \"&No\" cancel");
    alt(&fx, 'n');
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "no");
    close_fixture(&fx);

    /* The hot key of a text with no control after it, of a list box. */
    open_text(&fx, "dialog 20 5 \"t\"\ntext 0 0 \"&List\"\n"
              "list l 0 1 8 3 \"a\" \"b\"\ntext 10 4 \"&Zed\"\n"
              "check c 0 4 \"x\"");
    alt(&fx, 'l');
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "l"), "b");
    alt(&fx, 'z');
    CHECK(focused_at(&fx, 0, 4));
    close_fixture(&fx);
}


static void
test_edit_field(void)
{
    struct fixture fx;

    open_sample(&fx);
    CHECK_TEXT(text_of(&fx, "name"), "bob");
    key(&fx, "Home");
    type(&fx, "A");
    CHECK_TEXT(text_of(&fx, "name"), "Abob");
    key(&fx, "End");
    key(&fx, "Backspace");
    CHECK_TEXT(text_of(&fx, "name"), "Abo");
    key(&fx, "Left");
    key(&fx, "Del");
    CHECK_TEXT(text_of(&fx, "name"), "Ab");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    CHECK_TEXT(text_of(&fx, "name"), "");
    type(&fx, "a b");
    CHECK_TEXT(text_of(&fx, "name"), "a b");

    /* UTF-8 is edited by character. */
    key(&fx, "Home");
    type(&fx, "\xc3\xa9\xe2\x82\xac");
    CHECK_TEXT(text_of(&fx, "name"), "\xc3\xa9\xe2\x82\xac" "a b");
    key(&fx, "Backspace");
    CHECK_TEXT(text_of(&fx, "name"), "\xc3\xa9" "a b");
    key(&fx, "Right");
    key(&fx, "Del");
    CHECK_TEXT(text_of(&fx, "name"), "\xc3\xa9" "ab");
    key(&fx, "Home");
    key(&fx, "Right");
    key(&fx, "Backspace");
    CHECK_TEXT(text_of(&fx, "name"), "ab");

    /* A key with Alt or Ctrl which no one wants does not type. */
    key_mods(&fx, "Ctrl-x", "\030", MOD_CTRL);
    key_mods(&fx, "F5", "", 0);
    CHECK_TEXT(text_of(&fx, "name"), "ab");
    close_fixture(&fx);
}


static void
test_int_field(void)
{
    struct fixture fx;

    open_sample(&fx);
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "count"), "42");
    type(&fx, "x");
    CHECK_TEXT(text_of(&fx, "count"), "42");
    type(&fx, "-");
    CHECK_TEXT(text_of(&fx, "count"), "42");
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "count"), "42");
    type(&fx, "1.5");
    CHECK_TEXT(text_of(&fx, "count"), "4215");
    key(&fx, "Home");
    type(&fx, "-");
    CHECK_TEXT(text_of(&fx, "count"), "-4215");
    CHECK(number_of(&fx, "count") == -4215);
    type(&fx, "-");
    CHECK_TEXT(text_of(&fx, "count"), "-4215");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "End");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    CHECK_TEXT(text_of(&fx, "count"), "");
    CHECK(number_of(&fx, "count") == 0);
    type(&fx, "-");
    CHECK_TEXT(text_of(&fx, "count"), "-");

    /* At most 18 digits. */
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    type(&fx, "1234567890123456789");
    CHECK_TEXT(text_of(&fx, "count"), "123456789012345678");
    CHECK(number_of(&fx, "count") == 123456789012345678LL);
    type(&fx, "9");
    CHECK_TEXT(text_of(&fx, "count"), "123456789012345678");

    /* The cursor stays where it was when a key is refused. */
    key(&fx, "Home");
    key(&fx, "Right");
    type(&fx, "z");
    type(&fx, "7");
    CHECK_TEXT(text_of(&fx, "count"), "123456789012345678");
    key(&fx, "Del");
    type(&fx, "0");
    CHECK_TEXT(text_of(&fx, "count"), "103456789012345678");
    close_fixture(&fx);
}


/* The word select after the initial text of a field shows it selected: the
 * first key which types replaces it (C127). */
static void
test_edit_select(void)
{
    struct fixture fx;
    const struct cell *cell;

    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old cmd\" select\n"
              "edit b 0 1 8 string \"keep\"\n"
              "button ok 0 3 \"OK\" default\nbutton no 8 3 \"No\" cancel");
    CHECK_TEXT(text_of(&fx, "a"), "old cmd");
    cell = screen_cell(fx.layer->surface, 2, 1);
    CHECK(cell != NULL && cell_bg(cell) == role_fg(LAYER_FIELD));
    type(&fx, "u");
    CHECK_TEXT(text_of(&fx, "a"), "u");
    cell = screen_cell(fx.layer->surface, 2, 1);
    CHECK(cell != NULL && cell_bg(cell) != role_fg(LAYER_FIELD));
    type(&fx, "v");
    CHECK_TEXT(text_of(&fx, "a"), "uv");
    close_fixture(&fx);

    /* A text typed with a space, and a character of UTF-8, replace too. */
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\" select\n"
              "button ok 0 3 \"OK\" default");
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "a"), " ");
    close_fixture(&fx);
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\" select\n"
              "button ok 0 3 \"OK\" default");
    type(&fx, "\xc3\xa9");
    CHECK_TEXT(text_of(&fx, "a"), "\xc3\xa9");
    close_fixture(&fx);

    /* Backspace and Del clear it; a cursor key keeps it and edits it. */
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\" select\n"
              "button ok 0 3 \"OK\" default");
    key(&fx, "Backspace");
    CHECK_TEXT(text_of(&fx, "a"), "");
    type(&fx, "x");
    CHECK_TEXT(text_of(&fx, "a"), "x");
    close_fixture(&fx);
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\" select\n"
              "button ok 0 3 \"OK\" default");
    key(&fx, "Del");
    CHECK_TEXT(text_of(&fx, "a"), "");
    close_fixture(&fx);
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\" select\n"
              "button ok 0 3 \"OK\" default");
    key(&fx, "Home");
    type(&fx, "x");
    CHECK_TEXT(text_of(&fx, "a"), "xold");
    close_fixture(&fx);

    /* Enter keeps the text; a field without the word is edited as before. */
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\" select\n"
              "button ok 0 3 \"OK\" default");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1);
    CHECK_TEXT(text_of(&fx, "a"), "old");
    close_fixture(&fx);
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 8 string \"old\"\n"
              "button ok 0 3 \"OK\" default");
    type(&fx, "x");
    CHECK_TEXT(text_of(&fx, "a"), "oldx");
    close_fixture(&fx);
}


static void
test_validation(void)
{
    struct fixture fx;
    char row[100];

    open_sample(&fx);

    /* An empty integer field is refused, the focus goes to it. */
    key(&fx, "Tab");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "End");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "Tab");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 0);
    row_text(&fx, 14, row, sizeof row);
    CHECK(strstr(row, "Field count needs a number.") != NULL);
    CHECK(cell_fg(screen_cell(fx.layer->surface, 3, 14)) ==
          role_fg(LAYER_ERROR));
    type(&fx, "5");
    CHECK_TEXT(text_of(&fx, "count"), "5");
    CHECK(row_has(&fx, 14, "needs") == 0);
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(dialog_button(fx.dialog), "ok");
    close_fixture(&fx);

    /* A lone minus sign is not a number. */
    open_sample(&fx);
    key(&fx, "Tab");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "End");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    type(&fx, "-");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 0);
    CHECK(row_has(&fx, 14, "Field count needs a number."));
    close_fixture(&fx);

    /* A field which must not be blank. */
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 5 nonblank \"  \"\n"
              "edit b 0 1 5 nonblank \"x\"\n"
              "button ok 0 3 \"OK\" default\nbutton no 8 3 \"No\" cancel");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 0);
    CHECK(row_has(&fx, 5, "Field a needs text."));
    type(&fx, "q");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    close_fixture(&fx);

    /* The first field which is wrong is the one which gets the focus. */
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 5 nonblank \"\"\n"
              "edit b 0 1 5 int \"\"\n"
              "button ok 0 3 \"OK\" default\nbutton no 8 3 \"No\" cancel");
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Enter");
    CHECK(row_has(&fx, 5, "Field a needs text."));
    type(&fx, "a");
    key(&fx, "Enter");
    CHECK(row_has(&fx, 5, "Field b needs a number."));
    type(&fx, "2");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1);
    close_fixture(&fx);

    /* A cancel is never refused. */
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 5 nonblank \"\"\n"
              "button ok 0 3 \"OK\" default\nbutton no 8 3 \"No\" cancel");
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "no");
    close_fixture(&fx);
    open_text(&fx, "dialog 30 4 \"t\"\nedit a 0 0 5 nonblank \"\"\n"
              "button ok 0 3 \"OK\" default\nbutton no 8 3 \"No\" cancel");
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "no");
    close_fixture(&fx);
}


static void
test_buttons(void)
{
    struct fixture fx;

    /* Enter presses the default button, whatever has the focus. */
    open_sample(&fx);
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(dialog_button(fx.dialog), "ok");
    CHECK(fx.stack.count == 0);
    key(&fx, "Esc");
    close_fixture(&fx);

    open_sample(&fx);
    key(&fx, "Keypad-Enter");
    CHECK(dialog_done(fx.dialog) == 1);
    close_fixture(&fx);

    /* Enter in a list box, a check box and a radio button too. */
    open_sample(&fx);
    alt(&fx, 'o');
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    close_fixture(&fx);

    /* Esc cancels, with the name of the cancel button. */
    open_sample(&fx);
    type(&fx, "x");
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "cancel");
    CHECK_TEXT(text_of(&fx, "name"), "bobx");
    close_fixture(&fx);

    /* Enter on the cancel button, Space on a button. */
    open_text(&fx, "dialog 20 3 \"t\"\nbutton a 0 0 \"A\"\n"
              "button b 8 0 \"B\" cancel\nbutton c 14 0 \"C\" default");
    key(&fx, "Tab");
    key_mods(&fx, "space", " ", 0);
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "b");
    close_fixture(&fx);
    open_text(&fx, "dialog 20 3 \"t\"\nbutton a 0 0 \"A\"\n"
              "button b 8 0 \"B\" cancel\nbutton c 14 0 \"C\" default");
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Enter");
    CHECK(dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(dialog_button(fx.dialog), "c");
    close_fixture(&fx);

    /* The focused button is pressed by Enter, not the default. */
    open_text(&fx, "dialog 20 3 \"t\"\nbutton a 0 0 \"A\"\n"
              "button c 14 0 \"C\" default");
    key(&fx, "Enter");
    CHECK(dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(dialog_button(fx.dialog), "a");
    close_fixture(&fx);

    /* No default button: Enter on a field does nothing; Esc with no cancel
     * button gives an empty name. */
    open_text(&fx, "dialog 20 3 \"t\"\nedit a 0 0 5 string \"x\"\n"
              "button a2 0 2 \"A\"");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 0);
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "");
    key(&fx, "Tab");
    close_fixture(&fx);

    /* The window closes. */
    open_sample(&fx);
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_CLOSE;
        layer_stack_event(&fx.stack, &event);
    }
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "cancel");
    CHECK(fx.stack.count == 0);
    close_fixture(&fx);

    /* A dialog which is done takes no more keys; opening it again clears the
     * result. */
    open_sample(&fx);
    key(&fx, "Enter");
    type(&fx, "zzz");
    CHECK_TEXT(text_of(&fx, "name"), "bob");
    fx.layer = dialog_open(fx.dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(fx.layer != NULL && dialog_done(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "");
    layer_stack_push(&fx.stack, fx.layer);
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) == 1);
    close_fixture(&fx);
}


static void
test_check_radio(void)
{
    struct fixture fx;

    open_sample(&fx);
    alt(&fx, 'o');
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "opt"), "0");
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    type(&fx, "x");
    CHECK_TEXT(text_of(&fx, "opt"), "1");

    /* Radio buttons: the arrows move and choose, in the group around. */
    key(&fx, "Tab");
    CHECK(focused_at(&fx, 0, 6));
    key(&fx, "Right");
    CHECK_TEXT(text_of(&fx, "color"), "green");
    CHECK(focused_at(&fx, 12, 6));
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    key(&fx, "Right");
    CHECK_TEXT(text_of(&fx, "color"), "red");
    key(&fx, "Left");
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    key(&fx, "Up");
    CHECK_TEXT(text_of(&fx, "color"), "green");
    key(&fx, "Keypad-Up");
    CHECK_TEXT(text_of(&fx, "color"), "red");
    key(&fx, "Keypad-Left");
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    key(&fx, "Keypad-Down");
    CHECK_TEXT(text_of(&fx, "color"), "red");
    key(&fx, "Keypad-Right");
    CHECK_TEXT(text_of(&fx, "color"), "green");

    /* Tab leaves the group from the button which is chosen, and comes back
     * to it. */
    key(&fx, "Tab");
    key(&fx, "Shift-Tab");
    CHECK(focused_at(&fx, 12, 6));
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "color"), "green");
    close_fixture(&fx);

    /* Space on a radio button which has the focus chooses it: the focus
     * reaches another button by the mouse. */
    open_sample(&fx);
    mouse(&fx, LAYER_PRESS, 1, CELL_X(26), CELL_Y(6));
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    CHECK(focused_at(&fx, 24, 6));
    close_fixture(&fx);
}


static void
test_choice_field(void)
{
    struct fixture fx;

    open_sample(&fx);
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    CHECK(number_of(&fx, "mode") == 1);

    /* Up and Down stop at the ends, Space goes around. */
    key(&fx, "Up");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "mode"), "fast");
    key(&fx, "Keypad-Down");
    CHECK_TEXT(text_of(&fx, "mode"), "medium");
    CHECK(number_of(&fx, "mode") == 3);
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "mode"), "medium");
    key_mods(&fx, "space", " ", 0);
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    key(&fx, "Keypad-Up");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");

    /* A letter goes to the next item which starts with it. */
    type(&fx, "m");
    CHECK_TEXT(text_of(&fx, "mode"), "medium");
    type(&fx, "F");
    CHECK_TEXT(text_of(&fx, "mode"), "fast");
    type(&fx, "s");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    type(&fx, "s");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    type(&fx, "q");
    CHECK_TEXT(text_of(&fx, "mode"), "slow");

    /* Alt-Down opens a menu of the choices; a choice is taken. */
    key_mods(&fx, "Alt-Down", "", MOD_ALT);
    CHECK(fx.stack.count == 2);
    key(&fx, "Down");
    key(&fx, "Down");
    key(&fx, "Enter");
    CHECK(fx.stack.count == 1);
    CHECK_TEXT(text_of(&fx, "mode"), "medium");
    CHECK(dialog_done(fx.dialog) == 0);

    /* Esc closes the menu only. */
    key_mods(&fx, "Alt-Down", "", MOD_ALT);
    CHECK(fx.stack.count == 2);
    key(&fx, "Esc");
    CHECK(fx.stack.count == 1 && dialog_done(fx.dialog) == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "medium");

    /* A click opens the menu, a click on an entry takes it. */
    click(&fx, CELL_X(10), CELL_Y(3));
    CHECK(fx.stack.count == 2);
    {
        struct layer *top = layer_stack_top(&fx.stack);

        CHECK(top->x == CELL_X(8) && top->y == CELL_Y(3) + 1);
        click(&fx, top->x + 3, top->y + 1);
    }
    CHECK(fx.stack.count == 1);
    CHECK_TEXT(text_of(&fx, "mode"), "slow");

    /* A click outside the menu closes it, and the dialog stays. */
    click(&fx, CELL_X(19), CELL_Y(3));
    CHECK(fx.stack.count == 2);
    click(&fx, 1, 1);
    CHECK(fx.stack.count == 1 && dialog_done(fx.dialog) == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "slow");
    close_fixture(&fx);
}


static void
test_list_box(void)
{
    struct fixture fx;

    open_sample(&fx);
    alt(&fx, 'o');
    key(&fx, "Tab");
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "items"), "one");

    /* The keys move the selection; the list scrolls to show it. */
    key(&fx, "Up");
    CHECK_TEXT(text_of(&fx, "items"), "one");
    key(&fx, "Down");
    key(&fx, "Keypad-Down");
    CHECK_TEXT(text_of(&fx, "items"), "three");
    CHECK(row_has(&fx, 9, "one"));
    key(&fx, "Down");
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "items"), "five");
    CHECK(number_of(&fx, "items") == 5);
    CHECK(row_has(&fx, 9, "two"));
    CHECK(row_has(&fx, 12, "five"));
    key(&fx, "End");
    CHECK_TEXT(text_of(&fx, "items"), "six");
    CHECK(row_has(&fx, 9, "three"));
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "items"), "six");
    key(&fx, "Home");
    CHECK_TEXT(text_of(&fx, "items"), "one");
    CHECK(row_has(&fx, 9, "one"));
    key(&fx, "PgDn");
    CHECK_TEXT(text_of(&fx, "items"), "four");
    key(&fx, "PgDn");
    CHECK_TEXT(text_of(&fx, "items"), "six");
    key(&fx, "PgUp");
    CHECK_TEXT(text_of(&fx, "items"), "three");
    key(&fx, "PgUp");
    CHECK_TEXT(text_of(&fx, "items"), "one");
    key(&fx, "Keypad-PgDn");
    CHECK_TEXT(text_of(&fx, "items"), "four");
    key(&fx, "Keypad-PgUp");
    key(&fx, "Keypad-End");
    CHECK_TEXT(text_of(&fx, "items"), "six");
    key(&fx, "Keypad-Home");
    CHECK_TEXT(text_of(&fx, "items"), "one");
    key(&fx, "Keypad-Up");
    close_fixture(&fx);
}


/* The sample has the list box as its first control which takes the focus
 * after the fields before it, so a small dialog of its own is used. */
static const char fruit[] =
    "dialog 30 8 \"t\"\n"
    "list l 0 0 20 3 \"apple\" \"avocado\" \"banana\" \"Blueberry\" "
    "\"cherry\" \"7up\"\n"
    "button ok 2 6 \"OK\" default\n"
    "button cancel 12 6 \"Cancel\" cancel\n";


/* Typing letters in a list box goes to the first item which starts with all
 * of them (worklist C47). */
static void
test_list_type_ahead(void)
{
    struct fixture fx;

    open_text(&fx, fruit);
    CHECK_TEXT(text_of(&fx, "l"), "apple");
    type(&fx, "b");
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    type(&fx, "L");
    CHECK_TEXT(text_of(&fx, "l"), "Blueberry");
    CHECK(number_of(&fx, "l") == 4);

    /* A letter which no item can follow is not taken. */
    type(&fx, "z");
    CHECK_TEXT(text_of(&fx, "l"), "Blueberry");
    type(&fx, "u");
    CHECK_TEXT(text_of(&fx, "l"), "Blueberry");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    CHECK_TEXT(text_of(&fx, "l"), "Blueberry");
    type(&fx, "a");
    CHECK_TEXT(text_of(&fx, "l"), "apple");
    type(&fx, "v");
    CHECK_TEXT(text_of(&fx, "l"), "avocado");

    /* Another key starts again; the search goes round the end. */
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    type(&fx, "a");
    CHECK_TEXT(text_of(&fx, "l"), "apple");
    key(&fx, "End");
    type(&fx, "c");
    CHECK_TEXT(text_of(&fx, "l"), "cherry");

    /* A digit, a space which starts, and a letter with Ctrl or Alt. */
    type(&fx, "7");
    CHECK_TEXT(text_of(&fx, "l"), "cherry");
    key(&fx, "Home");
    type(&fx, "7");
    CHECK_TEXT(text_of(&fx, "l"), "7up");
    key(&fx, "Home");
    type(&fx, " ");
    CHECK_TEXT(text_of(&fx, "l"), "apple");
    key_mods(&fx, "Ctrl-c", "c", MOD_CTRL);
    CHECK_TEXT(text_of(&fx, "l"), "apple");

    /* The search starts at the selected item, which may be the one. */
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "l"), "avocado");
    type(&fx, "a");
    CHECK_TEXT(text_of(&fx, "l"), "avocado");
    key(&fx, "Up");
    CHECK_TEXT(text_of(&fx, "l"), "apple");

    /* A click gives the typed letters up. */
    key(&fx, "Home");
    type(&fx, "b");
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    click(&fx, 23 + 2 + 3, 6 + 1);
    CHECK_TEXT(text_of(&fx, "l"), "apple");
    type(&fx, "l");
    CHECK_TEXT(text_of(&fx, "l"), "apple");

    /* The typed letters are given up when the focus moves. */
    type(&fx, "b");
    key(&fx, "Tab");
    key(&fx, "Shift-Tab");
    type(&fx, "l");
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    type(&fx, "b");
    type(&fx, "l");
    CHECK_TEXT(text_of(&fx, "l"), "Blueberry");
    CHECK(dialog_done(fx.dialog) == 0);
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK(number_of(&fx, "l") == 4);
    close_fixture(&fx);

    /* Backspace takes back one letter, and a space goes on a name. */
    open_text(&fx, "dialog 30 8 \"t\"\nlist l 0 0 20 3 \"bat\" \"blue\" "
              "\"bag\" \"newark\" \"new york\" \" lead\"\nbutton ok 2 6 \"OK\" "
              "default");
    type(&fx, "b");
    type(&fx, "l");
    CHECK_TEXT(text_of(&fx, "l"), "blue");
    key(&fx, "Backspace");
    type(&fx, "a");
    CHECK_TEXT(text_of(&fx, "l"), "bag");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    type(&fx, "n");
    type(&fx, "e");
    type(&fx, "w");
    type(&fx, " ");
    CHECK_TEXT(text_of(&fx, "l"), "new york");
    key(&fx, "Up");
    CHECK_TEXT(text_of(&fx, "l"), "newark");
    type(&fx, " ");
    CHECK_TEXT(text_of(&fx, "l"), "newark");
    close_fixture(&fx);
}


/* A person who still holds Alt after Alt-B (worklist C47): the keys come
 * with the Alt state, and the list still moves and Enter still chooses. */
static void
test_list_alt_held(void)
{
    struct fixture fx;

    open_text(&fx, fruit);
    key_mods(&fx, "Alt-Down", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "avocado");
    key_mods(&fx, "Alt-Keypad-Down", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    key_mods(&fx, "Alt-End", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "7up");
    key_mods(&fx, "Alt-Up", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "cherry");
    key_mods(&fx, "Alt-PgUp", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    key_mods(&fx, "Alt-PgDn", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "cherry");
    key_mods(&fx, "Alt-Home", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "l"), "apple");
    key_mods(&fx, "Alt-Down", "", MOD_ALT);
    CHECK(dialog_done(fx.dialog) == 0);
    key_mods(&fx, "Alt-Enter", "", MOD_ALT);
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK(number_of(&fx, "l") == 2);
    close_fixture(&fx);

    /* Alt-Down still opens the popup of a list field. */
    open_text(&fx, "dialog 20 3 \"t\"\nedit m 0 0 8 list \"a\" \"a\" "
              "\"b\"");
    key_mods(&fx, "Alt-Down", "", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "m"), "a");
    close_fixture(&fx);
}


/* The colors of the row of the list box fruit, as table entries. */
static void
row_colors(const struct fixture *fx, int row, int *fg, int *bg)
{
    const struct cell *cell = screen_cell(fx->layer->surface, 2, 1 + row);

    *fg = conv_uint_to_int(cell_fg(cell));
    *bg = conv_uint_to_int(cell_bg(cell));
}


/* The chosen item of a list box is always seen (worklist C47: with a blue
 * background for the text, chosen items were blue on blue until the focus
 * left the list).  Checked at every step of the selection, with the focus in
 * the list and without it, with the colors of the scheme, and with a scheme
 * which gives the selection the color of the text. */
static void
test_list_highlight(void)
{
    struct color_scheme scheme;
    int step;
    int pass;

    for (pass = 0; pass < 2; pass++) {
        struct fixture fx;
        int focus;

        colors_default(&scheme);
        if (pass == 1) {
            scheme.role_bg[ROLE_SELECTED] = scheme.role_bg[ROLE_TEXT];
            scheme.role_bg[ROLE_DIALOG] = scheme.role_bg[ROLE_TEXT];
        }
        colors_activate(&scheme);
        open_text(&fx, fruit);
        for (focus = 0; focus < 2; focus++) {
            for (step = 0; step < 8; step++) {
                int selected = -1;
                int other = -1;
                int row;

                for (row = 0; row < 3; row++) {
                    if (row_has(&fx, 1 + row, text_of(&fx, "l")) != 0) {
                        selected = row;
                    }
                }
                CHECK(selected >= 0);
                other = selected == 0 ? 1 : 0;
                if (selected >= 0) {
                    int fg;
                    int bg;
                    int other_fg;
                    int other_bg;

                    row_colors(&fx, selected, &fg, &bg);
                    row_colors(&fx, other, &other_fg, &other_bg);
                    CHECK(bg != other_bg || fg != other_fg);
                    CHECK(rolepick_ratio(&scheme.table[bg],
                                         &scheme.table[other_bg]) >= 1.5);
                }
                key(&fx, step < 4 ? "Down" : "Up");
            }
            key(&fx, "Tab");
        }
        close_fixture(&fx);
    }
    colors_activate(NULL);

    /* The same background is never taken for a selection: the role of the
     * others turned round is. */
    colors_default(&scheme);
    colors_activate(&scheme);
    CHECK(layer_highlight(ROLE_SELECTED, ROLE_MENU) == ROLE_SELECTED);
    scheme.role_bg[ROLE_SELECTED] = scheme.role_bg[ROLE_MENU];
    {
        uint8_t turned = layer_highlight(ROLE_SELECTED, ROLE_MENU);

        CHECK(scheme.role_fg[turned] == scheme.role_bg[ROLE_MENU]);
        CHECK(scheme.role_bg[turned] == scheme.role_fg[ROLE_MENU]);
    }
    colors_activate(NULL);
}


/* A double click on an item chooses it; a click does not (worklist C47). */
static void
test_list_double_click(void)
{
    struct fixture fx;
    struct layer_event event;

    open_text(&fx, fruit);
    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_MOUSE;
    event.action = LAYER_PRESS;
    event.button = 1;
    event.column = 23 + 2 + 3;
    event.row = 6 + 1 + 2;
    event.clicks = 1;
    layer_stack_event(&fx.stack, &event);
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    CHECK(dialog_done(fx.dialog) == 0);
    event.clicks = 2;
    layer_stack_event(&fx.stack, &event);
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(text_of(&fx, "l"), "banana");
    close_fixture(&fx);

    /* A double click on the empty part of a list does not choose. */
    open_text(&fx, "dialog 30 8 \"t\"\nlist l 0 0 20 4 \"a\" \"b\"\n"
              "button ok 2 6 \"OK\" default");
    event.row = 6 + 1 + 3;
    event.clicks = 2;
    layer_stack_event(&fx.stack, &event);
    CHECK(dialog_done(fx.dialog) == 0);
    close_fixture(&fx);
}


/* The wheel does not scroll a list while mouse::enable is false (C155). */
static void
test_list_wheel_off(void)
{
    struct fixture fx;

    open_sample(&fx);
    mouse_set_wheel_enabled(0);
    mouse(&fx, LAYER_PRESS, 5, CELL_X(5), CELL_Y(9));
    mouse(&fx, LAYER_PRESS, 5, CELL_X(5), CELL_Y(9));
    CHECK(row_has(&fx, 9, "one"));
    mouse_set_wheel_enabled(1);
    mouse(&fx, LAYER_PRESS, 5, CELL_X(5), CELL_Y(9));
    CHECK(row_has(&fx, 9, "three"));
}


static void
test_list_mouse(void)
{
    struct fixture fx;
    const struct screen *surface;
    int bar;

    open_sample(&fx);
    surface = fx.layer->surface;
    bar = 2 + 19;

    /* A click selects an item and gives the focus. */
    click(&fx, CELL_X(5), CELL_Y(9));
    CHECK_TEXT(text_of(&fx, "items"), "two");
    click(&fx, CELL_X(5), CELL_Y(11));
    CHECK_TEXT(text_of(&fx, "items"), "four");
    type(&fx, "x");
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "items"), "five");

    /* The wheel scrolls the view, not the selection. */
    mouse(&fx, LAYER_PRESS, 4, CELL_X(5), CELL_Y(9));
    CHECK_TEXT(text_of(&fx, "items"), "five");
    CHECK(row_has(&fx, 9, "one"));
    mouse(&fx, LAYER_PRESS, 5, CELL_X(5), CELL_Y(9));
    CHECK(row_has(&fx, 9, "three"));
    CHECK(row_has(&fx, 12, "six"));
    mouse(&fx, LAYER_PRESS, 5, CELL_X(5), CELL_Y(9));
    CHECK(row_has(&fx, 9, "three"));
    mouse(&fx, LAYER_PRESS, 4, CELL_X(5), CELL_Y(9));
    mouse(&fx, LAYER_PRESS, 4, CELL_X(5), CELL_Y(9));
    CHECK(row_has(&fx, 9, "one"));
    CHECK_TEXT(text_of(&fx, "items"), "five");

    /* The wheel over something else does nothing. */
    mouse(&fx, LAYER_PRESS, 5, CELL_X(5), CELL_Y(0));
    CHECK(row_has(&fx, 9, "one"));

    /* The bar: the arrows, the track and the thumb. */
    CHECK(screen_cell(surface, bar, 9)->ch == '^');
    CHECK(screen_cell(surface, bar, 12)->ch == 'v');
    CHECK(screen_cell(surface, bar, 10)->ch == 0x2588);
    CHECK(screen_cell(surface, bar, 11)->ch == 0x2591);
    click(&fx, CELL_X(19), CELL_Y(11));
    CHECK(row_has(&fx, 9, "two"));
    CHECK(screen_cell(surface, bar, 10)->ch == 0x2588);
    click(&fx, CELL_X(19), CELL_Y(11));
    CHECK(row_has(&fx, 9, "three"));
    CHECK(screen_cell(surface, bar, 11)->ch == 0x2588);
    CHECK(screen_cell(surface, bar, 10)->ch == 0x2591);
    click(&fx, CELL_X(19), CELL_Y(11));
    CHECK(row_has(&fx, 9, "three"));
    click(&fx, CELL_X(19), CELL_Y(8));
    CHECK(row_has(&fx, 9, "two"));
    click(&fx, CELL_X(19), CELL_Y(8));
    CHECK(row_has(&fx, 9, "one"));
    click(&fx, CELL_X(19), CELL_Y(8));
    CHECK(row_has(&fx, 9, "one"));

    /* The track: a page down when the click is below the thumb, a page up
     * when it is above. */
    click(&fx, CELL_X(19), CELL_Y(10));
    CHECK(row_has(&fx, 9, "three"));
    click(&fx, CELL_X(19), CELL_Y(9));
    CHECK(row_has(&fx, 9, "one"));
    CHECK_TEXT(text_of(&fx, "items"), "five");

    /* Dragging the thumb. */
    mouse(&fx, LAYER_PRESS, 1, CELL_X(19), CELL_Y(9));
    CHECK(row_has(&fx, 9, "one"));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(19), CELL_Y(11));
    CHECK(row_has(&fx, 9, "three"));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(19), CELL_Y(10));
    CHECK(row_has(&fx, 9, "three"));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(19), CELL_Y(9));
    CHECK(row_has(&fx, 9, "one"));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(19), CELL_Y(20));
    CHECK(row_has(&fx, 9, "three"));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(19), CELL_Y(0));
    CHECK(row_has(&fx, 9, "one"));
    mouse(&fx, LAYER_RELEASE, 1, CELL_X(19), CELL_Y(11));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(19), CELL_Y(11));
    CHECK(row_has(&fx, 9, "one"));
    close_fixture(&fx);

    /* A list with fewer items than rows: the bar does not move it, and a
     * click below the last item selects nothing.  This dialog is not as high
     * as the first, so it is at another place. */
    open_text(&fx, "dialog 20 7 \"t\"\nlist l 0 0 10 5 \"a\" \"b\"\n"
              "button ok 0 6 \"OK\" default");
    {
        int ox = fx.layer->x + 2;
        int oy = fx.layer->y + 1;

        mouse(&fx, LAYER_PRESS, 5, ox + 2, oy + 1);
        CHECK(row_has(&fx, 1, "a"));
        click(&fx, ox + 9, oy + 4);
        click(&fx, ox + 9, oy + 0);
        click(&fx, ox + 9, oy + 2);
        mouse(&fx, LAYER_PRESS, 1, ox + 9, oy + 1);
        mouse(&fx, LAYER_MOVE, 0, ox + 9, oy + 3);
        CHECK(row_has(&fx, 1, "a"));
        mouse(&fx, LAYER_RELEASE, 1, ox + 9, oy + 3);
        CHECK_TEXT(text_of(&fx, "l"), "a");
        click(&fx, ox + 2, oy + 3);
        CHECK_TEXT(text_of(&fx, "l"), "a");
        click(&fx, ox + 2, oy + 2);
        CHECK_TEXT(text_of(&fx, "l"), "a");
        click(&fx, ox + 2, oy + 1);
        CHECK_TEXT(text_of(&fx, "l"), "b");
        click(&fx, ox + 2, oy + 0);
        CHECK_TEXT(text_of(&fx, "l"), "a");
    }
    close_fixture(&fx);
}


static void
test_mouse(void)
{
    struct fixture fx;

    /* A click in an edit field puts the cursor there. */
    open_sample(&fx);
    click(&fx, CELL_X(9), CELL_Y(0));
    type(&fx, "X");
    CHECK_TEXT(text_of(&fx, "name"), "bXob");
    click(&fx, CELL_X(8 + 15), CELL_Y(0));
    type(&fx, "Y");
    CHECK_TEXT(text_of(&fx, "name"), "bXobY");
    click(&fx, CELL_X(8), CELL_Y(1));
    type(&fx, "1");
    CHECK_TEXT(text_of(&fx, "count"), "142");

    /* A click on a check box, on a radio button, on text and outside. */
    click(&fx, CELL_X(3), CELL_Y(5));
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    click(&fx, CELL_X(12), CELL_Y(5));
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    click(&fx, CELL_X(40), CELL_Y(5));
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    click(&fx, CELL_X(9), CELL_Y(5));
    CHECK_TEXT(text_of(&fx, "opt"), "0");
    click(&fx, CELL_X(15), CELL_Y(6));
    CHECK_TEXT(text_of(&fx, "color"), "green");
    click(&fx, CELL_X(1), CELL_Y(0));
    type(&fx, "k");
    CHECK_TEXT(text_of(&fx, "count"), "142");
    click(&fx, 1, 1);
    click(&fx, ORIGIN_X, ORIGIN_Y);
    CHECK(dialog_done(fx.dialog) == 0);

    /* Other buttons do nothing; a release alone does nothing. */
    mouse(&fx, LAYER_PRESS, 3, CELL_X(2), CELL_Y(12));
    mouse(&fx, LAYER_PRESS, 2, CELL_X(2), CELL_Y(12));
    mouse(&fx, LAYER_RELEASE, 1, CELL_X(2), CELL_Y(12));
    mouse(&fx, LAYER_MOVE, 0, CELL_X(2), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 0);

    /* The buttons. */
    click(&fx, CELL_X(3), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 1);
    CHECK_TEXT(dialog_button(fx.dialog), "ok");
    close_fixture(&fx);

    open_sample(&fx);
    click(&fx, CELL_X(20), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "cancel");
    close_fixture(&fx);

    /* A click on the edge of a button works; one past does not. */
    open_sample(&fx);
    click(&fx, CELL_X(8), CELL_Y(12));
    click(&fx, CELL_X(13), CELL_Y(12));
    click(&fx, CELL_X(14 + 10), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 0);
    click(&fx, CELL_X(14 + 9), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    close_fixture(&fx);

    /* The integer field is checked by a click on OK. */
    open_sample(&fx);
    click(&fx, CELL_X(8), CELL_Y(1));
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "End");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    click(&fx, CELL_X(3), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 0);
    CHECK(row_has(&fx, 14, "Field count needs a number."));
    close_fixture(&fx);
}


static void
test_files(void)
{
    struct fixture fx;
    char saved[PATH_MAX];

    CHECK(getcwd(saved, sizeof saved) != NULL);
    CHECK(chdir(root) == 0);
    open_text(&fx, "dialog 30 4 \"Files\"\n"
              "edit f 0 0 20 file \"al\"\n"
              "edit g 0 1 20 string \"\"\n"
              "button ok 0 3 \"OK\" default");
    key(&fx, "End");

    /* Tab completes as far as the names agree. */
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "f"), "alpha.");
    CHECK(fx.stack.count == 1);

    /* The second Tab shows the menu; a choice is taken. */
    key(&fx, "Tab");
    CHECK(fx.stack.count == 2);
    key(&fx, "Down");
    key(&fx, "Enter");
    CHECK(fx.stack.count == 1);
    CHECK_TEXT(text_of(&fx, "f"), "alpha.txt");
    CHECK(dialog_done(fx.dialog) == 0);

    /* With one name, it is completed whole. */
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    type(&fx, "be");
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "f"), "beta");

    /* Nothing to complete: Tab moves to the next control. */
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "f"), "beta");
    type(&fx, "z");
    CHECK_TEXT(text_of(&fx, "g"), "z");
    key(&fx, "Shift-Tab");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "End");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    type(&fx, "q");
    key(&fx, "Tab");
    type(&fx, "w");
    CHECK_TEXT(text_of(&fx, "f"), "q");
    CHECK_TEXT(text_of(&fx, "g"), "zw");

    /* A menu which is closed with the mouse leaves the text. */
    key(&fx, "Shift-Tab");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    key(&fx, "End");
    key_mods(&fx, "Ctrl-u", "\025", MOD_CTRL);
    type(&fx, "dir");
    key(&fx, "Tab");
    CHECK_TEXT(text_of(&fx, "f"), "dir");
    key(&fx, "Tab");
    CHECK(fx.stack.count == 2);
    click(&fx, 1, 1);
    CHECK(fx.stack.count == 1);
    CHECK_TEXT(text_of(&fx, "f"), "dir");
    close_fixture(&fx);

    /* A file field takes any text; a string field does not complete. */
    open_text(&fx, "dialog 30 2 \"Files\"\n"
              "edit g 0 0 20 string \"al\"\n"
              "edit h 0 1 20 string \"x\"");
    key(&fx, "End");
    key(&fx, "Tab");
    type(&fx, "k");
    CHECK_TEXT(text_of(&fx, "g"), "al");
    CHECK_TEXT(text_of(&fx, "h"), "xk");
    close_fixture(&fx);
    CHECK(chdir(saved) == 0);
}


static void
test_edit_scroll(void)
{
    struct fixture fx;

    open_text(&fx, "dialog 30 2 \"Scroll\"\n"
              "edit a 2 0 10 string \"0123456789abcdefghij\"\n"
              "edit m 2 1 10 list \"p\" \"p\" \"q\"");
    key(&fx, "End");

    /* The end of a long text is shown, with the cursor after it. */
    CHECK(row_has(&fx, 1, "bcdefghij"));
    CHECK(row_has(&fx, 1, "abcdefghij") == 0);
    CHECK(cell_bg(screen_cell(fx.layer->surface, 4 + 9, 1)) ==
          role_fg(LAYER_FIELD));
    key(&fx, "Home");
    CHECK(row_has(&fx, 1, "0123456789"));
    CHECK(cell_bg(screen_cell(fx.layer->surface, 4, 1)) ==
          role_fg(LAYER_FIELD));
    key(&fx, "Right");
    CHECK(row_has(&fx, 1, "0123456789"));
    key(&fx, "End");
    key(&fx, "Left");
    CHECK(row_has(&fx, 1, "bcdefghij"));
    key(&fx, "Left");
    key(&fx, "Left");
    CHECK(row_has(&fx, 1, "bcdefghij"));
    type(&fx, "!");
    CHECK(row_has(&fx, 1, "bcdefg!hij"));
    close_fixture(&fx);
}


static void
test_drawing(void)
{
    struct fixture fx;
    const struct screen *surface;
    const struct cell *cell;
    char row[100];

    open_sample(&fx);
    surface = fx.layer->surface;
    CHECK(fx.layer->x == ORIGIN_X && fx.layer->y == ORIGIN_Y);
    CHECK(surface->columns == 44 && surface->rows == 16);

    /* The frame, with the title in the top. */
    CHECK(screen_cell(surface, 0, 0)->ch == 0x2554);
    CHECK(screen_cell(surface, 43, 0)->ch == 0x2557);
    CHECK(screen_cell(surface, 0, 15)->ch == 0x255a);
    CHECK(screen_cell(surface, 43, 15)->ch == 0x255d);
    CHECK(screen_cell(surface, 10, 15)->ch == 0x2550);
    CHECK(screen_cell(surface, 0, 7)->ch == 0x2551);
    CHECK(screen_cell(surface, 43, 7)->ch == 0x2551);
    row_text(&fx, 0, row, sizeof row);
    CHECK(strstr(row, " Sample ") != NULL);

    /* The text and the fields. */
    CHECK(row_has(&fx, 1, "Name:"));
    CHECK(screen_cell(surface, 2, 1)->ch == 'N');
    CHECK(cell_fg(screen_cell(surface, 2, 1)) == role_fg(LAYER_HOT));
    CHECK((screen_cell(surface, 2, 1)->attr & CELL_BOLD) != 0);
    CHECK(cell_fg(screen_cell(surface, 3, 1)) == role_fg(LAYER_TEXT));
    CHECK(screen_cell(surface, 3, 1)->attr == 0);
    CHECK(row_has(&fx, 1, "bob"));
    cell = screen_cell(surface, 10, 1);
    CHECK(cell->ch == 'b' && cell_bg(cell) == role_bg(LAYER_FOCUS));
    CHECK(cell_bg(screen_cell(surface, 13, 1)) == role_fg(LAYER_FIELD));
    CHECK(cell_bg(screen_cell(surface, 14, 1)) == role_bg(LAYER_FOCUS));
    CHECK(cell_bg(screen_cell(surface, 29, 1)) == role_bg(LAYER_FOCUS));
    CHECK(cell_bg(screen_cell(surface, 30, 1)) == role_bg(LAYER_TEXT));
    CHECK(row_has(&fx, 2, "Count:"));
    cell = screen_cell(surface, 10, 2);
    CHECK(cell->ch == '4' && cell_bg(cell) == role_bg(LAYER_FIELD));
    CHECK(cell_fg(cell) == role_fg(LAYER_FIELD));
    CHECK(cell_bg(screen_cell(surface, 15, 2)) == role_bg(LAYER_FIELD));
    CHECK(cell_bg(screen_cell(surface, 16, 2)) == role_bg(LAYER_TEXT));

    /* A list field has an arrow. */
    CHECK(row_has(&fx, 4, "slow"));
    CHECK(screen_cell(surface, 10 + 11, 4)->ch == 'v');
    CHECK(cell_bg(screen_cell(surface, 10 + 10, 4)) == role_bg(LAYER_FIELD));

    /* Check box, radio buttons, push buttons. */
    row_text(&fx, 6, row, sizeof row);
    CHECK(strncmp(row + 2, "[ ] Option", 10) == 0);
    CHECK(screen_cell(surface, 6, 6)->ch == 'O');
    CHECK(cell_fg(screen_cell(surface, 6, 6)) == role_fg(LAYER_HOT));
    row_text(&fx, 7, row, sizeof row);
    CHECK(strncmp(row + 2, "(*) Red", 7) == 0);
    CHECK(strncmp(row + 14, "( ) Green", 9) == 0);
    CHECK(strncmp(row + 26, "( ) Blue", 8) == 0);
    row_text(&fx, 13, row, sizeof row);
    CHECK(strncmp(row + 4, "  OK  ", 6) == 0);
    CHECK(strncmp(row + 16, "  Cancel  ", 10) == 0);
    CHECK(cell_bg(screen_cell(surface, 8, 13)) ==
          role_bg(ROLE_BUTTON_DEFAULT));
    CHECK(screen_cell(surface, 20, 13)->role == ROLE_BUTTON);

    /* The list box: the items, the selected one, the bar. */
    CHECK(row_has(&fx, 9, "one"));
    CHECK(row_has(&fx, 12, "four"));
    CHECK(row_has(&fx, 13, "five") == 0);
    cell = screen_cell(surface, 3, 9);
    CHECK(cell->role == LAYER_TEXT);
    cell = screen_cell(surface, 3, 10);
    CHECK(cell_bg(cell) == role_bg(LAYER_FIELD));
    CHECK(screen_cell(surface, 21, 9)->ch == '^');
    CHECK(screen_cell(surface, 21, 12)->ch == 'v');
    CHECK(screen_cell(surface, 21, 10)->ch == 0x2588);
    CHECK(screen_cell(surface, 21, 11)->ch == 0x2591);

    /* The focus is shown; the one before loses it. */
    key(&fx, "Tab");
    CHECK(cell_bg(screen_cell(surface, 10, 2)) == role_bg(LAYER_FOCUS));
    CHECK(cell_bg(screen_cell(surface, 10, 1)) == role_bg(LAYER_FIELD));
    alt(&fx, 'o');
    cell = screen_cell(surface, 2, 6);
    CHECK(cell->role == LAYER_FOCUS);
    cell = screen_cell(surface, 11, 6);
    CHECK(cell->role == LAYER_FOCUS);
    CHECK(screen_cell(surface, 12, 6)->role == LAYER_TEXT);
    row_text(&fx, 6, row, sizeof row);
    CHECK(strncmp(row + 2, "[x] Option", 10) == 0);
    cell = screen_cell(surface, 6, 6);
    CHECK(cell_fg(cell) == role_fg(LAYER_HOT));
    key(&fx, "Tab");
    key(&fx, "Tab");
    CHECK(row_has(&fx, 9, "one"));
    cell = screen_cell(surface, 3, 9);
    CHECK(cell->role == LAYER_SELECT);
    key(&fx, "Tab");
    cell = screen_cell(surface, 4, 13);
    CHECK(cell->role == ROLE_BUTTON_FOCUS);
    key(&fx, "Tab");
    cell = screen_cell(surface, 16, 13);
    CHECK(cell->role == ROLE_BUTTON_FOCUS);
    cell = screen_cell(surface, 4, 13);
    CHECK(cell_bg(cell) == role_bg(ROLE_BUTTON_DEFAULT));

    /* A radio button which is chosen. */
    alt(&fx, 'g');
    row_text(&fx, 7, row, sizeof row);
    CHECK(strncmp(row + 2, "( ) Red", 7) == 0);
    CHECK(strncmp(row + 14, "(*) Green", 9) == 0);
    close_fixture(&fx);

    /* A dialog which is wider than the screen is moved to the edge. */
    {
        char error[100];
        struct dialog *dialog;
        struct layer *layer;

        CHECK(dialog_parse("dialog 40 3 \"Wide\"\ntext 0 0 \"x\"", &dialog,
                           error, sizeof error) == 0);
        layer = dialog_open(dialog, 30, 5);
        CHECK(layer->x == 0 && layer->y == 0);
        CHECK(layer->surface->columns == 44 && layer->surface->rows == 6);
        dialog_free(dialog);

        CHECK(dialog_parse("dialog 10 3 \"\"\ntext 0 0 \"x\"", &dialog,
                           error, sizeof error) == 0);
        layer = dialog_open(dialog, 80, 24);
        CHECK(layer->x == (80 - 14) / 2 && layer->y == (24 - 6) / 2);
        dialog_free(dialog);
    }
}


static void
test_utf8(void)
{
    struct fixture fx;

    open_text(&fx, "dialog 30 5 \"\xc3\x89t\xc3\xa9\"\n"
              "text 0 0 \"&\xc3\x89t\xc3\xa9:\"\n"
              "edit e 6 0 8 string \"\xc3\xa9\xe2\x82\xac\"\n"
              "check c 0 1 \"\xc3\xa0 &\xc3\xa7\"\n"
              "list l 0 2 8 3 \"\xc3\xa9t\xc3\xa9\" \"\xe2\x82\xac\"");
    CHECK(screen_cell(fx.layer->surface, 8, 1)->ch == 0xe9);
    CHECK(screen_cell(fx.layer->surface, 9, 1)->ch == 0x20ac);
    CHECK(screen_cell(fx.layer->surface, 2, 1)->ch == 0xc9);
    CHECK(screen_cell(fx.layer->surface, 2, 1)->role == LAYER_HOT);
    CHECK(screen_cell(fx.layer->surface, 6, 2)->ch == 0xe0);
    CHECK(screen_cell(fx.layer->surface, 8, 2)->ch == 0xe7);
    CHECK(screen_cell(fx.layer->surface, 8, 2)->role == LAYER_HOT);
    CHECK_TEXT(text_of(&fx, "e"), "\xc3\xa9\xe2\x82\xac");
    key(&fx, "End");
    key(&fx, "Backspace");
    CHECK_TEXT(text_of(&fx, "e"), "\xc3\xa9");
    type(&fx, "\xf0\x9f\x98\x80");
    CHECK_TEXT(text_of(&fx, "e"), "\xc3\xa9\xf0\x9f\x98\x80");
    CHECK(screen_cell(fx.layer->surface, 9, 1)->ch == 0x1f600);

    /* The hot key which is not ASCII. */
    key_mods(&fx, "Alt-\xc3\xa7", "\xc3\xa7", MOD_ALT);
    CHECK_TEXT(text_of(&fx, "c"), "1");
    key_mods(&fx, "Alt-\xc3\x89", "\xc3\x89", MOD_ALT);
    type(&fx, "k");
    CHECK_TEXT(text_of(&fx, "e"), "\xc3\xa9\xf0\x9f\x98\x80" "k");
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Down");
    CHECK_TEXT(text_of(&fx, "l"), "\xe2\x82\xac");
    close_fixture(&fx);
}


static void
test_values(void)
{
    struct fixture fx;
    char text[300];
    int64_t value;
    char one[] = "uno";
    char two[] = "dos";
    char *items[] = { one, two };

    open_sample(&fx);

    /* Edit fields. */
    CHECK(dialog_set_text(fx.dialog, "name", "new name") == 0);
    CHECK_TEXT(text_of(&fx, "name"), "new name");
    CHECK(dialog_set_text(fx.dialog, "name", "") == 0);
    CHECK_TEXT(text_of(&fx, "name"), "");
    CHECK(dialog_set_int(fx.dialog, "name", -7) == 0);
    CHECK_TEXT(text_of(&fx, "name"), "-7");
    CHECK(dialog_set_text(fx.dialog, "count", "17") == 0);
    CHECK(number_of(&fx, "count") == 17);
    CHECK(dialog_set_text(fx.dialog, "count", "") == 0);
    CHECK(number_of(&fx, "count") == 0);
    CHECK(dialog_set_text(fx.dialog, "count", "1x") != 0);
    CHECK(dialog_set_text(fx.dialog, "count", "12345678901234567890") != 0);
    CHECK(dialog_set_int(fx.dialog, "count", 99) == 0);
    CHECK_TEXT(text_of(&fx, "count"), "99");
    CHECK(dialog_set_int(fx.dialog, "count", -99) == 0);
    CHECK_TEXT(text_of(&fx, "count"), "-99");
    CHECK(dialog_set_int(fx.dialog, "count", INT64_MAX) != 0);
    CHECK(dialog_set_int(fx.dialog, "count", 123456789012345678LL) == 0);
    CHECK_TEXT(text_of(&fx, "count"), "123456789012345678");
    CHECK(dialog_set_text(fx.dialog, "file", "some/where") == 0);
    CHECK_TEXT(text_of(&fx, "file"), "some/where");

    /* A text which is longer than the line is cut. */
    {
        char big[PROMPT_MAX * 2];

        memset(big, 'b', sizeof big);
        big[sizeof big - 1] = '\0';
        CHECK(dialog_set_text(fx.dialog, "name", big) == 0);
        CHECK(strlen(text_of(&fx, "name")) == PROMPT_MAX - 1);
    }

    /* A list field takes one of its items. */
    CHECK(dialog_set_text(fx.dialog, "mode", "medium") == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "medium");
    CHECK(dialog_set_text(fx.dialog, "mode", "other") != 0);
    CHECK_TEXT(text_of(&fx, "mode"), "medium");
    CHECK(dialog_set_int(fx.dialog, "mode", 2) == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "fast");
    CHECK(dialog_set_int(fx.dialog, "mode", 0) != 0);
    CHECK(dialog_set_int(fx.dialog, "mode", 4) != 0);
    CHECK(dialog_set_int(fx.dialog, "mode", -1) != 0);
    CHECK_TEXT(text_of(&fx, "mode"), "fast");

    /* A check box. */
    CHECK(dialog_set_text(fx.dialog, "opt", "1") == 0);
    CHECK(number_of(&fx, "opt") == 1);
    CHECK(dialog_set_text(fx.dialog, "opt", "0") == 0);
    CHECK(number_of(&fx, "opt") == 0);
    CHECK(dialog_set_text(fx.dialog, "opt", "yes") != 0);
    CHECK(dialog_set_int(fx.dialog, "opt", 5) == 0);
    CHECK_TEXT(text_of(&fx, "opt"), "1");
    CHECK(dialog_set_int(fx.dialog, "opt", 0) == 0);
    CHECK_TEXT(text_of(&fx, "opt"), "0");

    /* Radio buttons. */
    CHECK(dialog_set_text(fx.dialog, "color", "blue") == 0);
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    CHECK(number_of(&fx, "color") == 3);
    CHECK(dialog_set_text(fx.dialog, "color", "pink") != 0);
    CHECK_TEXT(text_of(&fx, "color"), "blue");
    CHECK(dialog_set_int(fx.dialog, "color", 2) == 0);
    CHECK_TEXT(text_of(&fx, "color"), "green");
    CHECK(dialog_set_int(fx.dialog, "color", 4) != 0);
    CHECK(dialog_set_int(fx.dialog, "color", 0) != 0);
    CHECK_TEXT(text_of(&fx, "color"), "green");

    /* A list box. */
    CHECK(dialog_set_text(fx.dialog, "items", "five") == 0);
    CHECK(number_of(&fx, "items") == 5);
    CHECK(row_has(&fx, 12, "five"));
    CHECK(dialog_set_text(fx.dialog, "items", "seven") != 0);
    CHECK(dialog_set_int(fx.dialog, "items", 2) == 0);
    CHECK_TEXT(text_of(&fx, "items"), "two");
    CHECK(dialog_set_int(fx.dialog, "items", 0) == 0);
    CHECK_TEXT(text_of(&fx, "items"), "");
    CHECK(number_of(&fx, "items") == 0);
    CHECK(dialog_set_int(fx.dialog, "items", 7) != 0);
    CHECK(dialog_set_int(fx.dialog, "items", -1) != 0);
    CHECK(dialog_set_items(fx.dialog, "items", items, 2) == 0);
    CHECK_TEXT(text_of(&fx, "items"), "uno");
    CHECK(dialog_set_int(fx.dialog, "items", 2) == 0);
    CHECK_TEXT(text_of(&fx, "items"), "dos");
    CHECK(dialog_set_items(fx.dialog, "items", items, 0) == 0);
    CHECK(number_of(&fx, "items") == 0);
    CHECK_TEXT(text_of(&fx, "items"), "");

    /* The items of a list field; the text is kept if it is one of them. */
    CHECK(dialog_set_items(fx.dialog, "mode", items, 2) == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "uno");
    CHECK(dialog_set_text(fx.dialog, "mode", "dos") == 0);
    CHECK(dialog_set_items(fx.dialog, "mode", items, 2) == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "dos");
    CHECK(number_of(&fx, "mode") == 2);
    CHECK(dialog_set_items(fx.dialog, "mode", items, 0) == 0);
    CHECK_TEXT(text_of(&fx, "mode"), "");
    CHECK(number_of(&fx, "mode") == 0);

    /* Things which have no items or no value. */
    CHECK(dialog_set_items(fx.dialog, "name", items, 2) != 0);
    CHECK(dialog_set_items(fx.dialog, "color", items, 2) != 0);
    CHECK(dialog_set_items(fx.dialog, "nothing", items, 2) != 0);
    CHECK(dialog_set_text(fx.dialog, "ok", "x") != 0);
    CHECK(dialog_set_int(fx.dialog, "ok", 1) != 0);
    CHECK(dialog_set_text(fx.dialog, "nothing", "x") != 0);
    CHECK(dialog_set_int(fx.dialog, "nothing", 1) != 0);
    CHECK(dialog_get_text(fx.dialog, "cancel", text, sizeof text) != 0);
    CHECK(dialog_get_int(fx.dialog, "cancel", &value) != 0);

    /* Too many items. */
    {
        char **many = malloc(100001 * sizeof *many);
        size_t n;

        CHECK(many != NULL);
        for (n = 0; n < 100001; n++) {
            many[n] = one;
        }
        CHECK(dialog_set_items(fx.dialog, "items", many, 100001) != 0);
        CHECK(number_of(&fx, "items") == 0);
        CHECK(dialog_set_items(fx.dialog, "items", many, 100000) == 0);
        CHECK(dialog_set_int(fx.dialog, "items", 100000) == 0);
        free(many);
    }

    /* A short buffer cuts the text. */
    {
        char small[4];

        CHECK(dialog_set_text(fx.dialog, "name", "abcdef") == 0);
        CHECK(dialog_get_text(fx.dialog, "name", small, sizeof small) == 0);
        CHECK_TEXT(small, "abc");
    }
    close_fixture(&fx);
}


static void
test_degenerate(void)
{
    struct fixture fx;

    /* A dialog with no control which can have the focus. */
    open_text(&fx, "dialog 10 2 \"t\"\ntext 0 0 \"x &y\"");
    key(&fx, "Tab");
    key(&fx, "Shift-Tab");
    key(&fx, "Enter");
    type(&fx, "abc");
    alt(&fx, 'y');
    click(&fx, CELL_X(1) - 2, CELL_Y(0) - 1);
    CHECK(dialog_done(fx.dialog) == 0);
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) == 1 && dialog_accepted(fx.dialog) == 0);
    close_fixture(&fx);

    /* A dialog with no controls at all. */
    open_text(&fx, "dialog 10 2 \"t\"");
    key(&fx, "Tab");
    key(&fx, "Enter");
    key(&fx, "Down");
    click(&fx, 40, 12);
    mouse(&fx, LAYER_PRESS, 5, 40, 12);
    mouse(&fx, LAYER_MOVE, 0, 40, 12);
    CHECK(dialog_done(fx.dialog) == 0);
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) == 1);
    close_fixture(&fx);

    /* A list field with a popup closed by the dialog; a dialog which is
     * freed with a menu open. */
    open_text(&fx, "dialog 20 2 \"t\"\nedit m 0 0 8 list \"a\" \"a\" \"b\"");
    key_mods(&fx, "Alt-Down", "", MOD_ALT);
    CHECK(fx.stack.count == 2);
    close_fixture(&fx);

    /* A dialog which is not on a stack gives no menu. */
    {
        struct dialog *dialog;
        struct layer *layer;
        struct layer_event event;
        char error[100];

        CHECK(dialog_parse("dialog 20 2 \"t\"\nedit m 0 0 8 list \"a\" \"a\" "
                           "\"b\"", &dialog, error, sizeof error) == 0);
        layer = dialog_open(dialog, 80, 24);
        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_KEY;
        snprintf(event.name, sizeof event.name, "Alt-Down");
        event.mods = MOD_ALT;
        layer->ops->key(layer, &event);
        CHECK(dialog_done(dialog) == 0);
        dialog_free(dialog);
    }
}


static void
test_host(void)
{
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct dialog *dialog;
    struct layer *layer;
    char error[100];
    char text[300];
    int64_t value;

    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    CHECK(dialog_parse(sample, &dialog, error, sizeof error) == 0);

    /* A person fills in the dialog: the keys and a click. */
    script_reset(&script);
    script_type(&script, "ny");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Ctrl-u", "\025", MOD_CTRL);
    script_key(&script, "End", "", 0);
    script_key(&script, "Ctrl-u", "\025", MOD_CTRL);
    script_type(&script, "5");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "space", " ", 0);
    script_mouse(&script, LAYER_PRESS, 1, CELL_X(15), CELL_Y(6));
    script_mouse(&script, LAYER_RELEASE, 1, CELL_X(15), CELL_Y(6));
    script_mouse(&script, LAYER_PRESS, 1, CELL_X(5), CELL_Y(10));
    script_mouse(&script, LAYER_RELEASE, 1, CELL_X(5), CELL_Y(10));
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "q", "q", 0);
    layer = dialog_open(dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(layer != NULL);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(dialog_done(dialog) == 1 && dialog_accepted(dialog) == 1);
    CHECK_TEXT(dialog_button(dialog), "ok");
    CHECK(dialog_get_text(dialog, "name", text, sizeof text) == 0);
    CHECK_TEXT(text, "bobny");
    CHECK(dialog_get_int(dialog, "count", &value) == 0 && value == 5);
    CHECK(dialog_get_text(dialog, "mode", text, sizeof text) == 0);
    CHECK_TEXT(text, "fast");
    CHECK(dialog_get_int(dialog, "opt", &value) == 0 && value == 1);
    CHECK(dialog_get_text(dialog, "color", text, sizeof text) == 0);
    CHECK_TEXT(text, "green");
    CHECK(dialog_get_text(dialog, "items", text, sizeof text) == 0);
    CHECK_TEXT(text, "three");
    CHECK(script.next == script.count - 1);
    CHECK(stack.count == 0);

    /* The events end: the dialog was not answered. */
    script_reset(&script);
    script_type(&script, "x");
    layer = dialog_open(dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(dialog_done(dialog) == 0 && dialog_accepted(dialog) == 0);
    CHECK_TEXT(dialog_button(dialog), "");
    CHECK(stack.count == 0);

    /* A menu which is open when the events end. */
    script_reset(&script);
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Alt-Down", "", MOD_ALT);
    layer = dialog_open(dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(stack.count == 0);
    dialog_free(dialog);
}


static void
make_file(const char *name)
{
    char path[PATH_MAX * 2];
    FILE *stream;

    snprintf(path, sizeof path, "%s/%s", root, name);
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fclose(stream);
    }
}


static void
remove_tree(const char *path)
{
    DIR *stream = opendir(path);
    struct dirent *entry;

    if (stream == NULL) {
        unlink(path);

        return;
    }
    while ((entry = readdir(stream)) != NULL) {
        char child[PATH_MAX * 2];

        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
        remove_tree(child);
    }
    closedir(stream);
    rmdir(path);
}



/* ---- Swatches: text in two DOS colors (worklist C38) ---- */

static const char *swatch_dialog =
    "dialog 40 8 \"Swatches\"\n"
    "edit fg 0 0 4 int \"3\"\n"
    "edit bg 6 0 4 int \"5\"\n"
    "edit name 12 0 10 string \"x\"\n"
    "swatch fixed 0 2 6 \"ab\" 14 1\n"
    "swatch same 0 3 6 \"cd\" fg bg\n"
    "swatch plain 0 4 6 \"ef\" dialog dialog\n"
    "swatch mixed 8 2 6 \"gh\" 2 bg press\n"
    "swatch fieldfg 8 3 6 \"ij\" fg dialog press\n"
    "button ok 2 6 \"OK\" default\n"
    "button cancel 14 6 \"Cancel\" cancel\n";


static void
test_swatch_parse(void)
{
    static const char *const cases[][2] = {
        { "dialog 20 4 \"T\"\nswatch s 0 0 4 \"ab\" 1\n",
          "line 2: the background color is expected" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 4 \"ab\" 16 1\n",
          "line 2: a color is a number from 0 to 15" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 4 \"ab\" 1 123\n",
          "line 2: a color is a number from 0 to 15" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 4 \"ab\" 1 x\n",
          "line 2: x is not an int or color field defined above" },
        { "dialog 20 4 \"T\"\nedit s 0 0 4 string \"\"\n"
          "swatch t 0 1 4 \"ab\" 1 s\n",
          "line 3: s is not an int or color field defined above" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 4 \"ab\" 1 2\n"
          "swatch s 0 1 4 \"ab\" 1 2\n",
          "line 3: the name s is used twice" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 0 \"\" 1 2\n",
          "line 2: a swatch is at least 1 wide" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 2 \"abc\" 1 2\n",
          "line 2: the text is wider than the swatch" },
        { "dialog 20 4 \"T\"\nswatch s 0 0 4 \"ab\" 1 2 push\n",
          "line 2: unexpected push" },
        { "dialog 20 4 \"T\"\nswatch s 18 0 4 \"ab\" 1 2\n",
          "line 2: the control does not fit in the dialog" },
        { "dialog 20 4 \"T\"\nswatch 1-x 0 0 4 \"ab\" 1 2\n",
          "line 2: the name must be letters, digits and underscores, "
          "31 at most" }
    };
    size_t i;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct dialog *dialog = NULL;
        char error[200];

        CHECK(dialog_parse(cases[i][0], &dialog, error, sizeof error) != 0);
        CHECK(dialog == NULL);
        if (strcmp(error, cases[i][1]) != 0) {
            printf("swatch case %zu: got \"%s\", wanted \"%s\"\n", i, error,
                   cases[i][1]);
            failures++;
        }
    }
}


/* The dialog of the swatches is 44 by 11 cells with its frame: its layer is
 * at column 18, row 6 of the screen. */
#define SWATCH_X(x) (18 + 2 + (x))
#define SWATCH_Y(y) (6 + 1 + (y))


/* The cell of the layer at a place of the inside of the dialog. */
static const struct cell *
inside(const struct fixture *fx, int x, int y)
{
    return screen_cell(fx->layer->surface, x + 2, y + 1);
}


/* A text as wide as the swatch fits. */
static void
test_swatch_fit(void)
{
    struct dialog *dialog = NULL;
    char error[200];

    CHECK(dialog_parse("dialog 20 4 \"T\"\nswatch s 0 0 2 \"ab\" 1 2\n",
                       &dialog, error, sizeof error) == 0);
    dialog_free(dialog);
    dialog = NULL;
    CHECK(dialog_parse("dialog 20 4 \"T\"\nswatch s 0 0 2 \"\" 1 2\n",
                       &dialog, error, sizeof error) == 0);
    dialog_free(dialog);
}


static void
test_swatch(void)
{
    struct fixture fx;
    char name[DIALOG_LABEL];
    int64_t value = 0;

    open_text(&fx, swatch_dialog);
    CHECK(fx.layer->x == 18 && fx.layer->y == 6);

    /* Constant colors, from the number, with the text and the fill. */
    CHECK(inside(&fx, 0, 2)->ch == 'a' && inside(&fx, 1, 2)->ch == 'b');
    CHECK(cell_fg(inside(&fx, 0, 2)) == pal(14) &&
          cell_bg(inside(&fx, 0, 2)) == pal(1));
    CHECK(inside(&fx, 2, 2)->ch == ' ' &&
          cell_bg(inside(&fx, 5, 2)) == pal(1));
    CHECK(inside(&fx, 6, 2)->role == LAYER_TEXT);

    /* The colors of the fields, and a swatch which is the dialog. */
    CHECK(cell_fg(inside(&fx, 0, 3)) == 3 && cell_bg(inside(&fx, 0, 3)) == 5);
    CHECK(cell_fg(inside(&fx, 0, 4)) == role_fg(LAYER_TEXT));
    CHECK(cell_bg(inside(&fx, 0, 4)) == role_bg(LAYER_TEXT));
    CHECK(cell_fg(inside(&fx, 8, 2)) == pal(2) &&
          cell_bg(inside(&fx, 8, 2)) == 5);
    CHECK(cell_fg(inside(&fx, 8, 3)) == 3);
    CHECK(cell_bg(inside(&fx, 8, 3)) == role_bg(LAYER_TEXT));

    /* A swatch follows what is typed in the field which has the focus: a
     * number from 0 to 255 is the color, anything else is the dialog's. */
    key(&fx, "Backspace");
    type(&fx, "12");
    CHECK(cell_fg(inside(&fx, 0, 3)) == 12);
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    CHECK(cell_fg(inside(&fx, 0, 3)) == role_fg(LAYER_TEXT));
    type(&fx, "256");
    CHECK(cell_fg(inside(&fx, 0, 3)) == role_fg(LAYER_TEXT));
    key(&fx, "Backspace");
    type(&fx, "5");
    CHECK(cell_fg(inside(&fx, 0, 3)) == 255);
    key(&fx, "Backspace");
    type(&fx, "0");
    CHECK(cell_fg(inside(&fx, 0, 3)) == 250);
    CHECK(cell_fg(inside(&fx, 8, 3)) == 250);
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    type(&fx, "7");
    CHECK(cell_fg(inside(&fx, 0, 3)) == 7);
    CHECK(cell_bg(inside(&fx, 8, 2)) == 5);

    /* There is no value in a swatch. */
    CHECK(dialog_get_text(fx.dialog, "fixed", name, sizeof name) != 0);
    CHECK(dialog_get_int(fx.dialog, "fixed", &value) != 0);
    CHECK(dialog_set_int(fx.dialog, "fixed", 1) != 0);
    CHECK(dialog_set_text(fx.dialog, "fixed", "x") != 0);
    CHECK(dialog_set_focus(fx.dialog, "fixed") != 0);
    CHECK(dialog_set_focus(fx.dialog, "nothing") != 0);

    /* A click on a swatch which is not pressable does nothing. */
    click(&fx, SWATCH_X(1), SWATCH_Y(2));
    CHECK(!dialog_done(fx.dialog));
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "fg");

    /* Tab never stops on a swatch. */
    key(&fx, "Tab");
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "bg");
    key(&fx, "Tab");
    key(&fx, "Tab");
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "ok");
    key(&fx, "Tab");
    key(&fx, "Tab");
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "fg");
    close_fixture(&fx);
}


static void
test_swatch_press(void)
{
    struct fixture fx;
    char name[DIALOG_LABEL];

    /* A click on a pressable swatch ends the dialog at once, as a button
     * which is not a cancel button, without the check of the fields, and
     * leaves the focus where it was. */
    open_text(&fx, swatch_dialog);
    key(&fx, "Tab");
    key(&fx, "Backspace");
    type(&fx, "x");
    click(&fx, SWATCH_X(9), SWATCH_Y(2));
    CHECK(dialog_done(fx.dialog) != 0);
    CHECK(dialog_accepted(fx.dialog) != 0);
    CHECK_TEXT(dialog_button(fx.dialog), "mixed");
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "bg");
    close_fixture(&fx);

    /* The same for the other, and for a click at the edge. */
    open_text(&fx, swatch_dialog);
    click(&fx, SWATCH_X(13), SWATCH_Y(3));
    CHECK(dialog_done(fx.dialog) != 0);
    CHECK_TEXT(dialog_button(fx.dialog), "fieldfg");
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "fg");
    close_fixture(&fx);

    open_text(&fx, swatch_dialog);
    click(&fx, SWATCH_X(14), SWATCH_Y(3));
    CHECK(!dialog_done(fx.dialog));
    click(&fx, SWATCH_X(7), SWATCH_Y(3));
    CHECK(!dialog_done(fx.dialog));
    click(&fx, SWATCH_X(8), SWATCH_Y(4));
    CHECK(!dialog_done(fx.dialog));
    close_fixture(&fx);

    /* The keys do not press a swatch (Enter is the default button). */
    open_text(&fx, swatch_dialog);
    key(&fx, "Enter");
    CHECK_TEXT(dialog_button(fx.dialog), "ok");
    close_fixture(&fx);

    /* The focus of the next run: set before, used once. */
    open_text(&fx, swatch_dialog);
    CHECK(dialog_set_focus(fx.dialog, "bg") == 0);
    CHECK(dialog_focus_name(fx.dialog, name, sizeof name) == 0);
    CHECK_TEXT(name, "bg");
    key(&fx, "Esc");
    CHECK(dialog_done(fx.dialog) != 0);
    CHECK(dialog_set_focus(fx.dialog, "ok") == 0);
    fx.layer = dialog_open(fx.dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(fx.layer != NULL);
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "ok");
    key(&fx, "Esc");
    fx.layer = dialog_open(fx.dialog, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(fx.layer != NULL);
    dialog_focus_name(fx.dialog, name, sizeof name);
    CHECK_TEXT(name, "fg");
    close_fixture(&fx);

    /* A dialog with no controls has no focus. */
    open_text(&fx, "dialog 10 2 \"Empty\"\n");
    CHECK(dialog_focus_name(fx.dialog, name, sizeof name) == 1);
    CHECK_TEXT(name, "");
    close_fixture(&fx);
}


/* ---- The color grid (worklist C54) ---- */

/* A dialog of 66 by 19: two int fields, a button, a label with the hot key
 * G before the grid, and the grid at column 34.  The layer is 70 by 22 cells
 * at column 5, row 1 of the screen, so the inside starts at (7, 2). */
static const char *const grid_dialog =
    "dialog 66 19 \"Grid\"\n"
    "text 0 3 \"&Name (0-255):\"\n"
    "edit a 14 3 4 int \"3\"\n"
    "text 0 4 \"&Bee:\"\n"
    "edit b 14 4 4 int \"9\"\n"
    "button ok 0 6 \"OK\" default\n"
    "text 0 8 \"Alt-&G: the grid\"\n"
    "grid g 34 0\n";
#define GRID_X(n) (7 + 34 + ((n) % 16) * 2)
#define GRID_Y(n) (2 + (n) / 16)


static int
grid_number(const struct fixture *fx, const char *name)
{
    int64_t value = -1;

    dialog_get_int(fx->dialog, name, &value);

    return conv_int(value);
}


static void
test_grid_parse(void)
{
    static const char *const cases[][2] = {
        { "dialog 40 19 \"T\"\ngrid g 0 0\n",
          "line 2: a grid is at column 1 or more" },
        { "dialog 40 19 \"T\"\ngrid g 6 0 x\n",
          "line 2: nothing may follow a grid" },
        { "dialog 40 19 \"T\"\ngrid g 6 1\n",
          "line 2: the control does not fit in the dialog" },
        { "dialog 40 19 \"T\"\ngrid g 9 0\n",
          "line 2: the control does not fit in the dialog" },
        { "dialog 40 19 \"T\"\ngrid g 6 0\ngrid g 6 0\n",
          "line 3: the name g is used twice" },
        { "dialog 40 19 \"T\"\ngrid\n",
          "line 2: the name is expected" }
    };
    size_t i;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct dialog *dialog = NULL;
        char error[200];

        CHECK(dialog_parse(cases[i][0], &dialog, error, sizeof error) != 0);
        CHECK(dialog == NULL);
        if (strcmp(error, cases[i][1]) != 0) {
            printf("grid case %zu: got \"%s\", wanted \"%s\"\n", i, error,
                   cases[i][1]);
            failures++;
        }
    }
}


/* The color field (C106): what it takes, its value, its patch, and that the
 * grid sets it and shows its color. */
static void
test_color_field(void)
{
    static const char *const bad[] = {
        "dialog 40 19 \"T\"\ncolor c 0 0 2\n",
        "dialog 40 19 \"T\"\ncolor c 0 0 8 256\n",
        "dialog 40 19 \"T\"\ncolor c 0 0 8 red\n",
        "dialog 40 19 \"T\"\ncolor c 0 0 8 1 x\n",
        "dialog 40 19 \"T\"\ncolor c 36 0 8\n"
    };
    struct fixture fx;
    char text[16];
    int64_t value = -1;
    size_t i;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        struct dialog *dialog = NULL;
        char error[200];

        CHECK(dialog_parse(bad[i], &dialog, error, sizeof error) != 0);
        CHECK(dialog == NULL);
    }

    open_text(&fx, "dialog 66 19 \"T\"\ncolor c 14 3 8 3\n"
              "color d 14 4 8\nbutton ok 0 6 \"OK\" default\n"
              "grid g 34 0\n");
    CHECK(dialog_get_int(fx.dialog, "c", &value) == 0 && value == 3);
    CHECK(dialog_get_int(fx.dialog, "d", &value) == 0 && value == 0);
    CHECK(dialog_get_text(fx.dialog, "c", text, sizeof text) == 0);
    CHECK(strcmp(text, "3") == 0);
    CHECK(inside(&fx, 14, 3)->ch == '[' && inside(&fx, 21, 3)->ch == ']');
    CHECK(inside(&fx, 15, 3)->ch == ' ' && cell_bg(inside(&fx, 15, 3)) == 3);
    CHECK(cell_bg(inside(&fx, 20, 3)) == 3);
    CHECK(dialog_set_int(fx.dialog, "c", 256) != 0);
    CHECK(dialog_set_int(fx.dialog, "c", -1) != 0);
    CHECK(dialog_set_text(fx.dialog, "c", "pink") != 0);
    CHECK(dialog_set_int(fx.dialog, "d", 77) == 0);

    /* Down to the second field: the grid shows its color.  The space bar
     * goes to the grid, and there sets the field. */
    key(&fx, "Down");
    CHECK(grid_number(&fx, "g") == 77);
    key(&fx, "space");
    key(&fx, "Right");
    key(&fx, "Enter");
    CHECK(dialog_get_int(fx.dialog, "d", &value) == 0 && value == 78);
    CHECK(dialog_get_int(fx.dialog, "c", &value) == 0 && value == 3);

    /* A second Enter sets the same field; Shift-Tab goes to the item before
     * it, Tab to the one after it. */
    key(&fx, "Right");
    key(&fx, "Enter");
    CHECK(dialog_get_int(fx.dialog, "d", &value) == 0 && value == 79);
    {
        char name[DIALOG_LABEL];

        key(&fx, "Shift-Tab");
        dialog_focus_name(fx.dialog, name, sizeof name);
        CHECK(strcmp(name, "c") == 0);
        key(&fx, "space");
        key(&fx, "Tab");
        dialog_focus_name(fx.dialog, name, sizeof name);
        CHECK(strcmp(name, "d") == 0);
    }
    close_fixture(&fx);
}


/* A list of the roles: the two color fields it names show the colors of the
 * chosen role when the dialog opens and each time the choice moves. */
static void
test_roles_list(void)
{
    static const char *const bad[] = {
        "dialog 66 21 \"T\"\nrolelist r 0 1 30 15\n",
        "dialog 66 21 \"T\"\nrolelist r 0 1 30 15 fg\n",
        "dialog 66 21 \"T\"\nrolelist r 0 1 30 15 fg bg x\n",
        "dialog 66 21 \"T\"\nrolelist r 0 1 30 15 fg \"b g\"\n"
    };
    const struct color_scheme *scheme = colors_active();
    struct fixture fx;
    char name[DIALOG_LABEL];
    int64_t value = -1;
    size_t i;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        struct dialog *dialog = NULL;
        char error[200];

        CHECK(dialog_parse(bad[i], &dialog, error, sizeof error) != 0);
        CHECK(dialog == NULL);
    }

    open_text(&fx, "dialog 66 21 \"T\"\nrolelist roles 0 1 30 15 fg bg\n"
              "color fg 13 17 8 0\ncolor bg 13 18 8 0\n"
              "button done 22 19 \"Done\" default\n");
    CHECK(dialog_focus_name(fx.dialog, name, sizeof name) == 0);
    CHECK(strcmp(name, "roles") == 0);
    CHECK(dialog_get_int(fx.dialog, "fg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 0, 0));
    CHECK(dialog_get_int(fx.dialog, "bg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 0, 1));

    /* Down moves the choice to the role 1, Down again to the role 2, and
     * Up back to the role 1: the fields follow each move. */
    key(&fx, "Down");
    CHECK(dialog_get_int(fx.dialog, "fg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 1, 0));
    CHECK(dialog_get_int(fx.dialog, "bg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 1, 1));
    key(&fx, "Down");
    CHECK(dialog_get_int(fx.dialog, "fg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 2, 0));
    key(&fx, "Up");
    CHECK(dialog_get_int(fx.dialog, "fg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 1, 0));
    CHECK(dialog_get_int(fx.dialog, "bg", &value) == 0);
    CHECK(value == colors_role_entry(scheme, 1, 1));

    /* A key which does not move the choice leaves the fields as they are. */
    CHECK(dialog_set_int(fx.dialog, "fg", 77) == 0);
    key(&fx, "Tab");
    key(&fx, "Shift-Tab");
    CHECK(dialog_get_int(fx.dialog, "fg", &value) == 0 && value == 77);
    close_fixture(&fx);
}


/* All 256 colors are drawn: the front end paints each tile from the color
 * table of the screen over its two cells, and the cursor has marks at the
 * left and below. */
static void
test_grid_draw(void)
{
    struct fixture fx;
    int n;

    open_text(&fx, grid_dialog);
    CHECK(fx.layer->x == 5 && fx.layer->y == 1);
    for (n = 0; n < 256; n++) {
        CHECK(inside(&fx, 34 + (n % 16) * 2, n / 16)->ch ==
              (n == 0 ? '[' : ' '));
        CHECK(inside(&fx, 35 + (n % 16) * 2, n / 16)->ch ==
              (n == 0 ? ']' : ' '));
    }
    CHECK(fx.layer->surface->grid_table == colors_active()->table);
    CHECK(grid_number(&fx, "g") == 0);
    CHECK(inside(&fx, 33, 0)->ch == '>' && inside(&fx, 33, 1)->ch == ' ');
    CHECK(inside(&fx, 34, 16)->ch == '^' && inside(&fx, 35, 16)->ch == '^');
    CHECK(inside(&fx, 36, 16)->ch == ' ');
    CHECK(inside(&fx, 34, 17)->ch == 'C');
    CHECK(inside(&fx, 34, 18)->ch == 'E');
    close_fixture(&fx);
}


/* The text of a row of the layer, from a column, as many cells as it holds. */
static void
text_at(const struct fixture *fx, int x, int y, int count, char *text)
{
    int i;

    for (i = 0; i < count; i++) {
        text[i] = conv_char(inside(fx, x + i, y)->ch);
    }
    text[count] = '\0';
}


/* The pointer over a cell of the grid names its color under the grid: the X11
 * name when there is one, else #rrggbb; when it leaves the grid the color of
 * the cursor is named.  A layer which does not ask hears nothing of it. */
static void
test_grid_hover(void)
{
    struct color_scheme scheme;
    struct fixture fx;
    char text[40];
    int n;

    colors_default(&scheme);
    for (n = 0; n < 256; n++) {
        scheme.table[n].red = conv_uchar(n);
        scheme.table[n].green = 0;
        scheme.table[n].blue = 0;
    }
    scheme.table[40].red = 250;
    scheme.table[40].green = 128;
    scheme.table[40].blue = 114;
    scheme.table[41].red = 0x12;
    scheme.table[41].green = 0xab;
    scheme.table[41].blue = 0xcd;
    colors_activate(&scheme);
    open_text(&fx, grid_dialog);
    CHECK(fx.layer->hover != 0);

    /* The cursor is on color 0, which is black: not an X11 color by that
     * number, but (0, 0, 0) is X11 black. */
    text_at(&fx, 34, 17, 20, text);
    CHECK(strncmp(text, "Color 0  X11::black", 19) == 0);
    mouse(&fx, LAYER_HOVER, 0, GRID_X(40), GRID_Y(40));
    text_at(&fx, 34, 17, 24, text);
    CHECK(strncmp(text, "Color 40  X11::salmon", 21) == 0);
    mouse(&fx, LAYER_HOVER, 0, GRID_X(41) + 1, GRID_Y(41));
    text_at(&fx, 34, 17, 24, text);
    CHECK(strncmp(text, "Color 41  #12abcd", 17) == 0);
    CHECK(grid_number(&fx, "g") == 0);

    /* Off the grid the name is the one of the cursor again. */
    mouse(&fx, LAYER_HOVER, 0, 8, 3);
    text_at(&fx, 34, 17, 20, text);
    CHECK(strncmp(text, "Color 0  X11::black", 19) == 0);
    close_fixture(&fx);
    colors_activate(NULL);
}


/* The keys of the grid reach every color; the number is the value of the
 * grid. */
static void
test_grid_keys(void)
{
    struct fixture fx;
    int n;
    int seen[256];
    int count = 0;
    int column;

    open_text(&fx, grid_dialog);
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Tab");
    CHECK(strcmp(text_of(&fx, "b"), "9") == 0);
    key(&fx, "Right");
    CHECK(grid_number(&fx, "g") == 10);

    /* Every number can be reached: the cursor visits all 256 by rows. */
    memset(seen, 0, sizeof seen);
    key_mods(&fx, "Ctrl-Home", "", 0);
    CHECK(grid_number(&fx, "g") == 0);
    for (n = 0; n < 16; n++) {
        for (column = 0; column < 16; column++) {
            int now = grid_number(&fx, "g");

            if (seen[now] == 0) {
                seen[now] = 1;
                count++;
            }
            if (column < 15) {
                key(&fx, "Right");
            }
        }
        key(&fx, "Down");
        key(&fx, "Home");
    }
    CHECK(count == 256);
    CHECK(grid_number(&fx, "g") == 240);

    /* The ends and the pages. */
    key(&fx, "Down");
    CHECK(grid_number(&fx, "g") == 240);
    key(&fx, "Left");
    CHECK(grid_number(&fx, "g") == 240);
    key(&fx, "End");
    CHECK(grid_number(&fx, "g") == 255);
    key(&fx, "Right");
    CHECK(grid_number(&fx, "g") == 255);
    key(&fx, "PgUp");
    CHECK(grid_number(&fx, "g") == 191);
    key(&fx, "PgDn");
    CHECK(grid_number(&fx, "g") == 255);
    key(&fx, "Up");
    key(&fx, "Up");
    key(&fx, "Up");
    key(&fx, "Up");
    CHECK(grid_number(&fx, "g") == 191);
    key(&fx, "PgDn");
    CHECK(grid_number(&fx, "g") == 255);
    key_mods(&fx, "Ctrl-End", "", 0);
    CHECK(grid_number(&fx, "g") == 255);
    key_mods(&fx, "Ctrl-Home", "", 0);
    key(&fx, "Up");
    CHECK(grid_number(&fx, "g") == 0);

    /* The marks follow the cursor. */
    key(&fx, "Down");
    key(&fx, "Right");
    CHECK(grid_number(&fx, "g") == 17);
    CHECK(inside(&fx, 33, 1)->ch == '>' && inside(&fx, 33, 0)->ch == ' ');
    CHECK(inside(&fx, 36, 1)->ch == '[' && inside(&fx, 37, 1)->ch == ']');
    CHECK(inside(&fx, 34, 0)->ch == ' ' && inside(&fx, 35, 0)->ch == ' ');
    CHECK(inside(&fx, 36, 16)->ch == '^' && inside(&fx, 34, 16)->ch == ' ');
    close_fixture(&fx);
}


/* Enter in the grid sets the field which had the focus last, which stays the
 * one it sets; the dialog stays open and a number can still be typed. */
static void
test_grid_enter(void)
{
    struct fixture fx;

    open_text(&fx, grid_dialog);

    /* From the first field backwards to the grid (it is the last control). */
    key(&fx, "Shift-Tab");
    CHECK(grid_number(&fx, "g") == 3);
    CHECK(inside(&fx, 34, 18)->ch == 'E');
    key(&fx, "Right");
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) == 0);
    CHECK(grid_number(&fx, "a") == 4 && grid_number(&fx, "b") == 9);
    key(&fx, "Down");
    key(&fx, "Enter");
    CHECK(grid_number(&fx, "a") == 20 && grid_number(&fx, "b") == 9);
    key(&fx, "Down");
    key(&fx, "space");
    CHECK(grid_number(&fx, "a") == 36 && dialog_done(fx.dialog) == 0);

    /* The caption says which field Enter sets (the label to its left,
     * without the hot key mark and the range). */
    {
        char text[40];

        screen_row_text(fx.layer->surface, 1 + 18, 2 + 34, 30, text,
                        sizeof text);
        CHECK(strncmp(text, "Enter sets: Name", 16) == 0);
    }

    /* The second field by its hot key; the grid by its own. */
    key(&fx, "Alt-b");
    key(&fx, "Alt-g");
    CHECK(grid_number(&fx, "g") == 9);
    key(&fx, "Ctrl-End");
    key(&fx, "Enter");
    CHECK(grid_number(&fx, "b") == 255 && grid_number(&fx, "a") == 36);
    {
        char text[40];

        screen_row_text(fx.layer->surface, 1 + 18, 2 + 34, 30, text,
                        sizeof text);
        CHECK(strncmp(text, "Enter sets: Bee", 15) == 0);
    }

    /* A number typed in a field still works, and Enter in a field presses
     * the default button. */
    key(&fx, "Alt-n");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    key(&fx, "Backspace");
    type(&fx, "77");
    CHECK(grid_number(&fx, "a") == 77);
    key(&fx, "Enter");
    CHECK(dialog_done(fx.dialog) != 0);
    CHECK(strcmp(dialog_button(fx.dialog), "ok") == 0);
    close_fixture(&fx);

    /* The value of the grid is a color, not text. */
    open_text(&fx, grid_dialog);
    CHECK(dialog_set_int(fx.dialog, "g", 77) == 0);
    CHECK(grid_number(&fx, "g") == 77);
    CHECK(dialog_set_int(fx.dialog, "g", 256) != 0);
    CHECK(dialog_set_int(fx.dialog, "g", -1) != 0);
    CHECK(grid_number(&fx, "g") == 77);
    CHECK(dialog_set_text(fx.dialog, "g", "5") != 0);
    CHECK(strcmp(text_of(&fx, "g"), "(none)") == 0);
    close_fixture(&fx);
}


/* The mouse: a click on a cell is the answer of the field which has the
 * focus, or of the field the grid sets when the grid
 * has the focus; with the focus on a button nothing is set. */
static void
test_grid_mouse(void)
{
    struct fixture fx;

    open_text(&fx, grid_dialog);
    click(&fx, GRID_X(200), GRID_Y(200));
    CHECK(grid_number(&fx, "a") == 200 && grid_number(&fx, "b") == 9);
    CHECK(grid_number(&fx, "g") == 200);

    /* The focus stays on the field. */
    click(&fx, GRID_X(31), GRID_Y(31));
    CHECK(grid_number(&fx, "a") == 31 && grid_number(&fx, "b") == 9);
    {
        char name[DIALOG_LABEL];

        dialog_focus_name(fx.dialog, name, sizeof name);
        CHECK(strcmp(name, "a") == 0);
    }

    /* With the focus on the button, a click only moves the cursor. */
    key(&fx, "Tab");
    key(&fx, "Tab");
    click(&fx, GRID_X(5), GRID_Y(5));
    CHECK(grid_number(&fx, "a") == 31 && grid_number(&fx, "b") == 9);
    CHECK(grid_number(&fx, "g") == 5);

    /* A click on the label of a field chooses the field. */
    click(&fx, 7, 2 + 4);
    {
        char name[DIALOG_LABEL];

        dialog_focus_name(fx.dialog, name, sizeof name);
        CHECK(strcmp(name, "b") == 0);
    }
    click(&fx, GRID_X(255), GRID_Y(255));
    CHECK(grid_number(&fx, "b") == 255 && grid_number(&fx, "a") == 31);

    /* The grid with the focus: a click is the answer of its field. */
    key(&fx, "Alt-g");
    click(&fx, GRID_X(100), GRID_Y(100));
    CHECK(grid_number(&fx, "b") == 100 && dialog_done(fx.dialog) == 0);

    /* A click on the caption rows sets nothing. */
    click(&fx, GRID_X(0), 2 + 17);
    CHECK(grid_number(&fx, "b") == 100);
    close_fixture(&fx);
}



/* The controls which the dialog tells the screen (worklist C94): kind,
 * place and state of each. */
static int
find_controls(const struct fixture *fx, enum screen_control_kind kind,
              const struct screen_control **first)
{
    const struct screen *surface = fx->layer->surface;
    int count = 0;
    int i;

    for (i = 0; i < surface->control_count; i++) {
        if (surface->controls[i].kind == kind) {
            if (count == 0 && first != NULL) {
                *first = &surface->controls[i];
            }
            count++;
        }
    }

    return count;
}


static void
test_controls(void)
{
    struct fixture fx;
    const struct screen_control *control = NULL;
    const struct screen *surface;
    int accepted;

    open_sample(&fx);
    surface = fx.layer->surface;
    CHECK(find_controls(&fx, SCREEN_CTL_BUTTON, &control) == 2);
    /* The first is the default button, at its place (in the layer: the
     * margins of 2 and 1), as wide as its cells (4 and the label). */
    CHECK(control != NULL && control->column == 4 && control->row == 13);
    CHECK(control != NULL && control->width == 6 && control->height == 1);
    CHECK(control != NULL && (control->flags & SCREEN_CTL_DEFAULT) != 0);
    CHECK(control != NULL && (control->flags & SCREEN_CTL_FOCUS) == 0);
    CHECK(find_controls(&fx, SCREEN_CTL_CHECK, &control) == 1);
    CHECK(control != NULL && control->width == 3 && control->column == 2 &&
          control->row == 6 && (control->flags & SCREEN_CTL_CHECKED) == 0);
    CHECK(find_controls(&fx, SCREEN_CTL_RADIO, &control) == 3);
    CHECK(control != NULL && (control->flags & SCREEN_CTL_CHECKED) != 0);
    CHECK(find_controls(&fx, SCREEN_CTL_BAR, &control) == 1);
    CHECK(control != NULL && control->height == 4 && control->column == 21 &&
          control->row == 9 && control->start == 0 && control->length == 1);
    CHECK(find_controls(&fx, SCREEN_CTL_GRID, NULL) == 0);

    /* The check box changes with Space, and the control follows. */
    alt(&fx, 'o');
    CHECK(find_controls(&fx, SCREEN_CTL_CHECK, &control) == 1);
    CHECK(control != NULL && (control->flags & SCREEN_CTL_CHECKED) != 0);
    CHECK(control != NULL && (control->flags & SCREEN_CTL_FOCUS) != 0);

    /* The focus is on one button only. */
    key(&fx, "Tab");
    key(&fx, "Tab");
    key(&fx, "Tab");
    CHECK(find_controls(&fx, SCREEN_CTL_BUTTON, &control) == 2);
    CHECK(control != NULL && (control->flags & SCREEN_CTL_FOCUS) != 0);
    CHECK(control != NULL && (surface->controls[0].flags &
                              SCREEN_CTL_PRESSED) == 0);
    close_fixture(&fx);

    /* A press on a button shows it pressed and does nothing else; moving off
     * it lifts it, moving back presses it again; the release on the button
     * acts, the release elsewhere does not. */
    open_sample(&fx);
    surface = fx.layer->surface;
    mouse(&fx, LAYER_PRESS, 1, CELL_X(14), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) == 0);
    CHECK(find_controls(&fx, SCREEN_CTL_BUTTON, NULL) == 2);
    CHECK((surface->controls[surface->control_count - 1].flags &
           SCREEN_CTL_PRESSED) != 0);
    CHECK(screen_cell(surface, 16, 13)->role == ROLE_BUTTON_PRESSED);
    mouse(&fx, LAYER_MOVE, 0, CELL_X(5), CELL_Y(9));
    CHECK((surface->controls[surface->control_count - 1].flags &
           SCREEN_CTL_PRESSED) == 0);
    mouse(&fx, LAYER_MOVE, 0, CELL_X(15), CELL_Y(12));
    CHECK((surface->controls[surface->control_count - 1].flags &
           SCREEN_CTL_PRESSED) != 0);
    mouse(&fx, LAYER_MOVE, 0, CELL_X(5), CELL_Y(9));
    mouse(&fx, LAYER_RELEASE, 1, CELL_X(5), CELL_Y(9));
    CHECK(dialog_done(fx.dialog) == 0);
    CHECK((surface->controls[surface->control_count - 1].flags &
           SCREEN_CTL_PRESSED) == 0);
    mouse(&fx, LAYER_PRESS, 1, CELL_X(14), CELL_Y(12));
    mouse(&fx, LAYER_RELEASE, 1, CELL_X(15), CELL_Y(12));
    CHECK(dialog_done(fx.dialog) != 0);
    accepted = dialog_accepted(fx.dialog);
    CHECK(accepted == 0);
    CHECK_TEXT(dialog_button(fx.dialog), "cancel");
    close_fixture(&fx);
}


/* What the fake commands of a control type received, and the count of each
 * kind of call.  The context of the hooks is probe_context. */
static int probe_context;
static int probe_draws;
static int probe_keys;
static int probe_clicks;
static int probe_hovers;
static int probe_focuses;
static char probe_command[96];
static char probe_key[DIALOG_NAME];
static char probe_focused[DIALOG_NAME];
static int probe_kind;
static int probe_x;
static int probe_y;


/* A fake command of a control type.  When it is drawn it paints "Hi" in the
 * control, and every call is counted and kept.  The key a is taken by it, and
 * no other key is. */
static int
probe_call(void *context, const struct dialog *dialog, const char *command,
           enum dialog_call kind, const char *name, int x, int y,
           const char *key)
{
    CHECK(context == &probe_context);
    snprintf(probe_command, sizeof probe_command, "%s", command);
    switch (kind) {
    case DIALOG_CALL_DRAW:
        probe_draws++;
        CHECK(dialog_paint(dialog, name, 0, 0, "Hi", DIALOG_ROLE_HOT) == 0);
        break;
    case DIALOG_CALL_KEY:
        probe_keys++;
        snprintf(probe_key, sizeof probe_key, "%s", key);

        return strcmp(key, "a") == 0;
    case DIALOG_CALL_CLICK:
        probe_clicks++;
        probe_x = x;
        probe_y = y;
        break;
    case DIALOG_CALL_HOVER:
        probe_hovers++;
        probe_x = x;
        probe_y = y;
        break;
    case DIALOG_CALL_FOCUS:
        probe_focuses++;
        probe_kind = x;
        snprintf(probe_focused, sizeof probe_focused, "%s", key);
        break;
    default:
        break;
    }

    return 0;
}


/* A control of a defined type: its type is defined, replaced and checked, its
 * commands draw it and get its keys, clicks and hovers, its state is kept and
 * its text is cut at its right edge. */
static void
test_control_types(void)
{
    struct fixture fx;
    struct dialog_hooks hooks;
    struct dialog *parsed = NULL;
    const struct cell *cell;
    char error[200];
    char focus[DIALOG_NAME];
    int64_t state = 0;

    memset(&hooks, 0, sizeof hooks);
    hooks.context = &probe_context;
    hooks.call = probe_call;
    dialog_set_hooks(&hooks);
    CHECK(dialog_type_define("bad name", "probe_draw", "", "", "", "") != 0);
    CHECK(dialog_type_define("probe", "probe_draw", "probe_key",
                             "probe_click", "probe_hover",
                             "probe_focus") == 0);
    CHECK(dialog_type_define("probe", "probe_draw", "probe_key",
                             "probe_click", "probe_hover",
                             "probe_focus") == 0);
    CHECK(dialog_parse("dialog 40 8 \"P\"\n"
                       "control nosuch box 0 0 5 1\n",
                       &parsed, error, sizeof error) != 0);
    CHECK(strstr(error, "line 2: the control type is not defined") != NULL);
    CHECK(dialog_parse("dialog 40 8 \"P\"\n"
                       "control probe box 0 0 0 1\n",
                       &parsed, error, sizeof error) != 0);
    CHECK(strstr(error, "a control is at least one cell wide and high")
          != NULL);

    open_text(&fx, "dialog 40 8 \"P\"\ncontrol probe box 2 1 10 3\n"
              "button ok 2 5 \"OK\" default\n");
    CHECK(probe_draws >= 1);
    CHECK(strcmp(probe_command, "probe_draw") == 0);
    cell = inside(&fx, 2, 1);
    CHECK(cell->ch == 'H');
    CHECK(cell->role == LAYER_HOT);
    CHECK(inside(&fx, 3, 1)->ch == 'i');

    /* The focus is on the control, so its key and its mouse calls go to the
     * commands of its type.  The place of a click is in the control. */
    key(&fx, "a");
    CHECK(probe_keys == 1 && strcmp(probe_key, "a") == 0);
    CHECK(dialog_focus_name(fx.dialog, focus, sizeof focus) == 0);
    CHECK(strcmp(focus, "box") == 0);
    click(&fx, fx.layer->x + 6, fx.layer->y + 3);
    CHECK(probe_clicks == 1 && probe_x == 2 && probe_y == 1);
    mouse(&fx, LAYER_HOVER, 0, fx.layer->x + 7, fx.layer->y + 4);
    CHECK(probe_hovers == 1 && probe_x == 3 && probe_y == 2);

    /* The int state, and the text cut at the right edge of the control. */
    CHECK(dialog_state_set(fx.dialog, "box", 42) == 0);
    CHECK(dialog_state_get(fx.dialog, "box", &state) == 0 && state == 42);
    CHECK(dialog_state_get(fx.dialog, "none", &state) != 0);
    CHECK(dialog_paint(fx.dialog, "box", 8, 0, "ABCDEFG",
                       DIALOG_ROLE_TEXT) == 0);
    CHECK(inside(&fx, 10, 1)->ch == 'A');
    CHECK(inside(&fx, 11, 1)->ch == 'B');
    CHECK(inside(&fx, 12, 1)->ch != 'C');
    CHECK(dialog_paint(fx.dialog, "box", 10, 0, "x",
                       DIALOG_ROLE_TEXT) != 0);
    CHECK(dialog_paint(fx.dialog, "nosuch", 0, 0, "x",
                       DIALOG_ROLE_TEXT) != 0);
    /* Tab is not taken by the control, so the focus goes to the button, and
     * the control is told which control has the focus now. */
    key(&fx, "Tab");
    CHECK(probe_keys == 2 && strcmp(probe_key, "Tab") == 0);
    CHECK(probe_focuses == 1 && strcmp(probe_focused, "ok") == 0);
    CHECK(probe_kind == 0);
    close_fixture(&fx);
    dialog_set_hooks(NULL);
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char saved[PATH_MAX];

    snprintf(root, sizeof root, "%s/bdialXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(root) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    CHECK(getcwd(saved, sizeof saved) != NULL);
    services_start();
    prompt_set_default_services(&dialogs.services);
    make_file("alpha.txt");
    make_file("alpha.c");
    make_file("beta");
    {
        char path[PATH_MAX * 2];

        snprintf(path, sizeof path, "%s/dir1", root);
        CHECK(mkdir(path, 0700) == 0);
        snprintf(path, sizeof path, "%s/dir2", root);
        CHECK(mkdir(path, 0700) == 0);
    }

    CHECK(chdir(root) == 0);
    test_control_types();
    test_parse_errors();
    test_parse_ok();
    test_initial_values();
    test_focus();
    test_hot_keys();
    test_edit_field();
    test_edit_select();
    test_int_field();
    test_validation();
    test_buttons();
    test_check_radio();
    test_choice_field();
    test_list_box();
    test_list_type_ahead();
    test_list_alt_held();
    test_list_double_click();
    test_list_highlight();
    test_list_mouse();
    test_list_wheel_off();
    test_mouse();
    test_files();
    test_edit_scroll();
    test_drawing();
    test_utf8();
    test_values();
    test_degenerate();
    test_host();
    test_swatch_parse();
    test_swatch_fit();
    test_swatch();
    test_swatch_press();
    test_grid_parse();
    test_grid_draw();
    test_grid_hover();
    test_grid_keys();
    test_color_field();
    test_roles_list();
    test_grid_enter();
    test_grid_mouse();
    test_controls();

    CHECK(chdir(saved) == 0);
    prompt_set_default_services(NULL);
    services_stop();
    remove_tree(root);
    if (failures != 0) {
        printf("test_dialog: %d checks failed\n", failures);

        return 1;
    }
    printf("test_dialog: all checks passed\n");

    return 0;
}
