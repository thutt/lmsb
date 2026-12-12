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
 * Unit test of the primitives for marks, the scrap, undo and the repeat
 * prefix, of the modules column and repeat, and of the keys of
 * macros/g4_keys.cb, all through the editor and its engine, as a person
 * reaches them: the numbering from one, the messages, the cursor, the steps of
 * undo made by keys and by macros, the repeat count, and big buffers.  No
 * display is needed.  The files are made in a directory which mkdtemp makes
 * inside TMPDIR, and it is removed at the end.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "keynames.h"
#include "conv.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char root[PATH_MAX];

/* A module of the test: it runs the primitives which give their results in
 * variables, and keeps the results in variables of the module. */
static const char probe_source[] =
    "module probe {\n"
    "    int kind, a, b, c, d;\n"
    "    int lines, scrap_kind, found, size, undoable, redoable, runs;\n"
    "    string text;\n"
    "    void marked(void) { kind = inq_marked(a, b, c, d); }\n"
    "    void scrap(void)\n"
    "    {\n"
    "        found = bool_to_int(inq_scrap(lines, scrap_kind));\n"
    "    }\n"
    "    void scrap_text(void)\n"
    "    {\n"
    "        found = bool_to_int(inq_scrap_text(text, scrap_kind));\n"
    "    }\n"
    "    void mark_size(void) { size = inq_mark_size(); }\n"
    "    void raised(void) { found = bool_to_int(raise_anchor()); }\n"
    "    void swapped(void) { found = bool_to_int(swap_anchor()); }\n"
    "    void undo_info(void) { found = inq_undo(undoable, redoable); }\n"
    "    void one_step(void) { insert(\"a\"); insert(\"b\"); insert(\"c\"); }\n"
    "    void two_steps(void)\n"
    "    {\n"
    "        insert(\"a\");\n"
    "        undo_boundary();\n"
    "        insert(\"b\");\n"
    "    }\n"
    "    void boom(void) { runs = runs + 1; drop_anchor(9); }\n"
    "    void count(void) { runs = runs + 1; insert(\"x\"); }\n"
    "    void pair(void) { insert(\"ab\"); }\n"
    "    void save_type(void)\n"
    "    {\n"
    "        insert(\"x\");\n"
    "        write_buffer();\n"
    "        insert(\"y\");\n"
    "    }\n"
    "    void crlf_scrap(void)\n"
    "    {\n"
    "        set_scrap_info(\"x\\r\\ny\\rz\\n\", 3);\n"
    "    }\n"
    "    void _init(void)\n"
    "    {\n"
    "        assign_to_key(\"<Alt-b>\", \"probe::boom\");\n"
    "        assign_to_key(\"<Alt-n>\", \"probe::count\");\n"
    "        assign_to_key(\"<Alt-p>\", \"probe::pair\");\n"
    "    }\n"
    "}\n";


static void
remove_tree(const char *path)
{
    DIR *dir;
    struct dirent *entry;
    struct stat info;

    if (lstat(path, &info) != 0) {
        return;
    }
    if (S_ISDIR(info.st_mode) == 0) {
        unlink(path);

        return;
    }
    chmod(path, 0700);
    dir = opendir(path);
    if (dir != NULL) {
        while ((entry = readdir(dir)) != NULL) {
            char child[PATH_MAX];

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
            remove_tree(child);
        }
        closedir(dir);
    }
    rmdir(path);
}


/* An editor with the real start-up file, the keys of the package and the
 * module of the test. */
