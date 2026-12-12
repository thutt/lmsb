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
 * Unit test of the keys of the editor (src/macro_keys.[ch]): the default key
 * table (every command exists, no key which a window manager takes), the
 * user's table over the system one, key maps and sequences through the
 * editor, keystroke macros with a key which fails, pushed back keys, the
 * primitives through macros, the key files of the user, and the macro files
 * of the key editor, the key capture and the pop-up menu.  No display is
 * needed.  Files are made in a directory which mkdtemp makes inside TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "editor.h"
#include "keynames.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct editor editor;
static char user_path[PATH_MAX * 2];

/* The keys which the fake reader gives to read_char. */
static struct ks_key script[8];
static size_t script_count;
static size_t script_next;
static long fake_time;

static const char *const test_module =
    "module t {\n"
    "    void seq_x(void) { insert(\"[x]\"); }\n"
    "    void five(void) { insert(inq_command()); }\n"
    "    void pushz(void) { push_back(key_to_int(\"<z>\")); }\n"
    "    void six(void) { insert(\"6\"); }\n"
    "    void top(void) { insert(\"T\"); }\n"
    "    void local(void) { insert(\"L\"); }\n"
    "    int recorded(void)\n"
    "    {\n"
    "        return keystroke::state();\n"
    "    }\n"
    "    int rc_playback(int times)\n"
    "    {\n"
    "        return keystroke::playback(times);\n"
    "    }\n"
    "    bool first_is_alt_f3(void)\n"
    "    {\n"
    "        return keystroke::name_at(1) == \"Alt-F3\";\n"
    "    }\n"
    "    int reads(void)\n"
    "    {\n"
    "        return read_char();\n"
    "    }\n"
    "    int idle(void)\n"
    "    {\n"
    "        return inq_idle_time();\n"
    "    }\n"
    "}\n";


static const char *const test_module_u =
    "module u {\n"
    "    int maps(void)\n"
    "    {\n"
    "        int map;\n"
    "        int old;\n"
    "\n"
    "        map = new_keyboard();\n"
    "        if (map == 0) { return 1; }\n"
    "        keyboard_push(map);\n"
    "        if (inq_keyboard() != map) { return 2; }\n"
    "        assign_to_key(\"<F12>\", \"t::six\");\n"
    "        if (inq_assignment(\"<F12>\") != \"t::six\") { return 3; }\n"
    "        old = keyboard_pop(1);\n"
    "        if (old != map) { return 4; }\n"
    "        if (inq_assignment(\"<F12>\") != \"\") { return 5; }\n"
    "        if (inq_keyboard() != 1) { return 6; }\n"
    "        if (keyboard_pop(0) != 0) { return 7; }\n"
    "        return 0;\n"
    "    }\n"
    "    int locals(void)\n"
    "    {\n"
    "        int map;\n"
    "        int copy;\n"
    "\n"
    "        map = new_keyboard();\n"
    "        keyboard_push(map);\n"
    "        assign_to_key(\"<F11>\", \"t::top\");\n"
    "        keyboard_pop(0);\n"
    "        copy = copy_keyboard(map);\n"
    "        if (copy == 0 || copy == map) { return 1; }\n"
    "        if (use_local_keyboard(copy) != 0) { return 2; }\n"
    "        if (inq_local_keyboard() != copy) { return 3; }\n"
    "        if (inq_assignment(\"<F11>\") != \"t::top\") { return 4; }\n"
    "        if (use_local_keyboard(0) != copy) { return 5; }\n"
    "        if (inq_assignment(\"<F11>\") != \"\") { return 6; }\n"
    "        if (copy_keyboard(9999) != 0) { return 7; }\n"
    "        return 0;\n"
    "    }\n"
    "    int ints(void)\n"
    "    {\n"
    "        if (key_to_int(\"<a>\") != 97) { return 1; }\n"
    "        if (int_to_key(97) != \"<a>\") { return 2; }\n"
    "        if (key_to_int(\"<Alt-Ctrl-x>\") !=\n"
    "            key_to_int(\"<Ctrl-Alt-x>\")) {\n"
    "            return 3;\n"
    "        }\n"
    "        if (key_to_int(\"<Foo>\") != 0) { return 4; }\n"
    "        if (int_to_key(0) != \"\") { return 5; }\n"
    "        return 0;\n"
    "    }\n"
    "    int typeables(void)\n"
    "    {\n"
    "        int map;\n"
    "\n"
    "        map = new_keyboard();\n"
    "        keyboard_push(map);\n"
    "        keyboard_typeables();\n"
    "        if (inq_assignment(\"<a>\") != \"self_insert\") { return 1; }\n"
    "        if (inq_assignment(\"<}>\") != \"self_insert\") { return 2; }\n"
    "        if (inq_assignment(\"<!>\") != \"self_insert\") { return 5; }\n"
    "        if (inq_assignment(\"<~>\") != \"self_insert\") { return 6; }\n"
    "        if (inq_assignment(\"<space>\") != \"self_insert\") {\n"
    "            return 3;\n"
    "        }\n"
    "        if (inq_assignment(\"<Alt-F6>\") != \"\") { return 4; }\n"
    "        keyboard_pop(1);\n"
    "        return 0;\n"
    "    }\n"
    "    int bad_key(void)\n"
    "    {\n"
    "        assign_to_key(\"<Foo>\", \"left\");\n"
    "        return 1;\n"
    "    }\n"
    "    int bad_key2(void)\n"
    "    {\n"
    "        assign_to_key(\"<F1> x\", \"left\");\n"
    "        return 1;\n"
    "    }\n"
    "    int bad_cmd(void)\n"
    "    {\n"
    "        assign_to_key(\"<F1>\", \"\");\n"
    "        return 1;\n"
    "    }\n"
    "    int bad_local(void)\n"
    "    {\n"
    "        use_local_keyboard(4242);\n"
    "        return 1;\n"
    "    }\n"
    "}\n";


static const char *const test_module_v =
    "module v {\n"
    "    int assign_global(void)\n"
    "    {\n"
    "        assign_to_key(\"<F11>\", \"left\");\n"
    "        return 0;\n"
    "    }\n"
    "    int chars(void)\n"
    "    {\n"
    "        if (inq_kbd_char() != 0) { return 1; }\n"
    "        if (!push_back(key_to_int(\"<x>\"))) { return 2; }\n"
    "        if (!push_back(key_to_int(\"<Alt-F3>\"))) { return 3; }\n"
    "        if (push_back(0)) { return 4; }\n"
    "        if (inq_kbd_char() != key_to_int(\"<Alt-F3>\")) { return 5; }\n"
    "        if (read_char() != key_to_int(\"<Alt-F3>\")) { return 6; }\n"
    "        if (read_char() != key_to_int(\"<x>\")) { return 7; }\n"
    "        if (inq_kbd_char() != 0) { return 8; }\n"
    "        push_back(key_to_int(\"<y>\"));\n"
    "        keyboard_flush();\n"
    "        if (inq_kbd_char() != 0) { return 9; }\n"
    "        return 0;\n"
    "    }\n"
    "    int misc(void)\n"
    "    {\n"
    "        if (inq_idle_default() != 2) { return 1; }\n"
    "        if (insert_mode() != 1) { return 2; }\n"
    "        if (set_ctrl_state(5) != 0) { return 3; }\n"
    "        if (set_ctrl_state(0) != 5) { return 4; }\n"
    "        return 0;\n"
    "    }\n"
    "    int list_keys(void)\n"
    "    {\n"
    "        list found;\n"
    "        int count;\n"
    "\n"
    "        count = keyboard_assignments(1, found);\n"
    "        if (count != list_count(found)) { return 1; }\n"
    "        if (count < 40) { return 2; }\n"
    "        if (keyboard_assignments(4242, found) != 0) { return 3; }\n"
    "        if (list_count(found) != 0) { return 4; }\n"
    "        return 0;\n"
    "    }\n"
    "    int file_type(void)\n"
    "    {\n"
    "        if (use_file_type_keyboard(\".zzz\") != 0) { return 1; }\n"
    "        if (inq_local_keyboard() != 0) { return 2; }\n"
    "        if (use_file_type_keyboard(\"c\") == 0) { return 3; }\n"
    "        if (inq_assignment(\"<F12>\") != \"t::local\") { return 4; }\n"
    "        use_file_type_keyboard(\"zzz\");\n"
    "        if (inq_assignment(\"<F12>\") != \"\") { return 5; }\n"
    "        return 0;\n"
    "    }\n"
    "}\n";


/* The question of leaving with changes is answered with n; the questions
 * are counted. */
static int questions_asked;

static int
fake_ask(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(question);
    LMSB_UNUSED(choices);
    questions_asked++;

    return 'n';
}


static int
fake_reader(void *context, struct ks_key *key)
{
    LMSB_UNUSED(context);
    if (script_next >= script_count) {
        return 0;
    }
    *key = script[script_next];
    script_next++;

    return 1;
}


static long
fake_clock(void *context)
{
    LMSB_UNUSED(context);

    return fake_time;
}


static void
set_script(const char *const *names, size_t count)
{
    size_t i;

    script_count = count;
    script_next = 0;
    for (i = 0; i < count; i++) {
        CHECK(keystroke_key_from_name(names[i], &script[i]) == 0);
    }
}


