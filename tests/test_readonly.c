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
 * Unit test of read only buffers (worklist C43): the flag and the one place
 * where the buffer functions refuse a change, every editing primitive and
 * every editing key in a read only buffer (the text, the count of changes
 * and the modified flag stay, the message "Buffer is read only." is shown,
 * the macro goes on and the primitive gives 0), the commands which still work
 * (cursor, search, marks, the copy of a block, bookmarks, windows), the
 * undo history which refusals leave alone, the primitives set_read_only,
 * inq_read_only and inq_buffer_read_only, the flag of a file which cannot be
 * written and the refusal to save, the mark in the list of buffers, and a
 * model test with random commands.  No display is needed.  Files are made in
 * a directory which mkdtemp makes inside TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "keynames.h"
#include "test_tmp.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define REFUSED "Buffer is read only."

static struct editor editor;
static char user_path[PATH_MAX * 2];

/* The text of most tests: line 1 and 2 have words, line 3 an indent, line 4
 * a comment, line 5 the abbreviation of a template, line 6 a closing brace
 * which is not in place, and line 7 is wider than the margin. */
static const char sample[] =
    "alpha beta\n"
    "gamma beta delta\n"
    "    indented\n"
    "// comment\n"
    "i\n"
    "    }\n"
    "one two three four five six seven eight nine ten eleven twelve "
    "thirteen fourteen fifteen sixteen\n";

static const char *const test_module =
    "module ro {\n"
    "    int marked(void)\n"
    "    {\n"
    "        int a;\n"
    "        int b;\n"
    "        int c;\n"
    "        int d;\n"
    "\n"
    "        return inq_marked(a, b, c, d);\n"
    "    }\n"
    "\n"
    "    bool scrap_is_first_line(void)\n"
    "    {\n"
    "        int kind;\n"
    "        string text;\n"
    "\n"
    "        inq_scrap_text(text, kind);\n"
    "        return text == \"alpha beta\\n\";\n"
    "    }\n"
    "\n"
    "    int allowed(void)\n"
    "    {\n"
    "        int length;\n"
    "        int line;\n"
    "        int column;\n"
    "        int kind;\n"
    "        string scrap;\n"
    "\n"
    "        if (!inq_read_only()) { return 1; }\n"
    "        top_of_buffer();\n"
    "        if (search_fwd(\"gamma\", 0, 1, length, 0) == 0) { return 2; }\n"
    "        inq_position(line, column);\n"
    "        if (line != 2 || column != 1) { return 3; }\n"
    "        if (search_back(\"alpha\", 0, 1, length, 0) == 0) { return 4; }\n"
    "        drop_anchor(3);\n"
    "        if (copy(0) != 1) { return 5; }\n"
    "        inq_scrap_text(scrap, kind);\n"
    "        if (substr(scrap, 1, 10) != \"alpha beta\") { return 6; }\n"
    "        drop_anchor(1);\n"
    "        next_word();\n"
    "        if (!raise_anchor()) { return 7; }\n"
    "        bookmarks::drop(1);\n"
    "        goto_line(4);\n"
    "        if (bookmarks::show(1) == 0) { return 8; }\n"
    "        inq_position(line, column);\n"
    "        if (line != 1) { return 9; }\n"
    "        if (split_window(0) == 0) { return 10; }\n"
    "        down();\n"
    "        page_down();\n"
    "        page_up();\n"
    "        set_top_left(1, 1);\n"
    "        end_of_buffer();\n"
    "        if (!inq_read_only()) { return 11; }\n"
    "        return 0;\n"
    "    }\n"
    "}\n";


/* The answer of a person who always says yes to a question. */
static int
answer_yes(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(question);
    LMSB_UNUSED(choices);

    return 'y';
}


