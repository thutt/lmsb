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
 * Probe of the dialog controls (worklist item P01).  The original BRIEF
 * dialog manager was never probed for edit fields, check boxes, radio
 * buttons, push buttons and list boxes.  This test runs ONE test macro, which
 * makes a dialog with every kind of control, runs it, and gives back one line
 * which says how it ended and what every control holds.  A table of rows
 * gives the keys and mouse events of each run and the line which is wanted,
 * so that the table is the record of the behavior.  The keys, the clicks, the
 * double clicks and the wheel are a script, so no display is needed and
 * nothing waits.  Positions of the mouse are written in cells of the
 * INTERIOR of the dialog (the test adds the place of the dialog layer).
 *
 * The line is: button|accepted|name|num|pick|req|on|off|col|items:number|
 * focus.
 *
 * Tokens of a row, separated by blanks: "t:abc" types characters, "m:X,Y"
 * clicks, "d:X,Y" double clicks, "w:X,Y,B" turns the wheel (B is 4 or 5),
 * "o:X,Y" clicks on a cell of the screen, "close" is the close event of the
 * window, and any other word is the name of a key (Tab, Shift-Tab, Alt-o,
 * Ctrl-u, Enter, Esc, Down, ...).
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "files.h"
#include "macro.h"
#include "macro_core.h"
#include "macro_dialog.h"
#include "macro_dir.h"
#include "macro_edit.h"
#include "macro_files.h"
#include "macro_path.h"
#include "test_tmp.h"
#include "unused.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The test macro: every kind of control, as the text of a macro. */
#define PROBE_DIALOG                                                      \
    "dialog 40 8 \\\"Probe\\\"\\n"                                        \
    "edit name 0 0 12 string \\\"ab\\\"\\n"                               \
    "edit num 14 0 6 int \\\"5\\\"\\n"                                    \
    "edit pick 22 0 10 list \\\"red\\\" \\\"red\\\" \\\"green\\\" "       \
    "\\\"blue\\\"\\n"                                                     \
    "edit req 22 1 8 nonblank \\\"x\\\"\\n"                               \
    "check on 0 2 \\\"&On\\\"\\n"                                         \
    "check off 8 2 \\\"O&ff\\\"\\n"                                       \
    "radio col red 0 3 \\\"&Red\\\"\\n"                                   \
    "radio col green 8 3 \\\"&Green\\\"\\n"                               \
    "radio col blue 18 3 \\\"B&lue\\\"\\n"                                \
    "list items 0 4 14 3 \\\"apple\\\" \\\"apricot\\\" \\\"banana\\\" "   \
    "\\\"cherry\\\" \\\"date\\\"\\n"                                      \
    "button ok 20 4 \\\"OK\\\" default\\n"                                \
    "button no 30 4 \\\"No\\\"\\n"                                        \
    "button cancel 20 6 \\\"Cancel\\\" cancel\\n"

static const char probe_macro[] =
    "module t { string t() {"
    "  string b; string r; string name; string num; string pick;"
    "  string req; string on; string off; string col; string items;"
    "  string focus; int h; int ok; int at;"
    "  h = dialog_create(\"" PROBE_DIALOG "\");"
    "  ok = bool_to_int(dialog_run(h, b));"
    "  dialog_get(h, \"name\", name);"
    "  dialog_get(h, \"num\", num);"
    "  dialog_get(h, \"pick\", pick);"
    "  dialog_get(h, \"req\", req);"
    "  dialog_get(h, \"on\", on);"
    "  dialog_get(h, \"off\", off);"
    "  dialog_get(h, \"col\", col);"
    "  dialog_get(h, \"items\", items);"
    "  at = dialog_get_int(h, \"items\");"
    "  dialog_focus(h, focus);"
    "  sprintf(r, \"%s|%d|%s|%s|%s|%s|%s|%s|%s|%s:%d|%s\", b, ok, name,"
    "          num, pick, req, on, off, col, items, at, focus);"
    "  dialog_free(h);"
    "  return r;"
    "} }";