static void
start(struct editor *editor, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_error error;

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(editor_command(editor, "load_macro g4_keys.cb") == 0);
    CHECK(macro_load_string(editor->engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    view_goto(&editor->view, 0, 0);
}


static void
finish(struct editor *editor)
{
    editor_free(editor);
}


static int
buffer_is(const struct editor *editor, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(editor->buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    if (same == 0) {
        printf("  buffer has \"");
        fwrite(got, 1, length, stdout);
        printf("\"\n");
    }
    free(got);

    return same;
}


/* Run a command, which must not fail. */
static void
run(struct editor *editor, const char *command)
{
    CHECK(editor_command(editor, command) == 0);
}


/* The value of a variable of the module probe. */
static int64_t
probe_int(const struct editor *editor, const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor->engine, full);
    CHECK(value != NULL);

    return value != NULL ? value->i : -12345;
}


static const char *
probe_string(const struct editor *editor, const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor->engine, full);
    CHECK(value != NULL && value->s != NULL);

    return value != NULL && value->s != NULL ? value->s : "";
}


/* inq_marked gives the given kind and ends, counted from one. */
static void
marked_is(struct editor *editor, int kind, int first_line, int first_column,
          int last_line, int last_column)
{
    run(editor, "probe::marked");
    CHECK(probe_int(editor, "kind") == kind);
    CHECK(probe_int(editor, "a") == first_line);
    CHECK(probe_int(editor, "b") == first_column);
    CHECK(probe_int(editor, "c") == last_line);
    CHECK(probe_int(editor, "d") == last_column);
}


static void
type_text(struct editor *editor, const char *text)
{
    size_t length = strlen(text);
    size_t at = 0;

    while (at < length) {
        char one[8];
        size_t size = buffer_char_length(text, length, at);

        memcpy(one, text + at, size);
        one[size] = '\0';
        at += size;
        if (one[0] == ' ') {
            editor_key(editor, "space", " ", 0);
        } else if (one[0] == '\n') {
            editor_key(editor, "Enter", "\r", 0);
        } else {
            editor_key(editor, one, one, 0);
        }
    }
}


static void
press(struct editor *editor, const char *name)
{
    int mods = 0;

    if (strncmp(name, "Ctrl-", 5) == 0) {
        mods |= MOD_CTRL;
    }
    if (strncmp(name, "Alt-", 4) == 0) {
        mods |= MOD_ALT;
    }
    editor_key(editor, name, "", mods);
}


static int
cursor_is(const struct editor *editor, size_t line, size_t column)
{
    return editor->view.line == line && editor->view.column == column;
}


/* The marks and their numbers. */
static void
test_marks(void)
{
    struct editor editor;

    start(&editor, "alpha\nbravo charlie\ndelta\n");
    marked_is(&editor, 0, 0, 0, 0, 0);

    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    marked_is(&editor, 1, 1, 2, 1, 2);
    run(&editor, "move_abs 2 4");
    marked_is(&editor, 1, 1, 2, 2, 4);

    /* The cursor before the anchor: the first end is the cursor. */
    run(&editor, "move_abs 1 1");
    marked_is(&editor, 1, 1, 1, 1, 2);

    /* The same key again takes the mark away; another kind changes it. */
    run(&editor, "mark 1");
    marked_is(&editor, 0, 0, 0, 0, 0);
    run(&editor, "mark 3");
    run(&editor, "move_abs 3 3");
    marked_is(&editor, 3, 1, 1, 3, 3);
    run(&editor, "mark 2");
    marked_is(&editor, 2, 1, 1, 3, 3);
    run(&editor, "mark 2");
    marked_is(&editor, 0, 0, 0, 0, 0);

    /* A column mark gives the corners of the rectangle. */
    run(&editor, "move_abs 3 5");
    run(&editor, "drop_anchor 2");
    run(&editor, "move_abs 1 2");
    marked_is(&editor, 2, 1, 2, 3, 5);
    run(&editor, "probe::raised");
    CHECK(probe_int(&editor, "found") == 1);
    run(&editor, "probe::raised");
    CHECK(probe_int(&editor, "found") == 0);
    marked_is(&editor, 0, 0, 0, 0, 0);

    /* The kinds of the original: 4 is non-inclusive. */
    run(&editor, "drop_anchor 4");
    marked_is(&editor, 4, 1, 2, 1, 2);
    run(&editor, "raise_anchor");

    /* A kind which is not one is an error of the macro. */
    CHECK(editor_command(&editor, "drop_anchor 9") != 0);
    CHECK(strstr(editor.message, "drop_anchor") != NULL);
    CHECK(editor.message_is_error != 0);
    CHECK(editor_command(&editor, "drop_anchor 0") != 0);
    CHECK(editor_command(&editor, "mark 5") != 0);
    marked_is(&editor, 0, 0, 0, 0, 0);

    /* Swap the cursor and the mark. */
    run(&editor, "move_abs 1 2");
    run(&editor, "drop_anchor 1");
    run(&editor, "move_abs 2 4");
    run(&editor, "swap_anchor");
    CHECK(cursor_is(&editor, 0, 1));
    marked_is(&editor, 1, 1, 2, 2, 4);
    run(&editor, "probe::swapped");
    CHECK(probe_int(&editor, "found") == 1);
    CHECK(cursor_is(&editor, 1, 3));
    run(&editor, "raise_anchor");
    run(&editor, "probe::swapped");
    CHECK(probe_int(&editor, "found") == 0);
    CHECK(cursor_is(&editor, 1, 3));

    /* The mark follows the text which changes in front of it. */
    run(&editor, "move_abs 2 4");
    run(&editor, "drop_anchor 1");
    run(&editor, "move_abs 1 1");
    run(&editor, "insert \"new\\nlines\\n\"");
    marked_is(&editor, 1, 3, 1, 4, 4);
    run(&editor, "raise_anchor");

    finish(&editor);
}


/* Copy, cut, delete and paste with the messages and the cursor. */
static void
test_scrap(void)
{
    struct editor editor;

    start(&editor, "alpha\nbravo charlie\ndelta\n");
    run(&editor, "probe::scrap");
    CHECK(probe_int(&editor, "found") == 0);

    /* Paste with nothing in the scrap. */
    run(&editor, "paste");
    CHECK_TEXT(editor.message, "No scrap to insert.");
    CHECK(editor.message_is_error != 0);
    CHECK(buffer_is(&editor, "alpha\nbravo charlie\ndelta\n"));

    /* Copy characters: the mark goes, the cursor stays. */
    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    run(&editor, "move_abs 1 4");
    run(&editor, "copy 0");
    CHECK_TEXT(editor.message, "Block copied to scrap.");
    CHECK(cursor_is(&editor, 0, 3));
    marked_is(&editor, 0, 0, 0, 0, 0);
    run(&editor, "probe::scrap");
    CHECK(probe_int(&editor, "found") == 1);
    CHECK(probe_int(&editor, "lines") == 1);
    CHECK(probe_int(&editor, "scrap_kind") == 1);
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lph");
    CHECK(buffer_is(&editor, "alpha\nbravo charlie\ndelta\n"));

    /* Paste: before the cursor, the cursor after the text. */
    run(&editor, "move_abs 3 1");
    run(&editor, "paste");
    CHECK_TEXT(editor.message, "Scrap inserted.");
    CHECK(editor.message_is_error == 0);
    CHECK(buffer_is(&editor, "alpha\nbravo charlie\nlphdelta\n"));
    CHECK(cursor_is(&editor, 2, 3));

    /* Cut characters across lines. */
    run(&editor, "move_abs 1 4");
    run(&editor, "mark 4");
    run(&editor, "move_abs 2 3");
    run(&editor, "cut 0");
    CHECK_TEXT(editor.message, "Block cut to scrap.");
    CHECK(buffer_is(&editor, "alpavo charlie\nlphdelta\n"));
    CHECK(cursor_is(&editor, 0, 3));
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "ha\nbr");

    /* Lines: with a mark and without. */
    run(&editor, "move_abs 1 3");
    run(&editor, "mark 3");
    run(&editor, "move_abs 2 1");
    run(&editor, "copy 0");
    CHECK_TEXT(editor.message, "Lines copied to scrap.");
    run(&editor, "probe::scrap");
    CHECK(probe_int(&editor, "lines") == 2);
    CHECK(probe_int(&editor, "scrap_kind") == 3);
    run(&editor, "goto_line 1");
    run(&editor, "copy 0");
    CHECK_TEXT(editor.message, "Line copied to scrap.");
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "alpavo charlie\n");
    run(&editor, "move_abs 2 4");
    run(&editor, "cut 0");
    CHECK_TEXT(editor.message, "Line cut to scrap.");
    CHECK(buffer_is(&editor, "alpavo charlie\n"));
    CHECK(cursor_is(&editor, 1, 3));
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lphdelta\n");

    /* Paste lines before the line of the cursor; the cursor goes to the end
     * of the pasted text, the start of the line which follows it. */
    run(&editor, "move_abs 1 5");
    run(&editor, "paste");
    CHECK(buffer_is(&editor, "lphdelta\nalpavo charlie\n"));
    CHECK(cursor_is(&editor, 1, 0));

    /* Append: the same kind adds, another kind is refused. */
    run(&editor, "goto_line 2");
    run(&editor, "copy 1");
    CHECK_TEXT(editor.message, "Line appended to scrap.");
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lphdelta\nalpavo charlie\n");
    run(&editor, "move_abs 1 1");
    run(&editor, "mark 1");
    run(&editor, "move_abs 1 3");
    run(&editor, "copy 1");
    CHECK_TEXT(editor.message, "The scrap holds another kind of block.");
    CHECK(editor.message_is_error != 0);
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lphdelta\nalpavo charlie\n");
    marked_is(&editor, 1, 1, 1, 1, 3);
    run(&editor, "raise_anchor");

    /* Delete the block without the scrap. */
    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    run(&editor, "move_abs 1 5");
    run(&editor, "delete_block");
    CHECK_TEXT(editor.message, "Block deleted.");
    CHECK(buffer_is(&editor, "llta\nalpavo charlie\n"));
    CHECK(cursor_is(&editor, 0, 1));
    marked_is(&editor, 0, 0, 0, 0, 0);
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lphdelta\nalpavo charlie\n");

    /* No mark: nothing to delete. */
    run(&editor, "delete_block");
    CHECK(buffer_is(&editor, "llta\nalpavo charlie\n"));
    finish(&editor);
}