static int
buffer_is(const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(editor.buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    if (same == 0 && got != NULL) {
        printf("  the buffer has \"%.*s\"\n", conv_uint_to_int(length), got);
    }
    free(got);

    return same;
}


static void
clear_buffer(void)
{
    CHECK(buffer_load_bytes(editor.buffer, "", 0) == 0);
    view_goto(&editor.view, 0, 0);
}


static void
load_test_module(void)
{
    struct macro_error error;
    char detail[300];

    if (macro_load_string(editor.engine, "t.cb", test_module,
                          strlen(test_module), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: t.cb: %s\n", detail);
        failures++;
    }
    if (macro_load_string(editor.engine, "u.cb", test_module_u,
                          strlen(test_module_u), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: u.cb: %s\n", detail);
        failures++;
    }
    if (macro_load_string(editor.engine, "v.cb", test_module_v,
                          strlen(test_module_v), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: v.cb: %s\n", detail);
        failures++;
    }
}


/* The text of the macro file of the user for the next start, or NULL. */
static const char *user_source;


/* Make an editor with the real start-up file; the user's key file has the
 * text, if it is not NULL. */
static void
start(const char *user_keys)
{
    char macro_path[PATH_MAX];

    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];

    CHECK(tmp_make_root("keys") == 0);
    tmp_path(user_path, sizeof user_path, "", "keys.txt");
    if (user_keys != NULL) {
        tmp_write("", "keys.txt", user_keys, 0);
    }
    CHECK(editor_init(&editor, 80, 10) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    if (user_source != NULL) {
        tmp_write("", "user.cb", user_source, 0);
        tmp_path(macro_path, sizeof macro_path, "", "user.cb");
        editor_set_user_macro(&editor, macro_path);
    }
    macro_keys_set_clock(&editor.keys, fake_clock, NULL);
    macro_keys_set_reader(&editor.keys, fake_reader, NULL);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    load_test_module();
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
    fake_time = 1000;
    script_count = 0;
    script_next = 0;
}


static void
finish(void)
{
    editor_free(&editor);
    tmp_remove_tree(root);
}


/* Run a command and give the integer it returns. */
static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t number;
    char detail[300];

    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: %s: %s\n", command, detail);
        failures++;

        return -1;
    }
    number = RESULT_IS_NUMBER(result) ? result.i : -2;
    macro_value_clear(&result);

    return number;
}


static void
press(const char *name)
{
    struct ks_key key;

    CHECK(keystroke_key_from_name(name, &key) == 0);
    editor_key(&editor, key.name, key.text, key.mods);
}


static void
type(const char *text)
{
    char name[8];

    while (*text != '\0') {
        snprintf(name, sizeof name, "<%c>", *text);
        press(name);
        text++;
    }
}


/* Load the module of a command "module::name", if the command has one. */
static void
load_module_of(const char *command)
{
    const char *colons = strstr(command, "::");
    char file[80];
    struct macro_error error;
    char detail[300];

    if (colons == NULL || macro_exists(editor.engine, command) != 0) {
        return;
    }
    snprintf(file, sizeof file, "%.*s.cb", conv_int(colons - command), command);
    if (macro_load_file(editor.engine, file, &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: %s: %s\n", file, detail);
        failures++;
    }
}


static const char *
text_start(void)
{
    static char copy[200000];
    size_t length = 0;
    char *text = buffer_to_bytes(editor.buffer, &length);

    if (text == NULL) {
        copy[0] = '\0';

        return copy;
    }
    if (length >= sizeof copy) {
        length = sizeof copy - 1;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    free(text);

    return copy;
}


static int
text_has(const char *needle)
{
    return strstr(text_start(), needle) != NULL;
}


/* The line of the list which starts with the text, or NULL.  The text of
 * the line is in a static copy, without its line end. */
static const char *
find_line(const char *start)
{
    static char copy[400];
    const char *at = text_start();
    size_t length = strlen(start);

    while (*at != '\0') {
        if (strncmp(at, start, length) == 0) {
            size_t n = strcspn(at, "\n");

            snprintf(copy, sizeof copy, "%.*s", conv_uint_to_int(n), at);

            return copy;
        }
        at += strcspn(at, "\n");
        if (*at == '\n') {
            at++;
        }
    }

    return NULL;
}


/* Shift-F1 shows the key bindings in a buffer of its own, made again at
 * every call: groups with a title, and the key and what it does in columns;
 * Shift-Ctrl-F1 shows the same buffer with the command of each key too (the
 * layout itself is tested in test_layout). */
static void
test_bindings_buffer(void)
{
    size_t before;
    const char *line;
    static const char *const titles[] = {
        "Cursor movement\n", "Editing\n", "Search and replace\n",
        "Windows and buffers\n", "Files\n", "Marks and bookmarks\n",
        "Macros and keystroke macros\n", "Colors and fonts\n",
        "Build and errors\n", "Other\n"
    };
    size_t i;

    start(NULL);
    before = bufferlist_count(&editor.buffers);
    press("<Shift-F1>");
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    CHECK(strncmp(text_start(), "Key bindings: ", 14) == 0);
    CHECK(text_has("keys.  Shift-Ctrl-F1 adds the commands."));

    /* A key and its description, in two columns: no command. */
    line = find_line("<Alt-w> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strstr(line, "write_buffer") == NULL);
        CHECK(strstr(line, "  Write the buffer to its file") != NULL);
    }
    line = find_line("<Alt-l> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strstr(line, "mark 3") == NULL);
        CHECK(strstr(line, "  Mark whole lines") != NULL);
    }
    line = find_line("<Alt-3> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strstr(line, "bookmarks::drop") == NULL);
        CHECK(strstr(line, "  Drop bookmark 3") != NULL);
    }
    line = find_line("<Shift-F1> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strstr(line, "keys::bindings") == NULL);
        CHECK(strstr(line, "  List the key assignments") != NULL);
    }
    line = find_line("<Shift-Ctrl-F1> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strstr(line, "  List keys with their commands") != NULL);
        CHECK(strstr(text_start(), "Macros and keystroke macros\n") <
              strstr(text_start(), "<Shift-Ctrl-F1> "));
        CHECK(strstr(text_start(), "<Shift-Ctrl-F1> ") <
              strstr(text_start(), "Colors and fonts\n"));
    }

    /* The groups come in order, each with a title line. */
    for (i = 0; i < sizeof titles / sizeof titles[0]; i++) {
        const char *at = strstr(text_start(), titles[i]);

        CHECK(at != NULL);
        CHECK(at == text_start() || at[-1] == '\n');
        if (i > 0) {
            CHECK(at != NULL &&
                  strstr(text_start(), titles[i - 1]) < at);
        }
    }

    /* The keys are in the order of their names within a group. */
    CHECK(strstr(text_start(), "<Alt-,>") != NULL);
    CHECK(strstr(text_start(), "<Alt-,>") <
          strstr(text_start(), "<Alt-s>"));
    CHECK(strstr(text_start(), "<Alt-comma>") == NULL);
    CHECK(strstr(text_start(), "bracketright") == NULL);
    CHECK(strstr(text_start(), "<Ctrl-End>") <
          strstr(text_start(), "<Down>"));

    /* The buffer is read only, and every key which would change it is
     * refused with the message. */
    CHECK(buffer_read_only(editor.buffer) != 0);
    {
        char *before_text;
        size_t before_length = 0;
        char *after_text;
        size_t after_length = 0;

        before_text = buffer_to_bytes(editor.buffer, &before_length);
        press("<x>");
        CHECK(strcmp(editor.message, "Buffer is read only.") == 0);
        CHECK(editor.message_is_error != 0);
        editor.message[0] = '\0';
        press("<Enter>");
        CHECK(strcmp(editor.message, "Buffer is read only.") == 0);
        press("<Del>");
        press("<Backspace>");
        press("<Tab>");
        press("<Alt-u>");
        after_text = buffer_to_bytes(editor.buffer, &after_length);
        CHECK(before_text != NULL && after_text != NULL);
        CHECK(before_length == after_length);
        CHECK(before_text != NULL && after_text != NULL &&
              memcmp(before_text, after_text, before_length) == 0);
        CHECK(buffer_modified(editor.buffer) == 1);
        free(before_text);
        free(after_text);
    }

    /* The cursor and the search work in it. */
    press("<Ctrl-End>");
    CHECK(editor.view.line > 50);
    press("<Ctrl-Home>");
    CHECK(editor.view.line == 0);

    /* A second call does not make a second buffer, and shows a change. */
    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<F11>", "left",
                          "") == 0);
    press("<Shift-F1>");
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    line = find_line("<F11> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK_TEXT(line, "<F11>                Move one column left");
    }

    /* The other key makes the same buffer again, in the other form, with
     * the cursor at the top; the first key goes back. */
    press("<Ctrl-End>");
    CHECK(editor.view.line > 50);
    press("<Shift-Ctrl-F1>");
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    CHECK(run("find_buffer \"Key bindings\"") != 0);
    CHECK(run("find_buffer \"Key bindings\"") == run("inq_buffer"));
    CHECK(editor.view.line == 0);
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(strncmp(text_start(), "Key bindings: ", 14) == 0);
    CHECK(text_has("keys.  Shift-F1 shows only the keys and what they do."));
    line = find_line("<F11> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strncmp(line, "<F11>     ", 10) == 0);
        CHECK(strstr(line, "  left  ") != NULL);
        CHECK(strstr(line, "  Move one column left") != NULL);
    }
    line = find_line("<Alt-w> ");
    CHECK(line != NULL);
    if (line != NULL) {
        CHECK(strstr(line, "  write_buffer  ") != NULL);
        CHECK(strstr(line, "  Write the buffer to its file") != NULL);
    }
    press("<Ctrl-End>");
    press("<Shift-Ctrl-F1>");
    CHECK(editor.view.line == 0);
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    press("<Shift-F1>");
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    CHECK(editor.view.line == 0);
    CHECK(text_has("keys.  Shift-Ctrl-F1 adds the commands."));
    CHECK(find_line("<Alt-w>  ") != NULL);

    /* The list is not a file: leaving while it is shown asks nothing. */
    editor_set_hooks(&editor, NULL, fake_ask, NULL);
    questions_asked = 0;
    press("<Alt-x>");
    CHECK(questions_asked == 0);
    CHECK(editor.quit != 0);
    finish();

    /* A modified file still asks. */
    start(NULL);
    editor_set_hooks(&editor, NULL, fake_ask, NULL);
    type("text");
    questions_asked = 0;
    press("<Alt-x>");
    CHECK(questions_asked == 1);
    finish();
}


static void
test_default_table(void)
{
    char path[PATH_MAX * 2];
    char *text = NULL;
    size_t length = 0;
    const char *at;
    size_t count = 0;
    static const char *const taken[] = {
        "<Alt-Tab>", "<Alt-F1>", "<Alt-F2>", "<Alt-F3>", "<Alt-F4>",
        "<Alt-F7>", "<Alt-F8>", "<Alt-space>", "<Alt-Left>", "<Alt-Right>",
        "<Ctrl-Alt-Left>", "<Ctrl-Alt-Right>", "<Ctrl-Alt-Delete>",
        "<Ctrl-Alt-t>", "<Ctrl-Alt-F1>", "<Ctrl-Alt-F2>", "<Ctrl-Alt-F3>",
        "<Ctrl-Alt-F4>", "<Ctrl-Alt-F5>", "<Ctrl-Alt-F6>"
    };
    size_t i;

    start(NULL);
    snprintf(path, sizeof path, "%s/keytables/default.keys",
             LMSB_MACROS_SOURCE);
    CHECK(config_read_file(path, &text, &length) == 0);
    CHECK(text != NULL);
    if (text == NULL) {
        finish();

        return;
    }

    /* Every key of the file is in the table, with its command, and every
     * command is a primitive or a macro which the editor can load. */
    at = text;
    while (*at != '\0') {
        const char *end = strchr(at, '\n');
        char line[KT_COMMAND + KT_SEQ];
        char seq[KT_SEQ];
        char first[128];
        size_t used = 0;
        const char *command;
        size_t n;

        if (end == NULL) {
            end = at + strlen(at);
        }
        snprintf(line, sizeof line, "%.*s", conv_int(end - at), at);
        at = *end == '\0' ? end : end + 1;
        if (line[0] != '<') {
            continue;
        }
        count++;
        CHECK(kt_canonical_sequence(line, seq, sizeof seq, &used, NULL, 0) ==
              0);
        command = line + used;
        while (*command == ' ') {
            command++;
        }
        n = strcspn(command, " ");
        snprintf(first, sizeof first, "%.*s", conv_uint_to_int(n), command);
        load_module_of(first);
        if (macro_exists(editor.engine, first) == 0) {
            printf("  the command %s of %s does not exist\n", first, seq);
        }
        CHECK(macro_exists(editor.engine, first) != 0);
        CHECK(strcmp(line, seq) == 0 || strncmp(line, seq, used) == 0);
        {
            const struct kt_binding *binding = keytable_find(
                &editor.keys.table, KT_GLOBAL, seq);

            CHECK(binding != NULL);
            CHECK(binding != NULL && strcmp(binding->command, command) == 0);
        }
        for (i = 0; i < sizeof taken / sizeof taken[0]; i++) {
            if (strcmp(seq, taken[i]) == 0) {
                printf("  %s is taken by the window managers\n", seq);
                failures++;
            }
        }
    }
    CHECK(count >= 60);
    {
        static const struct {
            const char *key;
            const char *command;
        } required[] = {
            { "<F7>", "keystroke::remember" },
            { "<F8>", "keystroke::playback 1" },
            { "<Shift-F10>", "popup::open" }, { "<Menu>", "popup::open" },
            { "<Shift-F9>", "keys::edit" }, { "<Ctrl-F9>", "key::show" },
            { "<Alt-x>", "exit" }, { "<Alt-w>", "write_buffer" },
            { "<Left>", "left" }, { "<Home>", "beginning_of_line" }
        };

        for (i = 0; i < sizeof required / sizeof required[0]; i++) {
            const struct kt_binding *binding = keytable_find(
                &editor.keys.table, KT_GLOBAL, required[i].key);

            CHECK(binding != NULL);
            CHECK(binding != NULL &&
                  strcmp(binding->command, required[i].command) == 0);
        }
    }
    CHECK(keytable_count(&editor.keys.table, KT_GLOBAL) == count);

    /* The engine knows the keys too (for macro_key_command). */
    CHECK(macro_key_command(editor.engine, "<Alt-w>") != NULL);
    CHECK(macro_key_command(editor.engine, "<Alt-w>") != NULL &&
          strcmp(macro_key_command(editor.engine, "<Alt-w>"),
                 "write_buffer") == 0);
    free(text);
    finish();
}


static void
test_popup_data(void)
{
    char path[PATH_MAX * 2];
    char *text = NULL;
    size_t length = 0;
    const char *at;
    int entries = 0;

    start(NULL);
    snprintf(path, sizeof path, "%s/popup.txt", LMSB_MACROS_SOURCE);
    CHECK(config_read_file(path, &text, &length) == 0);
    if (text == NULL) {
        finish();

        return;
    }
    at = text;
    while (*at != '\0') {
        const char *end = strchr(at, '\n');
        char line[300];
        const char *bar;

        if (end == NULL) {
            end = at + strlen(at);
        }
        snprintf(line, sizeof line, "%.*s", conv_int(end - at), at);
        at = *end == '\0' ? end : end + 1;
        if (line[0] == '#' || line[0] == '\0') {
            continue;
        }
        entries++;
        bar = strchr(line, '|');
        if (bar != NULL) {
            char first[128];
            const char *command = bar + 1;

            while (*command == ' ') {
                command++;
            }
            snprintf(first, sizeof first, "%.*s",
                     conv_uint_to_int(strcspn(command, " ")), command);
            load_module_of(first);
            if (macro_exists(editor.engine, first) == 0) {
                printf("  the command %s of the pop-up menu is missing\n",
                       first);
            }
            CHECK(macro_exists(editor.engine, first) != 0);
        }
    }
    CHECK(entries >= 10);
    free(text);
    finish();
}


/* The pop-up menu with no menu file in the macro path says so. */
static void
test_popup_missing(void)
{
    struct macro_error error;
    char dirs[EDITOR_DIRS][PATH_MAX];

    start(NULL);
    CHECK(macro_load_file(editor.engine, "popup.cb", &error) == 0);
    tmp_path(dirs[0], PATH_MAX, "", "");
    editor_set_dirs(&editor, dirs, 1);
    run("popup::open");
    CHECK(editor.message_is_error == 1);
    CHECK_TEXT(editor.message,
               "The pop-up menu file popup.txt is empty or missing.");
    finish();
}



static void
test_macro_files(void)
{
    struct macro_error error;
    char detail[300];
    static const char *const files[] = { "keys.cb", "key.cb", "popup.cb" };
    size_t i;

    start(NULL);
    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        if (macro_load_file(editor.engine, files[i], &error) != 0) {
            macro_error_format(&error, detail, sizeof detail);
            printf("FAILED: %s: %s\n", files[i], detail);
            failures++;
        }
    }
    CHECK(macro_exists(editor.engine, "keys::edit") != 0);
    CHECK(macro_exists(editor.engine, "key::capture") != 0);
    CHECK(macro_exists(editor.engine, "key::show") != 0);
    CHECK(macro_exists(editor.engine, "popup::open") != 0);

    /* The menu is read from the data file: labels and commands. */
    {
        const char *probe =
            "module probe {\n"
            "    int labels(void)\n"
            "    {\n"
            "        list labels;\n"
            "        list commands;\n"
            "        int count;\n"
            "\n"
            "        count = popup::load(labels, commands);\n"
            "        if (count < 10) { return 1; }\n"
            "        if (list_count(labels) != count) { return 2; }\n"
            "        if (list_count(commands) != count) { return 3; }\n"
            "        if (list_get(labels, 1) != \"&Write the file\") {\n"
            "            return 4;\n"
            "        }\n"
            "        if (list_get(commands, 1) != \"write_buffer\") {\n"
            "            return 5;\n"
            "        }\n"
            "        if (list_get(labels, 3) != \"-\") { return 6; }\n"
            "        if (list_get(commands, 3) != \"\") { return 7; }\n"
            "        return 0;\n"
            "    }\n"
            "    string describe(void)\n"
            "    {\n"
            "        return key::describe(\"<a>\", 97);\n"
            "    }\n"
            "}\n";

        CHECK(macro_load_string(editor.engine, "probe.cb", probe,
                                strlen(probe), &error) == 0);
        CHECK(run("probe::labels") == 0);
    }
    finish();
}


/* The text of a string result of a command, or "" when it failed. */
static void
run_text(const char *command, char *out, size_t size)
{
    struct macro_value result;
    struct macro_error error;

    out[0] = '\0';
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s\n", command);
        failures++;

        return;
    }
    if (result.type == MACRO_STRING) {
        snprintf(out, size, "%s", result.s);
    }
    macro_value_clear(&result);
}