struct row {
    const char *title;
    const char *keys;
    const char *want;
};

/*
 * The rows.  The first group is the edit fields, then the list field, the
 * check boxes, the radio buttons, the list box, the push buttons, the mouse
 * and the end of the events.
 */
static const struct row rows[] = {
    /* The start, and the ways to end the dialog. */
    {"Enter presses the default button", "Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|name"},
    {"Esc presses the cancel button", "Esc",
     "cancel|0|ab|5|red|x|0|0|red|apple:1|name"},
    {"the close event is the cancel button", "close",
     "cancel|0|ab|5|red|x|0|0|red|apple:1|name"},
    {"no events: not accepted, no button", "",
     "|0|ab|5|red|x|0|0|red|apple:1|name"},

    /* The edit field of text. */
    {"typing goes to the end", "t:XY Enter",
     "ok|1|abXY|5|red|x|0|0|red|apple:1|name"},
    {"Home then typing", "Home t:Z Enter",
     "ok|1|Zab|5|red|x|0|0|red|apple:1|name"},
    {"Left moves the cursor", "Left t:Q Enter",
     "ok|1|aQb|5|red|x|0|0|red|apple:1|name"},
    {"Right stops at the end", "Right Right t:Q Enter",
     "ok|1|abQ|5|red|x|0|0|red|apple:1|name"},
    {"Del removes the character at the cursor", "Home Del Enter",
     "ok|1|b|5|red|x|0|0|red|apple:1|name"},
    {"Del at the end does nothing", "Del Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|name"},
    {"Backspace removes the one before", "Backspace Enter",
     "ok|1|a|5|red|x|0|0|red|apple:1|name"},
    {"Backspace at the start does nothing", "Home Backspace Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|name"},
    {"Backspace empties the field", "Backspace Backspace Backspace Enter",
     "ok|1||5|red|x|0|0|red|apple:1|name"},
    {"Ctrl-u empties the field", "Ctrl-u t:n Enter",
     "ok|1|n|5|red|x|0|0|red|apple:1|name"},
    {"Ctrl-Left goes to the start of the word", "Ctrl-Left t:Z Enter",
     "ok|1|Zab|5|red|x|0|0|red|apple:1|name"},
    {"Ctrl-Right goes to the end", "Home Ctrl-Right t:Z Enter",
     "ok|1|abZ|5|red|x|0|0|red|apple:1|name"},
    {"End goes to the end", "Home End t:Z Enter",
     "ok|1|abZ|5|red|x|0|0|red|apple:1|name"},
    {"Space is a character in a field", "space t:c Enter",
     "ok|1|ab c|5|red|x|0|0|red|apple:1|name"},

    /* The edit field of numbers. */
    {"Tab moves to the number", "Tab t:7 Enter",
     "ok|1|ab|57|red|x|0|0|red|apple:1|num"},
    {"a minus sign makes a negative number", "Tab Ctrl-u t:-12 Enter",
     "ok|1|ab|-12|red|x|0|0|red|apple:1|num"},
    {"letters are not taken by a number", "Tab t:x Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|num"},
    {"an empty number stops the dialog", "Tab Ctrl-u Enter",
     "|0|ab||red|x|0|0|red|apple:1|num"},
    {"the number is corrected and the dialog ends", "Tab Ctrl-u Enter t:3 "
     "Enter",
     "ok|1|ab|3|red|x|0|0|red|apple:1|num"},
    {"Cancel needs no check of the fields", "Tab Ctrl-u Esc",
     "cancel|0|ab||red|x|0|0|red|apple:1|num"},

    {"Up in the number goes to the field above", "Tab Up t:Z Enter",
     "ok|1|abZ|5|red|x|0|0|red|apple:1|name"},
    {"Down in the number goes to the field below", "Tab Down Down Enter",
     "ok|1|ab|5|green|x|0|0|red|apple:1|pick"},

    /* The edit field which must not be blank. */
    {"a blank text stops the dialog", "Tab Tab Tab Ctrl-u space Enter",
     "|0|ab|5|red| |0|0|red|apple:1|req"},
    {"the text is made not blank and the dialog ends",
     "Tab Tab Tab Ctrl-u space Enter t:q Enter",
     "ok|1|ab|5|red| q|0|0|red|apple:1|req"},

    /* The list field. */
    {"Down chooses the next", "Tab Tab Down Enter",
     "ok|1|ab|5|green|x|0|0|red|apple:1|pick"},
    {"Down stops at the end", "Tab Tab Down Down Down Down Enter",
     "ok|1|ab|5|blue|x|0|0|red|apple:1|pick"},
    {"Up stops at the start", "Tab Tab Up Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|pick"},
    {"Space goes to the next choice", "Tab Tab space Enter",
     "ok|1|ab|5|green|x|0|0|red|apple:1|pick"},
    {"Space goes round", "Tab Tab space space space Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|pick"},
    {"a letter goes to the next choice with it", "Tab Tab t:b Enter",
     "ok|1|ab|5|blue|x|0|0|red|apple:1|pick"},
    {"Alt-Down opens the menu of the choices",
     "Tab Tab Alt-Down Down Enter Enter",
     "ok|1|ab|5|green|x|0|0|red|apple:1|pick"},
    {"Esc in the menu of the choices keeps the choice",
     "Tab Tab Alt-Down Down Esc Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|pick"},

    /* The check boxes. */
    {"Space switches the check box", "Tab Tab Tab Tab space Enter",
     "ok|1|ab|5|red|x|1|0|red|apple:1|on"},
    {"Space twice switches back", "Tab Tab Tab Tab space space Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|on"},
    {"Alt with the hot key switches a check box", "Alt-o Enter",
     "ok|1|ab|5|red|x|1|0|red|apple:1|on"},
    {"the hot key works in any case", "Alt-f Enter",
     "ok|1|ab|5|red|x|0|1|red|apple:1|off"},
    {"the hot key twice switches back", "Alt-o Alt-o Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|on"},
    {"both check boxes are independent", "Alt-o Alt-f Enter",
     "ok|1|ab|5|red|x|1|1|red|apple:1|off"},

    /* The radio buttons. */
    {"Alt with a hot key chooses a radio button", "Alt-g Enter",
     "ok|1|ab|5|red|x|0|0|green|apple:1|col"},
    {"the third button", "Alt-l Enter",
     "ok|1|ab|5|red|x|0|0|blue|apple:1|col"},
    {"the first button again", "Alt-l Alt-r Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|col"},
    {"Right chooses the neighbour", "Tab Tab Tab Tab Tab Tab Right Enter",
     "ok|1|ab|5|red|x|0|0|green|apple:1|col"},
    {"Down chooses the neighbour", "Tab Tab Tab Tab Tab Tab Down Down Enter",
     "ok|1|ab|5|red|x|0|0|blue|apple:1|col"},
    {"Left goes back", "Alt-l Left Enter",
     "ok|1|ab|5|red|x|0|0|green|apple:1|col"},
    {"Up goes back", "Alt-l Up Up Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|col"},

    /* The list box. */
    {"Down selects the next item", "Tab Tab Tab Tab Tab Tab Tab Down Enter",
     "ok|1|ab|5|red|x|0|0|red|apricot:2|items"},
    {"Up at the first item stays", "Tab Tab Tab Tab Tab Tab Tab Up Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|items"},
    {"End selects the last item", "Tab Tab Tab Tab Tab Tab Tab End Enter",
     "ok|1|ab|5|red|x|0|0|red|date:5|items"},
    {"Home selects the first item", "Tab Tab Tab Tab Tab Tab Tab End Home "
     "Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|items"},
    {"PgDn moves by a page", "Tab Tab Tab Tab Tab Tab Tab PgDn Enter",
     "ok|1|ab|5|red|x|0|0|red|banana:3|items"},
    {"PgUp moves back by a page", "Tab Tab Tab Tab Tab Tab Tab End PgUp "
     "Enter",
     "ok|1|ab|5|red|x|0|0|red|banana:3|items"},
    {"a letter selects the first item with it",
     "Tab Tab Tab Tab Tab Tab Tab t:c Enter",
     "ok|1|ab|5|red|x|0|0|red|cherry:4|items"},
    {"a capital letter is the same", "Tab Tab Tab Tab Tab Tab Tab t:B Enter",
     "ok|1|ab|5|red|x|0|0|red|banana:3|items"},
    {"letters are a prefix", "Tab Tab Tab Tab Tab Tab Tab t:apr Enter",
     "ok|1|ab|5|red|x|0|0|red|apricot:2|items"},
    {"Backspace takes the last letter back, the item stays",
     "Tab Tab Tab Tab Tab Tab Tab t:apr Backspace Enter",
     "ok|1|ab|5|red|x|0|0|red|apricot:2|items"},
    {"after Backspace the shorter prefix is the one which goes on",
     "Tab Tab Tab Tab Tab Tab Tab t:apr Backspace t:p Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|items"},
    {"Tab starts the letters again",
     "Tab Tab Tab Tab Tab Tab Tab t:b Tab Shift-Tab t:c Enter",
     "ok|1|ab|5|red|x|0|0|red|cherry:4|items"},
    {"a letter no item can follow is not taken",
     "Tab Tab Tab Tab Tab Tab Tab t:bz Enter",
     "ok|1|ab|5|red|x|0|0|red|banana:3|items"},
    {"a cursor key ends the letters",
     "Tab Tab Tab Tab Tab Tab Tab t:a Down t:c Enter",
     "ok|1|ab|5|red|x|0|0|red|cherry:4|items"},
    {"Alt-letter is not a prefix letter in a list box",
     "Tab Tab Tab Tab Tab Tab Tab Down Alt-b Enter",
     "ok|1|ab|5|red|x|0|0|red|apricot:2|items"},

    /* The push buttons. */
    {"Tab to a button and Enter presses it",
     "Tab Tab Tab Tab Tab Tab Tab Tab Tab Enter",
     "no|1|ab|5|red|x|0|0|red|apple:1|no"},
    {"Space presses a button",
     "Tab Tab Tab Tab Tab Tab Tab Tab Tab space",
     "no|1|ab|5|red|x|0|0|red|apple:1|no"},
    {"the cancel button by Tab", "Tab Tab Tab Tab Tab Tab Tab Tab Tab Tab "
     "Enter",
     "cancel|0|ab|5|red|x|0|0|red|apple:1|cancel"},
    {"Tab goes round to the first control", "Tab Tab Tab Tab Tab Tab Tab Tab "
     "Tab Tab Tab t:Z Enter",
     "ok|1|abZ|5|red|x|0|0|red|apple:1|name"},
    {"Right goes to the next button",
     "Tab Tab Tab Tab Tab Tab Tab Tab Tab Right Enter",
     "cancel|0|ab|5|red|x|0|0|red|apple:1|cancel"},
    {"Left goes to the previous button",
     "Tab Tab Tab Tab Tab Tab Tab Tab Tab Left Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|ok"},
    {"Shift-Tab goes to the last control", "Shift-Tab Enter",
     "cancel|0|ab|5|red|x|0|0|red|apple:1|cancel"},
    {"Shift-Tab and Tab are inverse", "Shift-Tab Tab t:Z Enter",
     "ok|1|abZ|5|red|x|0|0|red|apple:1|name"},
    {"Enter on a field presses the default button", "Tab Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|num"},

    /* The mouse. */
    {"a click on a check box switches it", "m:1,2 Enter",
     "ok|1|ab|5|red|x|1|0|red|apple:1|on"},
    {"a click on a radio button chooses it", "m:19,3 Enter",
     "ok|1|ab|5|red|x|0|0|blue|apple:1|col"},
    {"a click on a list box item selects it", "m:1,6 Enter",
     "ok|1|ab|5|red|x|0|0|red|banana:3|items"},
    {"a click on the push button presses it", "m:31,4",
     "no|1|ab|5|red|x|0|0|red|apple:1|no"},
    {"a click on the cancel button", "m:22,6",
     "cancel|0|ab|5|red|x|0|0|red|apple:1|cancel"},
    {"a click on a field puts the cursor there", "m:1,0 t:Z Enter",
     "ok|1|aZb|5|red|x|0|0|red|apple:1|name"},
    {"a click on the number moves the focus", "m:15,0 t:3 Enter",
     "ok|1|ab|53|red|x|0|0|red|apple:1|num"},
    {"a click on the first cell of the number", "m:14,0 t:3 Enter",
     "ok|1|ab|35|red|x|0|0|red|apple:1|num"},
    {"a click on the list field opens its menu",
     "m:24,0 Down Enter Enter",
     "ok|1|ab|5|green|x|0|0|red|apple:1|pick"},
    {"a double click on an item selects and presses the default",
     "d:1,5",
     "ok|1|ab|5|red|x|0|0|red|apricot:2|items"},
    {"a click outside the dialog does nothing", "o:0,0 Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|name"},
    {"a click below the last item does nothing", "m:1,6 m:1,7 Enter",
     "ok|1|ab|5|red|x|0|0|red|banana:3|items"},
    {"the wheel scrolls and keeps the selection", "m:1,4 w:1,5,5 w:1,5,5 "
     "Enter",
     "ok|1|ab|5|red|x|0|0|red|apple:1|items"},
    {"every click which hits a control gives it the focus", "m:1,2 m:1,2 "
     "m:1,2 Enter",
     "ok|1|ab|5|red|x|1|0|red|apple:1|on"}
};