static void
start(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_error error;
    char detail[300];

    CHECK(tmp_make_root("ro") == 0);
    tmp_path(user_path, sizeof user_path, "", "keys.txt");
    CHECK(editor_init(&editor, 80, 10) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
    if (macro_load_string(editor.engine, "ro.cb", test_module,
                          strlen(test_module), &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: ro.cb: %s\n", detail);
        failures++;
    }
}


static void
finish(void)
{
    editor_free(&editor);
    tmp_remove_tree(root);
}


/* Run a command; returns zero when it ran without an error of the macro and
 * puts the integer it gave into *number, if that is not NULL. */
static int
run(const char *command, int64_t *number)
{
    struct macro_value result;
    struct macro_error error;
    char detail[300];
    int rc;

    memset(&result, 0, sizeof result);
    macro_message_clear(editor.engine);
    rc = macro_execute(editor.engine, command, &result, &error);
    if (rc != 0) {
        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: %s: %s\n", command, detail);
        failures++;
    }
    if (number != NULL) {
        *number = RESULT_IS_NUMBER(result) ? result.i : -99;
    }
    macro_value_clear(&result);

    return rc;
}


/* The integer which a command gives, or -99. */
static int64_t
value_of(const char *command)
{
    int64_t number = -99;

    run(command, &number);

    return number;
}


/* The text of the buffer, in a static copy. */
static const char *
text_now(void)
{
    static char copy[4000];
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &length);

    if (bytes == NULL) {
        copy[0] = '\0';

        return copy;
    }
    if (length >= sizeof copy) {
        length = sizeof copy - 1;
    }
    memcpy(copy, bytes, length);
    copy[length] = '\0';
    free(bytes);

    return copy;
}


/* Whether the last message of the engine is the refusal, as an error. */
static int
refusal_shown(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;
    const char *text;

    if (count == 0) {
        return 0;
    }
    text = macro_message_text(editor.engine, count - 1, &is_error);

    return is_error != 0 && strcmp(text, REFUSED) == 0;
}


/* Make the buffer ready: writable, the sample text, the language C, the
 * cursor at the start, no mark.  The commands of "setup", separated by
 * semicolons, are run; "typed=TEXT" sets the text of the key which is being
 * handled. */
static void
prepare(const char *setup)
{
    char copy[200];
    char *command;
    char *next;

    buffer_set_read_only(editor.buffer, 0);
    CHECK(buffer_load_bytes(editor.buffer, sample, strlen(sample)) == 0);
    view_goto(&editor.view, 0, 0);
    run("raise_anchor", NULL);
    run("set_language \"c\"", NULL);
    run("wp::set_wrap 0", NULL);
    editor.macros.typed[0] = '\0';
    snprintf(copy, sizeof copy, "%s", setup);
    command = copy;
    while (command[0] != '\0') {
        next = strchr(command, ';');
        if (next != NULL) {
            *next = '\0';
        }
        if (strncmp(command, "typed=", 6) == 0) {
            snprintf(editor.macros.typed, sizeof editor.macros.typed, "%s",
                     command + 6);
            if (strcmp(editor.macros.typed, "NL") == 0) {
                strcpy(editor.macros.typed, "\n");
            }
        } else {
            run(command, NULL);
        }
        if (next == NULL) {
            break;
        }
        command = next + 1;
    }
}


struct change_case {
    const char *name;
    const char *setup;
    const char *command;    /* A command, or a key as <Name>. */
};


/* Every command which changes the text, with what it needs. */
static const struct change_case cases[] = {
    { "insert", "", "insert \"x\"" },
    { "delete_char", "", "delete_char 1" },
    { "backspace", "move_abs 1 3", "backspace" },
    { "delete_line", "", "delete_line" },
    { "delete_to_eol", "move_abs 1 3", "delete_to_eol" },
    { "self_insert", "typed=x", "self_insert" },
    { "self_insert Enter", "typed=NL;move_abs 1 3", "self_insert" },
    { "delete_block", "drop_anchor 1;right;right", "delete_block" },
    { "cut", "drop_anchor 1;right;right", "cut 0" },
    { "paste", "copy 0", "paste" },
    { "undo", "insert \"zz\";undo_boundary", "undo 1" },
    { "redo", "insert \"zz\";undo_boundary;undo 1", "redo 1" },
    { "translate", "", "translate \"alpha\" \"ALPHA\" 0 1 1 0 0" },
    { "translate_again", "translate \"beta\" \"BETA\" 0 1 1 0 0",
      "translate_again" },
    { "indent_line", "", "indent_line 3" },
    { "set_indent", "", "set_indent 1 4" },
    { "indent::slide_lines_in", "", "indent::slide_lines_in 1 2" },
    { "indent::slide_lines_out", "", "indent::slide_lines_out 3 3" },
    { "lang_comment::block", "", "lang_comment::block 1 2" },
    { "lang_comment::unblock", "", "lang_comment::unblock 4 4" },
    { "indent::enter_key", "move_abs 1 6", "indent::enter_key" },
    { "indent::fix_electric", "move_abs 6 6",
      "indent::fix_electric \"}\"" },
    { "break_line", "move_abs 1 6", "break_line" },
    { "template::expand", "move_abs 5 2", "template::expand" },
    { "wp::paragraph", "move_abs 7 1", "wp::paragraph" },
    { "wp::center_line", "", "wp::center_line" },
    { "wp::typed", "wp::set_wrap 1;move_abs 7 1;end_of_line;typed=x",
      "wp::typed" },
    { "delete_next_word", "", "delete_next_word" },
    { "delete_previous_word", "move_abs 1 8", "delete_previous_word" },
    { "key x", "", "<x>" },
    { "key Enter", "move_abs 1 3", "<Enter>" },
    { "key Tab", "move_abs 1 3", "<Tab>" },
    { "key space", "move_abs 5 2", "<space>" },
    { "key Backspace", "move_abs 1 3", "<Backspace>" },
    { "key Del", "", "<Del>" },
    { "key Del with a block", "drop_anchor 1;right;right", "<Del>" },
    { "key Alt-u", "insert \"zz\";undo_boundary", "<Alt-u>" },
    { "key Ctrl-u", "insert \"zz\";undo_boundary;undo 1", "<Ctrl-u>" },
    { "key Ctrl-Backspace", "move_abs 1 8", "<Ctrl-Backspace>" },
    { "key Alt-Backspace", "", "<Alt-Backspace>" },
    { "key Keypad-Ins", "copy 0", "<Keypad-Ins>" },
    { "key Keypad-minus", "drop_anchor 1;right", "<Keypad-minus>" },
    { "key Ctrl-slash", "", "<Ctrl-slash>" },
    { "key Ctrl-backslash", "move_abs 4 1", "<Ctrl-backslash>" },
    { "key Shift-Tab", "move_abs 3 1", "<Shift-Tab>" },
    { "key close brace", "move_abs 6 6", "<}>" },
    { "key Alt-h", "", "<Alt-h>" },
    { "key Alt-f", "move_abs 7 1", "<Alt-f>" }
};


/* Run a command or press a key. */
static void
act(const char *command)
{
    struct ks_key key;

    if (command[0] == '<') {
        macro_message_clear(editor.engine);
        CHECK(keystroke_key_from_name(command, &key) == 0);
        editor_key(&editor, key.name, key.text, key.mods);
    } else {
        run(command, NULL);
    }
}


/* Whether the refusal is the last thing which the editor said (a key
 * leaves the message in the editor, a command in the engine). */
static int
refused_now(const char *command)
{
    if (command[0] == '<') {
        return strcmp(editor.message, REFUSED) == 0 &&
            editor.message_is_error != 0;
    }

    return refusal_shown();
}


/* Every command changes the text when the buffer can be changed, and none
 * changes it when the buffer is read only: the text, the count of changes
 * and the modified flag stay, the message is the refusal. */
static void
test_every_change(void)
{
    size_t i;

    start();
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const struct change_case *c = &cases[i];
        char before[4000];
        unsigned long changes;
        unsigned long refusals;
        int modified;

        /* It does change the text of a writable buffer. */
        prepare(c->setup);
        snprintf(before, sizeof before, "%s", text_now());
        act(c->command);
        if (strcmp(before, text_now()) == 0) {
            printf("  %s does not change the text\n", c->name);
        }
        CHECK(strcmp(before, text_now()) != 0);

        /* It does not change the text of a read only buffer. */
        prepare(c->setup);
        snprintf(before, sizeof before, "%s", text_now());
        changes = buffer_change_count(editor.buffer);
        modified = buffer_modified(editor.buffer);
        refusals = buffer_refusals();
        CHECK(value_of("set_read_only 1") == 0);
        act(c->command);
        if (strcmp(before, text_now()) != 0) {
            printf("  %s changed a read only buffer\n", c->name);
        }
        CHECK(strcmp(before, text_now()) == 0);
        CHECK(buffer_change_count(editor.buffer) == changes);
        CHECK(buffer_modified(editor.buffer) == modified);
        if (buffer_refusals() == refusals) {
            printf("  %s: nothing was refused\n", c->name);
        }
        CHECK(buffer_refusals() != refusals);
        if (refused_now(c->command) == 0) {
            printf("  %s: the message is not shown\n", c->name);
        }
        CHECK(refused_now(c->command) != 0);
    }
    finish();
}


