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
 * Unit test of the primitives for dialogs, menus, prompts and messages
 * (macro_dialog.c) and of the modules dialog.cb and prompt.cb.  Every check
 * runs a macro in an engine with the language library, the editor, file and
 * dialog primitives; the keys and the mouse are a script, so no display is
 * needed and nothing waits.  The files for the completion are made in a
 * directory which mkdtemp makes inside TMPDIR, and it is removed at the end.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "history_store.h"
#include "events.h"
#include "files.h"
#include "macro.h"
#include "macro_core.h"
#include "macro_dialog.h"
#include "macro_dir.h"
#include "macro_path.h"
#include "macro_edit.h"
#include "macro_files.h"
#include "unused.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BAD -999999

/* A dialog with a field, and the buttons OK and Cancel, as text of a macro. */
#define BASIC                                                             \
    "dialog 30 4 \\\"T\\\"\\n"                                            \
    "edit name 0 0 10 string \\\"x\\\"\\n"                                \
    "edit num 0 1 6 int \\\"7\\\"\\n"                                     \
    "check on 12 1 \\\"&On\\\"\\n"                                        \
    "radio col red 0 2 \\\"&Red\\\" on\\n"                                \
    "radio col blue 8 2 \\\"&Blue\\\"\\n"                                 \
    "list items 12 0 10 3 \\\"p\\\" \\\"q\\\"\\n"                         \
    "button ok 0 3 \\\"OK\\\" default\\n"                                 \
    "button cancel 12 3 \\\"Cancel\\\" cancel\\n"

static char root[PATH_MAX];
static int quiet;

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
    char shown[16][200];
    int shown_error[16];
    int shown_count;
};


/* The sink of the messages: the filter of macro_dialog.c, then a record. */
static void
sink(void *context, int is_error, const char *text)
{
    struct fixture *fx = context;

    if (macro_dialog_message(&fx->state, is_error, text) == 0 &&
        fx->shown_count < 16) {
        snprintf(fx->shown[fx->shown_count], sizeof fx->shown[0], "%s", text);
        fx->shown_error[fx->shown_count] = is_error;
        fx->shown_count++;
    }
}