/* Columns through the primitives, with tabs. */
static void
test_columns(void)
{
    struct editor editor;

    start(&editor, "alpha\nbravo\n\tindented\nxy\n");

    run(&editor, "move_abs 1 2");
    run(&editor, "mark 2");
    run(&editor, "move_abs 2 4");
    run(&editor, "cut 0");
    CHECK_TEXT(editor.message, "Columns cut to scrap.");
    CHECK(buffer_is(&editor, "aa\nbo\n\tindented\nxy\n"));
    CHECK(cursor_is(&editor, 0, 1));
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lph\nrav\n");
    CHECK(probe_int(&editor, "scrap_kind") == 2);

    run(&editor, "move_abs 3 1");
    run(&editor, "paste");
    CHECK_TEXT(editor.message, "Columns inserted.");
    CHECK(buffer_is(&editor, "aa\nbo\nlph\tindented\nravxy\n"));
    finish(&editor);
}


/* Messages and the file of write_block. */
static void
test_write_block(void)
{
    struct editor editor;
    char path[PATH_MAX + 32];
    char command[PATH_MAX + 128];
    FILE *stream;
    char got[64];
    size_t count;

    start(&editor, "alpha\nbravo\n");
    snprintf(path, sizeof path, "%s/block.txt", root);
    snprintf(command, sizeof command, "write_block \"%s\"", path);

    /* No mark: nothing is written. */
    run(&editor, command);
    CHECK_TEXT(editor.message, "No block is marked.");
    CHECK(access(path, F_OK) != 0);

    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    run(&editor, "move_abs 2 3");
    run(&editor, command);
    marked_is(&editor, 0, 0, 0, 0, 0);
    stream = fopen(path, "rb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        count = fread(got, 1, sizeof got - 1, stream);
        got[count] = '\0';
        fclose(stream);
        CHECK_TEXT(got, "lpha\nbra");
    }

    /* A file which is there is not overwritten. */
    run(&editor, "mark 3");
    run(&editor, command);
    CHECK(strstr(editor.message, "exists") != NULL);
    marked_is(&editor, 3, 2, 3, 2, 3);
    stream = fopen(path, "rb");
    if (stream != NULL) {
        count = fread(got, 1, sizeof got - 1, stream);
        got[count] = '\0';
        fclose(stream);
        CHECK_TEXT(got, "lpha\nbra");
    }
    finish(&editor);
}