/* The editing primitive gives 0 and the macro is not stopped: the commands
 * after a refused one run. */
static void
test_macro_goes_on(void)
{
    static const char probe[] =
        "module rg {\n"
        "    int steps(void)\n"
        "    {\n"
        "        int count;\n"
        "\n"
        "        count = 0;\n"
        "        set_read_only(1);\n"
        "        if (delete_char(1) == 0) { count = count + 1; }\n"
        "        insert(\"x\");\n"
        "        count = count + 10;\n"
        "        if (!paste()) { count = count + 100; }\n"
        "        return count;\n"
        "    }\n"
        "}\n";
    struct macro_error error;

    start();
    prepare("");
    CHECK(macro_load_string(editor.engine, "rg.cb", probe, strlen(probe),
                            &error) == 0);
    CHECK(value_of("rg::steps") == 111);
    CHECK(strcmp(text_now(), sample) == 0);
    CHECK(refusal_shown() != 0);

    /* Every top level command says it, also when the last one did: the
     * messages are not cleared between the two. */
    {
        struct macro_value result;

        memset(&result, 0, sizeof result);
        macro_message_clear(editor.engine);
        CHECK(macro_execute(editor.engine, "delete_char 1", &result,
                            &error) == 0);
        macro_value_clear(&result);
        CHECK(macro_message_count(editor.engine) == 1);
        CHECK(macro_execute(editor.engine, "delete_char 1", &result,
                            &error) == 0);
        macro_value_clear(&result);
        CHECK(macro_message_count(editor.engine) == 2);
        CHECK(refusal_shown() != 0);
    }
    finish();
}