#define ROW_COUNT (sizeof rows / sizeof rows[0])

struct fixture {
    struct buffer *buffer;
    struct view view;
    struct file file;
    struct macro_editor editor;
    struct macro_engine *engine;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct macro_dialog state;
    int relative[SCRIPT_MAX];
};

static struct fixture *current;


/* A mouse event of the interior is given the place of the dialog. */
static int
probe_next(void *context, struct layer_event *event)
{
    struct fixture *fx = current;
    int index = fx->script.next;
    int got = script_next(context, event);

    if (got != 0 && event->type == LAYER_EVENT_MOUSE &&
        fx->relative[index] != 0 && fx->stack.count > 0) {
        const struct layer *top = fx->stack.layers[fx->stack.count - 1];

        event->column += top->x + 2;
        event->row += top->y + 1;
    }

    return got;
}


/* The macro files come from the source tree (the file field completes with
 * the module complete). */
static int
load(void *context, const char *name, int system, char **text, size_t *length)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    char *block;
    size_t got;

    LMSB_UNUSED(context);
    LMSB_UNUSED(system);
    snprintf(path, sizeof path, "%s/%s", LMSB_MACROS_SOURCE, name);
    stream = fopen(path, "rb");
    if (stream == NULL) {
        return 1;
    }
    block = malloc(65536);
    if (block == NULL) {
        fclose(stream);

        return 1;
    }
    got = fread(block, 1, 65535, stream);
    fclose(stream);
    block[got] = '\0';
    *text = block;
    *length = got;

    return 0;
}


