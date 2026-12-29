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
 * Unit test of the help system through the editor (src/macro_help.[ch] and
 * macros/help.cb): the primitives, the help text of every key of the key
 * tables and of every primitive, the context help (the command which ran
 * before the key), the lookup of a key, the pages with their keys, the links
 * (Enter, Tab, Shift-Tab), the history (Backspace, f) and the problems of a
 * help file.  No display is needed.  The file which scripts/mkhelp.py makes
 * is made in a directory which mkdtemp makes inside TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "editor.h"
#include "events.h"
#include "keynames.h"
#include "layer.h"
#include "macro_dialog.h"
#include "keytable.h"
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
static char tree[PATH_MAX];
static char user_path[PATH_MAX * 2];
static char help_dir[PATH_MAX * 2];

/* The keys which the fake reader gives to read_char. */
static struct ks_key key_script[4];
static size_t key_script_count;
static size_t key_script_next;

static const char *const test_module =
    "module th {\n"
    "    int where(void)\n"
    "    {\n"
    "        int line;\n"
    "        int column;\n"
    "\n"
    "        inq_position(line, column);\n"
    "\n"
    "        return line * 1000 + column;\n"
    "    }\n"
    "    string line(void)\n"
    "    {\n"
    "        int line;\n"
    "        int column;\n"
    "        string text;\n"
    "\n"
    "        inq_position(line, column);\n"
    "        move_abs(line, 1);\n"
    "        text = read(1000);\n"
    "        move_abs(line, column);\n"
    "\n"
    "        return text;\n"
    "    }\n"
    "    int key_count(string command)\n"
    "    {\n"
    "        return list_count(help::keys_of(command));\n"
    "    }\n"
    "    string first_key(string command)\n"
    "    {\n"
    "        list keys;\n"
    "\n"
    "        keys = help::keys_of(command);\n"
    "\n"
    "        return list_get(keys, 1);\n"
    "    }\n"
    "    string name_of(string name)\n"
    "    {\n"
    "        return helpdata::name(helpdata::find(name));\n"
    "    }\n"
    "    string title_of(string name)\n"
    "    {\n"
    "        return helpdata::title(helpdata::find(name));\n"
    "    }\n"
    "    string group_of(string name)\n"
    "    {\n"
    "        return helpdata::group(helpdata::find(name));\n"
    "    }\n"
    "    void assign_nohelp(void)\n"
    "    {\n"
    "        assign_to_key(\"<Ctrl-F11>\", \"th::where\");\n"
    "    }\n"
    "    void assign_sequence(void)\n"
    "    {\n"
    "        assign_to_key(\"<Alt-F7><Alt-F8>\", \"left\");\n"
    "    }\n"
    "    int fill(void)\n"
    "    {\n"
    "        int made;\n"
    "\n"
    "        made = 0;\n"
    "        while (create_buffer(\"filler\", \"\", 1) != 0) {\n"
    "            made++;\n"
    "        }\n"
    "\n"
    "        return made;\n"
    "    }\n"
    "    int item_count(void)\n"
    "    {\n"
    "        return list_count(help::topic_items());\n"
    "    }\n"
    "    string item(int n)\n"
    "    {\n"
    "        return list_get(help::topic_items(), n);\n"
    "    }\n"
    "}\n";


static int
fake_reader(void *context, struct ks_key *key)
{
    LMSB_UNUSED(context);
    if (key_script_next >= key_script_count) {
        return 0;
    }
    *key = key_script[key_script_next];
    key_script_next++;

    return 1;
}


static void
set_script(const char *name)
{
    key_script_count = 1;
    key_script_next = 0;
    CHECK(keystroke_key_from_name(name, &key_script[0]) == 0);
}


static void
make_generated(void)
{
    char command[PATH_MAX * 8];
    char path[PATH_MAX * 3];

    snprintf(help_dir, sizeof help_dir, "%s/gen", root);
    CHECK(mkdir(help_dir, 0700) == 0);
    snprintf(path, sizeof path, "%s/help", help_dir);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(command, sizeof command,
             "python3 -I -B '%s/scripts/mkhelp.py' '%s/docs/MACRO-REFERENCE"
             ".txt' '%s/docs/PROGRAM-REFERENCE.txt' '%s/macros/keytables/"
             "default.help' '%s/help/generated.hlp'", tree, tree, tree, tree,
             help_dir);
    CHECK(system(command) == 0);
    snprintf(command, sizeof command,
             "python3 -I -B %s/scripts/docgen/mktext.py %s/docs/manual "
             "%s/help", tree, tree, help_dir);
    CHECK(system(command) == 0);
}


/* Make an editor with the real start-up file and the help files of the
 * source tree and of the directory of the test, which comes first. */