/* The macro files dialog.cb and prompt.cb come from the source tree. */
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
start(struct fixture *fx, int with_display)
{
    memset(fx, 0, sizeof *fx);
    fx->buffer = buffer_new();
    CHECK(fx->buffer != NULL);
    view_init(&fx->view, fx->buffer, 80, 24);
    file_init(&fx->file, fx->buffer);
    macro_editor_init(&fx->editor, &fx->view);
    fx->editor.file = &fx->file;
    layer_stack_init(&fx->stack);
    script_host(&fx->host, &fx->stack, &fx->script);
    script_reset(&fx->script);
    macro_dialog_init(&fx->state, with_display != 0 ? &fx->host : NULL);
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
    CHECK(history_double_register(fx->engine) == 0);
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


/* Copy the text of a macro and put the directory of the test in the place of
 * every "@ROOT@": a prompt for a file starts with the current directory, so a
 * name which a test types comes back with it in front. */
static void
expand_root(const char *body, char *out, size_t size)
{
    size_t used = 0;

    while (body[0] != '\0' && used + 1 < size) {
        if (strncmp(body, "@ROOT@", 6) == 0) {
            size_t length = strlen(root);

            if (used + length + 1 >= size) {
                break;
            }
            memcpy(out + used, root, length);
            used += length;
            body += 6;
        } else {
            out[used] = body[0];
            used++;
            body++;
        }
    }
    out[used] = '\0';
}


/* Run the macro text as "int t() { ... }", the only macro of the module t,
 * and return its int. */
static int64_t
run(struct fixture *fx, const char *body)
{
    char source[16384];
    char text_body[8192];
    struct macro_value result;
    struct macro_error error;
    int64_t value = BAD;

    expand_root(body, text_body, sizeof text_body);
    snprintf(source, sizeof source, "module t { t() { %s } }", text_body);
    memset(&result, 0, sizeof result);
    if (macro_load_string(fx->engine, "t.cb", source, strlen(source),
                          &error) != 0 ||
        macro_call(fx->engine, "t::t", NULL, 0, &result, &error) != 0) {
        char text[200];

        macro_error_format(&error, text, sizeof text);
        if (quiet == 0) {
            printf("  run failed: %s\n", text);
        }
        snprintf(fx->shown[0], sizeof fx->shown[0], "%s", text);
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    }
    macro_value_clear(&result);

    return value;
}


/* A macro which is meant to fail: the message of the failure is kept in
 * fx->shown[0]. */
static int64_t
run_error(struct fixture *fx, const char *body)
{
    int64_t value;

    quiet = 1;
    fx->shown[0][0] = '\0';
    value = run(fx, body);
    quiet = 0;

    return value;
}


static int
failed_with(const struct fixture *fx, const char *text)
{
    return strstr(fx->shown[0], text) != NULL;
}


static void
test_without_support(void)
{
    struct buffer *buffer = buffer_new();
    struct view view;
    struct file file;
    struct macro_editor editor;
    struct macro_engine *engine = macro_engine_new();
    struct macro_value result;
    struct macro_error error;
    const char *source = "module t { int t() { return dialog_create(\"x\"); "
                         "} }";

    view_init(&view, buffer, 80, 24);
    file_init(&file, buffer);
    macro_editor_init(&editor, &view);
    CHECK(macro_lib_register(engine) == 0);
    CHECK(macro_edit_register(engine, &editor) == 0);
    CHECK(macro_dialog_register(engine) == 0);

    /* Registered twice: refused. */
    CHECK(macro_dialog_register(engine) != 0);
    memset(&result, 0, sizeof result);
    CHECK(macro_load_string(engine, "t.cb", source, strlen(source),
                            &error) == 0);
    CHECK(macro_call(engine, "t::t", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "no dialog support") != NULL);
    macro_value_clear(&result);

    /* A message from the sink of the program with no state. */
    CHECK(macro_dialog_message(NULL, 1, "x") == 0);
    macro_engine_free(engine);
    file_release(&file);
    buffer_free(buffer);
}


static void
test_dialog_create(void)
{
    struct fixture fx;
    int i;

    start(&fx, 1);
    CHECK(run(&fx, "return dialog_create(\"" BASIC "\");") == 1);
    CHECK(run(&fx, "return dialog_create(\"" BASIC "\");") == 2);
    CHECK(run(&fx, "return dialog_free(1);") == 1);
    CHECK(run(&fx, "return dialog_create(\"" BASIC "\");") == 1);
    CHECK(run(&fx, "return dialog_free(2) + dialog_free(1);") == 2);

    /* An error in the description: the macro fails, with the line. */
    CHECK(run_error(&fx, "return dialog_create(\"dialog 10 3 \\\"t\\\"\\n"
                    "text 0 0\");") == BAD);
    CHECK(failed_with(&fx, "Dialog description: line 2: the text is "
                      "expected in double quotes"));
    CHECK(run_error(&fx, "return dialog_create(\"\");") == BAD);
    CHECK(failed_with(&fx, "line 1: the dialog line is missing"));

    /* A handle which is not a dialog. */
    CHECK(run_error(&fx, "return dialog_free(1);") == BAD);
    CHECK(failed_with(&fx, "There is no dialog with the handle 1."));
    CHECK(run_error(&fx, "string b; return dialog_run(3, b);") == BAD);
    CHECK(failed_with(&fx, "There is no dialog with the handle 3."));
    CHECK(run_error(&fx, "return dialog_get_int(0, \"x\");") == BAD);
    CHECK(failed_with(&fx, "There is no dialog with the handle 0."));
    CHECK(run_error(&fx, "return dialog_get_int(99, \"x\");") == BAD);
    CHECK(run_error(&fx, "return dialog_get_int(-1, \"x\");") == BAD);

    /* The number of dialogs is limited. */
    for (i = 0; i < MACRO_DIALOG_MAX; i++) {
        CHECK(run(&fx, "return dialog_create(\"" BASIC "\");") == i + 1);
    }
    CHECK(run_error(&fx, "return dialog_create(\"" BASIC "\");") == BAD);
    CHECK(failed_with(&fx, "Too many dialogs are open"));
    CHECK(run(&fx, "return dialog_free(5);") == 1);
    CHECK(run(&fx, "return dialog_create(\"" BASIC "\");") == 5);
    stop(&fx);
}


static void
test_dialog_run(void)
{
    struct fixture fx;

    start(&fx, 1);

    /* Type into the field, check the box, choose a button. */
    script_type(&fx.script, "yz");
    script_key(&fx.script, "Tab", "\t", 0);
    script_type(&fx.script, "5");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "space", " ", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "q", "q", 0);
    CHECK(run(&fx, "string b; string s; int h; int r;"
              "h = dialog_create(\"" BASIC "\");"
              "r = bool_to_int(dialog_run(h, b));"
              "if (r != 1 || b != \"ok\") { return 100; }"
              "dialog_get(h, \"name\", s);"
              "if (s != \"xyz\") { return 101; }"
              "dialog_get(h, \"num\", s);"
              "if (s != \"75\" || dialog_get_int(h, \"num\") != 75) {"
              "  return 102; }"
              "if (dialog_get_int(h, \"on\") != 1) { return 103; }"
              "dialog_get(h, \"col\", s);"
              "if (s != \"red\" || dialog_get_int(h, \"col\") != 1) {"
              "  return 104; }"
              "dialog_get(h, \"items\", s);"
              "if (s != \"p\" || dialog_get_int(h, \"items\") != 1) {"
              "  return 105; }"
              "return 7;") == 7);
    CHECK(fx.script.next == fx.script.count - 1);

    /* Esc: the result is 0 and the name of the cancel button. */
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string b; int h; int r;"
              "h = dialog_create(\"" BASIC "\");"
              "r = bool_to_int(dialog_run(h, b));"
              "if (r != 0 || b != \"cancel\") { return 100; }"
              "return 7;") == 7);

    /* The dialog may run again; the values stay. */
    script_reset(&fx.script);
    script_type(&fx.script, "a");
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string b; string s; int h; int r;"
              "h = dialog_create(\"" BASIC "\");"
              "r = bool_to_int(dialog_run(h, b));"
              "r = r + bool_to_int(dialog_run(h, b));"
              "dialog_get(h, \"name\", s);"
              "if (s != \"xa\") { return 100; }"
              "return r;") == 2);

    /* The events end: not accepted, no button. */
    script_reset(&fx.script);
    script_type(&fx.script, "a");
    CHECK(run(&fx, "string b; int h; int r;"
              "b = \"before\";"
              "h = dialog_create(\"" BASIC "\");"
              "r = bool_to_int(dialog_run(h, b));"
              "if (r != 0 || b != \"\") { return 100; }"
              "return 7;") == 7);

    /* A value which is not valid stops the dialog; the person corrects it. */
    script_reset(&fx.script);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Ctrl-u", "\025", MOD_CTRL);
    script_key(&fx.script, "End", "", 0);
    script_key(&fx.script, "Ctrl-u", "\025", MOD_CTRL);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "3");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string b; int h; int r;"
              "h = dialog_create(\"" BASIC "\");"
              "r = bool_to_int(dialog_run(h, b));"
              "return r * 10 + dialog_get_int(h, \"num\");") == 13);
    stop(&fx);
}