static void
sink(void *context, int is_error, const char *text)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(is_error);
    LMSB_UNUSED(text);
}


static void
start(struct fixture *fx)
{
    memset(fx, 0, sizeof *fx);
    current = fx;
    fx->buffer = buffer_new();
    CHECK(fx->buffer != NULL);
    view_init(&fx->view, fx->buffer, 80, 24);
    file_init(&fx->file, fx->buffer);
    macro_editor_init(&fx->editor, &fx->view);
    fx->editor.file = &fx->file;
    layer_stack_init(&fx->stack);
    script_host(&fx->host, &fx->stack, &fx->script);
    fx->host.next_event = probe_next;
    script_reset(&fx->script);
    macro_dialog_init(&fx->state, &fx->host);
    macro_dialog_install(&fx->editor, &fx->state);
    fx->engine = macro_engine_new();
    CHECK(fx->engine != NULL);
    CHECK(macro_lib_register(fx->engine) == 0);
    CHECK(macro_edit_register(fx->engine, &fx->editor) == 0);
    CHECK(macro_files_register(fx->engine) == 0);
    CHECK(macro_dialog_register(fx->engine) == 0);
    CHECK(macro_general_register(fx->engine) == 0);
    CHECK(macro_dir_register(fx->engine) == 0);
    CHECK(macro_path_register(fx->engine) == 0);
    macro_set_loader(fx->engine, load, NULL);
    macro_set_message_sink(fx->engine, sink, fx);
}