static void
start(const char *directory)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_error error;
    struct macro_value result;
    char detail[300];

    tmp_path(user_path, sizeof user_path, "", "keys.txt");
    CHECK(editor_init(&editor, 80, 24) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    macro_keys_set_reader(&editor.keys, fake_reader, NULL);
    snprintf(dirs[0], PATH_MAX, "%s", directory);
    snprintf(dirs[1], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
    key_script_count = 0;
    key_script_next = 0;
    if (macro_load_file(editor.engine, "helpdata.cb", &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: helpdata.cb: %s\n", detail);
        failures++;
    }
    if (macro_load_file(editor.engine, "help.cb", &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: help.cb: %s\n", detail);
        failures++;
    }
    if (macro_execute(editor.engine, "help::start", &result, &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: help::start: %s\n", detail);
        failures++;
    } else {
        macro_value_clear(&result);
    }
    if (macro_load_string(editor.engine, "th.cb", test_module,
                          strlen(test_module), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: th.cb: %s\n", detail);
        failures++;
    }
}


static void
finish(void)
{
    editor_free(&editor);
}


/* Run a command and give the integer it returns, or -1 after a failure. */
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


/* Run a command which gives a string; the text is in a static copy. */
static const char *
run_string(const char *command)
{
    static char copy[2000];
    struct macro_value result;
    struct macro_error error;

    copy[0] = '\0';
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;

        return copy;
    }
    if (result.type == MACRO_STRING) {
        snprintf(copy, sizeof copy, "%s", result.s);
    }
    macro_value_clear(&result);

    return copy;
}


static void
press(const char *name)
{
    struct ks_key key;

    CHECK(keystroke_key_from_name(name, &key) == 0);
    editor_key(&editor, key.name, key.text, key.mods);
}


static const char *
text_start(void)
{
    static char copy[400000];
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
page_starts(const char *name)
{
    char expected[200];
    size_t length = strlen(name);
    size_t i;

    snprintf(expected, sizeof expected, "%s\n", name);
    for (i = 0; i < length; i++) {
        strcat(expected, "=");
    }
    strcat(expected, "\n");

    return strncmp(text_start(), expected, strlen(expected)) == 0;
}


static int
message_is(const char *text)
{
    return strcmp(editor.message, text) == 0;
}


/* The place of the first link of the page: the line and the column, both
 * counted from one, as the macros count. */
static int
first_link_place(void)
{
    const char *start = text_start();
    const char *at = strstr(start, "[[");
    int line = 1;
    const char *p;
    const char *line_start = start;

    if (at == NULL) {
        return 0;
    }
    for (p = start; p < at; p++) {
        if (*p == '\n') {
            line++;
            line_start = p + 1;
        }
    }

    return line * 1000 + conv_int(at - line_start) + 1;
}


/* ---- The tests ---- */

static void
test_primitives(void)
{
    start(help_dir);
    CHECK(run("helpdata::count") == 0);
    macro_message_clear(editor.engine);
    CHECK(run("helpdata::load") > 0);
    CHECK(macro_message_count(editor.engine) == 0);
    CHECK(run("helpdata::load_rest") > 500);
    CHECK(run("helpdata::count") > 500);
    CHECK(run("helpdata::find \"STRLEN\"") > 0);
    CHECK(run("helpdata::find \"no such topic\"") == 0);
    CHECK_TEXT(run_string("th::name_of \"strlen\""), "strlen");
    CHECK_TEXT(run_string("th::title_of \"strlen\""),
               "The number of bytes of s");
    CHECK_TEXT(run_string("th::group_of \"strlen\""),
               "Primitives: Strings");
    CHECK(run("helpdata::for_command \"mark 3\"") > 0);
    CHECK(run("helpdata::for_command \"mark 3\"") ==
          run("helpdata::find \"mark\""));
    CHECK(run("helpdata::for_command \"nonesuch\"") == 0);
    CHECK(run("th::key_count \"write_buffer\"") == 1);
    CHECK_TEXT(run_string("th::first_key \"write_buffer\""), "<Alt-w>");
    CHECK(run("th::key_count \"nonesuch\"") == 0);

    /* A topic number which is no topic is an error of the macro (the list
     * index of the table, since the move of the help to macros). */
    {
        struct macro_value result;
        struct macro_error error;

        CHECK(macro_execute(editor.engine, "helpdata::name 0", &result,
                            &error) != 0);
        CHECK(strstr(error.message, "list index 0 is not from 1 to") !=
              NULL);
        char command[100];

        snprintf(command, sizeof command, "helpdata::name %d",
                 conv_int(run("helpdata::count")) + 1);
        CHECK(macro_execute(editor.engine, command, &result, &error) != 0);
        CHECK(strstr(error.message, "is not from 1 to") != NULL);
        snprintf(command, sizeof command, "helpdata::name %d",
                 conv_int(run("helpdata::count")));
        CHECK(macro_execute(editor.engine, command, &result, &error) == 0);
        macro_value_clear(&result);
        CHECK(macro_execute(editor.engine, "helpdata::name 100000", &result,
                            &error) != 0);
        CHECK(strstr(error.message, "list index 100000 is not from 1 to") !=
              NULL);
    }
    CHECK(run("helpdata::load") == run("helpdata::count"));
    finish();
}


/* The topic of every key of the tables, and of every primitive. */
static void
test_every_key_and_primitive(void)
{
    size_t count;
    size_t i;
    size_t checked = 0;
    const char *name;
    const char *args;

    start(help_dir);
    CHECK(run("helpdata::load") > 0);
    CHECK(run("helpdata::load_rest") > 500);
    CHECK(run("keys::style common") == 0);
    count = keytable_count(&editor.keys.table, KT_GLOBAL);
    CHECK(count > 120);
    for (i = 0; i < count; i++) {
        const struct kt_binding *binding =
            keytable_at(&editor.keys.table, KT_GLOBAL, i);
        char command[500];

        CHECK(strpbrk(binding->command, "\"\\") == NULL);
        snprintf(command, sizeof command, "helpdata::for_command \"%s\"",
                 binding->command);
        if (run(command) <= 0) {
            printf("  the key %s runs %s, which has no help topic\n",
                   binding->seq, binding->command);
            CHECK(0);
        }
        checked++;
    }
    for (i = 0; (name = macro_primitive_at(editor.engine, i, &args)) != NULL;
         i++) {
        char command[500];

        snprintf(command, sizeof command, "helpdata::find \"%s\"", name);
        if (run(command) <= 0) {
            printf("  the primitive %s has no help topic\n", name);
            CHECK(0);
        }
        snprintf(command, sizeof command, "helpdata::for_command \"%s\"",
                 name);
        CHECK(run(command) > 0);
    }
    CHECK(i > 300);
    CHECK(checked > 120);
    finish();
}


static void
test_context(void)
{
    start(help_dir);
    editor.macros.repeat = 0;

    /* The first key: no command before it, so the topic Help. */
    press("<Shift-Ctrl-F2>");
    CHECK(bufferlist_count(&editor.buffers) == 2);
    CHECK(run("find_buffer \"Help\"") == run("inq_buffer"));
    CHECK(page_starts("Help"));
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(message_is("Help: Help"));

    /* The command before the key. */
    press("<Left>");
    press("<Shift-Ctrl-F2>");
    CHECK(bufferlist_count(&editor.buffers) == 2);
    CHECK(page_starts("left"));
    CHECK(strstr(text_start(), "\nKeys:\n  <Left>") != NULL);
    CHECK(strstr(text_start(), "  <Keypad-Left>") != NULL);
    CHECK(strstr(text_start(), "Move the cursor one character left.") !=
          NULL);
    CHECK(strstr(text_start(), "\nKeys:\n") <
          strstr(text_start(), "Move the cursor one character left."));
    CHECK(strstr(text_start(), "Group: [[Commands: Cursor movement]]\n\nKeys:")
          != NULL);

    /* The same command again, and the key pressed twice. */
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("left"));
    press("<Right>");
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("right"));
    CHECK(strstr(text_start(), "  <Right>") != NULL);
    CHECK(strstr(text_start(), "  <Left>") == NULL);

    /* A command with arguments is found by its first word. */
    press("<Alt-m>");
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("mark"));
    CHECK(strstr(text_start(), "  <Alt-m>") != NULL);
    CHECK(strstr(text_start(), "  <Alt-l>") != NULL);

    /* A command of a macro module. */
    press("<Alt-n>");
    press("<Shift-Ctrl-F2>");
    CHECK(strncmp(text_start(), "buffers::next_key\n", 18) == 0);
    CHECK(strstr(text_start(), "  <Alt-n>") != NULL);
    finish();
}


/*
 * The prior command is the command which ran before the one which runs now.
 * A key which only starts a sequence is not a command, so the command before
 * the sequence is the prior command of the command which the sequence runs.
 */
static void
test_prior_sequence(void)
{
    start(help_dir);
    run("th::assign_sequence");
    editor.macros.repeat = 0;

    /* Right runs; the first key of the sequence only waits, so it is not a
     * command; the second key runs left.  The context key then finds left,
     * the command before it. */
    press("<Right>");
    press("<Alt-F7>");
    press("<Alt-F8>");
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("left"));

    /* A command which is typed again, after the sequence. */
    press("<Down>");
    press("<Down>");
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("down"));
    finish();
}


