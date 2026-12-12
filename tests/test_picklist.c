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
 * The test of the lists with a filter, which are the macro module picklist
 * (macros/picklist.cb) on the layers and the wait of the macro core.  Every
 * check runs a macro in an engine with the core; the keys and the mouse are a
 * script, and the host composes the layers over a screen each time it is asked
 * for an event, so that what the person would see is checked too.  The lines
 * and the keys are those of the test of the C list which this test replaced.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "events.h"
#include "buffer.h"
#include "conv.h"
#include "cursor.h"
#include "files.h"
#include "macro.h"
#include "macro_core.h"
#include "macro_edit.h"
#include "macro_files.h"
#include "macro_system.h"
#include "macro_text.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SNAPSHOTS 40

struct fixture {
    struct buffer *buffer;
    struct view view;
    struct file file;
    struct macro_editor editor;
    struct macro_engine *engine;
    struct macro_core core;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct screen *screen;
    char shot[SNAPSHOTS][SCREEN_ROWS][64]; /* The text of the rows, from the
                                            * column 20, at each wait. */
    int role[SNAPSHOTS][SCREEN_ROWS];      /* The role of the cell in the
                                            * column 25 of each row. */
    int snapshots;
};


static int screen_rows_now = SCREEN_ROWS;

/* The size of the screen, as the windows of the editor give it (the rows can
 * be made fewer by a test). */