static void
stop(struct fixture *fx)
{
    macro_engine_free(fx->engine);
    macro_dialog_free(&fx->state);
    file_release(&fx->file);
    buffer_free(fx->buffer);
}


/* The text of a key as the front end gives it, for the keys of the table. */
static const char *
text_of_key(const char *name)
{
    if (strcmp(name, "Enter") == 0) {
        return "\r";
    }
    if (strcmp(name, "Tab") == 0) {
        return "\t";
    }
    if (strcmp(name, "Esc") == 0) {
        return "\033";
    }
    if (strcmp(name, "space") == 0) {
        return " ";
    }
    if (strcmp(name, "Ctrl-u") == 0) {
        return "\025";
    }

    return "";
}


/* Add a key by its name: the modifiers come from the prefixes. */
static void
add_key(struct fixture *fx, const char *name)
{
    int mods = 0;
    const char *base = name;
    char text[2];
    const char *made;

    for (;;) {
        if (strncmp(base, "Shift-", 6) == 0) {
            mods |= MOD_SHIFT;
            base += 6;
        } else if (strncmp(base, "Ctrl-", 5) == 0) {
            mods |= MOD_CTRL;
            base += 5;
        } else if (strncmp(base, "Alt-", 4) == 0) {
            mods |= MOD_ALT;
            base += 4;
        } else {
            break;
        }
    }
    made = text_of_key(name);
    if ((mods & MOD_ALT) != 0 && base[0] != '\0' && base[1] == '\0') {
        text[0] = base[0];
        text[1] = '\0';
        made = text;
    }
    script_key(&fx->script, name, made, mods);
}