static void
test_key_lookup(void)
{
    start(help_dir);

    set_script("<Alt-w>");
    press("<Shift-Ctrl-F4>");
    CHECK(page_starts("write_buffer"));
    CHECK(message_is("<Alt-w> runs write_buffer."));
    CHECK(strstr(text_start(), "\nKeys:\n  <Alt-w>") != NULL);
    press("<q>");
    CHECK(run("find_buffer \"Help\"") == 0);

    set_script("<F11>");
    press("<Shift-Ctrl-F4>");
    CHECK(message_is("<F11> is not assigned."));
    CHECK(run("find_buffer \"Help\"") == 0);

    set_script("<z>");
    press("<Shift-Ctrl-F4>");
    CHECK(message_is("<z> is not assigned: it types the character."));

    /* A key which asks for help is a key like the others. */
    set_script("<Shift-Ctrl-F3>");
    press("<Shift-Ctrl-F4>");
    CHECK(page_starts("help::topics"));
    set_script("<Shift-F1>");
    press("<Shift-Ctrl-F4>");
    CHECK(strncmp(text_start(), "keys::bindings\n", 15) == 0);

    /* No key can be read. */
    key_script_count = 0;
    key_script_next = 0;
    press("<Shift-Ctrl-F4>");
    CHECK(message_is("No key could be read."));
    finish();
}