/* What still works in a read only buffer. */
static void
test_allowed(void)
{
    unsigned long refusals;

    start();
    prepare("");
    CHECK(value_of("set_read_only 1") == 0);
    refusals = buffer_refusals();
    CHECK(value_of("ro::allowed") == 0);
    CHECK(strcmp(text_now(), sample) == 0);
    CHECK(buffer_refusals() == refusals);
    CHECK(buffer_read_only(editor.buffer) != 0);
    CHECK(buffer_modified(editor.buffer) == 0);

    /* The scrap has what the block copy took. */
    CHECK(value_of("copy 0") == 1);

    /* A refused cut or delete leaves the scrap and the mark as they are. */
    prepare("drop_anchor 3;copy 0;move_abs 2 1;drop_anchor 3");
    CHECK(value_of("set_read_only 1") == 0);
    CHECK(value_of("cut 0") == 0);
    CHECK(refusal_shown() != 0);
    CHECK(value_of("delete_block") == 0);
    CHECK(refusal_shown() != 0);
    CHECK(value_of("ro::marked") == 3);
    CHECK(value_of("ro::scrap_is_first_line") == 1);
    CHECK(strcmp(text_now(), sample) == 0);

    /* A key which moves the cursor works, and shows no message. */
    prepare("");
    CHECK(value_of("set_read_only 1") == 0);
    editor.message[0] = '\0';
    {
        struct ks_key key;

        CHECK(keystroke_key_from_name("<Down>", &key) == 0);
        editor_key(&editor, key.name, key.text, key.mods);
    }
    CHECK(editor.view.line == 1);
    CHECK(editor.message[0] == '\0');
    finish();
}