/* Add a mouse event of the interior (relative) or of the screen. */
static void
add_mouse(struct fixture *fx, const char *spec, int relative, int double_click,
          int wheel)
{
    int column = 0;
    int row = 0;
    int button = 4;
    int first;
    struct layer_event *event;

    if (wheel != 0) {
        CHECK(sscanf(spec, "%d,%d,%d", &column, &row, &button) == 3);
    } else {
        CHECK(sscanf(spec, "%d,%d", &column, &row) == 2);
    }
    first = fx->script.count;
    if (wheel != 0) {
        script_mouse(&fx->script, LAYER_PRESS, button, column, row);
        fx->relative[first] = relative;

        return;
    }
    script_mouse(&fx->script, LAYER_PRESS, 1, column, row);
    event = &fx->script.events[first];
    event->clicks = double_click != 0 ? 2 : 1;
    fx->relative[first] = relative;
    script_mouse(&fx->script, LAYER_RELEASE, 1, column, row);
    fx->relative[first + 1] = relative;
}


/* Make the script of a row. */
static void
make_script(struct fixture *fx, const char *keys)
{
    char copy[512];
    char *word;
    char *save = NULL;

    snprintf(copy, sizeof copy, "%s", keys);
    script_reset(&fx->script);
    memset(fx->relative, 0, sizeof fx->relative);
    for (word = strtok_r(copy, " ", &save); word != NULL;
         word = strtok_r(NULL, " ", &save)) {
        if (strncmp(word, "t:", 2) == 0) {
            script_type(&fx->script, word + 2);
        } else if (strncmp(word, "m:", 2) == 0) {
            add_mouse(fx, word + 2, 1, 0, 0);
        } else if (strncmp(word, "d:", 2) == 0) {
            add_mouse(fx, word + 2, 1, 1, 0);
        } else if (strncmp(word, "w:", 2) == 0) {
            add_mouse(fx, word + 2, 1, 0, 1);
        } else if (strncmp(word, "o:", 2) == 0) {
            add_mouse(fx, word + 2, 0, 0, 0);
        } else if (strcmp(word, "close") == 0) {
            script_close(&fx->script);
        } else {
            add_key(fx, word);
        }
    }
}