/* The buffer of the key bindings has the language keys: the key of each line
 * is a keyword, the command is a string, the description and the heading are
 * comments, the title of a group is a directive. */
static void
check_language(const char *key_name)
{
    static const char probe[] =
        "module kp {\n"
        "    string roles(int line)\n"
        "    {\n"
        "        string r;\n"
        "        line_roles(line, r);\n"
        "        return r;\n"
        "    }\n"
        "}\n";
    struct macro_error error;
    char roles[400];
    const char *line;
    const char *newline;
    size_t key_length;
    size_t i;
    size_t titles_seen;
    char command[40];

    start(NULL);
    press(key_name);
    CHECK(macro_load_string(editor.engine, "kp.cb", probe, strlen(probe),
                            &error) == 0);
    /* The buffer says its language. */
    run_text("inq_language", roles, sizeof roles);
    CHECK(strcmp(roles, "keys") == 0);

    /* The heading is a comment, from its first byte to its last. */
    run_text("kp::roles 1", roles, sizeof roles);
    CHECK(strlen(roles) > 10);
    for (i = 0; roles[i] != '\0'; i++) {
        CHECK(roles[i] == 'c');
    }

    /* The line below the heading is empty. */
    run_text("kp::roles 2", roles, sizeof roles);
    CHECK(roles[0] == '\0');

    /* Every line after the heading is a group title, a binding or empty.
     * A title is a directive from its first byte to its last.  A binding
     * is cells: the key (a bold keyword), the command (a string) and the
     * description (a comment), and the blanks between them are plain. */
    line = text_start() + strcspn(text_start(), "\n") + 2;
    titles_seen = 0;
    for (i = 3; *line != '\0'; i++) {
        size_t length;
        size_t j;

        newline = strchr(line, '\n');
        CHECK(newline != NULL);
        if (newline == NULL) {
            break;
        }
        length = conv_size(newline - line);
        snprintf(command, sizeof command, "kp::roles %d", conv_uint_to_int(i));
        run_text(command, roles, sizeof roles);
        CHECK(strlen(roles) == length);
        if (length > 0) {
            CHECK(newline[-1] != ' ');
        }
        if (length == 0) {
            line = newline + 1;
            continue;
        }
        if (line[0] != '<') {
            titles_seen++;
            for (j = 0; j < length && j < strlen(roles); j++) {
                CHECK(roles[j] == 'p');
            }
        } else {
            size_t key_end = strcspn(line, " ");
            size_t command_start = key_end;
            size_t command_end;
            size_t text_start_at;

            key_length = key_end;
            CHECK(key_length > 2 && key_length < length);
            while (command_start < length && line[command_start] == ' ') {
                command_start++;
            }
            command_end = command_start;
            while (command_end < length &&
                   !(line[command_end] == ' ' &&
                     (command_end + 1 >= length ||
                      line[command_end + 1] == ' '))) {
                command_end++;
            }
            text_start_at = command_end;
            while (text_start_at < length && line[text_start_at] == ' ') {
                text_start_at++;
            }
            for (j = 0; j < length && j < strlen(roles); j++) {
                char want = 'c';

                if (j < key_end) {
                    want = 'k';
                } else if (j < command_start) {
                    want = '.';
                } else if (j < command_end) {
                    want = 's';
                } else if (j < text_start_at) {
                    want = '.';
                }
                CHECK(roles[j] == want);
            }
        }
        line = newline + 1;
    }
    CHECK(titles_seen == 10);
    CHECK(i > 50);
    finish();
}