/* The manuals in the text form (item C173): the key of the manual shows the
 * manual of the language of the buffer, the list of the manuals when there is
 * none, and the links of a manual lead to the other manuals. */
static void
test_manual(void)
{
    start(help_dir);
    editor.macros.repeat = 0;

    CHECK(run("set_language \"forth\"") == 1);
    press("<Shift-Ctrl-F6>");
    CHECK(bufferlist_count(&editor.buffers) == 2);
    CHECK(run("find_buffer \"Help\"") == run("inq_buffer"));
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(page_starts("Manual: The language Forth"));
    CHECK(message_is("Help: Manual: The language Forth"));
    CHECK(strstr(text_start(), "Group: [[Manuals]]\n") != NULL);
    CHECK(strstr(text_start(), "\n1.1 How the language is chosen\n") !=
          NULL);
    CHECK(strstr(text_start(), "of [[Manual: Languages]]") != NULL);

    /* A link of the manual leads to the manual it names, and Backspace
     * comes back. */
    press("<Tab>");
    press("<Enter>");
    CHECK(page_starts("Manuals"));
    press("<Backspace>");
    CHECK(page_starts("Manual: The language Forth"));
    press("<q>");

    /* The language of the buffer decides: C has its own manual. */
    CHECK(run("set_language \"c\"") == 1);
    press("<Shift-Ctrl-F6>");
    CHECK(page_starts("Manual: The language C and C++"));
    press("<q>");

    /* The language text has a manual too.  The list of the manuals has a
     * link to every manual, and a link leads to the manual. */
    CHECK(run("set_language \"text\"") == 1);
    press("<Shift-Ctrl-F6>");
    CHECK(page_starts("Manual: The language Plain text"));
    CHECK(run("help::show_topic \"Manuals\"") == 1);
    CHECK(page_starts("Manuals"));
    CHECK(strstr(text_start(), "[[Manual: The language Forth]]") != NULL);
    press("<Tab>");
    CHECK(strncmp(run_string("th::line") + (run("th::where") % 1000) - 1,
                  "[[Manual index]]", 16) == 0);
    press("<Tab>");
    CHECK(strncmp(run_string("th::line") + (run("th::where") % 1000) - 1,
                  "[[Manual: Starting lmsb]]", 25) == 0);
    press("<Enter>");
    CHECK(page_starts("Manual: Starting lmsb"));
    CHECK(strstr(text_start(), "Group: [[Manuals]]\n") != NULL);
    press("<Backspace>");
    CHECK(page_starts("Manuals"));
    press("<q>");
    finish();
}


/* The column at which the kind of the manual named is shown in the list:
 * the number of characters from the start of its line to "manual". */
static ptrdiff_t
kind_column(const char *text, const char *name)
{
    const char *line;
    const char *kind;

    line = strstr(text, name);
    if (line == NULL) {
        return -1;
    }
    while (line > text && line[-1] != '\n') {
        line--;
    }
    kind = strstr(line, "manual");

    return kind - line;
}


/* The list of the manuals (item C207, part 3) reads only the file of the
 * index of the manuals at first: the files of the manuals are read when a
 * manual is shown.  The kinds are in one column, as wide as the longest
 * name and two more, for every line of the list. */
static void
test_manual_lazy(void)
{
    int64_t lazy;
    int64_t full;
    ptrdiff_t column;

    start(help_dir);
    press("<Shift-Ctrl-F7>");
    lazy = run("helpdata::count");
    CHECK(strncmp(text_start(), "Building and terminal windows", 29) == 0);
    column = kind_column(text_start(), "Building and terminal windows");
    CHECK(column > 0);
    CHECK(column == kind_column(text_start(), "Editing text"));
    CHECK(column == kind_column(text_start(),
                                "Primitives for terminals, the shell and "
                                "claude"));
    CHECK(column == kind_column(text_start(),
                                "The expressions and operators of the macro "
                                "language"));
    finish();

    start(help_dir);
    run("helpdata::load");
    full = run("helpdata::load_rest");
    CHECK(lazy > 0);
    CHECK(lazy < full);
    finish();
}