static void
test_dialog_values(void)
{
    struct fixture fx;

    start(&fx, 1);
    CHECK(run(&fx, "string s; int h;"
              "h = dialog_create(\"" BASIC "\");"
              "if (!dialog_set(h, \"name\", \"new\")) { return 100; }"
              "dialog_get(h, \"name\", s);"
              "if (s != \"new\") { return 101; }"
              "if (dialog_set(h, \"num\", \"x\")) { return 102; }"
              "if (!dialog_set(h, \"num\", \"12\")) { return 103; }"
              "if (dialog_get_int(h, \"num\") != 12) { return 104; }"
              "if (!dialog_set_int(h, \"num\", -5)) { return 105; }"
              "dialog_get(h, \"num\", s);"
              "if (s != \"-5\") { return 106; }"
              "if (!dialog_set_int(h, \"on\", 1)) { return 107; }"
              "if (dialog_get_int(h, \"on\") != 1) { return 108; }"
              "if (!dialog_set(h, \"col\", \"blue\")) { return 109; }"
              "if (dialog_get_int(h, \"col\") != 2) { return 110; }"
              "if (dialog_set(h, \"col\", \"pink\")) { return 111; }"
              "if (!dialog_set_int(h, \"col\", 1)) { return 112; }"
              "dialog_get(h, \"col\", s);"
              "if (s != \"red\") { return 113; }"
              "if (!dialog_set_int(h, \"items\", 2)) { return 114; }"
              "dialog_get(h, \"items\", s);"
              "if (s != \"q\") { return 115; }"
              "if (dialog_set_int(h, \"items\", 9)) { return 116; }"
              "return 7;") == 7);

    /* The items of a list box: strings and ints. */
    CHECK(run(&fx, "string s; int h;"
              "h = dialog_create(\"" BASIC "\");"
              "dialog_set_items(h, \"items\", [\"a\", 2, \"c\"]);"
              "dialog_get(h, \"items\", s);"
              "if (s != \"a\") { return 100; }"
              "dialog_set_int(h, \"items\", 2);"
              "dialog_get(h, \"items\", s);"
              "if (s != \"2\") { return 101; }"
              "dialog_set_items(h, \"items\", []);"
              "if (dialog_get_int(h, \"items\") != 0) { return 102; }"
              "return 7;") == 7);

    /* Fields which do not exist, or have no value. */
    CHECK(run_error(&fx, "int h; h = dialog_create(\"" BASIC "\");"
                    "return dialog_set(h, \"nothing\", \"x\");") == BAD);
    CHECK(failed_with(&fx, "The dialog has no field nothing with a value."));
    CHECK(run_error(&fx, "int h; h = dialog_create(\"" BASIC "\");"
                    "return dialog_set_int(h, \"ok\", 1);") == BAD);
    CHECK(run_error(&fx, "int h; string s; h = dialog_create(\"" BASIC "\");"
                    "return dialog_get(h, \"cancel\", s);") == BAD);
    CHECK(run_error(&fx, "int h; h = dialog_create(\"" BASIC "\");"
                    "return dialog_get_int(h, \"nothing\");") == BAD);
    CHECK(run_error(&fx, "int h; h = dialog_create(\"" BASIC "\");"
                    "return dialog_set_items(h, \"name\", [\"a\"]);") == BAD);
    CHECK(failed_with(&fx, "The field name has no items to set."));
    CHECK(run_error(&fx, "int h; h = dialog_create(\"" BASIC "\");"
                    "return dialog_set_items(h, \"name\", [\"a\", \"b\"]);")
          == BAD);
    stop(&fx);
}


static void
test_menu_run(void)
{
    struct fixture fx;

    start(&fx, 1);

    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return menu_run(\"Title\", [\"&One\", \"Two\", \"-\", "
              "\"Three\"]);") == 2);

    script_reset(&fx.script);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return menu_run(\"\", [\"&One\", \"Two\", \"-\", "
              "\"Three\"]);") == 4);

    /* The hot key, a disabled entry, Esc. */
    script_reset(&fx.script);
    script_key(&fx.script, "w", "w", 0);
    CHECK(run(&fx, "return menu_run(\"T\", [\"~&One\", \"T&wo\"]);") == 2);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "return menu_run(\"T\", [\"One\", \"Two\"]);") == 0);

    /* A sub-menu: the number is the place in the list. */
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return menu_run(\"Menu\", [\"File\", \"  Open\", "
              "\"  Close\", \"Quit\"]);") == 3);

    /* The mouse: a click outside gives 0. */
    script_reset(&fx.script);
    script_click(&fx.script, 0, 0);
    CHECK(run(&fx, "return menu_run(\"Menu\", [\"One\", \"Two\"]);") == 0);

    /* The events end. */
    script_reset(&fx.script);
    CHECK(run(&fx, "return menu_run(\"Menu\", [\"One\", \"Two\"]);") == 0);

    /* A mistake in the entries is an error of the macro. */
    CHECK(run_error(&fx, "return menu_run(\"M\", [\"a\", \"   b\"]);") ==
          BAD);
    CHECK(failed_with(&fx, "Menu entries: line 2: indentation is not a "
                      "multiple of two blanks"));
    CHECK(run_error(&fx, "return menu_run(\"M\", []);") == BAD);
    CHECK(failed_with(&fx, "Menu entries: line 1: the menu has no entries"));
    CHECK(run_error(&fx, "return menu_run(\"M\", [\"a\", 2]);") == BAD);
    CHECK(failed_with(&fx, "The entries of a menu are strings."));
    stop(&fx);
}