/* The size of the mark, and the scrap set from a macro. */
static void
test_sizes_and_set_scrap(void)
{
    struct editor editor;

    start(&editor, "alpha\nbravo\n");
    run(&editor, "probe::mark_size");
    CHECK(probe_int(&editor, "size") == 0);
    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    run(&editor, "move_abs 2 3");
    run(&editor, "probe::mark_size");
    CHECK(probe_int(&editor, "size") == 8);
    run(&editor, "mark 3");
    run(&editor, "probe::mark_size");
    CHECK(probe_int(&editor, "size") == 12);
    run(&editor, "mark 2");
    run(&editor, "probe::mark_size");
    CHECK(probe_int(&editor, "size") == 6);
    run(&editor, "raise_anchor");

    /* set_scrap_info: the scrap from a text and a kind. */
    run(&editor, "set_scrap_info \"x\\ny\\n\" 3");
    run(&editor, "probe::scrap");
    CHECK(probe_int(&editor, "found") == 1);
    CHECK(probe_int(&editor, "lines") == 2);
    CHECK(probe_int(&editor, "scrap_kind") == 3);
    run(&editor, "goto_line 2");
    run(&editor, "paste");
    CHECK(buffer_is(&editor, "alpha\nx\ny\nbravo\n"));
    CHECK(editor_command(&editor, "set_scrap_info \"x\" 4") != 0);
    CHECK(editor_command(&editor, "set_scrap_info \"x\" 0") != 0);
    run(&editor, "set_scrap_info \"\" 1");
    run(&editor, "probe::scrap");
    CHECK(probe_int(&editor, "found") == 0);
    finish(&editor);
}


/* Undo and redo through the engine, by keys and by macros. */
static void
test_undo(void)
{
    struct editor editor;

    start(&editor, "");
    type_text(&editor, "hello world");
    CHECK(buffer_is(&editor, "hello world"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "hello "));
    CHECK_TEXT(editor.message, "Undo complete.");
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "hello"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, ""));
    press(&editor, "Alt-u");
    CHECK_TEXT(editor.message, "Nothing to undo.");
    CHECK(editor.message_is_error != 0);

    /* Redo with Ctrl-U, the cursor at the end of the text which came back. */
    press(&editor, "Ctrl-u");
    CHECK(buffer_is(&editor, "hello"));
    CHECK_TEXT(editor.message, "Redo complete.");
    CHECK(cursor_is(&editor, 0, 5));
    press(&editor, "Ctrl-u");
    press(&editor, "Ctrl-u");
    CHECK(buffer_is(&editor, "hello world"));
    press(&editor, "Ctrl-u");
    CHECK_TEXT(editor.message, "Nothing to redo.");

    /* Typing again discards what could be redone. */
    press(&editor, "Alt-u");
    type_text(&editor, "!");
    press(&editor, "Ctrl-u");
    CHECK_TEXT(editor.message, "Nothing to redo.");
    CHECK(buffer_is(&editor, "hello !"));
    finish(&editor);

    /* A line end is typed with the punctuation. */
    start(&editor, "");
    type_text(&editor, "ab\ncd");
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "ab\n"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "ab"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, ""));
    finish(&editor);

    /* Undo with a count, and the primitive's results. */
    start(&editor, "");
    type_text(&editor, "a b c");
    run(&editor, "probe::undo_info");
    CHECK(probe_int(&editor, "found") == 5);
    CHECK(probe_int(&editor, "undoable") == 5);
    CHECK(probe_int(&editor, "redoable") == 0);
    run(&editor, "undo 3");
    CHECK(buffer_is(&editor, "a "));
    run(&editor, "probe::undo_info");
    CHECK(probe_int(&editor, "undoable") == 2);
    CHECK(probe_int(&editor, "redoable") == 3);
    run(&editor, "undo 10");
    CHECK(buffer_is(&editor, ""));
    run(&editor, "redo 2");
    CHECK(buffer_is(&editor, "a "));
    run(&editor, "redo 0");
    CHECK(buffer_is(&editor, "a "));
    finish(&editor);
}