static int
prim_inq_screen_size(struct macro_call *call)
{
    if (macro_out_int(call, 0, screen_rows_now) != 0 ||
        macro_out_int(call, 1, SCREEN_COLUMNS) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static const struct macro_primitive test_primitives[] = {
    { "inq_screen_size", "II", prim_inq_screen_size }
};


/* The host: draw the layers, keep a snapshot of the list, then give the next
 * event of the script. */
static int
next_event(void *context, struct layer_event *event)
{
    struct fixture *fx = context;
    int at = fx->snapshots;
    const struct cell *cell;

    if (at < SNAPSHOTS && fx->stack.count > 0) {
        int row;

        screen_fill(fx->screen, 0, 0, SCREEN_COLUMNS, SCREEN_ROWS, ' ', 0);
        layer_stack_compose(&fx->stack, fx->screen);
        for (row = 0; row < SCREEN_ROWS; row++) {
            screen_row_text(fx->screen, row, 20, 40, fx->shot[at][row],
                            sizeof fx->shot[at][row]);
            cell = screen_cell(fx->screen, 25, row);
            fx->role[at][row] = cell != NULL ? cell->role : -1;
        }
        fx->snapshots++;
    }

    return script_next(&fx->script, event);
}


static void
host_size(void *context, int *columns, int *rows)
{
    LMSB_UNUSED(context);
    *columns = SCREEN_COLUMNS;
    *rows = SCREEN_ROWS;
}


/* The module picklist comes from the source tree. */
static int
load(void *context, const char *name, int system, char **text, size_t *length)
{
    char path[512];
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
start(struct fixture *fx)
{
    memset(fx, 0, sizeof *fx);
    fx->buffer = buffer_new();
    CHECK(fx->buffer != NULL);
    view_init(&fx->view, fx->buffer, 80, 24);
    file_init(&fx->file, fx->buffer);
    macro_editor_init(&fx->editor, &fx->view);
    fx->editor.file = &fx->file;
    fx->engine = macro_engine_new();
    CHECK(fx->engine != NULL);
    CHECK(macro_lib_register(fx->engine) == 0);
    CHECK(macro_edit_register(fx->engine, &fx->editor) == 0);
    CHECK(macro_core_init(&fx->core, fx->engine) == 0);
    CHECK(macro_core_register(fx->engine) == 0);
    CHECK(macro_general_register(fx->engine) == 0);
    CHECK(macro_files_register(fx->engine) == 0);
    CHECK(macro_system_register(fx->engine) == 0);
    CHECK(macro_text_register(fx->engine) == 0);
    CHECK(macro_register_primitives(fx->engine, test_primitives, 1) == 0);
    fx->editor.core = &fx->core;
    macro_set_loader(fx->engine, load, NULL);
    layer_stack_init(&fx->stack);
    script_reset(&fx->script);
    fx->host.stack = &fx->stack;
    fx->host.next_event = next_event;
    fx->host.size = host_size;
    fx->host.context = fx;
    macro_core_set_layers(&fx->core, &fx->stack);
    macro_core_set_host(&fx->core, &fx->host);
    fx->screen = screen_new(SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(fx->screen != NULL);
}


static void
stop(struct fixture *fx)
{
    macro_core_free(&fx->core);
    macro_engine_free(fx->engine);
    macro_system_release(&fx->editor);
    file_release(&fx->file);
    buffer_free(fx->buffer);
    screen_free(fx->screen);
}


/* Run the text as the body of "string t()", the only macro of the module t,
 * and put the string it returns in "out". */
static void
run_text(struct fixture *fx, const char *body, char *out, size_t size)
{
    char source[8192];
    struct macro_value result;
    struct macro_error error;

    fx->snapshots = 0;
    snprintf(source, sizeof source, "module t { string t() { %s } }", body);
    memset(&result, 0, sizeof result);
    snprintf(out, size, "ERROR");
    if (macro_load_string(fx->engine, "t.cb", source, strlen(source),
                          &error) != 0 ||
        macro_call(fx->engine, "t::t", NULL, 0, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        printf("  run failed: %s\n", text);
    } else if (result.type == MACRO_STRING) {
        snprintf(out, size, "%s", result.s);
    }
    macro_value_clear(&result);
}


/* The lines of the test: a buffer list as the buffer prompt shows. */
#define LINES "[\"main.c   /p/src/main.c\", \"Makefile   /p/Makefile\", "  \
              "\"notes.txt\", \"MAIN.h   /p/src/MAIN.h\", \"scratch\"]"


static void
key(struct fixture *fx, const char *name, const char *text)
{
    script_key(&fx->script, name, text, 0);
}


static void
test_keys(void)
{
    struct fixture fx;
    char got[64];

    start(&fx);

    /* Letters narrow the list without regard to case, and the choice is the
     * first match: m, A, Down, Enter takes the second match. */
    script_reset(&fx.script);
    script_type(&fx.script, "mA");
    key(&fx, "Down", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"Buffers\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "2");

    /* The layer is centered; it shows the title, the filter line and the
     * lines, and the chosen one has the role of a chosen item. */
    script_reset(&fx.script);
    script_type(&fx.script, "mA");
    key(&fx, "Esc", "\033");
    run_text(&fx, "picklist::pick(\"Buffers\", " LINES ", 1); return \"\";",
             got, sizeof got);
    CHECK(fx.snapshots == 3);
    CHECK(strncmp(fx.shot[0][8], " Buffers", 8) == 0);
    CHECK(strncmp(fx.shot[0][9], " Filter: _", 10) == 0);
    CHECK(strncmp(fx.shot[0][10], " main.c   /p/src/main.c", 23) == 0);
    CHECK(fx.role[0][10] == LAYER_SELECT);
    CHECK(strncmp(fx.shot[2][9], " Filter: mA_", 12) == 0);
    CHECK(strncmp(fx.shot[2][11], " Makefile", 9) == 0);

    /* Alt with the moving keys moves too. */
    script_reset(&fx.script);
    key(&fx, "Alt-Down", "");
    key(&fx, "Alt-Enter", "");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "2");

    /* Keys with modifiers and keys which make no text do not type; Backspace
     * widens the list again. */
    script_reset(&fx.script);
    key(&fx, "Ctrl-x", "\030");
    key(&fx, "Alt-x", "x");
    key(&fx, "F5", "");
    key(&fx, "Tab", "\t");
    script_type(&fx.script, "zz");
    key(&fx, "Backspace", "\b");
    key(&fx, "Backspace", "\b");
    key(&fx, "Backspace", "\b");
    key(&fx, "Down", "");
    key(&fx, "Down", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "3");

    /* A filter with a blank, and one which is a part of the path. */
    script_reset(&fx.script);
    key(&fx, "space", " ");
    script_type(&fx.script, "/p");
    key(&fx, "Down", "");
    key(&fx, "Down", "");
    key(&fx, "Down", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "4");

    /* Home, End, PgUp and PgDn stay inside the list. */
    script_reset(&fx.script);
    key(&fx, "End", "");
    key(&fx, "Down", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "5");
    script_reset(&fx.script);
    key(&fx, "PgDn", "");
    key(&fx, "PgUp", "");
    key(&fx, "Up", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "1");
    script_reset(&fx.script);
    key(&fx, "End", "");
    key(&fx, "Home", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "1");

    /* Esc, Ctrl-G, Enter with no match and the close of the window. */
    script_reset(&fx.script);
    key(&fx, "Esc", "\033");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "0");
    script_reset(&fx.script);
    key(&fx, "Ctrl-g", "\007");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "0");
    script_reset(&fx.script);
    script_type(&fx.script, "qq");
    key(&fx, "Down", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "0");
    script_reset(&fx.script);
    script_close(&fx.script);
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "0");

    /* The line which starts chosen. */
    script_reset(&fx.script);
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 3)); return s;", got, sizeof got);
    CHECK_TEXT(got, "3");
    script_reset(&fx.script);
    key(&fx, "Down", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 2)); return s;", got, sizeof got);
    CHECK_TEXT(got, "3");
    script_reset(&fx.script);
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 9)); return s;", got, sizeof got);
    CHECK_TEXT(got, "1");
    stop(&fx);
}