static void
test_choice_list(void)
{
    struct fixture fx;

    start(&fx, 1);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"alpha\", \"beta\", "
              "\"gamma\"], 1);") == 2);

    /* The start selection, Esc, and a number which is not an item. */
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\", \"c\"], 3);")
          == 3);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\", \"c\"], 9);")
          == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\", \"c\"], 0);")
          == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\"], 2);") == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\"], 2);") == 0);

    /* The buttons by name: Alt with the keys of the dialog. */
    script_reset(&fx.script);
    script_key(&fx.script, "End", "", 0);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\", \"c\"], 1);")
          == 3);

    /* Ints are shown as numbers; a long list is scrolled. */
    script_reset(&fx.script);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [10, 20, 30], 1);") == 2);
    script_reset(&fx.script);
    script_key(&fx.script, "End", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "list l; int i; i = 1;"
              "while (i <= 100) { l += i; i = i + 1; }"
              "return choice_list(\"Many\", l, 1);") == 100);
    script_reset(&fx.script);
    script_key(&fx.script, "PgDn", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "list l; string s; int i; i = 1;"
              "while (i <= 100) { sprintf(s, \"item%d\", i); l += s;"
              "  i = i + 1; }"
              "return choice_list(\"Many\", l, 1);") > 1);

    /* A title with quotes and a backslash. */
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"A \\\"b\\\" \\\\ c\", [\"x\"], 1);")
          == 1);

    /* No items: the dialog is shown and nothing is chosen. */
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [], 1);") == 0);

    /* The mouse. */
    script_reset(&fx.script);
    script_click(&fx.script, 1, 1);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return choice_list(\"Pick\", [\"a\", \"b\"], 1);") == 1);
    stop(&fx);
}


static void
test_prompt_read(void)
{
    struct fixture fx;

    start(&fx, 1);
    script_type(&fx.script, "cd");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; int r;"
              "r = bool_to_int(prompt_read(\"Name: \", \"names\", \"none\", "
              "\"ab\", s));"
              "if (r != 1 || s != \"abcd\") { return 100; }"
              "if (prompt::history_count(\"names\") != 1) { return 101; }"
              "return 7;") == 7);

    /* Esc: the variable is not changed, nothing goes to the history. */
    script_reset(&fx.script);
    script_type(&fx.script, "zz");
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string s; int r; s = \"keep\";"
              "r = bool_to_int(prompt_read(\"Name: \", \"names\", \"none\", "
              "\"\", s));"
              "if (r != 0 || s != \"keep\") { return 100; }"
              "if (prompt::history_count(\"names\") != 1) { return 101; }"
              "return 7;") == 7);

    /* Up gives the line of the history; the same line is not kept twice. */
    script_reset(&fx.script);
    script_key(&fx.script, "Up", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; int r;"
              "r = bool_to_int(prompt_read(\"Name: \", \"names\", \"none\", "
              "\"\", s));"
              "if (r != 1 || s != \"abcd\") { return 100; }"
              "if (prompt::history_count(\"names\") != 1) { return 101; }"
              "return 7;") == 7);

    /* Another kind of prompt has its own history. */
    script_reset(&fx.script);
    script_key(&fx.script, "Up", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; int r;"
              "r = bool_to_int(prompt_read(\"Name: \", \"other\", \"none\", "
              "\"\", s));"
              "if (r != 1 || s != \"\") { return 100; }"
              "return prompt::history_count(\"other\") +"
              "  10 * prompt::history_count(\"names\");") == 10);

    /* The history can be read and written by a macro. */
    CHECK(run(&fx, "string s;"
              "prompt::history_add(\"names\", \"second\");"
              "prompt::history_add(\"names\", \"\");"
              "if (prompt::history_count(\"names\") != 2) { return 100; }"
              "if (!prompt::history_get(\"names\", 1, s) ||"
              "    s != \"abcd\") { return 101; }"
              "if (!prompt::history_get(\"names\", 2, s) ||"
              "    s != \"second\") { return 102; }"
              "s = \"keep\";"
              "if (prompt::history_get(\"names\", 3, s) ||"
              "    s != \"keep\") { return 103; }"
              "if (prompt::history_get(\"names\", 0, s)) { return 104; }"
              "if (prompt::history_get(\"names\", -1, s)) { return 105; }"
              "if (prompt::history_get(\"nothing\", 1, s)) { return 106; }"
              "if (prompt::history_count(\"nothing\") != 0) { return 107; }"
              "return 7;") == 7);
    CHECK(store_count(history_double_store(), "names") == 2);

    /* The completion of file names. */
    script_reset(&fx.script);
    script_type(&fx.script, "al");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; int r;"
              "r = bool_to_int(prompt_read(\"F: \", \"f\", \"file\", \"\", s));"
              "if (r != 1 || s != \"@ROOT@/alpha.txt\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_read(\"F: \", \"f\", \"file\", \"\", s);"
              "if (s != \"@ROOT@/beta\") { return 100; }"
              "return prompt::history_count(\"f\");") == 2);

    /* The completion of names which the macro gave. */
    script_reset(&fx.script);
    script_type(&fx.script, "ex");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_names([\"edit_file\", \"edit_buffer\", \"exit\"]);"
              "prompt_read(\"C: \", \"c\", \"name\", \"\", s);"
              "if (s != \"exit\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "ed");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_names([\"edit_file\", \"edit_buffer\", \"exit\"]);"
              "prompt_names([\"edit_x\", \"edit_y\"]);"
              "prompt_read(\"C: \", \"c\", \"name\", \"\", s);"
              "if (s != \"edit_\") { return 100; }"
              "return 7;") == 7);

    /* A completion which is not known; no completion. */
    CHECK(run_error(&fx, "string s; return prompt_read(\"C: \", \"c\", "
                    "\"bogus\", \"\", s);") == BAD);
    CHECK(failed_with(&fx, "The completion bogus is not known"));
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_read(\"C: \", \"none\", \"none\", \"\", s);"
              "if (s != \"be\") { return 100; }"
              "return 7;") == 7);

    /* The events end: the person did not answer. */
    script_reset(&fx.script);
    script_type(&fx.script, "abc");
    CHECK(run(&fx, "string s; s = \"keep\";"
              "if (prompt_read(\"C: \", \"c\", \"none\", \"\", s)) {"
              "  return 100; }"
              "if (s != \"keep\") { return 101; }"
              "return 7;") == 7);
    stop(&fx);
}