/* A command is one step, whatever it does; a macro which marks steps makes
 * more. */
static void
test_undo_steps_of_commands(void)
{
    struct editor editor;

    start(&editor, "");
    run(&editor, "probe::one_step");
    CHECK(buffer_is(&editor, "abc"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, ""));

    run(&editor, "probe::two_steps");
    CHECK(buffer_is(&editor, "ab"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "a"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, ""));
    finish(&editor);

    /* A key which runs a macro: one step. */
    start(&editor, "");
    press(&editor, "Alt-p");
    press(&editor, "Alt-p");
    CHECK(buffer_is(&editor, "abab"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "ab"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, ""));
    finish(&editor);

    /* One character made by a macro is taken as typed, and joins the typed
     * characters before it. */
    start(&editor, "");
    press(&editor, "Alt-n");
    press(&editor, "Alt-n");
    CHECK(buffer_is(&editor, "xx"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, ""));
    finish(&editor);

    /* Cut and paste are steps of their own. */
    start(&editor, "alpha\nbravo\n");
    run(&editor, "goto_line 1");
    run(&editor, "cut 0");
    run(&editor, "goto_line 2");
    run(&editor, "paste");
    CHECK(buffer_is(&editor, "bravo\nalpha\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "bravo\n"));
    run(&editor, "undo 1");
    CHECK(buffer_is(&editor, "alpha\nbravo\n"));
    run(&editor, "redo 2");
    CHECK(buffer_is(&editor, "bravo\nalpha\n"));
    finish(&editor);
}


static void
test_undo_cursor_and_flag(void)
{
    struct editor editor;

    start(&editor, "alpha\nbravo\ncharlie\n");
    CHECK(buffer_modified(editor.buffer) == 0);
    run(&editor, "move_abs 2 3");
    type_text(&editor, "XY");
    CHECK(buffer_is(&editor, "alpha\nbrXYavo\ncharlie\n"));
    CHECK(buffer_modified(editor.buffer) != 0);
    run(&editor, "goto_line 3");
    run(&editor, "end_of_line");

    /* The cursor goes to the place of the change. */
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "alpha\nbravo\ncharlie\n"));
    CHECK(cursor_is(&editor, 1, 2));
    CHECK(buffer_modified(editor.buffer) == 0);
    press(&editor, "Ctrl-u");
    CHECK(cursor_is(&editor, 1, 4));
    CHECK(buffer_modified(editor.buffer) != 0);

    /* Delete lines, undo, and the cursor is at the first line which came
     * back. */
    run(&editor, "goto_line 1");
    run(&editor, "delete_line");
    CHECK(buffer_is(&editor, "brXYavo\ncharlie\n"));
    press(&editor, "Alt-u");
    CHECK(cursor_is(&editor, 0, 0));
    CHECK(buffer_is(&editor, "alpha\nbrXYavo\ncharlie\n"));
    finish(&editor);
}


static void
test_undo_cleared_by_load(void)
{
    struct editor editor;
    char path[PATH_MAX + 32];
    char message[200];
    FILE *stream;

    start(&editor, "alpha\n");
    snprintf(path, sizeof path, "%s/other.txt", root);
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("other\n", stream);
        fclose(stream);
    }
    type_text(&editor, "abc");
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "alpha\n"));
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    CHECK(buffer_is(&editor, "other\n"));
    CHECK(buffer_modified(editor.buffer) == 0);

    /* Neither undo nor redo has a step: the load cleared them. */
    press(&editor, "Alt-u");
    CHECK_TEXT(editor.message, "Nothing to undo.");
    press(&editor, "Ctrl-u");
    CHECK_TEXT(editor.message, "Nothing to redo.");
    CHECK(buffer_is(&editor, "other\n"));

    /* A mark is gone too. */
    run(&editor, "mark 1");
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    marked_is(&editor, 0, 0, 0, 0, 0);
    finish(&editor);
}


/* Saving the file through the key Alt-W: the saved text is the unmodified
 * one, and a typed run does not join the step which was saved. */