/* The list of the manuals (item C176) is the read only buffer "Manuals",
 * made again at every call, with a line for each manual; Enter shows the
 * manual of the line in the Help buffer, and a line with no manual says so. */
static void
test_manual_list(void)
{
    start(help_dir);
    editor.macros.repeat = 0;

    press("<Shift-Ctrl-F7>");
    CHECK(bufferlist_count(&editor.buffers) == 2);
    CHECK(run("find_buffer \"Manuals\"") == run("inq_buffer"));
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(run("th::where") == 1001);
    CHECK(strstr(text_start(), "The language Forth") != NULL);
    CHECK(strstr(text_start(), "Language manual") != NULL);
    CHECK(strstr(text_start(), "Program manual") != NULL);
    CHECK(strstr(text_start(), "Filter") == NULL);
    CHECK(strncmp(text_start(), "Building and terminal windows", 29) == 0);
    CHECK(message_is("The manuals: Enter or a click shows one."));

    /* Enter shows the manual of the first line; q leaves the help. */
    press("<Enter>");
    CHECK(page_starts("Manual: Building and terminal windows"));
    CHECK(run("find_buffer \"Help\"") == run("inq_buffer"));
    press("<q>");
    CHECK(run("find_buffer \"Help\"") == 0);
    press("<Shift-Ctrl-F7>");
    CHECK(run("find_buffer \"Manuals\"") == run("inq_buffer"));

    /* The list is made again at every call, and the cursor starts on the
     * first line. */
    press("<Down>");
    CHECK(run("th::where") == 2001);
    press("<Shift-Ctrl-F7>");
    CHECK(run("th::where") == 1001);
    CHECK(bufferlist_count(&editor.buffers) == 2);

    /* Enter on the second line shows the second manual (sorted by title). */
    press("<Down>");
    press("<Enter>");
    CHECK(page_starts("Manual: Editing text"));
    press("<q>");
    press("<Shift-Ctrl-F7>");

    /* A line with no manual (one added after the last) says so; the buffer
     * is made read only again at once. */
    press("<Ctrl-End>");
    CHECK(run("set_read_only 0") == 1);
    run("insert \"\\n\\n\"");
    run("set_read_only 1");
    press("<Enter>");
    CHECK(message_is("There is no manual on this line."));
    CHECK(run("find_buffer \"Manuals\"") == run("inq_buffer"));

    /* The list is read only: a letter changes nothing. */
    press("<Shift-Ctrl-F7>");
    press("<x>");
    CHECK(strstr(text_start(), "xThe manuals") == NULL);

    /* The key of the manual of the language is not changed. */
    CHECK(run("set_language \"forth\"") == 1);
    press("<Shift-Ctrl-F6>");
    CHECK(page_starts("Manual: The language Forth"));
    press("<q>");
    finish();
}


/* A language which has no manual shows the list of the manuals. */
static void
test_manual_missing(void)
{
    char path[PATH_MAX * 3];

    snprintf(path, sizeof path, "%s/stub", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof path, "%s/stub/help", root);
    CHECK(mkdir(path, 0700) == 0);
    tmp_write("stub/help", "files.txt", "stub.hlp\n", 0);
    tmp_write("stub/help", "stub.hlp", "%topic Manuals\n%title Stub\n"
              "The stub of the list of the manuals.\n", 0);
    snprintf(path, sizeof path, "%s/stub", root);
    start(path);
    CHECK(run("set_language \"forth\"") == 1);
    press("<Shift-Ctrl-F6>");
    CHECK(page_starts("Manuals"));
    CHECK(strstr(text_start(), "The stub of the list") != NULL);
    press("<q>");

    /* Without any manual the message says so. */
    tmp_write("stub/help", "stub.hlp", "%topic Other\n%title Stub\nx\n", 0);
    CHECK(run("helpdata::load") == 1);
    press("<Shift-Ctrl-F6>");
    CHECK(message_is("The manuals were not found in the help files."));
    CHECK(run("find_buffer \"Help\"") == 0);
    finish();
}