/* A prompt which does not want a path (C120): with the completion "none"
 * or "relative" the line starts empty even if the question has the word
 * "file" or "directory" in it, so that the name typed is the whole answer;
 * with "file" it starts with the current directory. */
static void
test_prompt_start_empty(void)
{
    struct fixture fx;

    start(&fx, 1);
    script_type(&fx.script, "python");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_read(\"Language (empty: by the file): \", \"l\","
              "\"none\", \"\", s);"
              "if (s != \"python\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "out.txt");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_read(\"Write block to file: \", \"f\","
              "\"relative\", \"\", s);"
              "if (s != \"out.txt\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_read(\"Make directory: \", \"f\","
              "\"relative\", \"\", s);"
              "if (s != \"be\" && s != \"beta\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "out.txt");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_read(\"Write block to file: \", \"f\","
              "\"file\", \"\", s);"
              "if (s != \"@ROOT@/out.txt\") { return 100; }"
              "return 7;") == 7);
    stop(&fx);
}


static void
test_ask_key(void)
{
    struct fixture fx;

    start(&fx, 1);
    script_key(&fx.script, "y", "y", 0);
    CHECK(run(&fx, "return ask_key(\"Sure?\", \"yn\");") == 'y');
    script_reset(&fx.script);
    script_key(&fx.script, "x", "x", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "N", "N", 0);
    CHECK(run(&fx, "return ask_key(\"Sure?\", \"yn\");") == 'n');
    CHECK(fx.script.next == 3);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "return ask_key(\"Sure?\", \"yn\");") == 0);
    script_reset(&fx.script);
    CHECK(run(&fx, "return ask_key(\"Sure?\", \"yn\");") == 0);
    script_reset(&fx.script);
    script_close(&fx.script);
    CHECK(run(&fx, "return ask_key(\"Sure?\", \"yn\");") == 0);
    stop(&fx);
}


static void
test_hooks(void)
{
    struct fixture fx;
    char path[PATH_MAX * 2];
    char body[PATH_MAX * 3];

    start(&fx, 1);
    snprintf(path, sizeof path, "%s/new_file", root);

    /* A call of edit_file with changes asks the question of the command
     * line. */
    snprintf(body, sizeof body, "insert(\"zz\"); return edit_file(\"%s\");",
             path);
    script_key(&fx.script, "x", "x", 0);
    script_key(&fx.script, "n", "n", 0);
    CHECK(run(&fx, body) == 1);
    CHECK(fx.script.next == 2);
    CHECK(fx.file.path != NULL && strcmp(fx.file.path, path) == 0);

    /* Esc keeps the buffer. */
    snprintf(path, sizeof path, "%s/other_file", root);
    snprintf(body, sizeof body, "insert(\"zz\"); return edit_file(\"%s\");",
             path);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, body) == 0);

    /* A call of exit asks too. */
    script_reset(&fx.script);
    script_key(&fx.script, "n", "n", 0);
    CHECK(run(&fx, "return exit();") == 1);
    CHECK(fx.editor.quit == 1);
    stop(&fx);

    /* The primitive read_string uses the command line: history under the
     * text of the prompt, completion of files when the prompt names a file. */
    start(&fx, 1);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "if (!read_string(\"Edit file: \", s)) { return 100; }"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return prompt::history_count(\"Edit file\");") == 1);
    {
        char want[PATH_MAX * 2];

        snprintf(want, sizeof want, "%s/beta", root);
        CHECK_TEXT(store_entry(history_double_store(), "edit_file", 0), want);
    }
    script_reset(&fx.script);
    script_key(&fx.script, "Up", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "if (!read_string(\"Edit file: \", s)) { return 100; }"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return 7;") == 7);
    /* The word "file" may be in any case. */
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "read_string(\"Name of a FILE: \", s);"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "read_string(\"A fIlE: \", s);"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "read_string(\"A fiLe: \", s);"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "read_string(\"A filE: \", s);"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "read_string(\"A Fil: \", s);"
              "if (s != \"be\") { return 101; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "al");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "if (!read_string(\"Search for: \", s)) { return 100; }"
              "if (s != \"al\") { return 101; }"
              "return prompt::history_count(\"Search for\");") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string s;"
              "return read_string(\"Edit file: \", s);") == 0);
    stop(&fx);
}