static void
test_undo_after_save(void)
{
    struct editor editor;
    char path[PATH_MAX + 32];
    char message[200];
    FILE *stream;

    start(&editor, "");
    snprintf(path, sizeof path, "%s/saved.txt", root);
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("abc\n", stream);
        fclose(stream);
    }
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    CHECK(buffer_modified(editor.buffer) == 0);
    type_text(&editor, "x");
    CHECK(buffer_modified(editor.buffer) != 0);
    press(&editor, "Alt-w");
    CHECK(buffer_modified(editor.buffer) == 0);

    /* "y" would join "x" as typing, but "x" is the saved state. */
    type_text(&editor, "y");
    CHECK(buffer_is(&editor, "xyabc\n"));
    CHECK(buffer_modified(editor.buffer) != 0);
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "xabc\n"));
    CHECK(buffer_modified(editor.buffer) == 0);
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "abc\n"));
    CHECK(buffer_modified(editor.buffer) != 0);
    press(&editor, "Ctrl-u");
    CHECK(buffer_modified(editor.buffer) == 0);
    finish(&editor);

    /* The save is made inside one macro with a change after it: the save is
     * still an undo point of its own, and undoing to it clears the flag. */
    start(&editor, "");
    snprintf(path, sizeof path, "%s/saved2.txt", root);
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("abc\n", stream);
        fclose(stream);
    }
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    run(&editor, "probe::save_type");
    CHECK(buffer_is(&editor, "xyabc\n"));
    CHECK(buffer_modified(editor.buffer) != 0);
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "xabc\n"));
    CHECK(buffer_modified(editor.buffer) == 0);
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "abc\n"));
    CHECK(buffer_modified(editor.buffer) != 0);
    finish(&editor);
}


static void
test_undo_limit(void)
{
    struct editor editor;

    start(&editor, "");
    run(&editor, "set_undo_limit 3 1000");
    run(&editor, "insert \"a\"");
    run(&editor, "insert \"bb\"");
    run(&editor, "insert \"cc\"");
    run(&editor, "insert \"dd\"");
    run(&editor, "insert \"ee\"");
    run(&editor, "probe::undo_info");
    CHECK(probe_int(&editor, "undoable") == 3);
    run(&editor, "undo 10");
    CHECK(buffer_is(&editor, "abb"));
    finish(&editor);
}


/* The repeat prefix. */
static void
test_repeat(void)
{
    struct editor editor;
    char text[400];
    int i;

    text[0] = '\0';
    for (i = 0; i < 60; i++) {
        strcat(text, "line\n");
    }
    start(&editor, text);

    /* Ctrl-R 5 Down: down five lines. */
    press(&editor, "Ctrl-r");
    CHECK_TEXT(editor.message, "Repeat count = 1: type count or command.");
    type_text(&editor, "5");
    CHECK_TEXT(editor.message, "Repeat count = 5: type count or command.");
    press(&editor, "Down");
    CHECK(cursor_is(&editor, 5, 0));

    /* The count is used once. */
    press(&editor, "Down");
    CHECK(cursor_is(&editor, 6, 0));

    /* Ctrl-R again multiplies by four; a digit after it starts a new count. */
    press(&editor, "Ctrl-r");
    press(&editor, "Ctrl-r");
    CHECK_TEXT(editor.message, "Repeat count = 4: type count or command.");
    press(&editor, "Ctrl-r");
    CHECK_TEXT(editor.message, "Repeat count = 16: type count or command.");
    press(&editor, "Ctrl-r");
    CHECK_TEXT(editor.message, "Repeat count = 64: type count or command.");
    type_text(&editor, "3");
    CHECK_TEXT(editor.message, "Repeat count = 3: type count or command.");
    type_text(&editor, "2");
    CHECK_TEXT(editor.message, "Repeat count = 32: type count or command.");
    press(&editor, "Ctrl-r");
    CHECK_TEXT(editor.message, "Repeat count = 128: type count or command.");
    press(&editor, "Up");
    CHECK(cursor_is(&editor, 0, 0));
    press(&editor, "Down");
    CHECK(cursor_is(&editor, 1, 0));

    /* Esc cancels. */
    press(&editor, "Ctrl-r");
    type_text(&editor, "9");
    press(&editor, "Esc");
    CHECK_TEXT(editor.message, "Command cancelled.");
    press(&editor, "Down");
    CHECK(cursor_is(&editor, 2, 0));

    /* A count of zero runs nothing. */
    press(&editor, "Ctrl-r");
    type_text(&editor, "0");
    press(&editor, "Down");
    CHECK(cursor_is(&editor, 2, 0));

    /* A typed character is repeated, and it is one step of undo. */
    press(&editor, "Ctrl-r");
    type_text(&editor, "3");
    type_text(&editor, "z");
    {
        size_t length = 0;
        const char *line = buffer_line_text(editor.buffer, 2, &length);

        CHECK(line != NULL && length == 7 && memcmp(line, "zzzline", 7) == 0);
    }
    press(&editor, "Alt-u");
    {
        size_t length = 0;

        buffer_line_text(editor.buffer, 2, &length);
        CHECK(length == 4);
    }

    /* The key which has no command does not end the prefix. */
    press(&editor, "Ctrl-r");
    type_text(&editor, "2");
    CHECK(editor_key(&editor, "F9", "", 0) != 0);
    press(&editor, "Down");
    CHECK(cursor_is(&editor, 4, 0));
    finish(&editor);
}