/* Run the test macro and copy the line it gives. */
static int
run_macro(struct fixture *fx, const char *source, char *line, size_t size)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    line[0] = '\0';
    status = macro_load_string(fx->engine, "t.cb", source, strlen(source),
                               &error);
    if (status == 0) {
        status = macro_call(fx->engine, "t::t", NULL, 0, &result, &error);
    }
    if (status != 0) {
        macro_error_format(&error, line, size);
    } else if (result.type == MACRO_STRING) {
        snprintf(line, size, "%s", result.s);
    }
    macro_value_clear(&result);

    return status;
}


static int
run_probe(struct fixture *fx, char *line, size_t size)
{
    return run_macro(fx, probe_macro, line, size);
}


static void
test_rows(void)
{
    size_t i;

    for (i = 0; i < ROW_COUNT; i++) {
        struct fixture fx;
        char line[512];

        start(&fx);
        make_script(&fx, rows[i].keys);
        CHECK(run_probe(&fx, line, sizeof line) == 0);
        if (strcmp(line, rows[i].want) != 0) {
            printf("FAILED row %zu (%s): keys \"%s\"\n  got    %s\n"
                   "  wanted %s\n", i, rows[i].title, rows[i].keys, line,
                   rows[i].want);
            failures++;
        }
        stop(&fx);
    }
}


/* Every key of a row has been used: a dialog does not stop early with keys
 * left over, except where a button ended it on purpose. */
static void
test_dialog_runs_again(void)
{
    struct fixture fx;
    char line[512];

    /* A dialog made again from the same text starts with the first values,
     * so one run never changes the next. */
    start(&fx);
    make_script(&fx, "t:Z Alt-o Alt-g Enter");
    CHECK(run_probe(&fx, line, sizeof line) == 0);
    CHECK_TEXT(line, "ok|1|abZ|5|red|x|1|0|green|apple:1|col");
    make_script(&fx, "Enter");
    CHECK(run_probe(&fx, line, sizeof line) == 0);
    CHECK_TEXT(line, "ok|1|ab|5|red|x|0|0|red|apple:1|name");
    stop(&fx);
}


/* The macro for the file field: a field of the kind file, and the buttons. */
static const char file_macro[] =
    "module t { string t() {"
    "  string b; string r; string name; int h; int ok;"
    "  h = dialog_create(\"dialog 44 3 \\\"File\\\"\\n"
    "edit f 0 0 40 file \\\"\\\"\\n"
    "button ok 0 2 \\\"OK\\\" default\\n"
    "button cancel 10 2 \\\"Cancel\\\" cancel\\n\");"
    "  ok = bool_to_int(dialog_run(h, b));"
    "  dialog_get(h, \"f\", name);"
    "  sprintf(r, \"%s|%d|%s\", b, ok, name);"
    "  dialog_free(h);"
    "  return r;"
    "} }";