static void
test_screen_and_mouse(void)
{
    struct fixture fx;
    char got[64];

    start(&fx);

    /* The wheel moves the choice, a click which is not a press does nothing,
     * and a click on a line takes it. */
    script_reset(&fx.script);
    script_mouse(&fx.script, LAYER_PRESS, 5, 25, 10);
    script_mouse(&fx.script, LAYER_PRESS, 5, 25, 10);
    script_mouse(&fx.script, LAYER_PRESS, 4, 25, 10);
    script_mouse(&fx.script, LAYER_RELEASE, 1, 25, 13);
    script_mouse(&fx.script, LAYER_PRESS, 1, 25, 13);
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "4");
    stop(&fx);
}


static void
test_long_list(void)
{
    struct fixture fx;
    char got[64];
    const char *many = "list l; string t; int i; i = 1;"
        "while (i <= 30) { sprintf(t, \"item %02d\", i); l += t;"
        "  i = i + 1; }";
    char body[1024];

    start(&fx);

    /* A long list shows fifteen lines and scrolls with the choice. */
    script_reset(&fx.script);
    key(&fx, "End", "");
    key(&fx, "Enter", "\r");
    snprintf(body, sizeof body, "%s string s; sprintf(s, \"%%d\", "
             "picklist::pick(\"Long\", l, 1)); return s;", many);
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "30");
    CHECK(fx.snapshots == 2);
    CHECK(strncmp(fx.shot[1][3 + 16], " item 30", 8) == 0);
    CHECK(strncmp(fx.shot[1][3 + 2], " item 16", 8) == 0);
    CHECK(fx.role[1][3 + 16] == LAYER_SELECT);
    script_reset(&fx.script);
    key(&fx, "End", "");
    key(&fx, "PgUp", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "16");
    script_reset(&fx.script);
    {
        int i;

        for (i = 0; i < 15; i++) {
            key(&fx, "Down", "");
        }
    }
    key(&fx, "Enter", "\r");
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "16");
    CHECK(strncmp(fx.shot[15][3 + 2], " item 02", 8) == 0);
    script_reset(&fx.script);
    script_type(&fx.script, "29");
    key(&fx, "Enter", "\r");
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "29");

    /* No lines at all: the list is shown and nothing is chosen. */
    script_reset(&fx.script);
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"None\", [], "
             "1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "0");
    stop(&fx);
}


static void
test_delete_and_filter(void)
{
    struct fixture fx;
    char got[64];

    start(&fx);

    /* Del asks to delete the chosen line: the answer has a minus sign, and
     * the filter comes back. */
    script_reset(&fx.script);
    key(&fx, "Down", "");
    key(&fx, "Del", "");
    run_text(&fx, "string f; string s; int n;"
             "n = picklist::pick_delete(\"B\", " LINES ", 1, \"\", f);"
             "sprintf(s, \"%d %s\", n, f); return s;", got, sizeof got);
    CHECK_TEXT(got, "-2 ");
    script_reset(&fx.script);
    key(&fx, "Ctrl-minus", "");
    run_text(&fx, "string f; string s; int n;"
             "n = picklist::pick_delete(\"B\", " LINES ", 1, \"ma\", f);"
             "sprintf(s, \"%d %s\", n, f); return s;", got, sizeof got);
    CHECK_TEXT(got, "-1 ma");

    /* The start filter, and the line which starts chosen: the first match at
     * or after it. */
    script_reset(&fx.script);
    key(&fx, "Enter", "\r");
    run_text(&fx, "string f; string s; int n;"
             "n = picklist::pick_delete(\"B\", " LINES ", 2, \"ma\", f);"
             "sprintf(s, \"%d %s\", n, f); return s;", got, sizeof got);
    CHECK_TEXT(got, "2 ma");
    script_reset(&fx.script);
    key(&fx, "Backspace", "\b");
    key(&fx, "Backspace", "\b");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string f; string s; int n;"
             "n = picklist::pick_delete(\"B\", " LINES ", 3, \"ma\", f);"
             "sprintf(s, \"%d %s\", n, f); return s;", got, sizeof got);
    CHECK_TEXT(got, "1 ");

    /* Del does nothing in a list which may not be deleted from. */
    script_reset(&fx.script);
    key(&fx, "Del", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "1");

    /* A character which is not ASCII is one character for Backspace. */
    script_reset(&fx.script);
    script_type(&fx.script, "\303\251");
    key(&fx, "Backspace", "\b");
    key(&fx, "Enter", "\r");
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             "[\"a\", \"\303\251\"], 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "1");

    /* Without a front end nothing waits and the answer is 0. */
    macro_core_set_host(&fx.core, NULL);
    script_reset(&fx.script);
    run_text(&fx, "string s; sprintf(s, \"%d\", picklist::pick(\"B\", "
             LINES ", 1)); return s;", got, sizeof got);
    CHECK_TEXT(got, "0");
    stop(&fx);
}