/* A command which fails stops the repetition. */
static void
test_repeat_stops_on_failure(void)
{
    struct editor editor;

    start(&editor, "");
    run(&editor, "repeat::prefix");
    CHECK(macro_exists(editor.engine, "repeat::prefix") != 0);
    type_text(&editor, "7");
    press(&editor, "Alt-b");
    CHECK(probe_int(&editor, "runs") == 1);
    CHECK(editor.message_is_error != 0);

    run(&editor, "repeat::prefix");
    type_text(&editor, "7");
    press(&editor, "Alt-n");
    CHECK(probe_int(&editor, "runs") == 8);
    CHECK(buffer_is(&editor, "xxxxxxx"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, ""));
    finish(&editor);
}


/* The count has a limit. */
static void
test_repeat_limit(void)
{
    struct editor editor;
    size_t i;

    start(&editor, "");
    run(&editor, "repeat::prefix");
    for (i = 0; i < 12; i++) {
        type_text(&editor, "9");
    }
    CHECK_TEXT(editor.message,
               "Repeat count = 1000000: type count or command.");
    press(&editor, "Esc");
    run(&editor, "repeat::prefix");
    for (i = 0; i < 12; i++) {
        press(&editor, "Ctrl-r");
    }
    CHECK_TEXT(editor.message,
               "Repeat count = 1000000: type count or command.");
    press(&editor, "Esc");
    finish(&editor);
}


/* The module column. */
static void
test_column_module(void)
{
    struct editor editor;

    start(&editor, "alpha beta\nbravo gamma\ncharlie delta\n");

    /* A character mark is made a column block. */
    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    run(&editor, "move_abs 2 4");
    run(&editor, "column::copy");
    CHECK_TEXT(editor.message, "Columns copied to scrap.");
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "lph\nrav\n");
    CHECK(probe_int(&editor, "scrap_kind") == 2);
    marked_is(&editor, 0, 0, 0, 0, 0);

    /* No mark: an error. */
    run(&editor, "column::cut");
    CHECK_TEXT(editor.message, "No block is marked.");
    CHECK(editor.message_is_error != 0);
    run(&editor, "column::delete");
    CHECK_TEXT(editor.message, "No block is marked.");

    run(&editor, "move_abs 1 2");
    run(&editor, "mark 3");
    run(&editor, "move_abs 3 4");
    run(&editor, "column::cut");
    CHECK_TEXT(editor.message, "Columns cut to scrap.");
    CHECK(buffer_is(&editor, "aa beta\nbo gamma\nclie delta\n"));
    CHECK(cursor_is(&editor, 0, 1));

    run(&editor, "column::paste");
    CHECK_TEXT(editor.message, "Columns inserted.");
    CHECK(buffer_is(&editor, "alpha beta\nbravo gamma\ncharlie delta\n"));
    CHECK(cursor_is(&editor, 2, 4));

    run(&editor, "move_abs 1 2");
    run(&editor, "mark 1");
    run(&editor, "move_abs 2 2");
    run(&editor, "column::delete");
    CHECK_TEXT(editor.message, "Columns deleted.");
    CHECK(buffer_is(&editor, "apha beta\nbavo gamma\ncharlie delta\n"));
    CHECK(cursor_is(&editor, 0, 1));
    finish(&editor);

    /* Paste of characters and of lines as columns; the scrap is not changed. */
    start(&editor, "1234\n5678\n9012\n");
    run(&editor, "set_scrap_info \"ab\\ncd\" 1");
    run(&editor, "move_abs 1 3");
    run(&editor, "column::paste");
    CHECK(buffer_is(&editor, "12ab34\n56cd78\n9012\n"));
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "ab\ncd");
    CHECK(probe_int(&editor, "scrap_kind") == 1);
    run(&editor, "probe::crlf_scrap");
    run(&editor, "move_abs 3 1");
    run(&editor, "column::paste");
    CHECK(buffer_is(&editor, "12ab34\n56cd78\nx9012\ny\nz\n"));
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "x\r\ny\rz\n");
    CHECK(probe_int(&editor, "scrap_kind") == 3);

    /* An empty scrap. */
    run(&editor, "set_scrap_info \"\" 1");
    run(&editor, "column::paste");
    CHECK_TEXT(editor.message, "No scrap to insert.");
    finish(&editor);
}