static void
test_links_and_history(void)
{
    int place;

    start(help_dir);
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("Help"));
    place = first_link_place();
    CHECK(place > 0);

    /* Tab goes to the first link, then on from link to link. */
    press("<Tab>");
    CHECK(run("th::where") == place);
    CHECK(strncmp(run_string("th::line") + (place % 1000) - 1, "[[Help keys]]",
                  13) == 0);
    press("<Tab>");
    CHECK(run("th::where") / 1000 == place / 1000 + 1);
    CHECK(strncmp(run_string("th::line") + (run("th::where") % 1000) - 1,
                  "[[Topic index]]", 15) == 0);
    press("<Shift-Tab>");
    CHECK(run("th::where") == place);
    press("<Shift-Tab>");
    CHECK(run("th::where") == place);
    CHECK(message_is("There is no previous link."));

    /* Enter follows the link; the cursor in the middle of it will do. */
    press("<Right>");
    press("<Right>");
    press("<Right>");
    press("<Enter>");
    CHECK(page_starts("Help keys"));
    press("<Backspace>");
    CHECK(page_starts("Help"));
    CHECK(message_is("Help: Help"));
    press("<Backspace>");
    CHECK(page_starts("Help"));
    CHECK(message_is("This is the first topic seen."));
    press("<f>");
    CHECK(page_starts("Help keys"));
    press("<f>");
    CHECK(message_is("This is the last topic seen."));
    CHECK(page_starts("Help keys"));

    /* The cursor on the second link of a line follows that one, and the
     * cursor behind the last link takes the first one of the line. */
    press("<Backspace>");
    CHECK(page_starts("Help"));
    {
        int guard = 0;

        press("<Tab>");
        while (guard < 40 && strncmp(run_string("th::line"), "See also: ",
                                     10) != 0) {
            press("<Tab>");
            guard++;
        }
        CHECK(guard < 40);
        press("<Tab>");
        CHECK(strncmp(run_string("th::line") + (run("th::where") % 1000) - 1,
                      "[[Topic index]]", 15) == 0);
        press("<Enter>");
        CHECK(page_starts("Topic index"));
        press("<Backspace>");
        press("<Ctrl-Home>");
        press("<Tab>");
        press("<End>");
        press("<Enter>");
        CHECK(page_starts("Help keys"));
        press("<Backspace>");
    }
    press("<f>");
    CHECK(page_starts("Help keys"));

    /* A line with no link under the cursor takes the next one on the
     * line, and a line with no link says so. */
    press("<Ctrl-Home>");
    press("<Enter>");
    CHECK(message_is("There is no link on this line."));
    CHECK(page_starts("Help keys"));
    press("<Tab>");
    press("<Home>");
    press("<Enter>");
    CHECK(page_starts("help::context"));
    press("<Backspace>");
    CHECK(page_starts("Help keys"));
    press("<Backspace>");
    CHECK(page_starts("Help"));
    press("<f>");
    CHECK(page_starts("Help keys"));

    /* A new topic after going back drops the topics ahead. */
    press("<Backspace>");
    CHECK(page_starts("Help"));
    press("<Tab>");
    press("<Tab>");
    press("<Enter>");
    CHECK(page_starts("Topic index"));
    press("<f>");
    CHECK(message_is("This is the last topic seen."));
    press("<Backspace>");
    CHECK(page_starts("Help"));
    press("<Backspace>");
    CHECK(message_is("This is the first topic seen."));

    /* The page is read only, and q leaves help. */
    press("<x>");
    CHECK(message_is("Buffer is read only."));
    CHECK(page_starts("Help"));
    press("<q>");
    CHECK(run("find_buffer \"Help\"") == 0);
    CHECK(bufferlist_count(&editor.buffers) == 1);
    finish();
}


static void
test_walk(void)
{
    int steps = 0;
    int last = 0;

    /* Tab visits every link of a page, in order, and stops at the last. */
    start(help_dir);
    press("<Shift-Ctrl-F2>");
    while (steps < 100) {
        int before = conv_int(run("th::where"));

        press("<Tab>");
        if (message_is("There is no next link.")) {
            break;
        }
        CHECK(conv_int(run("th::where")) > before);
        last = conv_int(run("th::where"));
        steps++;
    }
    CHECK(steps >= 9);
    CHECK(steps < 100);
    CHECK(run("th::where") == last);

    /* And back with Shift-Tab to the first link. */
    while (steps > 1) {
        press("<Shift-Tab>");
        steps--;
    }
    CHECK(run("th::where") == first_link_place());
    finish();
}


static void
test_index(void)
{
    int count;

    start(help_dir);
    count = conv_int(run("th::item_count"));
    CHECK(count > 500);
    CHECK(count == run("helpdata::count"));
    CHECK(strlen(run_string("th::item 1")) > 33);
    {
        /* The item of the topic strlen is the line of its name and title.
         * Building the items is slow (every call copies the list), so the
         * item is asked for by the number of the topic and not by a walk
         * over every item. */
        char command[100];
        int number = conv_int(run("helpdata::find \"strlen\""));

        CHECK(number >= 1 && number <= count);
        snprintf(command, sizeof command, "th::item %d", number);
        CHECK(strncmp(run_string(command), "strlen ", 7) == 0);
        CHECK(strstr(run_string(command), "The number of bytes of s") !=
              NULL);
    }

    /* Without a display the list is cancelled and nothing is shown. */
    press("<Shift-Ctrl-F3>");
    CHECK(run("find_buffer \"Help\"") == 0);
    CHECK(run("help::show_topic \"substr\"") == 1);
    CHECK(page_starts("substr"));
    CHECK(strstr(text_start(),
                 "  substr (string s, int start, int length)\n") != NULL);
    CHECK(strstr(text_start(), "Example (from the reference):") != NULL);
    CHECK(run("help::show_topic \"nonesuch\"") == 0);
    CHECK(page_starts("substr"));
    CHECK(message_is("There is no help topic nonesuch."));
    finish();
}