/* Both forms have the key as a keyword.  The full form has the command as a
 * string and the description as a comment; the short form has no command
 * column, so its description takes the role of the command. */
static void
test_bindings_language(void)
{
    check_language("<Shift-F1>");
    check_language("<Shift-Ctrl-F1>");
}


/* A macro which lays out a known small key table with keys::layout, at the
 * width of its argument, and gives the lines joined by line ends. */
static const char *const test_module_layout =
    "module kl {\n"
    "    string long_command(void)\n"
    "    {\n"
    "        return \"a_command_name_of_forty_one_characters_x\";\n"
    "    }\n"
    "\n"
    "    string lines(int width, int full)\n"
    "    {\n"
    "        list a;\n"
    "        list h;\n"
    "\n"
    "        list_append(a, \"<F2> up\");\n"
    "        list_append(a, \"<Down> down\");\n"
    "        list_append(a, \"<Alt-w> write_buffer\");\n"
    "        list_append(a, \"<Alt-s> search::forward\");\n"
    "        list_append(a, \"<F5> search::strange\");\n"
    "        list_append(a, \"<F4> mystery\");\n"
    "        list_append(a, \"<Ctrl-Keypad-Right> \"\n"
    "                       + \"brace::goto_match\");\n"
    "        list_append(a, \"<F3> \" + long_command());\n"
    "        list_append(h, \"up|Cursor movement|Move one line up\");\n"
    "        list_append(h, \"down|Cursor movement|Move one line down\");\n"
    "        list_append(h, \"write_buffer|Files|Write the buffer\");\n"
    "        list_append(h, \"search::forward|Search and replace|Search\");\n"
    "        list_append(h, \"brace::goto_match|Cursor movement|\"\n"
    "                   + \"A description which is far too long to fit in\"\n"
    "                   + \" a column of text\");\n"
    "        list_append(h, long_command() + \"|Editing|Short\");\n"
    "        return list_join(keys::layout(a, h, width, full), \"\\n\");\n"
    "    }\n"
    "}\n";


/* Run kl::lines at a width and copy the text. */
static const char *
layout_text(int width, int full)
{
    static char copy[4000];
    char command[40];

    snprintf(command, sizeof command, "kl::lines %d %d", width, full);
    run_text(command, copy, sizeof copy);

    return copy;
}


/* The line of the text at the index (from 0), in a static copy. */
static const char *
line_of(const char *text, size_t index)
{
    static char copy[400];

    while (index > 0 && *text != '\0') {
        text += strcspn(text, "\n");
        if (*text == '\n') {
            text++;
        }
        index--;
    }
    snprintf(copy, sizeof copy, "%.*s", conv_uint_to_int(strcspn(text, "\n")),
             text);

    return copy;
}


/* The layout of a known small key table in both forms: the heading, the
 * groups in their order and sorted keys, the key column which is never cut,
 * the columns which give way (with the cut mark), the group of a command
 * which the help does not know, narrow windows, and two columns of groups. */