/* The flag and its three primitives. */
static void
test_flag_and_primitives(void)
{
    struct buffer *buffer = buffer_new();
    unsigned long refusals = buffer_refusals();

    CHECK(buffer != NULL);
    if (buffer == NULL) {
        return;
    }
    CHECK(buffer_read_only(buffer) == 0);
    CHECK(buffer_set_read_only(buffer, 5) == 0);
    CHECK(buffer_read_only(buffer) == 1);
    CHECK(buffer_set_read_only(buffer, 0) == 1);
    CHECK(buffer_read_only(buffer) == 0);
    CHECK(buffer_refuse(buffer) == 0);
    CHECK(buffer_refusals() == refusals);
    buffer_set_read_only(buffer, 1);
    CHECK(buffer_refuse(buffer) == BUFFER_READ_ONLY);
    CHECK(buffer_refusals() == refusals + 1);
    buffer_free(buffer);

    start();
    CHECK(value_of("inq_read_only") == 0);
    CHECK(value_of("set_read_only 1") == 0);
    CHECK(value_of("inq_read_only") == 1);
    CHECK(value_of("set_read_only 1") == 1);
    CHECK(value_of("set_read_only 0") == 1);
    CHECK(value_of("inq_read_only") == 0);
    CHECK(value_of("set_read_only 7") == 0);
    CHECK(value_of("inq_read_only") == 1);
    CHECK(buffer_read_only(editor.buffer) == 1);
    CHECK(value_of("inq_buffer_read_only 99") == -1);
    CHECK(value_of("inq_buffer_read_only -1") == -1);
    CHECK(value_of("create_buffer \"two\" \"\" 0") == 2);
    CHECK(value_of("inq_buffer_read_only 2") == 0);
    CHECK(value_of("inq_buffer_read_only 1") == 1);
    CHECK(value_of("set_read_only 0") == 1);
    CHECK(value_of("inq_buffer_read_only 1") == 0);

    /* The modified flag by hand: set_modified gives the old flag. */
    CHECK(value_of("set_read_only 0") == 0);
    CHECK(value_of("inq_modified") == 0);
    CHECK(value_of("set_modified 1") == 0);
    CHECK(value_of("inq_modified") == 1);
    CHECK(value_of("set_modified 1") == 1);
    CHECK(value_of("set_modified 0") == 1);
    CHECK(value_of("inq_modified") == 0);
    CHECK(value_of("set_modified 0") == 0);
    finish();
}


/* The functions of the buffer: each refuses, with no change, no count, no
 * observer; loading is not a change which the flag stops. */
static unsigned long heard;

static void
count_changes(void *context, const struct change *change)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(change);
    heard++;
}