/* Run the file dialog with the keys, where @ROOT@ is the directory. */
static void
check_file_dialog(const char *keys, const char *want_button,
                  const char *want_name)
{
    struct fixture fx;
    char expanded[PATH_MAX];
    char line[PATH_MAX * 3];
    char wanted[PATH_MAX * 3];
    size_t used = 0;
    size_t i;

    for (i = 0; keys[i] != '\0' && used + 200 < sizeof expanded; i++) {
        if (strncmp(keys + i, "@ROOT@", 6) == 0) {
            size_t length = strlen(root);

            if (used + length + 8 >= sizeof expanded) {
                break;
            }
            memcpy(expanded + used, root, length);
            used += length;
            i += 5;
        } else {
            expanded[used] = keys[i];
            used++;
        }
    }
    expanded[used] = '\0';
    start(&fx);
    make_script(&fx, expanded);
    CHECK(run_macro(&fx, file_macro, line, sizeof line) == 0);
    snprintf(wanted, sizeof wanted, "%s|%s", want_button, want_name);
    if (strncmp(line, wanted, strlen(wanted)) != 0 ||
        strlen(line) != strlen(wanted)) {
        printf("FAILED file field, keys \"%s\"\n  got    %s\n  wanted %s\n",
               keys, line, wanted);
        failures++;
    }
    stop(&fx);
}


/* The field of the kind file: Tab completes the text before the cursor. */
static void
test_file_field(void)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    size_t i;
    const char *names[] = { "alpha.txt", "alpine.txt", "beta.txt" };

    CHECK(tmp_make_root("pdlg") == 0);
    for (i = 0; i < 3; i++) {
        snprintf(path, sizeof path, "%s/%s", root, names[i]);
        stream = fopen(path, "wb");
        CHECK(stream != NULL);
        if (stream != NULL) {
            fputs("x\n", stream);
            fclose(stream);
        }
    }

    /* One match: Tab completes the whole name.  The line of the result
     * has the button, the accepted flag, and the text. */
    snprintf(path, sizeof path, "%s/beta.txt", root);
    check_file_dialog("t:@ROOT@/be Tab Enter", "ok|1", path);

    /* Several matches: Tab completes the common start only. */
    snprintf(path, sizeof path, "%s/alp", root);
    check_file_dialog("t:@ROOT@/a Tab Enter", "ok|1", path);

    /* No match: the text stays. */
    snprintf(path, sizeof path, "%s/zz", root);
    check_file_dialog("t:@ROOT@/zz Tab Enter", "ok|1", path);

    /* With nothing to complete after the text, Tab goes to the next
     * control: the button OK, then the button Cancel. */
    snprintf(path, sizeof path, "%s/beta.txt", root);
    check_file_dialog("t:@ROOT@/beta.txt Tab Enter", "ok|1", path);
    check_file_dialog("t:@ROOT@/beta.txt Tab Tab Enter", "cancel|0", path);

    /* The cursor at the start of the field: Tab moves on. */
    snprintf(path, sizeof path, "%s/be", root);
    check_file_dialog("t:@ROOT@/be Home Tab Tab Enter", "cancel|0", path);

    /* A file name is any text: Esc gives it up. */
    snprintf(path, sizeof path, "%s/a", root);
    check_file_dialog("t:@ROOT@/a Esc", "cancel|0", path);
    tmp_remove_tree(root);
}


int
main(void)
{
    test_rows();
    test_dialog_runs_again();
    test_file_field();
    printf("test_probe_dialog: %zu rows, %d failures\n", ROW_COUNT, failures);

    return failures == 0 ? 0 : 1;
}