static void
test_history_list(void)
{
    start(help_dir);

    /* A key which is not assigned types its letter, and the list of the
     * topics seen needs a display; the page stays as it was. */
    press("<Shift-Ctrl-F2>");
    CHECK(page_starts("Help"));
    press("<h>");
    CHECK(strstr(editor.message, "There is no dialog support") != NULL);
    CHECK(page_starts("Help"));
    finish();
}


static void
test_file_problems(void)
{
    char path[PATH_MAX * 3];

    snprintf(path, sizeof path, "%s/bad", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof path, "%s/bad/help", root);
    CHECK(mkdir(path, 0700) == 0);
    tmp_write("bad/help", "files.txt", "good.hlp\nbad.hlp\n?absent.hlp\n"
              "missing.hlp\n", 0);
    tmp_write("bad/help", "good.hlp", "%topic Only One\n%title T\nbody\n",
              0);
    tmp_write("bad/help", "bad.hlp", "%topic Two\n%title U\nx\n"
              "%wrong thing\n%topic Three\n", 0);
    snprintf(path, sizeof path, "%s/bad", root);
    start(path);
    macro_message_clear(editor.engine);
    CHECK(run("helpdata::load") == 2);
    CHECK(macro_message_count(editor.engine) == 2);
    {
        int is_error = 0;

        CHECK(strstr(macro_message_text(editor.engine, 0, &is_error),
                     "help/bad.hlp:4: this directive is not known") != NULL);
        CHECK(is_error != 0);
        CHECK_TEXT(macro_message_text(editor.engine, 1, &is_error),
                   "The help file help/missing.hlp was not found.");
        CHECK(is_error != 0);
    }
    CHECK(run("helpdata::find \"only one\"") > 0);
    CHECK(run("helpdata::find \"two\"") > 0);
    CHECK(run("helpdata::find \"three\"") == 0);
    CHECK(run("helpdata::find \"strlen\"") == 0);

    /* A lazy file (a tilde) is read when a name is not found, and its
     * problems are reported then. */
    tmp_write("bad/help", "files.txt", "good.hlp\n~later.hlp\n"
              "~?absent.hlp\n~wrong.hlp\n", 0);
    tmp_write("bad/help", "later.hlp", "%topic Later One\n%title L\ny\n",
              0);
    tmp_write("bad/help", "wrong.hlp", "%topic Last\n%wrong thing\n", 0);
    macro_message_clear(editor.engine);
    CHECK(run("helpdata::load") == 1);
    CHECK(macro_message_count(editor.engine) == 0);
    CHECK(run("helpdata::find \"only one\"") == 1);
    CHECK(macro_message_count(editor.engine) == 0);
    CHECK(run("helpdata::find \"later one\"") > 0);
    CHECK(run("helpdata::count") == 2);
    CHECK(macro_message_count(editor.engine) == 0);
    CHECK(run("helpdata::find \"nowhere\"") == 0);
    CHECK(macro_message_count(editor.engine) == 1);
    {
        int is_error = 0;

        CHECK(strstr(macro_message_text(editor.engine, 0, &is_error),
                     "help/wrong.hlp:2: this directive is not known") != NULL);
        CHECK(is_error != 0);
    }
    CHECK(run("helpdata::more") == 0);
    finish();

    /* A source tree with no file list has no topics and says so. */
    snprintf(path, sizeof path, "%s/empty", root);
    CHECK(mkdir(path, 0700) == 0);
    start(path);
    CHECK(run("helpdata::load") > 0);
    finish();
}


/*
 * Item C212: the lookup of a command by name (the answer is cancelled, a
 * command which no key runs), a key which runs a command with no topic, the
 * history before any topic was shown, and a buffer list which is full.
 */
static struct layer_stack stack;
static struct layer_host host;
static struct script keys;
static struct macro_dialog dialogs;


/* The dialogs of the editor answer from the keys of the test. */
static void
dialogs_up(void)
{
    layer_stack_init(&stack);
    script_host(&host, &stack, &keys);
    script_reset(&keys);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
}


static void
dialogs_down(void)
{
    macro_dialog_free(&dialogs);
}