static void
test_messages(void)
{
    struct fixture fx;

    start(&fx, 1);
    CHECK(run(&fx, "return inq_msg_level();") == 3);
    CHECK(run(&fx, "string m; return inq_message(m);") == 0);

    /* All messages are shown at the start. */
    CHECK(run(&fx, "message(\"hello\"); error(\"bad\"); return 7;") == 7);
    CHECK(fx.shown_count == 2);
    CHECK_TEXT(fx.shown[0], "hello");
    CHECK(fx.shown_error[0] == 0 && fx.shown_error[1] == 1);
    CHECK(run(&fx, "string m; if (!inq_message(m)) { return 100; }"
              "if (m != \"bad\") { return 101; }"
              "return 7;") == 7);

    /* At level 0 only errors are shown. */
    fx.shown_count = 0;
    CHECK(run(&fx, "return set_msg_level(0);") == 3);
    CHECK(run(&fx, "return inq_msg_level();") == 0);
    CHECK(run(&fx, "message(\"quiet\"); return 7;") == 7);
    CHECK(fx.shown_count == 0);
    CHECK(run(&fx, "string m; inq_message(m); if (m != \"bad\") {"
              "  return 100; } return 7;") == 7);
    CHECK(run(&fx, "error(\"loud\"); return 7;") == 7);
    CHECK(fx.shown_count == 1 && fx.shown_error[0] == 1);
    CHECK(run(&fx, "string m; inq_message(m); if (m != \"loud\") {"
              "  return 100; } return 7;") == 7);

    /* Any other level shows all; the old level comes back. */
    CHECK(run(&fx, "return set_msg_level(1);") == 0);
    CHECK(run(&fx, "message(\"again\"); return 7;") == 7);
    CHECK(fx.shown_count == 2);
    CHECK(run(&fx, "return set_msg_level(2) * 10 + set_msg_level(3);") == 12);
    CHECK(run_error(&fx, "return set_msg_level(4);") == BAD);
    CHECK(failed_with(&fx, "The message level is from 0 to 3."));
    CHECK(run_error(&fx, "return set_msg_level(-1);") == BAD);
    CHECK(run(&fx, "return inq_msg_level();") == 3);

    /* An error waits for a key when asked to. */
    CHECK(run(&fx, "return pause_on_error(1);") == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "x", "x", 0);
    script_key(&fx.script, "space", " ", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    fx.shown_count = 0;
    CHECK(run(&fx, "error(\"boom\"); return 7;") == 7);
    CHECK(fx.script.next == 2);
    CHECK(fx.shown_count == 1);
    CHECK(run(&fx, "message(\"fine\"); return 7;") == 7);
    CHECK(fx.script.next == 2);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "error(\"boom\"); return 7;") == 7);
    CHECK(fx.script.next == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "error(\"boom\"); return 7;") == 7);
    CHECK(fx.script.next == 1);
    CHECK(run(&fx, "return pause_on_error(0);") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "error(\"boom\"); return 7;") == 7);
    CHECK(fx.script.next == 0);

    /* With no key to answer, the macro goes on. */
    CHECK(run(&fx, "pause_on_error(1); return 7;") == 7);
    script_reset(&fx.script);
    CHECK(run(&fx, "error(\"boom\"); return 7;") == 7);
    stop(&fx);
}


static void
test_no_display(void)
{
    struct fixture fx;
    char answer[100];

    start(&fx, 0);
    CHECK(run(&fx, "string b; int h; h = dialog_create(\"" BASIC "\");"
              "return bool_to_int(dialog_run(h, b)) * 10 + "
              "strlen(b);") == 0);
    CHECK(run(&fx, "return menu_run(\"T\", [\"a\"]);") == 0);
    CHECK(run(&fx, "return choice_list(\"T\", [\"a\"], 1);") == 0);
    CHECK(run(&fx, "string s; s = \"keep\";"
              "return prompt_read(\"P: \", \"p\", \"none\", \"\", s);") == 0);
    CHECK(run(&fx, "return ask_key(\"Q?\", \"yn\");") == 0);
    CHECK(macro_dialog_ask(&fx.state, "Q?", "yn") == 0);
    answer[0] = '\0';
    CHECK(macro_dialog_prompt(&fx.state, "P: ", "x", answer, sizeof answer)
          != 0);
    CHECK(macro_dialog_ask(NULL, "Q?", "yn") == 0);
    CHECK(macro_dialog_prompt(NULL, "P: ", "x", answer, sizeof answer) != 0);
    CHECK(macro_dialog_message(&fx.state, 1, "bad") == 0);
    stop(&fx);
}