static void
test_buffer_functions(void)
{
    struct buffer *buffer = buffer_new();
    const enum line_end ends[] = { LINE_END_LF };
    unsigned long changes;
    char *bytes;
    size_t length = 0;
    size_t line = 0;
    size_t offset = 0;

    CHECK(buffer != NULL);
    if (buffer == NULL) {
        return;
    }
    buffer_set_observer(buffer, count_changes, NULL);
    CHECK(buffer_load_bytes(buffer, "ab\ncd\n", 6) == 0);
    heard = 0;
    changes = buffer_change_count(buffer);
    buffer_set_read_only(buffer, 1);

    CHECK(buffer_insert(buffer, 0, 1, "x", 1) == BUFFER_READ_ONLY);
    CHECK(buffer_insert_with_ends(buffer, 0, 1, "x\n", 2, ends, 1) ==
          BUFFER_READ_ONLY);
    CHECK(buffer_delete(buffer, 0, 0, 0, 1) == BUFFER_READ_ONLY);
    CHECK(buffer_replace(buffer, 0, 0, 1, 1, "z", 1) == BUFFER_READ_ONLY);
    CHECK(buffer_split_line(buffer, 0, 1) == BUFFER_READ_ONLY);
    CHECK(buffer_join_lines(buffer, 0) == BUFFER_READ_ONLY);
    CHECK(buffer_replace_line(buffer, 1, "q", 1) == BUFFER_READ_ONLY);
    CHECK(buffer_delete_lines(buffer, 0, 1) == BUFFER_READ_ONLY);
    CHECK(buffer_insert_lines(buffer, 0, "n", 1) == BUFFER_READ_ONLY);
    CHECK(buffer_insert_at_column(buffer, 0, 1, "y", 1, &line, &offset) ==
          BUFFER_READ_ONLY);

    /* A call which changes nothing is not refused, a bad position is still
     * a bad position. */
    CHECK(buffer_insert(buffer, 0, 1, "", 0) == 0);
    CHECK(buffer_delete(buffer, 1, 1, 1, 1) == 0);
    CHECK(buffer_insert(buffer, 9, 0, "x", 1) == 1);

    bytes = buffer_to_bytes(buffer, &length);
    CHECK(bytes != NULL && length == 6 && memcmp(bytes, "ab\ncd\n", 6) == 0);
    free(bytes);
    CHECK(buffer_change_count(buffer) == changes);
    CHECK(buffer_modified(buffer) == 0);
    CHECK(heard == 0);

    /* Loading overrides the flag, which stays (filebuf, the file
     * handlers and the file layer fill a buffer this way). */
    CHECK(buffer_load_bytes(buffer, "new\n", 4) == 0);
    CHECK(buffer_read_only(buffer) == 1);
    CHECK(buffer_line_count(buffer) == 1);
    CHECK(heard == 1);

    buffer_set_read_only(buffer, 0);
    CHECK(buffer_insert(buffer, 0, 0, "x", 1) == 0);
    CHECK(heard == 2);
    buffer_free(buffer);
}


/* Whether the engine said anything with this text since the messages were
 * cleared. */
static int
said(const char *needle)
{
    size_t count = macro_message_count(editor.engine);
    size_t i;

    for (i = 0; i < count; i++) {
        const char *text = macro_message_text(editor.engine, i, NULL);

        if (text != NULL && strstr(text, needle) != NULL) {
            return 1;
        }
    }

    return 0;
}


/* Refusals leave the history of undo alone: what was done before the flag
 * was set can be undone when the flag is cleared, and what was undone can
 * be redone. */
static void
test_undo_history(void)
{
    start();
    prepare("");
    CHECK(value_of("undo_boundary") == 1);
    run("insert \"Q\"", NULL);
    run("undo_boundary", NULL);
    CHECK(value_of("set_read_only 1") == 0);
    run("insert \"R\"", NULL);
    run("delete_char 1", NULL);
    run("undo 1", NULL);
    CHECK(refusal_shown() != 0);
    CHECK(said("history was lost") == 0);
    CHECK(said("Nothing to undo") == 0);
    CHECK(strncmp(text_now(), "Qalpha", 6) == 0);
    CHECK(value_of("set_read_only 0") == 1);
    CHECK(value_of("undo 1") == 1);
    CHECK(strcmp(text_now(), sample) == 0);
    CHECK(value_of("undo 1") == 0);

    /* A step which was undone is still there to redo. */
    run("insert \"Q\"", NULL);
    run("undo_boundary", NULL);
    CHECK(value_of("undo 1") == 1);
    CHECK(strcmp(text_now(), sample) == 0);
    CHECK(value_of("set_read_only 1") == 0);
    run("redo 1", NULL);
    CHECK(refusal_shown() != 0);
    CHECK(said("history was lost") == 0);
    CHECK(said("Nothing to redo") == 0);
    CHECK(strcmp(text_now(), sample) == 0);
    CHECK(value_of("set_read_only 0") == 1);
    CHECK(value_of("redo 1") == 1);
    CHECK(strncmp(text_now(), "Qalpha", 6) == 0);
    finish();
}


/* A file which the person cannot write is read only; saving a read only
 * buffer is refused until the flag is cleared. */