static void
test_lookups_and_full_list(void)
{
    start(help_dir);
    dialogs_up();

    /* No topic has been shown yet. */
    CHECK(run("help::history") != -1);
    CHECK(message_is("No topic has been shown."));

    /* The prompt for a command is cancelled; a command which no key runs
     * still shows its topic. */
    script_reset(&keys);
    script_key(&keys, "Escape", "", 0);
    CHECK(run("help::command_lookup") != -1);
    CHECK(run("find_buffer \"Help\"") == 0);
    script_reset(&keys);
    script_type(&keys, "strlen");
    script_key(&keys, "Enter", "\r", 0);
    CHECK(run("help::command_lookup") != -1);
    CHECK(page_starts("strlen"));
    CHECK(message_is("No key runs strlen."));
    script_reset(&keys);
    script_type(&keys, "write_buffer");
    script_key(&keys, "Enter", "\r", 0);
    CHECK(run("help::command_lookup") != -1);
    CHECK(strncmp(editor.message, "write_buffer runs: ", 18) == 0);

    /* A key which runs a command which has no topic. */
    CHECK(run("th::assign_nohelp") != -1);
    set_script("<Ctrl-F11>");
    press("<Shift-Ctrl-F4>");
    CHECK(strstr(editor.message, "runs th::where, which has no help topic.") !=
          NULL);

    /* With every buffer used the pages cannot be made. */
    CHECK(run("help::quit") != -1);
    CHECK(run("find_buffer \"Help\"") == 0);
    CHECK(run("th::fill") > 100);
    CHECK(run("help::context") != -1);
    CHECK(message_is("There is no room for a buffer of the help."));
    CHECK(run("help::manual_index") != -1);
    CHECK(message_is("There is no room for the list of the manuals."));
    dialogs_down();
    finish();
}


/*
 * Item C212: help files which are not there, a link to a topic which does not
 * exist, a list of manuals which is empty, and Enter on a line of a buffer
 * which is not the list of the manuals.
 */
static void
test_missing_help(void)
{
    char path[PATH_MAX * 3];
    char dirs[EDITOR_DIRS][PATH_MAX];

    snprintf(path, sizeof path, "%s/lonely", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof path, "%s/lonely/help", root);
    CHECK(mkdir(path, 0700) == 0);
    tmp_write("lonely/help", "files.txt", "lonely.hlp\n", 0);
    tmp_write("lonely/help", "lonely.hlp",
              "%topic Help\n%title The help\nSee [[Nowhere]] for more.\n", 0);
    snprintf(path, sizeof path, "%s/lonely", root);
    start(path);

    /* A link to a topic which does not exist. */
    CHECK(run("help::context") != -1);
    CHECK(page_starts("Help"));
    press("<Tab>");
    press("<Enter>");
    CHECK(message_is("There is no help topic Nowhere."));
    CHECK(page_starts("Help"));

    /* The list of the manuals has nothing to list; Enter in another buffer
     * shows no manual. */
    CHECK(run("help::manual_index") != -1);
    CHECK(message_is("The manuals were not found in the help files."));
    CHECK(run("find_buffer \"Manuals\"") == 0);
    CHECK(run("help::manuals_choose") != -1);
    CHECK(message_is("There is no manual on this line."));

    /* No help file in any directory: nothing can be shown. */
    tmp_mkdir("none");
    tmp_path(dirs[0], PATH_MAX, "", "none");
    editor_set_dirs(&editor, dirs, 1);
    CHECK(run("helpdata::clear") != -1);
    CHECK(run("help::context") != -1);
    CHECK(message_is("The help files were not found."));
    CHECK(run("help::topics") != -1);
    CHECK(message_is("The help files were not found."));
    finish();
}


/* The list of the topics seen: the choice shows the topic again. */
static void
test_history_choice(void)
{
    start(help_dir);
    dialogs_up();
    CHECK(run("help::context") != -1);
    CHECK(run("help::show_topic \"strlen\"") == 1);
    CHECK(page_starts("strlen"));
    script_key(&keys, "Enter", "", 0);
    CHECK(run("help::history") != -1);
    CHECK(keys.next == 1);

    /* The first line of the list was chosen: the oldest topic is shown. */
    CHECK(page_starts("Help"));
    CHECK(message_is("Help: Help"));
    dialogs_down();
    finish();
}


int
main(void)
{
    char macros[PATH_MAX];
    size_t length;

    snprintf(macros, sizeof macros, "%s", LMSB_MACROS_SOURCE);
    length = strlen(macros);
    CHECK(length > 7 && strcmp(macros + length - 7, "/macros") == 0);
    snprintf(tree, sizeof tree, "%.*s", conv_uint_to_int(length - 7), macros);
    CHECK(tmp_make_root("mhelp") == 0);
    make_generated();
    test_primitives();
    test_every_key_and_primitive();
    test_context();
    test_prior_sequence();
    test_key_lookup();
    test_manual();
    test_manual_list();
    test_manual_lazy();
    test_manual_missing();
    test_links_and_history();
    test_walk();
    test_index();
    test_history_list();
    test_file_problems();
    test_lookups_and_full_list();
    test_missing_help();
    test_history_choice();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_macro_help: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_help: all checks passed\n");

    return 0;
}