/* The modules dialog.cb and prompt.cb. */
static void
test_modules(void)
{
    struct fixture fx;

    start(&fx, 1);

    /* The macro message_box. */
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return dialog::message_box(\"Title\", \"Hello\");") == 1);
    CHECK(fx.script.next == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return dialog::message_box(\"A \\\"q\\\" \\\\ b\", "
              "\"x \\\"y\\\" \\\\\");") == 1);
    CHECK(fx.script.next == 1);

    /* The macro quote. */
    CHECK(run(&fx, "if (dialog::quote(\"ab\") != \"\\\"ab\\\"\") {"
              "  return 100; }"
              "if (dialog::quote(\"a\\\"b\\\\c\") != "
              "\"\\\"a\\\\\\\"b\\\\\\\\c\\\"\") { return 101; }"
              "if (dialog::quote(\"\") != \"\\\"\\\"\") { return 102; }"
              "return 7;") == 7);

    /* The macro confirm: Enter is Yes, Esc is No, the keys of the buttons. */
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return dialog::confirm(\"Q\", \"Sure?\");") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "return dialog::confirm(\"Q\", \"Sure?\");") == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Alt-n", "n", MOD_ALT);
    CHECK(run(&fx, "return dialog::confirm(\"Q\", \"Sure?\");") == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Alt-y", "y", MOD_ALT);
    CHECK(run(&fx, "return dialog::confirm(\"Q\", \"Sure?\");") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return dialog::confirm(\"Q\", \"Sure?\");") == 0);

    /* The macro ask_string. */
    script_reset(&fx.script);
    script_type(&fx.script, "!");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; bool r;"
              "r = dialog::ask_string(\"T\", \"Name:\", \"init\", s);"
              "if (!r || s != \"init!\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_type(&fx.script, "!");
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string s; bool r; s = \"keep\";"
              "r = dialog::ask_string(\"T\", \"Name:\", \"init\", s);"
              "if (r || s != \"keep\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; bool r;"
              "r = dialog::ask_string(\"A \\\"long\\\" title for the box\", "
              "\"A label which is long enough to widen the dialog box:\", "
              "\"a \\\"quoted\\\" start\", s);"
              "if (!r || s != \"a \\\"quoted\\\" start\") {"
              "  return 100; }"
              "return 7;") == 7);

    /* The macro ask_selected: the first key typed replaces the initial text
     * (C127). */
    script_reset(&fx.script);
    script_type(&fx.script, "!");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; bool r;"
              "r = dialog::ask_selected(\"T\", \"Name:\", \"init\", s);"
              "if (!r || s != \"!\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_key(&fx.script, "Home", "", 0);
    script_type(&fx.script, "!");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; bool r;"
              "r = dialog::ask_selected(\"T\", \"Name:\", \"init\", s);"
              "if (!r || s != \"!init\") { return 100; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s; bool r;"
              "r = dialog::ask_selected(\"T\", \"Name:\", \"\", s);"
              "if (!r || s != \"\") { return 100; }"
              "return 7;") == 7);

    /* The macro pick. */
    script_reset(&fx.script);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "return dialog::pick(\"Pick\", [\"a\", \"b\", \"c\"]);") ==
          3);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "return dialog::pick(\"Pick\", [\"a\", \"b\", \"c\"]);") ==
          0);

    /* The macro prompt::line. */
    script_reset(&fx.script);
    script_type(&fx.script, "c");
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "if (!prompt::line(\"Q: \", \"h\", \"ab\", s)) {"
              "  return 100; }"
              "if (s != \"abc\") { return 101; }"
              "return prompt::history_count(\"h\");") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string s; s = \"keep\";"
              "if (prompt::line(\"Q: \", \"h\", \"ab\", s)) {"
              "  return 100; }"
              "if (s != \"keep\") { return 101; }"
              "return 7;") == 7);

    /* The macro prompt::file completes file names and keeps the history of
     * files. */
    script_reset(&fx.script);
    script_type(&fx.script, "be");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "if (!prompt::file(\"F: \", \"\", s)) { return 100; }"
              "if (s != \"@ROOT@/beta\") { return 101; }"
              "return prompt::history_count(\"file\");") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string s; return prompt::file(\"F: \", \"\", s);") == 0);

    /* The macro prompt::command completes the names which were given. */
    script_reset(&fx.script);
    script_type(&fx.script, "g");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string s;"
              "prompt_names([\"gamma\", \"delta\"]);"
              "if (!prompt::command(\"C: \", \"\", s)) { return 100; }"
              "if (s != \"gamma\") { return 101; }"
              "return 7;") == 7);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "string s; return prompt::command(\"C: \", \"\", s);") ==
          0);

    /* The macro prompt::yes_no. */
    script_reset(&fx.script);
    script_key(&fx.script, "y", "y", 0);
    CHECK(run(&fx, "return prompt::yes_no(\"Sure?\");") == 1);
    script_reset(&fx.script);
    script_key(&fx.script, "n", "n", 0);
    CHECK(run(&fx, "return prompt::yes_no(\"Sure?\");") == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run(&fx, "return prompt::yes_no(\"Sure?\");") == 0);
    stop(&fx);
}


/* The real editor with the dialog support: the filter of the messages, and
 * the key Alt-E of lmsb.cb which asks for a file name with completion. */
static void
test_editor(void)
{
    struct editor editor;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct macro_dialog state;
    char dirs[EDITOR_DIRS][PATH_MAX];
    char text[EDITOR_MESSAGE];

    CHECK(editor_init(&editor, 80, 22) == 0);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&state, &host);
    macro_dialog_install(&editor.macros, &state);
    CHECK(editor.macros.dialogs == &state);
    CHECK(editor.macros.ask != NULL && editor.macros.prompt != NULL);

    /* At level 0 only errors reach the message line. */
    CHECK(editor_command(&editor, "message first") == 0);
    CHECK_TEXT(editor.message, "first");
    CHECK(editor_command(&editor, "set_msg_level 0") == 0);
    editor_message(&editor, 0, "");
    CHECK(editor_command(&editor, "message quiet") == 0);
    CHECK_TEXT(editor.message, "");
    CHECK(editor_command(&editor, "error loud") == 0);
    CHECK_TEXT(editor.message, "loud");
    CHECK(editor.message_is_error == 1);
    CHECK(editor_command(&editor, "set_msg_level 3") == 0);
    CHECK(editor_command(&editor, "message shown") == 0);
    CHECK_TEXT(editor.message, "shown");
    CHECK(editor.message_is_error == 0);

    /* Alt-E, with the start-up file. */
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, text, sizeof text) == 0);
    script_type(&script, "be");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Alt-e", "e", MOD_ALT) == 0);
    {
        char want[PATH_MAX * 2];

        snprintf(want, sizeof want, "%s/beta", root);
        CHECK(editor.file.path != NULL &&
              strcmp(editor.file.path, want) == 0);
    }

    /* The question of the exit uses the command line. */
    CHECK(editor_command(&editor, "insert zz") == 0);
    script_reset(&script);
    script_key(&script, "n", "n", 0);
    CHECK(editor_key(&editor, "Alt-x", "x", MOD_ALT) == 0);
    CHECK(editor.quit == 1);
    macro_dialog_free(&state);
    editor_free(&editor);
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