static void
test_files(void)
{
    char path[PATH_MAX * 2];
    char writable[PATH_MAX * 2];
    char text[PATH_MAX * 2];
    struct stat info;

    start();
    tmp_path(path, sizeof path, "", "fixed.txt");
    tmp_path(writable, sizeof writable, "", "open.txt");
    tmp_write("", "fixed.txt", "one\ntwo\n", 0);
    tmp_write("", "open.txt", "three\n", 0);
    CHECK(chmod(path, 0444) == 0);
    CHECK(chmod(writable, 0644) == 0);

    CHECK(editor_open(&editor, writable, text, sizeof text) == FILES_OK);
    CHECK(buffer_read_only(editor.buffer) == 0);
    CHECK(editor_open(&editor, path, text, sizeof text) == FILES_OK);
    if (access(path, W_OK) != 0) {
        char fresh[PATH_MAX * 2];

        CHECK(buffer_read_only(editor.buffer) == 1);
        CHECK(value_of("inq_read_only") == 1);

        /* A file which does not exist yet is new and not read only. */
        tmp_path(fresh, sizeof fresh, "", "fresh.txt");
        CHECK(editor_open(&editor, fresh, text, sizeof text) == FILES_NEW);
        CHECK(buffer_read_only(editor.buffer) == 0);
        CHECK(editor_open(&editor, path, text, sizeof text) == FILES_OK);
        CHECK(buffer_read_only(editor.buffer) == 1);

        /* Saving is refused, and the file stays as it was. */
        CHECK(value_of("write_buffer") == 0);
        CHECK(refusal_shown() != 0);
        CHECK(stat(path, &info) == 0);
        CHECK(info.st_size == 8);

        /* Clearing the flag lets the person change and save. */
        CHECK(value_of("set_read_only 0") == 1);
        run("insert \"X\"", NULL);
        CHECK(strncmp(text_now(), "Xone", 4) == 0);

        /* The file is also read only on the disk: the editor asks, and with
         * no answer (Esc) writes nothing; "y" writes it. */
        CHECK(value_of("write_buffer") == 0);
        CHECK(stat(path, &info) == 0);
        CHECK(info.st_size == 8);
        editor_set_hooks(&editor, NULL, answer_yes, NULL);
        CHECK(value_of("write_buffer") == 1);
        editor_set_hooks(&editor, NULL, NULL, NULL);
        CHECK(stat(path, &info) == 0);
        CHECK(info.st_size == 9);
    } else {
        printf("  the file is writable (a privileged user): skipped\n");
    }

    /* A new file is not read only, and neither is one which is writable
     * again after a file which was not. */
    tmp_path(path, sizeof path, "", "none.txt");
    CHECK(editor_open(&editor, path, text, sizeof text) == FILES_NEW);
    CHECK(buffer_read_only(editor.buffer) == 0);
    CHECK(editor_open(&editor, writable, text, sizeof text) == FILES_OK);
    CHECK(buffer_read_only(editor.buffer) == 0);

    /* A read only buffer with no file is not saved either, and no name is
     * asked for. */
    CHECK(value_of("set_read_only 1") == 0);
    CHECK(value_of("write_buffer") == 0);
    CHECK(refusal_shown() != 0);
    finish();
}


/* The list of buffers marks a read only buffer with a percent sign. */
static void
test_buffer_list_mark(void)
{
    struct macro_value result;
    struct macro_error error;
    char command[80];
    int id;

    start();
    id = editor.buffers.active->id;
    snprintf(command, sizeof command, "buffers::describe %d", id);
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(editor.engine, command, &result, &error) == 0);
    CHECK(result.type == MACRO_STRING);
    if (result.type == MACRO_STRING) {
        CHECK(strstr(result.s, " %") == NULL);
    }
    macro_value_clear(&result);
    CHECK(value_of("set_read_only 1") == 0);
    CHECK(macro_execute(editor.engine, command, &result, &error) == 0);
    CHECK(result.type == MACRO_STRING);
    if (result.type == MACRO_STRING) {
        CHECK(strstr(result.s, "untitled %") == result.s);
    }
    macro_value_clear(&result);
    finish();
}