/* The list goes back to the top when the choice goes above it, a screen too
 * small for the list, a key of deletion with Alt, and a start filter which
 * ends with a line end. */
static void
test_edges(void)
{
    struct fixture fx;
    char got[64];
    const char *many = "list l; string t; int i; i = 1;"
        "while (i <= 30) { sprintf(t, \"item %02d\", i); l += t;"
        "  i = i + 1; }";
    char body[1024];

    start(&fx);

    /* End and then Home: the first line is in sight again. */
    script_reset(&fx.script);
    key(&fx, "End", "");
    key(&fx, "Home", "");
    key(&fx, "Enter", "\r");
    snprintf(body, sizeof body, "%s string s; sprintf(s, \"%%d\", "
             "picklist::pick(\"Long\", l, 1)); return s;", many);
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "1");
    CHECK(fx.snapshots == 3);
    CHECK(strncmp(fx.shot[2][3 + 2], " item 01", 8) == 0);
    CHECK(fx.role[2][3 + 2] == LAYER_SELECT);

    /* A screen of six rows shows four lines of the list. */
    screen_rows_now = 6;
    script_reset(&fx.script);
    key(&fx, "End", "");
    key(&fx, "Enter", "\r");
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "30");
    CHECK(strncmp(fx.shot[1][2], " item 27", 8) == 0);
    CHECK(strncmp(fx.shot[1][5], " item 30", 8) == 0);

    /* Two rows are too few for a list: nothing is shown and nothing is
     * chosen. */
    screen_rows_now = 2;
    script_reset(&fx.script);
    key(&fx, "Enter", "\r");
    run_text(&fx, body, got, sizeof got);
    CHECK_TEXT(got, "0");
    CHECK(fx.snapshots == 0);
    CHECK(fx.script.next == 0);
    screen_rows_now = SCREEN_ROWS;

    /* Alt with Del asks to delete as well. */
    script_reset(&fx.script);
    key(&fx, "Down", "");
    key(&fx, "Alt-Del", "");
    run_text(&fx, "string f; string s; int n;"
             "n = picklist::pick_delete(\"B\", " LINES ", 1, \"\", f);"
             "sprintf(s, \"%d %s\", n, f); return s;", got, sizeof got);
    CHECK_TEXT(got, "-2 ");

    /* A line end alone is no character of the filter: it ends the filter. */
    script_reset(&fx.script);
    key(&fx, "Enter", "\r");
    run_text(&fx, "string f; string s; int n;"
             "n = picklist::pick_delete(\"B\", " LINES ", 1, \"ma\\n\", "
             "f); sprintf(s, \"%d %s\", n, f); return s;", got, sizeof got);
    CHECK_TEXT(got, "1 ma");
    stop(&fx);
}



int
main(void)
{
    char template[256];
    const char *base = getenv("TMPDIR");

    snprintf(template, sizeof template, "%s/bpickXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(template) == NULL) {
        printf("FAILED: cannot make the directory of the test\n");

        return 1;
    }
    test_keys();
    test_screen_and_mouse();
    test_long_list();
    test_delete_and_filter();
    test_edges();
    if (rmdir(template) != 0) {
        printf("FAILED: cannot remove %s\n", template);
        failures++;
    }
    if (failures != 0) {
        printf("test_picklist: %d checks failed\n", failures);

        return 1;
    }
    printf("test_picklist: all checks passed\n");

    return 0;
}