/* A control type of the macro language: the commands paint the control, count
 * the key a, keep the place of a click, and do nothing for a hover. */
static const char probe_module[] =
    "module probe {\n"
    "    paint(int h, string n) {\n"
    "        dialog_paint(h, n, 0, 0, \"Hi\", 2);\n"
    "    }\n"
    "    keyed(int h, string n, string k) {\n"
    "        if (k == \"a\") {\n"
    "            dialog_state_set(h, n, dialog_state_get(h, n) + 1);\n"
    "        }\n"
    "    }\n"
    "    clicked(int h, string n, int x, int y) {\n"
    "        dialog_state_set(h, n, x * 100 + y);\n"
    "    }\n"
    "    hovered(int h, string n, int x, int y) {\n"
    "    }\n"
    "    focused(int h, string n, string f, int k) {\n"
    "    }\n"
    "}\n";

#define PROBE_DIALOG                                                      \
    "dialog 40 8 \\\"P\\\"\\n"                                            \
    "control probe box 2 1 10 3\\n"                                       \
    "button ok 2 5 \\\"OK\\\" default\\n"


/* control_type_define and the control of the type in a dialog: the commands
 * of the type draw it and get its keys, and its int state is kept. */
static void
test_control_types(void)
{
    struct fixture fx;
    struct macro_error error;

    start(&fx, 1);
    CHECK(run(&fx, "return bool_to_int(control_type_define(\"bad name\", "
              "\"\", \"\", \"\", \"\", \"\"));") == 0);
    CHECK(run(&fx, "return bool_to_int(control_type_define(\"probe\", "
              "\"probe::paint\", \"probe::keyed\", \"probe::clicked\", "
              "\"probe::hovered\", \"probe::focused\"));") == 1);
    CHECK(macro_load_string(fx.engine, "probe.cb", probe_module,
                            strlen(probe_module), &error) == 0);

    /* The key a adds one to the state; Tab and Enter end the dialog. */
    script_reset(&fx.script);
    script_key(&fx.script, "a", "a", 0);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run(&fx, "string b; int h; int r;"
              "h = dialog_create(\"" PROBE_DIALOG "\");"
              "r = bool_to_int(dialog_run(h, b));"
              "if (r != 1 || b != \"ok\") { return 100; }"
              "return dialog_state_get(h, \"box\");") == 1);
    CHECK(fx.script.next == fx.script.count);

    /* Errors: a handle which is not a dialog, a control which is not there,
     * and a role which is not one of the four. */
    CHECK(run_error(&fx, "return dialog_state_get(99, \"box\");") == BAD);
    CHECK(failed_with(&fx, "There is no dialog with the handle 99."));
    CHECK(run_error(&fx, "return dialog_state_get(1, \"nosuch\");") == BAD);
    CHECK(failed_with(&fx, "The dialog has no control nosuch."));
    CHECK(run_error(&fx, "dialog_paint(1, \"box\", 0, 0, \"x\", 9); "
                    "return 1;") == BAD);
    CHECK(failed_with(&fx, "The role of a text is 0 to 4, not 9."));
    stop(&fx);
}


static void
test_sample_primitives(void)
{
    struct fixture fx;

    start(&fx, 1);
    CHECK(run(&fx, "list got; int h; int w; int hh; int n;"
              "h = dialog_create(\"" BASIC "\");"
              "dialog_set_items(h, \"items\", [\"a\", 2, \"c\"]);"
              "n = dialog_items(h, \"items\", got);"
              "if (n != 3) { return 100; }"
              "if (list_get(got, 1) != \"a\") { return 101; }"
              "if (list_get(got, 2) != \"2\") { return 102; }"
              "if (!dialog_control_size(h, \"items\", w, hh)) { return 103; }"
              "if (w < 1 || hh < 1) { return 104; }"
              "if (dialog_items(h, \"nothing\", got) != 0) { return 105; }"
              "if (!dialog_has_control(h, \"items\")) { return 106; }"
              "if (dialog_has_control(h, \"nothing\")) { return 107; }"
              "return 7;") == 7);
    CHECK(run(&fx, "list braced; list lines; int n;"
              "lines = [\"if (x)\", \"{\"];"
              "n = lang_brace_lines(\"knr\", lines, braced);"
              "if (n != 2) { return 110; }"
              "if (list_get(braced, 2) != \"{\") { return 111; }"
              "return 7;") == 7);
    CHECK(run_error(&fx, "list braced; return lang_brace_lines(\"nope\", "
                    "[\"x\"], braced);") == BAD);
    CHECK(failed_with(&fx, "The brace style nope is not known."));
    stop(&fx);
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char saved[PATH_MAX];

    snprintf(root, sizeof root, "%s/bmdialXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(root) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    CHECK(getcwd(saved, sizeof saved) != NULL);
    make_file("alpha.txt");
    make_file("alpha.c");
    make_file("beta");
    CHECK(chdir(root) == 0);

    test_without_support();
    test_dialog_create();
    test_dialog_run();
    test_dialog_values();
    test_menu_run();
    test_choice_list();
    test_prompt_read();
    test_prompt_start_empty();
    test_ask_key();
    test_hooks();
    test_messages();
    test_no_display();
    test_modules();
    test_editor();
    test_control_types();
    test_sample_primitives();

    CHECK(chdir(saved) == 0);
    remove_tree(root);
    if (failures != 0) {
        printf("test_macro_dialog: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_dialog: all checks passed\n");

    return 0;
}