static void
test_layout(void)
{
    struct macro_error error;
    const char *text;
    char detail[300];
    size_t i;

    start(NULL);
    load_module_of("keys::layout");
    if (macro_load_string(editor.engine, "kl.cb", test_module_layout,
                          strlen(test_module_layout), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: kl.cb: %s\n", detail);
        failures++;
        finish();

        return;
    }

    /* The short form at 80 columns: the key column is as wide as the
     * longest key (19), the description gets what is left (59). */
    text = layout_text(80, 0);
    CHECK_TEXT(line_of(text, 0),
               "Key bindings: 8 keys.  Shift-Ctrl-F1 adds th"
               "e commands.");
    CHECK_TEXT(line_of(text, 1),
               "");
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  A description which is "
               "far too long to fit in a column of ~");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               Move one line down");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 Move one line up");
    CHECK_TEXT(line_of(text, 6),
               "");
    CHECK_TEXT(line_of(text, 7),
               "Editing");
    CHECK_TEXT(line_of(text, 8),
               "<F3>                 Short");
    CHECK_TEXT(line_of(text, 9),
               "");
    CHECK_TEXT(line_of(text, 10),
               "Search and replace");
    CHECK_TEXT(line_of(text, 11),
               "<Alt-s>              Search");
    CHECK_TEXT(line_of(text, 12),
               "<F5>                 search::strange");
    CHECK_TEXT(line_of(text, 13),
               "");
    CHECK_TEXT(line_of(text, 14),
               "Files");
    CHECK_TEXT(line_of(text, 15),
               "<Alt-w>              Write the buffer");
    CHECK_TEXT(line_of(text, 16),
               "");
    CHECK_TEXT(line_of(text, 17),
               "Other");
    CHECK_TEXT(line_of(text, 18),
               "<F4>                 mystery");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 80);
    }
    /* The full form: the command column is cut at 36, and what is left
     * is the description. */
    text = layout_text(80, 1);
    CHECK_TEXT(line_of(text, 0),
               "Key bindings: 8 keys.  Shift-F1 shows only t"
               "he keys and what they do.");
    CHECK_TEXT(line_of(text, 1),
               "");
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  brace::goto_match      "
               "               A description which ~");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               down                   "
               "               Move one line down");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 up                     "
               "               Move one line up");
    CHECK_TEXT(line_of(text, 6),
               "");
    CHECK_TEXT(line_of(text, 7),
               "Editing");
    CHECK_TEXT(line_of(text, 8),
               "<F3>                 a_command_name_of_forty"
               "_one_charact~  Short");
    CHECK_TEXT(line_of(text, 9),
               "");
    CHECK_TEXT(line_of(text, 10),
               "Search and replace");
    CHECK_TEXT(line_of(text, 11),
               "<Alt-s>              search::forward        "
               "               Search");
    CHECK_TEXT(line_of(text, 12),
               "<F5>                 search::strange");
    CHECK_TEXT(line_of(text, 13),
               "");
    CHECK_TEXT(line_of(text, 14),
               "Files");
    CHECK_TEXT(line_of(text, 15),
               "<Alt-w>              write_buffer           "
               "               Write the buffer");
    CHECK_TEXT(line_of(text, 16),
               "");
    CHECK_TEXT(line_of(text, 17),
               "Other");
    CHECK_TEXT(line_of(text, 18),
               "<F4>                 mystery");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 80);
    }
    /* A narrow window: the description gives way, the key stays whole. */
    text = layout_text(40, 0);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  A description whic~");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               Move one line down");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 Move one line up");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 40);
    }
    text = layout_text(40, 1);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  brac~  A descripti~");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               down   Move one li~");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 up     Move one li~");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 40);
    }
    /* Less than 12 columns for the description: it is left out. */
    text = layout_text(30, 0);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>");
    CHECK_TEXT(line_of(text, 4),
               "<Down>");
    CHECK_TEXT(line_of(text, 5),
               "<F2>");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 30);
    }
    /* The command is cut to what is left, and goes at 4 columns. */
    text = layout_text(30, 1);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  brace::g~");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               down");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 up");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 30);
    }
    text = layout_text(24, 1);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>");
    CHECK_TEXT(line_of(text, 4),
               "<Down>");
    CHECK_TEXT(line_of(text, 5),
               "<F2>");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 24);
    }
    /* A window which has no room for the key and the next column: the
     * line is the key alone, uncut. */
    text = layout_text(20, 0);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>");
    CHECK_TEXT(line_of(text, 4),
               "<Down>");
    CHECK_TEXT(line_of(text, 5),
               "<F2>");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 20);
    }
    text = layout_text(20, 1);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>");
    CHECK_TEXT(line_of(text, 4),
               "<Down>");
    CHECK_TEXT(line_of(text, 5),
               "<F2>");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 20);
    }
    /* A window of 160 columns or more has two columns of groups. */
    text = layout_text(170, 0);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement                             "
               "                                          Fi"
               "les");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  A description which is "
               "far too long to fit in a column of text   <A"
               "lt-w>              Write the buffer");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               Move one line down");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 Move one line up       "
               "                                          Ot"
               "her");
    CHECK_TEXT(line_of(text, 6),
               "                                            "
               "                                          <F"
               "4>                 mystery");
    CHECK_TEXT(line_of(text, 7),
               "Editing");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 170);
    }
    text = layout_text(170, 1);
    CHECK_TEXT(line_of(text, 2),
               "Cursor movement                             "
               "                                          Fi"
               "les");
    CHECK_TEXT(line_of(text, 3),
               "<Ctrl-Keypad-Right>  brace::goto_match      "
               "               A description which is f~  <A"
               "lt-w>              write_buffer             "
               "             Write the buffer");
    CHECK_TEXT(line_of(text, 4),
               "<Down>               down                   "
               "               Move one line down");
    CHECK_TEXT(line_of(text, 5),
               "<F2>                 up                     "
               "               Move one line up           Ot"
               "her");
    CHECK_TEXT(line_of(text, 6),
               "                                            "
               "                                          <F"
               "4>                 mystery");
    CHECK_TEXT(line_of(text, 7),
               "Editing");
    for (i = 0; i < 21; i++) {
        CHECK(strlen(line_of(text, i)) <= 170);
    }

    /* The edges of the widths.  The short form needs 12 columns for the
     * description after the key and two blanks (33), else it is left out. */
    CHECK_TEXT(line_of(layout_text(33, 0), 3),
               "<Ctrl-Keypad-Right>  A descripti~");
    CHECK_TEXT(line_of(layout_text(32, 0), 3), "<Ctrl-Keypad-Right>");

    /* The full form needs the key, a command of 4 columns and a description
     * of 12 (39); with less the command has what is left, and the
     * description is left out; the command needs 4 columns (25). */
    CHECK_TEXT(line_of(layout_text(39, 1), 3),
               "<Ctrl-Keypad-Right>  bra~  A descripti~");
    CHECK_TEXT(line_of(layout_text(38, 1), 3),
               "<Ctrl-Keypad-Right>  brace::goto_match");
    CHECK_TEXT(line_of(layout_text(25, 1), 3),
               "<Ctrl-Keypad-Right>  bra~");
    CHECK_TEXT(line_of(layout_text(24, 1), 3), "<Ctrl-Keypad-Right>");
    CHECK_TEXT(line_of(layout_text(21, 1), 3), "<Ctrl-Keypad-Right>");

    /* The description of the full form is at most 39 columns wide however
     * wide the window is; the short form has no limit but the window. */
    CHECK_TEXT(line_of(layout_text(159, 1), 3),
               "<Ctrl-Keypad-Right>  brace::goto_match"
               "                     A description which is far too long to~");
    CHECK_TEXT(line_of(layout_text(159, 0), 3),
               "<Ctrl-Keypad-Right>  A description which is far too long "
               "to fit in a column of text");

    /* Two columns of groups start at 160 columns and not before. */
    CHECK(strstr(line_of(layout_text(160, 0), 2), "Files") != NULL);
    CHECK(strstr(line_of(layout_text(159, 0), 2), "Files") == NULL);

    /* The columns are (width - 2) / 2 wide, with two blanks between: at an
     * odd width the second column starts at 86 as at 170. */
    CHECK_TEXT(line_of(layout_text(171, 0), 2) + 86, "Files");
    CHECK_TEXT(line_of(layout_text(170, 0), 2) + 86, "Files");
    finish();
}


/* A macro which lays out punctuation keys in the short form, with no help
 * file, so that the description of each line is its command. */
static const char *const test_module_short =
    "module ks {\n"
    "    string lines(void)\n"
    "    {\n"
    "        list a;\n"
    "        list h;\n"
    "\n"
    "        list_append(a, \"<Alt-comma> c01\");\n"
    "        list_append(a, \"<Alt-equal> c02\");\n"
    "        list_append(a, \"<Alt-period> c03\");\n"
    "        list_append(a, \"<Ctrl-bracketright> c04\");\n"
    "        list_append(a, \"<Ctrl-bracketleft> c05\");\n"
    "        list_append(a, \"<Shift-Ctrl-backslash> c06\");\n"
    "        list_append(a, \"<Ctrl-Alt-slash> c07\");\n"
    "        list_append(a, \"<Alt-semicolon> c08\");\n"
    "        list_append(a, \"<Alt-apostrophe> c09\");\n"
    "        list_append(a, \"<Ctrl-grave> c10\");\n"
    "        list_append(a, \"<Alt-minus> c11\");\n"
    "        list_append(a, \"<Ctrl-minus> c12\");\n"
    "        list_append(a, \"<Keypad-minus> c13\");\n"
    "        list_append(a, \"<Keypad-period> c14\");\n"
    "        list_append(a, \"<comma> c15\");\n"
    "        list_append(a, \"<Alt-space> c16\");\n"
    "        list_append(a, \"<Alt-Left> c17\");\n"
    "        list_append(a, \"<Ctrl-Keypad-Right> c18\");\n"
    "        list_append(a, \"<Alt-F2> c19\");\n"
    "        list_append(a, \"<Alt-x> c20\");\n"
    "        return list_join(keys::layout(a, h, 80, 0), \"\\n\");\n"
    "    }\n"
    "}\n";


/* The short names of the punctuation keys: a key with a modifier shows its
 * character, minus keeps its name (and so do the keypad and the keys which
 * have no modifier), and the list stays in the order of the long names. */
static void
test_short_keys(void)
{
    struct macro_error error;
    char detail[300];
    static char text[4000];
    static const struct {
        const char *key;
        const char *command;
        const char *absent;
    } shown[] = {
        { "<Alt-,>", "c01", "<Alt-comma>" },
        { "<Alt-=>", "c02", "<Alt-equal>" },
        { "<Alt-.>", "c03", "<Alt-period>" },
        { "<Ctrl-]>", "c04", "<Ctrl-bracketright>" },
        { "<Ctrl-[>", "c05", "<Ctrl-bracketleft>" },
        { "<Shift-Ctrl-\\>", "c06", "<Shift-Ctrl-backslash>" },
        { "<Ctrl-Alt-/>", "c07", "<Ctrl-Alt-slash>" },
        { "<Alt-;>", "c08", "<Alt-semicolon>" },
        { "<Alt-'>", "c09", "<Alt-apostrophe>" },
        { "<Ctrl-`>", "c10", "<Ctrl-grave>" }
    };
    static const struct {
        const char *key;
        const char *command;
    } kept[] = {
        { "<Alt-minus>", "c11" }, { "<Ctrl-minus>", "c12" },
        { "<Keypad-minus>", "c13" }, { "<Keypad-period>", "c14" },
        { "<comma>", "c15" }, { "<Alt-space>", "c16" },
        { "<Alt-Left>", "c17" }, { "<Ctrl-Keypad-Right>", "c18" },
        { "<Alt-F2>", "c19" }, { "<Alt-x>", "c20" }
    };
    size_t i;

    start(NULL);
    load_module_of("keys::layout");
    if (macro_load_string(editor.engine, "ks.cb", test_module_short,
                          strlen(test_module_short), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: ks.cb: %s\n", detail);
        failures++;
        finish();

        return;
    }
    run_text("ks::lines", text, sizeof text);
    for (i = 0; i < sizeof shown / sizeof shown[0]; i++) {
        char want[80];

        snprintf(want, sizeof want, "\n%-19s  %s\n", shown[i].key,
                 shown[i].command);
        if (strstr(text, want) == NULL) {
            printf("  missing: %s\n", want);
        }
        CHECK(strstr(text, want) != NULL);
        CHECK(strstr(text, shown[i].absent) == NULL);
    }
    for (i = 0; i < sizeof kept / sizeof kept[0]; i++) {
        char want[80];

        snprintf(want, sizeof want, "\n%-19s  %s\n", kept[i].key,
                 kept[i].command);
        if (strstr(text, want) == NULL) {
            printf("  missing: %s\n", want);
        }
        CHECK(strstr(text, want) != NULL);
    }

    /* The order is that of the long names: comma, equal, period. */
    CHECK(strstr(text, "<Alt-,>") < strstr(text, "<Alt-=>"));
    CHECK(strstr(text, "<Alt-=>") < strstr(text, "<Alt-.>"));

    /* The key table keeps the long names. */
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL,
                        "<Ctrl-bracketright>") != NULL);
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<Alt-comma>") !=
          NULL);
    finish();
}


/* The short form of a key of the key table, as the list shows it (written
 * again here from the rule, to check the macro against). */