/* The keys of macros/g4_keys.cb. */
static void
test_keys(void)
{
    struct editor editor;

    start(&editor, "alpha\nbravo\ncharlie\n");

    press(&editor, "Alt-m");
    press(&editor, "Right");
    press(&editor, "Right");
    marked_is(&editor, 1, 1, 1, 1, 3);
    press(&editor, "Keypad-plus");
    CHECK_TEXT(editor.message, "Block copied to scrap.");
    run(&editor, "probe::scrap_text");
    CHECK_TEXT(probe_string(&editor, "text"), "alp");
    press(&editor, "Down");
    press(&editor, "Keypad-Ins");
    CHECK(buffer_is(&editor, "alpha\nbralpavo\ncharlie\n"));

    /* Del with a block deletes the block, without one the character. */
    run(&editor, "move_abs 1 1");
    press(&editor, "Alt-a");
    press(&editor, "Right");
    press(&editor, "Right");
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "pha\nbralpavo\ncharlie\n"));
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "ha\nbralpavo\ncharlie\n"));

    /* Alt-L marks lines, Keypad-minus cuts; undo brings them back. */
    press(&editor, "Alt-l");
    press(&editor, "Down");
    press(&editor, "Keypad-minus");
    CHECK(buffer_is(&editor, "charlie\n"));
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "ha\nbralpavo\ncharlie\n"));
    press(&editor, "Keypad-star");
    CHECK(buffer_is(&editor, "pha\nbralpavo\ncharlie\n"));

    /* Alt-C marks columns. */
    run(&editor, "move_abs 1 1");
    press(&editor, "Alt-c");
    press(&editor, "Down");
    press(&editor, "Right");
    marked_is(&editor, 2, 1, 1, 2, 2);
    finish(&editor);
}


/* Del at the end of the buffer, with no mark, does nothing and shows no
 * error (C118). */
static void
test_del_at_end(void)
{
    struct editor editor;

    start(&editor, "ab\ncd");
    run(&editor, "end_of_buffer");
    editor.message[0] = '\0';
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "ab\ncd"));
    CHECK(editor.message_is_error == 0);
    CHECK_TEXT(editor.message, "");
    finish(&editor);

    /* A final line end: the cursor on the empty line after it is at the
     * end of the buffer too. */
    start(&editor, "ab\ncd\n");
    run(&editor, "end_of_buffer");
    editor.message[0] = '\0';
    press(&editor, "Del");
    press(&editor, "Keypad-Del");
    CHECK(editor.message_is_error == 0);
    CHECK_TEXT(editor.message, "");
    finish(&editor);

    /* Not at the end: the character goes, and a line end joins. */
    start(&editor, "ab\ncd");
    run(&editor, "move_abs 1 3");
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "abcd"));
    finish(&editor);
}


/* A big buffer through the primitives: lines cut and pasted, one command. */
static void
test_big(void)
{
    enum { LINES = 300000 };
    struct editor editor;
    char *text = malloc(LINES * 12 + 1);
    size_t used = 0;
    size_t i;
    size_t length = 0;
    char *before;
    size_t before_length = 0;
    char *after;

    CHECK(text != NULL);
    for (i = 0; i < LINES; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    start(&editor, "");
    CHECK(buffer_load_bytes(editor.buffer, text, used) == 0);
    before = buffer_to_bytes(editor.buffer, &before_length);

    run(&editor, "goto_line 1000");
    run(&editor, "mark 3");
    run(&editor, "goto_line 250000");
    run(&editor, "cut 0");
    CHECK(buffer_line_count(editor.buffer) == LINES - 249001);
    run(&editor, "goto_line 1");
    run(&editor, "paste");
    CHECK(buffer_line_count(editor.buffer) == LINES);
    run(&editor, "undo 1");
    CHECK(buffer_line_count(editor.buffer) == LINES - 249001);
    run(&editor, "undo 1");
    CHECK(buffer_line_count(editor.buffer) == LINES);
    after = buffer_to_bytes(editor.buffer, &length);
    CHECK(after != NULL && length == before_length &&
          memcmp(after, before, length) == 0);
    free(after);

    /* A column through all the lines, and its undo. */
    run(&editor, "goto_line 1");
    run(&editor, "move_abs 1 3");
    run(&editor, "mark 2");
    run(&editor, "goto_line 300000");
    run(&editor, "move_abs 300000 5");
    run(&editor, "cut 0");
    CHECK(buffer_size(editor.buffer) < before_length);
    run(&editor, "undo 1");
    after = buffer_to_bytes(editor.buffer, &length);
    CHECK(after != NULL && length == before_length &&
          memcmp(after, before, length) == 0);
    free(after);
    free(before);
    free(text);
    finish(&editor);
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char template[PATH_MAX];

    snprintf(template, sizeof template, "%s/bmarkXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(template) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    snprintf(root, sizeof root, "%s", template);

    test_marks();
    test_scrap();
    test_columns();
    test_write_block();
    test_sizes_and_set_scrap();
    test_undo();
    test_undo_steps_of_commands();
    test_undo_cursor_and_flag();
    test_undo_cleared_by_load();
    test_undo_after_save();
    test_undo_limit();
    test_repeat();
    test_repeat_stops_on_failure();
    test_repeat_limit();
    test_column_module();
    test_keys();
    test_del_at_end();
    test_big();

    remove_tree(root);
    if (failures != 0) {
        printf("test_macro_marks: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_marks: all checks passed\n");

    return 0;
}