/* The commands of the model: changes, movements, marks and keys. */
static const char *const model_commands[] = {
    "insert \"x\"", "delete_char 1", "delete_char 5", "backspace",
    "delete_line", "delete_to_eol", "self_insert", "delete_block",
    "cut 0", "cut 1", "copy 0", "paste", "undo 1", "redo 1",
    "translate \"a\" \"b\" 0 1 1 0 0", "translate_again", "indent_line 2",
    "set_indent 2 3", "indent::slide_lines_in 1 3",
    "indent::slide_lines_out 1 3",
    "lang_comment::block 1 3", "lang_comment::unblock 1 3",
    "indent::enter_key", "indent::fix_electric \"}\"", "break_line",
    "template::expand", "wp::paragraph",
    "wp::center_line", "wp::typed", "delete_next_word",
    "delete_previous_word", "up", "down", "left", "right", "next_word",
    "prev_word", "beginning_of_line", "end_of_line", "page_down",
    "page_up", "top_of_buffer", "end_of_buffer", "goto_line 3",
    "drop_anchor 1", "drop_anchor 2", "drop_anchor 3", "raise_anchor",
    "mark 1", "mark 3", "swap_anchor", "bookmarks::drop 2", "bookmarks::show 2",
    "<x>", "<Enter>", "<Tab>", "<Backspace>", "<Del>", "<space>",
    "<Alt-u>", "<Ctrl-u>", "<Ctrl-Backspace>", "<Alt-Backspace>",
    "<Keypad-Ins>",
    "<Keypad-minus>", "<Keypad-plus>", "<Ctrl-slash>", "<Ctrl-backslash>",
    "<Shift-Tab>", "<}>", "<Alt-h>", "<Alt-f>", "<Left>", "<Right>",
    "<Up>", "<Down>", "<Home>", "<End>", "<PgDn>", "<PgUp>", "<Ctrl-Home>",
    "<Ctrl-End>", "<Alt-g>", "<Alt-5>", "<Alt-j>"
};


/* Random commands never change a read only buffer. */
static void
test_model(void)
{
    unsigned long seed = 12345;
    unsigned long refused = 0;
    unsigned long steps;
    size_t count = sizeof model_commands / sizeof model_commands[0];
    unsigned long changes;

    start();
    prepare("");
    CHECK(value_of("set_read_only 1") == 0);
    changes = buffer_change_count(editor.buffer);
    for (steps = 0; steps < 600; steps++) {
        const char *command;
        unsigned long before = buffer_refusals();

        seed = seed * 1103515245ul + 12345ul;
        command = model_commands[(seed >> 16) % count];
        if (strcmp(command, "self_insert") == 0 ||
            strcmp(command, "wp::typed") == 0) {
            strcpy(editor.macros.typed, (seed & 0x100) != 0 ? "a" : "\n");
        }
        if (command[0] == '<') {
            act(command);
        } else {
            struct macro_value result;
            struct macro_error error;

            memset(&result, 0, sizeof result);
            macro_execute(editor.engine, command, &result, &error);
            macro_value_clear(&result);
        }
        CHECK(strcmp(text_now(), sample) == 0);
        CHECK(buffer_change_count(editor.buffer) == changes);
        CHECK(buffer_modified(editor.buffer) == 0);
        CHECK(buffer_read_only(editor.buffer) == 1);
        refused += buffer_refusals() - before;
        if (strcmp(text_now(), sample) != 0) {
            printf("  the model stopped after %lu steps (%s)\n", steps,
                   command);
            break;
        }
    }
    CHECK(refused > 50);
    finish();
}


int
main(void)
{
    test_flag_and_primitives();
    test_buffer_functions();
    test_every_change();
    test_macro_goes_on();
    test_allowed();
    test_undo_history();
    test_files();
    test_buffer_list_mark();
    test_model();
    if (failures != 0) {
        printf("test_readonly: %d checks failed\n", failures);

        return 1;
    }
    printf("test_readonly: all checks passed\n");

    return 0;
}