static void
short_form(const char *key, char *out, size_t size)
{
    static const struct {
        const char *name;
        const char *character;
    } punctuation[] = {
        { "bracketleft", "[" }, { "bracketright", "]" }, { "comma", "," },
        { "period", "." }, { "slash", "/" }, { "backslash", "\\" },
        { "semicolon", ";" }, { "apostrophe", "'" }, { "equal", "=" },
        { "grave", "`" }
    };
    const char *at = key + 1;
    size_t i;

    for (;;) {
        if (strncmp(at, "Shift-", 6) == 0) {
            at += 6;
        } else if (strncmp(at, "Ctrl-", 5) == 0) {
            at += 5;
        } else if (strncmp(at, "Alt-", 4) == 0) {
            at += 4;
        } else {
            break;
        }
    }
    snprintf(out, size, "%s", key);
    if (at == key + 1) {
        return;
    }
    for (i = 0; i < sizeof punctuation / sizeof punctuation[0]; i++) {
        size_t length = strlen(punctuation[i].name);

        if (strncmp(at, punctuation[i].name, length) == 0 &&
            strcmp(at + length, ">") == 0) {
            snprintf(out, size, "%.*s%s>", conv_int(at - key), key,
                     punctuation[i].character);
        }
    }
}


#define SHIPPED_KEYS 400

struct shipped {
    char shown[SHIPPED_KEYS][200];
    char command[SHIPPED_KEYS][200];
    int seen[SHIPPED_KEYS];
    size_t count;
    size_t widest;
};

static struct shipped shipped;


/* Read the shipped key table: the key of each line as the list shows it,
 * its command, and the length of the longest key. */
static void
read_shipped(void)
{
    char path[PATH_MAX * 2];
    char *text = NULL;
    size_t length = 0;
    const char *at;

    memset(&shipped, 0, sizeof shipped);
    snprintf(path, sizeof path, "%s/keytables/default.keys",
             LMSB_MACROS_SOURCE);
    CHECK(config_read_file(path, &text, &length) == 0);
    if (text == NULL) {
        return;
    }
    at = text;
    while (*at != '\0') {
        const char *end = strchr(at, '\n');
        char line[200];
        size_t key_length;

        if (end == NULL) {
            end = at + strlen(at);
        }
        snprintf(line, sizeof line, "%.*s", conv_int(end - at), at);
        at = *end == '\0' ? end : end + 1;
        if (line[0] != '<' || shipped.count >= SHIPPED_KEYS) {
            continue;
        }
        key_length = strcspn(line, " ");
        line[key_length] = '\0';
        short_form(line, shipped.shown[shipped.count],
                   sizeof shipped.shown[0]);
        snprintf(shipped.command[shipped.count],
                 sizeof shipped.command[0], "%s", line + key_length + 1);
        if (strlen(shipped.shown[shipped.count]) > shipped.widest) {
            shipped.widest = strlen(shipped.shown[shipped.count]);
        }
        shipped.count++;
    }
    free(text);
}


/* The list of the shipped key table at 80 columns, in one of the forms:
 * every key of the table is in it once and in full, no line is longer than
 * the window, the key column is as wide as the longest key, no line is cut
 * inside a key, and the full form has the command in the next column. */
static void
check_shipped(const char *key_name, int full)
{
    const char *at;
    size_t lines = 0;
    size_t bindings = 0;
    size_t i;

    read_shipped();
    CHECK(shipped.count >= 100);
    CHECK(shipped.widest >= 18);
    start(NULL);
    press(key_name);
    at = text_start();
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        char line[400];
        char token[64];
        size_t token_length;
        size_t found = SHIPPED_KEYS;

        snprintf(line, sizeof line, "%.*s", conv_uint_to_int(length), at);
        at += length;
        if (*at == '\n') {
            at++;
        }
        lines++;
        CHECK(length <= 80);
        if (line[0] != '<') {
            continue;
        }
        bindings++;
        token_length = strcspn(line, " ");
        CHECK(token_length < sizeof token);
        snprintf(token, sizeof token, "%.*s", conv_uint_to_int(token_length),
                 line);
        CHECK(strchr(token, '~') == NULL);
        CHECK(token[token_length - 1] == '>');
        for (i = 0; i < shipped.count; i++) {
            if (strcmp(token, shipped.shown[i]) == 0) {
                found = i;
            }
        }
        if (found == SHIPPED_KEYS) {
            printf("  the key %s is not in the table\n", token);
        }
        CHECK(found != SHIPPED_KEYS);
        if (found == SHIPPED_KEYS) {
            continue;
        }
        shipped.seen[found]++;

        /* The second column starts after the key column, always. */
        CHECK(length > shipped.widest + 2);
        CHECK(line[shipped.widest] == ' ');
        CHECK(line[shipped.widest + 1] == ' ');
        CHECK(line[shipped.widest + 2] != ' ');
        if (full) {
            size_t n = strlen(shipped.command[found]);

            if (n > 6) {
                n = 6;
            }
            CHECK(strncmp(line + shipped.widest + 2,
                          shipped.command[found], n) == 0);
        }
    }
    CHECK(lines > 100);
    CHECK(bindings == shipped.count);
    for (i = 0; i < shipped.count; i++) {
        if (shipped.seen[i] != 1) {
            printf("  the key %s is listed %d times\n", shipped.shown[i],
                   shipped.seen[i]);
        }
        CHECK(shipped.seen[i] == 1);
    }

    /* A short form in the list is the whole key, whatever its length. */
    CHECK(text_has("<Ctrl-]>"));
    CHECK(text_has("<Alt-,>"));
    CHECK(text_has("<Alt-minus>"));
    finish();
}


static void
test_shipped_table(void)
{
    check_shipped("<Shift-F1>", 0);
    check_shipped("<Shift-Ctrl-F1>", 1);
}


static void
test_keys_in_editor(void)
{
    start(NULL);
    editor_set_hooks(&editor, NULL, fake_ask, NULL);
    CHECK(buffer_load_bytes(editor.buffer, "", 0) == 0);
    type("ab");
    CHECK(buffer_is("ab"));
    press("<Left>");
    type("X");
    CHECK(buffer_is("aXb"));
    press("<Alt-x>");
    CHECK(editor.quit != 0);
    finish();
}


static void
test_user_table(void)
{
    start("# Mine.\n"
          "<Alt-w> up\n"
          "unassign <Alt-x>\n"
          "<F11> t::five\n"
          "<F8> t::six\n");
    CHECK(editor.message[0] == '\0' || editor.message_is_error == 0);
    clear_buffer();

    /* The user's table changes the system one, and adds keys. */
    CHECK(macro_key_command(editor.engine, "<Alt-w>") != NULL);
    CHECK(strcmp(macro_key_command(editor.engine, "<Alt-w>"), "up") == 0);
    press("<Alt-x>");
    CHECK(editor.quit == 0);
    press("<F11>");
    CHECK(buffer_is("t::five"));
    clear_buffer();

    /* The key has the new command; the others of the system table stay. */
    press("<F8>");
    CHECK(buffer_is("6"));
    press("<Left>");
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<Left>") != NULL);
    finish();
}


static void
test_user_table_problems(void)
{
    start("<Alt-w> up\n"
          "<Foo> left\n"
          "<F11> no_such_command_anywhere\n"
          "<F12> left\n");

    /* The good lines count, the bad ones are reported with the line. */
    CHECK(macro_key_command(editor.engine, "<Alt-w>") != NULL);
    CHECK(strcmp(macro_key_command(editor.engine, "<Alt-w>"), "up") == 0);
    CHECK(macro_key_command(editor.engine, "<F12>") != NULL);
    CHECK(macro_key_command(editor.engine, "<F11>") == NULL);
    CHECK(strstr(editor.message, "keys.txt:2: unknown key name 'Foo'") !=
          NULL);
    CHECK(editor.message_is_error != 0);
    finish();
}


/* True when the key has the command. */
static int
key_is(const char *key, const char *command)
{
    const char *found = macro_key_command(editor.engine, key);

    return found != NULL && strcmp(found, command) == 0;
}


/* The order of the start is lmsb.cb, user.cb, keys.txt: a line of keys.txt
 * can name a command of user.cb, and wins over a key which user.cb assigns. */
static void
test_user_macro_before_keys(void)
{
    user_source = "module user {\n"
        "    void hello(void)\n"
        "    {\n"
        "    }\n"
        "\n"
        "    void _init(void)\n"
        "    {\n"
        "        assign_to_key(\"<F11>\", \"user::hello\");\n"
        "        assign_to_key(\"<F12>\", \"user::hello\");\n"
        "    }\n"
        "}\n";
    start("<F9> user::hello\n"
          "<F12> left\n");
    user_source = NULL;
    CHECK(key_is("<F9>", "user::hello"));
    CHECK(strstr(editor.message, "unknown command") == NULL);
    CHECK(key_is("<F11>", "user::hello"));
    CHECK(key_is("<F12>", "left"));
    finish();
}


static void
test_missing_table(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char path[PATH_MAX * 2];

    CHECK(tmp_make_root("keys") == 0);
    tmp_write("", "lmsb.cb",
              "module lmsb {\n"
              "    void _init(void)\n"
              "    {\n"
              "        load_key_table(\"keytables/none.keys\");\n"
              "    }\n"
              "}\n", 0);
    LMSB_UNUSED(path);
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", root);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 2);
    CHECK(editor.builtin_keys != 0);
    CHECK(strstr(message, "keytables/none.keys was not found") != NULL);
    editor_free(&editor);
    tmp_remove_tree(root);
}


static void
test_maps_and_primitives(void)
{
    start(NULL);
    CHECK(run("u::maps") == 0);
    CHECK(run("u::locals") == 0);
    CHECK(run("u::ints") == 0);
    CHECK(run("u::typeables") == 0);
    CHECK(run("v::chars") == 0);
    CHECK(run("v::assign_global") == 0);
    CHECK(macro_key_command(editor.engine, "<F11>") != NULL);
    CHECK(macro_key_command(editor.engine, "<F11>") != NULL &&
          strcmp(macro_key_command(editor.engine, "<F11>"), "left") == 0);
    CHECK(run("v::misc") == 0);
    CHECK(run("v::list_keys") == 0);

    /* A bad key, a bad command and a bad keyboard are errors. */
    {
        struct macro_value result;
        struct macro_error error;

        CHECK(macro_execute(editor.engine, "u::bad_key", &result, &error) !=
              0);
        CHECK(strstr(error.message, "unknown key name 'Foo'") != NULL);
        CHECK(macro_execute(editor.engine, "u::bad_key2", &result, &error) !=
              0);
        CHECK(strstr(error.message, "extra text after the key") != NULL);
        CHECK(macro_execute(editor.engine, "u::bad_cmd", &result, &error) !=
              0);
        CHECK(strstr(error.message, "empty or too long") != NULL);
        CHECK(macro_execute(editor.engine, "u::bad_local", &result, &error) !=
              0);
        CHECK(strstr(error.message, "there is no such keyboard") != NULL);
    }
    finish();
}


static void
test_local_and_stack_in_editor(void)
{
    int top;
    int local;

    start(NULL);
    clear_buffer();
    top = keytable_new_map(&editor.keys.table, "top");
    local = keytable_new_map(&editor.keys.table, "local");
    CHECK(keytable_assign(&editor.keys.table, top, "<F3>", "t::top", "") == 0);
    CHECK(keytable_assign(&editor.keys.table, local, "<F3>", "t::local",
                          "") == 0);
    CHECK(keytable_assign(&editor.keys.table, local, "<F12>", "t::local",
                          "") == 0);
    CHECK(keytable_assign(&editor.keys.table, keytable_new_map(
                              &editor.keys.table, ".c"), "<F12>", "t::local",
                          "") == 0);
    CHECK(run("v::file_type") == 0);
    press("<F3>");
    CHECK(buffer_is(""));
    CHECK(keytable_use_local(&editor.keys.table, local) == 0);
    press("<F3>");
    CHECK(buffer_is("L"));
    CHECK(keytable_push(&editor.keys.table, top) == 0);
    press("<F3>");
    CHECK(buffer_is("LT"));
    press("<F12>");
    CHECK(buffer_is("LTL"));
    CHECK(keytable_pop(&editor.keys.table) == top);
    CHECK(keytable_use_local(&editor.keys.table, 0) == 0);
    press("<F3>");
    CHECK(buffer_is("LTL"));
    finish();
}


static void
test_sequences_in_editor(void)
{
    start(NULL);
    clear_buffer();
    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<Alt-k><x>",
                          "t::seq_x", "") == 0);
    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<Alt-k><Alt-k><x>",
                          "t::six", "") == 0);

    /* The first key does nothing by itself. */
    press("<Alt-k>");
    CHECK(buffer_is(""));
    CHECK(editor.message[0] == '\0');
    press("<x>");
    CHECK(buffer_is("[x]"));

    /* After a key which is not in the sequence: an error, and the key is not
     * typed and not run. */
    press("<Alt-k>");
    press("<q>");
    CHECK(buffer_is("[x]"));
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "not assigned") != NULL);
    type("q");
    CHECK(buffer_is("[x]q"));

    /* A key with a command ends the sequence, and is not run either. */
    press("<Alt-k>");
    press("<Left>");
    CHECK(buffer_is("[x]q"));
    CHECK(editor.message_is_error != 0);
    press("<Left>");
    CHECK(editor.message_is_error == 0);

    /* Three keys. */
    press("<Alt-k>");
    press("<Alt-k>");
    CHECK(buffer_is("[x]q"));
    press("<x>");
    CHECK(buffer_is("[x]6q"));
    finish();
}


static void
test_playback(void)
{
    start(NULL);
    clear_buffer();
    CHECK(run("t::recorded") == 0);
    press("<F7>");
    CHECK(run("t::recorded") == 1);
    type("ab");
    press("<F7>");
    CHECK(run("t::recorded") == 0);
    CHECK(buffer_is("ab"));
    CHECK(run("keystroke::count") == 2);

    press("<F8>");
    CHECK(buffer_is("abab"));
    CHECK(run("t::recorded") == 0);
    CHECK(run("t::rc_playback 3") == 0);
    CHECK(buffer_is("ababababab"));

    /* A recording of keys with a sequence and a key of the user. */
    clear_buffer();
    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<Alt-k><x>",
                          "t::seq_x", "") == 0);
    press("<F7>");
    press("<Alt-k>");
    press("<x>");
    press("<Home>");
    press("<F7>");
    CHECK(buffer_is("[x]"));
    editor_set_hooks(&editor, NULL, fake_ask, NULL);
    press("<Alt-x>");
    press("<F8>");
    CHECK(buffer_is("[x][x]"));
    CHECK(editor.quit != 0);
    editor.quit = 0;

    /* A key which fails stops the playback. */
    clear_buffer();
    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<F9>",
                          "no_such_command", "") == 0);
    press("<F7>");
    type("a");
    press("<F9>");
    type("b");
    press("<F7>");
    CHECK(buffer_is("ab"));
    clear_buffer();
    press("<F8>");
    CHECK(buffer_is("a"));
    CHECK(editor.message_is_error != 0);
    CHECK(run("t::rc_playback 1") == 1);
    CHECK(buffer_is("aa"));

    /* A key which has no command fails too. */
    clear_buffer();
    press("<F7>");
    press("<Ctrl-F2>");
    type("c");
    press("<F7>");
    CHECK(run("keystroke::count") == 2);
    press("<F8>");
    CHECK(buffer_is("c"));

    /* Nothing recorded; a bad count; while recording. */
    CHECK(run("t::rc_playback 0") == 4);
    press("<F7>");
    press("<F7>");
    CHECK(run("keystroke::count") == 0);
    CHECK(run("t::rc_playback 1") == 2);
    press("<F7>");
    type("x");
    CHECK(run("t::rc_playback 1") == 3);
    press("<F7>");
    finish();
}


static void
test_keystroke_files(void)
{
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 3];

    start(NULL);
    clear_buffer();
    press("<F7>");
    type("hi");
    press("<F7>");
    tmp_path(path, sizeof path, "", "macro.keys");
    {
        struct macro_error error;
        struct macro_value result;
        const char *probe =
            "module sav {\n"
            "    int save(string path) { return keystroke::save(path); }\n"
            "    int load(string path) { return keystroke::load(path); }\n"
            "}\n";

        CHECK(macro_load_string(editor.engine, "sav.cb", probe, strlen(probe),
                                &error) == 0);
        snprintf(command, sizeof command, "sav::save \"%s\"", path);
        CHECK(run(command) == 1);
        press("<F7>");
        press("<F7>");
        CHECK(run("keystroke::count") == 0);
        snprintf(command, sizeof command, "sav::load \"%s\"", path);
        CHECK(run(command) == 1);
        CHECK(run("keystroke::count") == 2);
        press("<F8>");
        CHECK(buffer_is("hihi"));
        snprintf(command, sizeof command, "sav::load \"%s/none\"", root);
        CHECK(run(command) == 0);
        CHECK(run("keystroke::count") == 2);
        snprintf(command, sizeof command, "sav::save \"%s/none/x/y\"", path);
        CHECK(run(command) == 0);
        LMSB_UNUSED(result);
    }
    finish();
}


static void
test_pushed_back(void)
{
    static const char *const names[] = { "<Alt-F3>", "<q>" };

    start(NULL);
    clear_buffer();

    /* A key which a command pushed back is handled after the command. */
    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<F3>",
                          "t::pushz", "") == 0);
    press("<F3>");
    CHECK(buffer_is("z"));
    press("<F3>");
    CHECK(buffer_is("zz"));

    /* The reader gives the keys to read_char; none means 0. */
    CHECK(run("t::reads") == 0);
    set_script(names, 2);
    CHECK(run("t::reads") == kt_key_to_int("<Alt-F3>"));
    CHECK(run("t::reads") == 'q');
    CHECK(run("t::reads") == 0);

    /* A pushed back key comes before the reader. */
    set_script(names, 2);
    CHECK(run("t::pushz") != -1);
    CHECK(run("t::reads") == 'z');
    CHECK(run("t::reads") == kt_key_to_int("<Alt-F3>"));

    /* read_char while recording is recorded. */
    set_script(names, 2);
    press("<F7>");
    CHECK(run("t::reads") == kt_key_to_int("<Alt-F3>"));
    press("<F7>");
    CHECK(run("keystroke::count") == 1);
    CHECK(run("t::first_is_alt_f3") == 1);
    finish();
}


static void
test_idle_and_command(void)
{
    start(NULL);
    clear_buffer();
    fake_time = 1000;
    press("<Left>");
    fake_time = 1007;
    CHECK(run("t::idle") == 7);
    press("<Left>");
    CHECK(run("t::idle") == 0);
    fake_time = 900;
    CHECK(run("t::idle") == 0);
    CHECK(run("v::misc") == 0);

    CHECK(keytable_assign(&editor.keys.table, KT_GLOBAL, "<F11>", "t::five",
                          "") == 0);
    press("<F11>");
    CHECK(buffer_is("t::five"));
    finish();
}


/* The text of the user's key file. */
static int
user_file_is(const char *wanted)
{
    char *text = NULL;
    size_t length = 0;
    int same;

    if (config_read_file(user_path, &text, &length) != 0) {
        return 0;
    }
    same = strcmp(text, wanted) == 0;
    if (same == 0) {
        printf("  the user's key file is:\n%s", text);
    }
    free(text);

    return same;
}


static void
test_user_file_writing(void)
{
    char message[300];

    start(NULL);

    /* A new file: a header and one line; the key works at once. */
    CHECK(macro_keys_user_set(&editor.keys, "<Alt-Ctrl-j>", "t::six", message,
                              sizeof message) == 0);
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<Ctrl-Alt-j>") !=
          NULL);
    CHECK(macro_key_command(editor.engine, "<Ctrl-Alt-j>") != NULL);
    CHECK(user_file_is("# The key assignments of the user, written by lmsb.\n"
                       "<Ctrl-Alt-j>     t::six\n"));

    /* A second key; the first assignment of a key is replaced. */
    CHECK(macro_keys_user_set(&editor.keys, "<F11>", "t::five", message,
                              sizeof message) == 0);
    CHECK(macro_keys_user_set(&editor.keys, "<Ctrl-Alt-j>", "t::top", message,
                              sizeof message) == 0);
    CHECK(user_file_is("# The key assignments of the user, written by lmsb.\n"
                       "<F11>            t::five\n"
                       "<Ctrl-Alt-j>     t::top\n"));

    /* Removing a key of the system table writes an unassign line. */
    CHECK(macro_keys_user_set(&editor.keys, "<Alt-w>", NULL, message,
                              sizeof message) == 0);
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<Alt-w>") == NULL);
    CHECK(user_file_is("# The key assignments of the user, written by lmsb.\n"
                       "<F11>            t::five\n"
                       "<Ctrl-Alt-j>     t::top\n"
                       "unassign <Alt-w>\n"));

    /* Reset forgets the line of the user only. */
    CHECK(macro_keys_user_reset(&editor.keys, "<Alt-w>", message,
                                sizeof message) == 0);
    CHECK(macro_keys_user_reset(&editor.keys, "<F11>", message,
                                sizeof message) == 0);
    CHECK(user_file_is("# The key assignments of the user, written by lmsb.\n"
                       "<Ctrl-Alt-j>     t::top\n"));

    /* Bad requests. */
    CHECK(macro_keys_user_set(&editor.keys, "Alt-w", "left", message,
                              sizeof message) != 0);
    CHECK(strstr(message, "angle brackets") != NULL);
    CHECK(macro_keys_user_set(&editor.keys, "<Alt-w> x", "left", message,
                              sizeof message) != 0);
    CHECK(strstr(message, "Only a key is wanted") != NULL);
    CHECK(macro_keys_user_set(&editor.keys, "<Alt-w>", "", message,
                              sizeof message) != 0);
    CHECK(strstr(message, "empty or too long") != NULL);
    {
        char big[KT_COMMAND + 8];

        memset(big, 'a', sizeof big);
        big[KT_COMMAND] = '\0';
        CHECK(macro_keys_user_set(&editor.keys, "<F11>", big, message,
                                  sizeof message) != 0);
        CHECK(strstr(message, "empty or too long") != NULL);
        big[KT_COMMAND - 1] = '\0';
        CHECK(macro_keys_user_set(&editor.keys, "<F12>", big, message,
                                  sizeof message) == 0);
        CHECK(macro_keys_user_reset(&editor.keys, "<F12>", message,
                                    sizeof message) == 0);
    }
    CHECK(macro_keys_user_reset(&editor.keys, "w", message, sizeof message) !=
          0);
    CHECK(user_file_is("# The key assignments of the user, written by lmsb.\n"
                       "<Ctrl-Alt-j>     t::top\n"));
    finish();

    /* The next start reads the file after the system table. */
    start("# Mine.\n"
          "<F2> t::six\n"
          "map text\n"
          "<F3> t::top\n");
    CHECK(macro_keys_user_set(&editor.keys, "<F4>", "t::six", message,
                              sizeof message) == 0);
    CHECK(macro_keys_user_set(&editor.keys, "<F2>", "t::top", message,
                              sizeof message) == 0);
    CHECK(macro_keys_user_set(&editor.keys, "<Alt-w>", NULL, message,
                              sizeof message) == 0);

    /* The other maps of the file are kept, and the new lines are global. */
    CHECK(user_file_is("# Mine.\n"
                       "map text\n"
                       "<F3> t::top\n"
                       "map global\n"
                       "<F4>             t::six\n"
                       "<F2>             t::top\n"
                       "unassign <Alt-w>\n"));
    CHECK(keytable_find_map(&editor.keys.table, "text") != 0);
    finish();
}


static void
test_user_file_in_global_part(void)
{
    char message[300];

    /* A file which ends in the global part gets no second "map global". */
    start("map text\n"
          "<F3> t::top\n"
          "map global\n"
          "<F2> t::six\n");
    CHECK(macro_keys_user_set(&editor.keys, "<F4>", "t::six", message,
                              sizeof message) == 0);
    CHECK(user_file_is("map text\n"
                       "<F3> t::top\n"
                       "map global\n"
                       "<F2> t::six\n"
                       "<F4>             t::six\n"));

    /* A line of the global part is replaced, one of another map is not. */
    CHECK(macro_keys_user_set(&editor.keys, "<F3>", "t::top", message,
                              sizeof message) == 0);
    CHECK(macro_keys_user_set(&editor.keys, "<F2>", "t::top", message,
                              sizeof message) == 0);
    CHECK(user_file_is("map text\n"
                       "<F3> t::top\n"
                       "map global\n"
                       "<F4>             t::six\n"
                       "<F3>             t::top\n"
                       "<F2>             t::top\n"));
    finish();
}


static void
test_styles(void)
{
    struct kt_report report;
    struct macro_error error;
    const struct kt_binding *binding;
    size_t i;
    size_t count;

    start(NULL);
    CHECK(macro_load_file(editor.engine, "keys.cb", &error) == 0);
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<Ctrl-s>") == NULL);
    CHECK(run("keys::style common") == 0);
    binding = keytable_find(&editor.keys.table, KT_GLOBAL, "<Ctrl-s>");
    CHECK(binding != NULL && strcmp(binding->command, "write_buffer") == 0);
    binding = keytable_find(&editor.keys.table, KT_GLOBAL, "<Ctrl-v>");
    CHECK(binding != NULL && strcmp(binding->command, "paste") == 0);

    /* The keys of the default table stay. */
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<Alt-w>") != NULL);

    /* A style which is not there is an error of the macro. */
    {
        struct macro_value result;

        CHECK(macro_execute(editor.engine, "keys::style nonesuch", &result,
                            &error) != 0);
        CHECK(strstr(error.message, "keytables/nonesuch.keys was not found") !=
              NULL);
    }

    /* Every command of the style exists. */
    count = keytable_count(&editor.keys.table, KT_GLOBAL);
    for (i = 0; i < count; i++) {
        char first[128];
        const char *command = keytable_at(&editor.keys.table, KT_GLOBAL,
                                          i)->command;

        snprintf(first, sizeof first, "%.*s", conv_uint_to_int(strcspn(command,
                                                                       " ")),
                 command);
        load_module_of(first);
        CHECK(macro_exists(editor.engine, first) != 0);
    }
    CHECK(macro_keys_load_table(&editor.keys, "keytables/common.keys",
                                &report) == 0);
    CHECK(report.count == 0);
    finish();
}


static void
test_no_user_path(void)
{
    char message[300];

    start(NULL);
    macro_keys_set_user_path(&editor.keys, "");
    CHECK(macro_keys_user_set(&editor.keys, "<F11>", "left", message,
                              sizeof message) != 0);
    CHECK(strstr(message, "no key file") != NULL);
    CHECK(keytable_find(&editor.keys.table, KT_GLOBAL, "<F11>") != NULL);
    finish();
}


/* Three faults of the key tables (worklist C150): a command of a module
 * which has no such macro is refused at load, the blanks at the end of a line
 * are not part of the command, and the map of the extension of the file is
 * the local map without a macro which asks for it. */
static void
test_table_faults(void)
{
    char message[EDITOR_MESSAGE];

    start("<Ctrl-Alt-F9> lmsb::nosuch_macro\n"
          "<F8> t::six   \t \n"
          "map .c\n"
          "<F9> t::local  \n"
          "map global\n");
    CHECK(macro_key_command(editor.engine, "<Ctrl-Alt-F9>") == NULL);
    CHECK(strstr(editor.message, "keys.txt:1: unknown command") != NULL);
    CHECK(key_is("<F8>", "t::six"));
    clear_buffer();
    press("<F9>");
    CHECK(buffer_is(""));
    CHECK(file_set_path(&editor.file, "x.c", message, sizeof message) ==
          FILES_OK);
    press("<F9>");
    CHECK(buffer_is("L"));
    CHECK(file_set_path(&editor.file, "x.h", message, sizeof message) ==
          FILES_OK);
    press("<F9>");
    CHECK(buffer_is("L"));
    finish();
}


int
main(void)
{
    test_default_table();
    test_bindings_buffer();
    test_bindings_language();
    test_layout();
    test_short_keys();
    test_shipped_table();
    test_popup_data();
    test_popup_missing();
    test_macro_files();
    test_keys_in_editor();
    test_user_table();
    test_user_table_problems();
    test_user_macro_before_keys();
    test_missing_table();
    test_maps_and_primitives();
    test_local_and_stack_in_editor();
    test_sequences_in_editor();
    test_table_faults();
    test_playback();
    test_keystroke_files();
    test_pushed_back();
    test_idle_and_command();
    test_user_file_writing();
    test_user_file_in_global_part();
    test_styles();
    test_no_user_path();
    if (failures != 0) {
        printf("test_macro_keys: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_keys: all checks passed\n");

    return 0;
}
