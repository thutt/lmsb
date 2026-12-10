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
 * Unit test of the editor: the start-up file macros/lmsb.cb (its keys are
 * checked against the names which keynames.c makes and against the engine),
 * the keys through the editor, saving with Alt-w, leaving with Alt-x, editing
 * another file with Alt-e, an error in a macro, the built-in keys which are
 * used when there is no start-up file, and the search path of the macros.  No
 * display is needed.  The files are made in a directory which mkdtemp makes
 * inside TMPDIR, and it is removed at the end.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "keynames.h"
#include "screen.h"
#include "statusrow.h"
#include "conv.h"
#include "unused.h"

#include <X11/keysym.h>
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

#define MAX_KEYS 128

static char root[256];

struct key_entry {
    char name[48];
    char command[48];
};

/* The script for the questions and the prompt. */
static char answers[16];
static size_t answer_count;
static size_t answer_next;
static char asked[16][200];
static size_t asked_count;
static const char *prompt_answer;


static int
fake_ask(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(choices);
    if (asked_count < 16) {
        snprintf(asked[asked_count], sizeof asked[0], "%s", question);
        asked_count++;
    }
    if (answer_next < answer_count) {
        char answer = answers[answer_next];

        answer_next++;

        return answer;
    }

    return 0;
}


static int
fake_prompt(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(prompt);
    LMSB_UNUSED(initial);
    if (prompt_answer == NULL) {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_answer);

    return 0;
}


static void
script(const char *keys)
{
    answer_count = strlen(keys);
    memcpy(answers, keys, answer_count);
    answer_next = 0;
    asked_count = 0;
}


/* Helpers for the files. */

static int
put_file(const char *path, const char *bytes)
{
    FILE *stream = fopen(path, "wb");
    size_t length = strlen(bytes);
    size_t done;

    if (stream == NULL) {
        return 1;
    }
    done = fwrite(bytes, 1, length, stream);

    return fclose(stream) != 0 || done != length;
}


static int
file_is(const char *path, const char *text)
{
    char block[4096];
    FILE *stream = fopen(path, "rb");
    size_t got;

    if (stream == NULL) {
        return 0;
    }
    got = fread(block, 1, sizeof block - 1, stream);
    fclose(stream);
    block[got] = '\0';

    return strcmp(block, text) == 0;
}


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


static void
fresh_dir(char *path, const char *name)
{
    snprintf(path, 600, "%s/%s", root, name);
    remove_tree(path);
    CHECK(mkdir(path, 0755) == 0);
}


static int
buffer_is(const struct editor *editor, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(editor->buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    free(got);

    return same;
}


/* An editor which loaded the real start-up file. */
static void
start(struct editor *editor, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];

    CHECK(editor_init(editor, 80, 10) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    editor_set_hooks(editor, NULL, fake_ask, fake_prompt);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(editor->builtin_keys == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    script("");
    prompt_answer = NULL;
}


/* Press a key which makes text (a letter, a digit, a mark). */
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


/* The start-up file. */

/* Whether keynames.c can make the name, for some key and modifiers. */
static void
mark_names(const char *const *names, size_t count, int *found)
{
    unsigned long base;
    int mods;
    int numlock;
    size_t i;

    for (base = 0x20; base < 0x10000; base++) {
        if (base == 0x100) {
            base = 0xff00;
        }
        for (mods = 0; mods < 8; mods++) {
            for (numlock = 0; numlock < 2; numlock++) {
                char name[48];

                key_name(base, mods, numlock, "", name, sizeof name);
                for (i = 0; i < count; i++) {
                    if (strcmp(names[i], name) == 0) {
                        found[i] = 1;
                    }
                }
            }
        }
    }
}


/* Copy at most 47 bytes of a part of the file as a string. */
static void
copy_part(char *to, const char *from, size_t length)
{
    if (length > 47) {
        length = 47;
    }
    memcpy(to, from, length);
    to[length] = '\0';
}


/* The keys of the key table file: each line "<name> command" which is not a
 * comment is taken by a scan of the file. */
static size_t
scan_keys(const char *text, struct key_entry *keys)
{
    const char *at = text;
    size_t count = 0;

    while (count < MAX_KEYS && *at != '\0') {
        const char *line_end = strchr(at, '\n');
        const char *close;
        const char *command;

        if (line_end == NULL) {
            line_end = at + strlen(at);
        }
        close = strstr(at, "> ");
        if (*at == '<' && close != NULL && close < line_end) {
            command = close + 2;
            while (*command == ' ') {
                command++;
            }
            copy_part(keys[count].name, at + 1, conv_size(close - at - 1));
            copy_part(keys[count].command, command,
                      conv_size(line_end - command));
            count++;
        }
        at = *line_end == '\0' ? line_end : line_end + 1;
    }

    return count;
}


/* Load the module of a command "module::name", so that it can be found. */
static void
load_module_of(struct editor *editor, const char *command)
{
    const char *colons = strstr(command, "::");
    char file[80];
    struct macro_error error;

    if (colons != NULL && macro_exists(editor->engine, command) == 0) {
        snprintf(file, sizeof file, "%.*s.cb", conv_int(colons - command),
                 command);
        CHECK(macro_load_file(editor->engine, file, &error) == 0);
    }
}


static void
test_key_table(void)
{
    struct editor editor;
    char path[PATH_MAX];
    struct key_entry keys[MAX_KEYS];
    const char *list[MAX_KEYS];
    int found[MAX_KEYS];
    size_t length = 0;
    char *text = NULL;
    FILE *stream;
    size_t count;
    size_t i;

    snprintf(path, sizeof path, "%s/keytables/default.keys",
             LMSB_MACROS_SOURCE);
    stream = fopen(path, "rb");
    CHECK(stream != NULL);
    if (stream == NULL) {
        return;
    }
    text = malloc(100000);
    CHECK(text != NULL);
    if (text != NULL) {
        length = fread(text, 1, 99999, stream);
        text[length] = '\0';
    }
    fclose(stream);
    if (text == NULL) {
        return;
    }
    count = scan_keys(text, keys);
    free(text);
    CHECK(count >= 30);
    for (i = 0; i < count; i++) {
        list[i] = keys[i].name;
        found[i] = 0;
    }
    mark_names(list, count, found);
    start(&editor, "");
    for (i = 0; i < count; i++) {
        char wrapped[64];
        char first[48];
        size_t n = 0;
        const char *assigned;

        /* A key which types a character is named by the character, which
         * mark_names does not try. */
        if (found[i] == 0 && strlen(keys[i].name) > 1) {
            printf("  the key name %s is not made by keynames.c\n",
                   keys[i].name);
            CHECK(found[i] != 0);
        }
        snprintf(wrapped, sizeof wrapped, "<%.47s>", keys[i].name);
        assigned = macro_key_command(editor.engine, wrapped);
        CHECK(assigned != NULL);
        CHECK(assigned != NULL && strcmp(assigned, keys[i].command) == 0);
        while (keys[i].command[n] != '\0' && keys[i].command[n] != ' ') {
            first[n] = keys[i].command[n];
            n++;
        }
        first[n] = '\0';
        load_module_of(&editor, first);
        if (macro_exists(editor.engine, first) == 0) {
            printf("  the command %s of %s is not a macro or primitive\n",
                   first, keys[i].name);
        }
        CHECK(macro_exists(editor.engine, first) != 0);
    }

    /* The keys which the task names are all there. */
    {
        static const char *const wanted[] = {
            "Left", "Right", "Up", "Down", "Home", "End", "PgUp", "PgDn",
            "Ctrl-Left", "Ctrl-Right", "Ctrl-Home", "Ctrl-End",
            "Keypad-Left", "Keypad-Right", "Keypad-Up", "Keypad-Down",
            "Keypad-Home", "Keypad-End", "Keypad-PgUp", "Keypad-PgDn",
            "Backspace",
            "Alt-w", "Alt-x", "Alt-e"
        };

        for (i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
            char wrapped[64];

            snprintf(wrapped, sizeof wrapped, "<%s>", wanted[i]);
            if (macro_key_command(editor.engine, wrapped) == NULL) {
                printf("  no command for %s\n", wanted[i]);
            }
            CHECK(macro_key_command(editor.engine, wrapped) != NULL);
        }
    }

    /* A name which is not in the table, and one with no brackets. */
    CHECK(macro_key_command(editor.engine, "<Alt-z>") == NULL);
    CHECK(macro_key_command(editor.engine, "Alt-x") == NULL);
    CHECK(macro_exists(editor.engine, "lmsb::_invalid_key") != 0);
    editor_free(&editor);
}


/* Keys through the editor. */

static void
test_typing(void)
{
    struct editor editor;

    start(&editor, "");
    type_text(&editor, "Hello, world");
    CHECK(buffer_is(&editor, "Hello, world"));
    press(&editor, "Enter");
    type_text(&editor, "line 2");
    CHECK(buffer_is(&editor, "Hello, world\nline 2"));
    press(&editor, "Tab");
    type_text(&editor, "x");
    CHECK(buffer_is(&editor, "Hello, world\nline 2\tx"));
    CHECK(editor.view.line == 1);
    press(&editor, "Backspace");
    press(&editor, "Backspace");
    CHECK(buffer_is(&editor, "Hello, world\nline 2"));
    press(&editor, "Keypad-Enter");
    CHECK(buffer_is(&editor, "Hello, world\nline 2\n"));
    CHECK(editor.view.line == 2);
    type_text(&editor, "\xc3\xa9\xe2\x82\xac");
    CHECK(buffer_is(&editor, "Hello, world\nline 2\n\xc3\xa9\xe2\x82\xac"));
    press(&editor, "Backspace");
    CHECK(buffer_is(&editor, "Hello, world\nline 2\n\xc3\xa9"));
    CHECK(buffer_modified(editor.buffer) != 0);
    CHECK(editor.message[0] == '\0');
    editor_free(&editor);

    /* Keys which make text and are assigned, and keys with a modifier which
     * are not assigned, do not type. */
    start(&editor, "abc");
    CHECK(editor_key(&editor, "Alt-z", "q", MOD_ALT) != 0);
    CHECK(editor_key(&editor, "Ctrl-q", "\021", MOD_CTRL) != 0);
    CHECK(editor_key(&editor, "F11", "", 0) != 0);
    CHECK(editor_key(&editor, "F12", "", 0) != 0);
    CHECK(buffer_is(&editor, "abc"));
    CHECK(buffer_modified(editor.buffer) == 0);
    /* A digit of the keypad with NumLock on makes text. */
    CHECK(editor_key(&editor, "Keypad-1", "1", 0) == 0);
    CHECK(buffer_is(&editor, "1abc"));
    editor_free(&editor);
}


/* The text of the status row as main.c draws it, 80 columns wide. */
static void
status_text(struct editor *editor, char *text)
{
    struct screen *screen = screen_new(80, 1);
    int column;

    text[0] = '\0';
    CHECK(screen != NULL);
    if (screen == NULL) {
        return;
    }
    statusrow_draw(screen, 0, "name", editor_status_state(editor),
                   editor->view.line + 1, editor->view.column + 1, NULL);
    for (column = 0; column < 80; column++) {
        uint32_t ch = screen_cell(screen, column, 0)->ch;

        text[column] = '?';
        if (ch >= ' ' && ch < 0x7f) {
            snprintf(text + column, 2, "%c", conv_int(ch));
        }
    }
    text[80] = '\0';
    screen_free(screen);
}


/* What the primitive insert_mode gives, or -1 when it fails. */
static int64_t
mode_of(struct editor *editor)
{
    struct macro_value result;
    struct macro_error error;
    int64_t mode = -1;

    memset(&result, 0, sizeof result);
    if (macro_execute(editor->engine, "insert_mode", &result, &error) == 0) {
        mode = result.i;
    }
    macro_value_clear(&result);

    return mode;
}


/* Ins switches between inserting and typing over (C67). */
static void
test_overwrite(void)
{
    struct editor editor;
    char status[81];

    start(&editor, "abcdef\nxy\n\tz\n");
    status_text(&editor, status);
    CHECK(strstr(status, "Ovr") == NULL);
    CHECK(mode_of(&editor) == 1);
    press(&editor, "Right");
    press(&editor, "Ins");
    CHECK_TEXT(editor.message, "Overwrite mode.");
    CHECK(mode_of(&editor) == 0);
    status_text(&editor, status);
    CHECK(strstr(status, "Ovr  Line: 1  Col: 2") != NULL);

    /* A typed character replaces the one under the cursor, and one key is
     * one step of undo. */
    type_text(&editor, "X");
    CHECK(buffer_is(&editor, "aXcdef\nxy\n\tz\n"));
    CHECK(editor.view.column == 2);
    press(&editor, "Alt-u");
    CHECK(buffer_is(&editor, "abcdef\nxy\n\tz\n"));
    type_text(&editor, "X Y");
    CHECK(buffer_is(&editor, "aX Yef\nxy\n\tz\n"));

    /* Backspace leaves a blank where the character was. */
    press(&editor, "Backspace");
    CHECK(buffer_is(&editor, "aX  ef\nxy\n\tz\n"));
    CHECK(editor.view.column == 3);

    /* Enter goes to the next line and Tab to the next stop; neither puts
     * anything into the text. */
    press(&editor, "Enter");
    CHECK(editor.view.line == 1 && editor.view.column == 0);
    press(&editor, "Tab");
    CHECK(editor.view.line == 1 && editor.view.column > 2);
    CHECK(buffer_is(&editor, "aX  ef\nxy\n\tz\n"));

    /* At the end of a line the character is added; a tab at the cursor is
     * replaced as one character, and Backspace only passes a tab. */
    CHECK(editor_command(&editor, "move_abs 2 3") == 0);
    type_text(&editor, "w");
    CHECK(buffer_is(&editor, "aX  ef\nxyw\n\tz\n"));
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    press(&editor, "Right");
    CHECK(editor_command(&editor, "end_of_line") == 0);
    press(&editor, "Backspace");
    press(&editor, "Backspace");
    CHECK(editor.view.column == 0);
    CHECK(buffer_is(&editor, "aX  ef\nxyw\n\t \n"));
    type_text(&editor, "q");
    CHECK(buffer_is(&editor, "aX  ef\nxyw\nq \n"));

    /* Backspace at the first column joins nothing. */
    CHECK(editor_command(&editor, "move_abs 2 1") == 0);
    press(&editor, "Backspace");
    CHECK(editor.view.line == 0 && editor.view.column == 6);
    CHECK(buffer_is(&editor, "aX  ef\nxyw\nq \n"));

    /* Ins again: typing inserts. */
    press(&editor, "Ins");
    CHECK_TEXT(editor.message, "Insert mode.");
    CHECK(editor.macros.overwrite == 0);
    status_text(&editor, status);
    CHECK(strstr(status, "Ovr") == NULL);
    CHECK(editor_command(&editor, "move_abs 1 1") == 0);
    type_text(&editor, "n");
    CHECK(buffer_is(&editor, "naX  ef\nxyw\nq \n"));

    /* The primitive gives the mode and sets it. */
    CHECK(editor_command(&editor, "insert_mode 0") == 0);
    CHECK(editor.macros.overwrite != 0);
    CHECK(editor_command(&editor, "insert_mode 1") == 0);
    CHECK(editor.macros.overwrite == 0);
    CHECK(editor_command(&editor, "insert_mode no") != 0);
    editor_free(&editor);

    /* With smart indenting Enter opens a line and splits nothing. */
    start(&editor, "int x;\n");
    CHECK(editor_command(&editor, "output_file \"over.c\"") == 0);
    CHECK(editor_command(&editor, "startup::reapply") == 0);
    press(&editor, "Right");
    press(&editor, "Ins");
    press(&editor, "Enter");
    CHECK(buffer_is(&editor, "int x;\n\n"));
    CHECK(editor.view.line == 1);
    editor_free(&editor);
}


static void
test_cursor_keys(void)
{
    struct editor editor;

    start(&editor, "alpha bravo\ncharlie delta\n\nfoxtrot\n");
    press(&editor, "Right");
    press(&editor, "Right");
    CHECK(editor.view.line == 0 && editor.view.column == 2);
    press(&editor, "Down");
    CHECK(editor.view.line == 1 && editor.view.column == 2);
    press(&editor, "Left");
    CHECK(editor.view.column == 1);
    press(&editor, "Up");
    CHECK(editor.view.line == 0 && editor.view.column == 1);

    /* Home and End, and again at once. */
    press(&editor, "End");
    CHECK(editor.view.line == 0 && editor.view.column == 11);
    press(&editor, "Home");
    CHECK(editor.view.column == 0);
    press(&editor, "Down");
    press(&editor, "Down");
    press(&editor, "End");
    press(&editor, "End");
    CHECK(editor.view.line == 4);
    press(&editor, "End");
    CHECK(editor.view.line == 3 && editor.view.column == 7);

    /* More presses stay at the end of the file; another command between the
     * presses starts the count again; the keypad key does the same. */
    press(&editor, "End");
    CHECK(editor.view.line == 3 && editor.view.column == 7);
    press(&editor, "Up");
    press(&editor, "End");
    CHECK(editor.view.line == 2 && editor.view.column == 0);
    press(&editor, "Keypad-End");
    press(&editor, "Keypad-End");
    press(&editor, "Keypad-End");
    CHECK(editor.view.line == 3 && editor.view.column == 7);

    /* Home has three steps: the first column, the first line shown and the
     * start of the buffer. */
    editor.view.top = 2;
    press(&editor, "Home");
    CHECK(editor.view.line == 3 && editor.view.column == 0);
    press(&editor, "Home");
    CHECK(editor.view.line == 2 && editor.view.column == 0);
    press(&editor, "Home");
    CHECK(editor.view.line == 0 && editor.view.column == 0);
    press(&editor, "Ctrl-Home");
    CHECK(editor.view.line == 0 && editor.view.column == 0);
    press(&editor, "Down");
    press(&editor, "Down");
    press(&editor, "Home");
    press(&editor, "Home");
    CHECK(editor.view.line == 0);
    press(&editor, "Down");
    press(&editor, "Down");
    press(&editor, "Home");
    press(&editor, "Home");
    press(&editor, "Home");
    CHECK(editor.view.line == 0 && editor.view.column == 0);

    /* A key which is not a move between two presses breaks the run. */
    press(&editor, "Down");
    press(&editor, "Down");
    press(&editor, "Home");
    type_text(&editor, "z");
    press(&editor, "Home");
    CHECK(editor.view.line == 2 && editor.view.column == 0);

    /* A command which is not a move (here a write which fails, as the file
     * has no name) also breaks the run. */
    press(&editor, "Ctrl-Home");
    press(&editor, "Down");
    press(&editor, "Down");
    press(&editor, "Home");
    press(&editor, "Alt-w");
    CHECK(editor.message_is_error != 0);
    press(&editor, "Home");
    CHECK(editor.view.line == 2 && editor.view.column == 0);
    press(&editor, "End");
    prompt_answer = LMSB_MACROS_SOURCE;
    script("n");
    press(&editor, "Alt-e");
    CHECK(editor.message_is_error != 0);
    CHECK(asked_count == 0);
    press(&editor, "End");
    CHECK(editor.view.line == 2);

    /* Words, the start and the end of the buffer. */
    press(&editor, "Ctrl-Home");
    press(&editor, "Ctrl-Right");
    CHECK(editor.view.line == 0 && editor.view.column == 6);
    press(&editor, "Ctrl-Right");
    CHECK(editor.view.line == 1 && editor.view.column == 0);
    press(&editor, "Ctrl-Left");
    CHECK(editor.view.line == 0 && editor.view.column == 6);
    press(&editor, "Ctrl-End");
    CHECK(editor.view.line == 3 && editor.view.column == 7);
    editor_free(&editor);

    /* The keys of the keypad do the same. */
    start(&editor, "one two\nthree\n");
    press(&editor, "Keypad-Right");
    press(&editor, "Keypad-Down");
    CHECK(editor.view.line == 1 && editor.view.column == 1);
    press(&editor, "Keypad-Left");
    press(&editor, "Keypad-Up");
    CHECK(editor.view.line == 0 && editor.view.column == 0);
    press(&editor, "Keypad-End");
    CHECK(editor.view.column == 7);
    press(&editor, "Keypad-Home");
    CHECK(editor.view.column == 0);
    press(&editor, "Ctrl-Keypad-Right");
    CHECK(editor.view.column == 4);
    press(&editor, "Ctrl-Keypad-Left");
    CHECK(editor.view.column == 0);
    press(&editor, "Ctrl-Keypad-End");
    CHECK(editor.view.line == 1 && editor.view.column == 5);
    press(&editor, "Ctrl-Keypad-Home");
    CHECK(editor.view.line == 0);
    press(&editor, "Keypad-Del");
    CHECK(buffer_is(&editor, "ne two\nthree\n"));
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "e two\nthree\n"));
    editor_free(&editor);
}


static void
test_pages(void)
{
    struct editor editor;
    char text[400];
    size_t i;

    text[0] = '\0';
    for (i = 0; i < 40; i++) {
        char line[16];

        snprintf(line, sizeof line, "line %zu\n", i);
        strcat(text, line);
    }
    start(&editor, text);
    press(&editor, "PgDn");
    CHECK(editor.view.line == 10);
    press(&editor, "Keypad-PgDn");
    CHECK(editor.view.line == 20);
    press(&editor, "PgUp");
    CHECK(editor.view.line == 10);
    press(&editor, "Keypad-PgUp");
    CHECK(editor.view.line == 0);
    editor_free(&editor);
}


/* Saving, leaving, editing another file. */

static void
test_save_and_exit(void)
{
    struct editor editor;
    char directory[600];
    char path[PATH_MAX];
    char message[EDITOR_MESSAGE];

    fresh_dir(directory, "keys");
    snprintf(path, sizeof path, "%s/typed.txt", directory);

    /* Open a file which does not exist, type, write, check the bytes. */
    start(&editor, "");
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_NEW);
    type_text(&editor, "typed text");
    press(&editor, "Enter");
    type_text(&editor, "more");
    CHECK(file_is_modified(&editor.file) != 0);
    press(&editor, "Alt-w");
    CHECK(file_is(path, "typed text\nmore"));
    CHECK(file_is_modified(&editor.file) == 0);
    CHECK(strstr(editor.message, "Wrote 15 bytes to") != NULL);
    CHECK(editor.message_is_error == 0);
    CHECK(editor.quit == 0);
    CHECK(asked_count == 0);

    /* A key clears the message. */
    press(&editor, "Left");
    CHECK(editor.message[0] == '\0');

    /* Leaving with no changes asks nothing. */
    press(&editor, "Alt-x");
    CHECK(editor.quit == 1);
    CHECK(asked_count == 0);
    editor_free(&editor);

    /* Leaving with changes: y writes, n does not, Esc stays. */
    start(&editor, "");
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    type_text(&editor, "A");
    script("");
    press(&editor, "Alt-x");
    CHECK(editor.quit == 0);
    CHECK(asked_count == 1);
    CHECK(strstr(asked[0], "Write changes? (y/n/Esc)") != NULL);
    CHECK(file_is(path, "typed text\nmore"));
    script("n");
    press(&editor, "Alt-x");
    CHECK(editor.quit == 1);
    CHECK(file_is(path, "typed text\nmore"));
    editor_free(&editor);

    start(&editor, "");
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    type_text(&editor, "B");
    script("y");
    press(&editor, "Alt-x");
    CHECK(editor.quit == 1);
    CHECK(file_is(path, "Btyped text\nmore"));
    editor_free(&editor);

    /* The window is closed: the same macro runs. */
    start(&editor, "");
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
    type_text(&editor, "C");
    script("y");
    CHECK(editor_command(&editor, "exit") == 0);
    CHECK(editor.quit == 1);
    CHECK(file_is(path, "CBtyped text\nmore"));
    editor_free(&editor);
}


static void
test_edit_another(void)
{
    struct editor editor;
    char directory[600];
    char one[PATH_MAX];
    char two[PATH_MAX];
    char message[EDITOR_MESSAGE];

    fresh_dir(directory, "edit");
    snprintf(one, sizeof one, "%s/one.txt", directory);
    snprintf(two, sizeof two, "%s/two.txt", directory);
    CHECK(put_file(one, "first\n") == 0);
    CHECK(put_file(two, "second\n") == 0);

    start(&editor, "");
    CHECK(editor_open(&editor, one, message, sizeof message) == FILES_OK);
    prompt_answer = two;
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "second\n"));
    CHECK_TEXT(editor.file.path, two);
    CHECK(asked_count == 0);

    /* A modified buffer is kept, with no question: the file of the name is
     * shown in a buffer of its own (here the one which has it already). */
    type_text(&editor, "X");
    prompt_answer = one;
    script("");
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "first\n"));
    CHECK_TEXT(editor.file.path, one);
    CHECK(asked_count == 0);
    CHECK(file_is(two, "second\n"));
    prompt_answer = two;
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "Xsecond\n"));
    CHECK(file_is(two, "second\n"));
    prompt_answer = one;
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "first\n"));
    CHECK_TEXT(editor.file.path, one);
    CHECK(file_is(two, "second\n"));

    /* Escape from the prompt for the name. */
    prompt_answer = NULL;
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "first\n"));
    CHECK(editor.message_is_error != 0);

    /* A file which cannot be read: a message, nothing lost, and on. */
    prompt_answer = directory;
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "first\n"));
    CHECK(strstr(editor.message, "directory") != NULL);
    CHECK(editor.message_is_error != 0);
    CHECK(editor.quit == 0);

    /* Alt-o and Ctrl-w. */
    prompt_answer = NULL;
    press(&editor, "Ctrl-w");
    CHECK(strstr(editor.message, "Backups off.") != NULL);
    CHECK(editor.file.backup == 0);
    press(&editor, "Ctrl-w");
    CHECK(strstr(editor.message, "Backups on.") != NULL);
    CHECK(editor.file.backup == 1);
    {
        char three[PATH_MAX];

        snprintf(three, sizeof three, "%s/three.txt", directory);
        prompt_answer = three;
        press(&editor, "Alt-o");
        CHECK_TEXT(editor.file.path, three);
        press(&editor, "Alt-w");
        CHECK(file_is(three, "first\n"));
    }
    editor_free(&editor);
}


/* An error in a macro shows the place and never closes the editor. */
static void
test_macro_error(void)
{
    struct editor editor;
    static const char bad[] =
        "module bad {\n"
        "    void bad(void)\n"
        "    {\n"
        "        int a = 0;\n"
        "        insert(\"before\");\n"
        "        a = 1 / a;\n"
        "    }\n"
        "    static void hidden(void)\n"
        "    {\n"
        "        insert(\"h\");\n"
        "    }\n"
        "    void _init(void)\n"
        "    {\n"
        "        assign_to_key(\"<F11>\", \"bad::bad\");\n"
        "        assign_to_key(\"<F12>\", \"no_such_macro\");\n"
        "        assign_to_key(\"<F7>\", \"nomodule::m\");\n"
        "        assign_to_key(\"<F9>\", \"bad::hidden\");\n"
        "        assign_to_key(\"<F10>\", \"hide::steal\");\n"
        "    }\n"
        "}\n";
    static const char hide[] =
        "module hide {\n"
        "    void steal(void)\n"
        "    {\n"
        "        bad::hidden();\n"
        "    }\n"
        "}\n";
    struct macro_error error;

    start(&editor, "");
    CHECK(macro_load_string(editor.engine, "bad.cb", bad, strlen(bad),
                            &error) == 0);
    CHECK(macro_load_string(editor.engine, "hide.cb", hide, strlen(hide),
                            &error) == 0);
    CHECK(editor_key(&editor, "F11", "", 0) == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "bad.cb:6:") != NULL);
    CHECK(strstr(editor.message, "division by zero (in bad::bad)") != NULL);
    CHECK(editor.quit == 0);
    CHECK(buffer_is(&editor, "before"));
    CHECK(editor_key(&editor, "F12", "", 0) == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "'no_such_macro' is not a primitive") !=
          NULL);
    CHECK(editor.quit == 0);
    CHECK(editor_key(&editor, "F7", "", 0) == 0);
    CHECK(strstr(editor.message, "module 'nomodule' is not loaded") != NULL);

    /* A key which a module gave to its own static macro runs it; a macro
     * of another module cannot reach it. */
    CHECK(editor_key(&editor, "F9", "", 0) == 0);
    CHECK(editor.message_is_error == 0);
    CHECK(buffer_is(&editor, "beforeh"));
    CHECK(editor_key(&editor, "F10", "", 0) == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "macro 'bad::hidden' is static") != NULL);
    CHECK(editor_command(&editor, "bad::hidden") != 0);
    CHECK(editor_command(&editor, "bad") != 0);

    /* The editor still works. */
    type_text(&editor, "x");
    CHECK(buffer_is(&editor, "beforehx"));
    editor_free(&editor);
}


/* A macro which asks the person for a line, with read_string, uses the same
 * prompt function as the keys of lmsb.cb. */
static void
test_read_string(void)
{
    struct editor editor;
    static const char unit[] =
        "module ask {\n"
        "    void ask_name(void)\n"
        "    {\n"
        "        string name;\n"
        "\n"
        "        if (read_string(\"Name: \", name) != 0) {\n"
        "            insert(\"%s\", name);\n"
        "        } else {\n"
        "            insert(\"none\");\n"
        "        }\n"
        "    }\n"
        "    void _init(void)\n"
        "    {\n"
        "        assign_to_key(\"<F8>\", \"ask::ask_name\");\n"
        "    }\n"
        "}\n";
    struct macro_error error;

    start(&editor, "");
    CHECK(macro_load_string(editor.engine, "ask.cb", unit, strlen(unit),
                            &error) == 0);
    prompt_answer = "given";
    CHECK(editor_key(&editor, "F8", "", 0) == 0);
    CHECK(buffer_is(&editor, "given"));
    prompt_answer = NULL;
    CHECK(editor_key(&editor, "F8", "", 0) == 0);
    CHECK(buffer_is(&editor, "givennone"));
    editor_free(&editor);
}


/* The hooks of the core: a key filter which consumes keys, push_keys which
 * puts keys into the input, and the range of the event buffer_changed. */
static void
test_hooks(void)
{
    struct editor editor;
    struct macro_value result;
    struct macro_error error;
    static const char unit[] =
        "module hooks {\n"
        "    string log;\n"
        "    int filter(string name, string text)\n"
        "    {\n"
        "        if (name == \"F7\") {\n"
        "            push_keys(\"a b\");\n"
        "            return 1;\n"
        "        }\n"
        "        if (name == \"F6\") {\n"
        "            return 1;\n"
        "        }\n"
        "        return 0;\n"
        "    }\n"
        "    void changed(int buffer, string kind, int line, int column,\n"
        "                 int length, int end_line, int end_column)\n"
        "    {\n"
        "        sprintf(log, \"%s%s %d %d %d %d %d|\", log, kind, line,\n"
        "                column, length, end_line, end_column);\n"
        "    }\n"
        "    string get(void)\n"
        "    {\n"
        "        return log;\n"
        "    }\n"
        "    int bad(void)\n"
        "    {\n"
        "        return push_keys(\"a NoSuchKey\");\n"
        "    }\n"
        "    void _init(void)\n"
        "    {\n"
        "        event_register(\"key_filter\", \"hooks::filter\");\n"
        "        event_register(\"buffer_changed\", \"hooks::changed\");\n"
        "    }\n"
        "}\n";

    start(&editor, "");
    CHECK(macro_load_string(editor.engine, "hooks.cb", unit, strlen(unit),
                            &error) == 0);
    /* A consumed key does nothing, even if it has a command. */
    CHECK(editor_key(&editor, "F6", "", 0) == 0);
    CHECK(buffer_is(&editor, ""));
    type_text(&editor, "x");
    /* The pushed keys are handled, in order, as if typed. */
    CHECK(editor_key(&editor, "F7", "", 0) == 0);
    CHECK(buffer_is(&editor, "xab"));
    /* A list with a name which is no key pushes nothing. */
    CHECK(macro_execute(editor.engine, "hooks::bad", &result, &error) == 0);
    CHECK(RESULT_IS_NUMBER(result) && result.i == 0);
    macro_value_clear(&result);
    CHECK(buffer_is(&editor, "xab"));
    editor_events_run(&editor, 1000);
    press(&editor, "Backspace");
    press(&editor, "Backspace");
    editor_events_run(&editor, 1000);
    CHECK(buffer_is(&editor, "x"));
    CHECK(macro_execute(editor.engine, "hooks::get", &result, &error) == 0);
    CHECK(result.type == MACRO_STRING);
    CHECK_TEXT(result.s, "insert 1 1 3 1 4|delete 1 2 2 1 4|");
    macro_value_clear(&result);
    editor_free(&editor);
}


/* No start-up file, or one which does not load: the built-in keys. */
static void
test_builtin_keys(void)
{
    struct editor editor;
    char directory[600];
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char path[PATH_MAX];
    char target[PATH_MAX];

    fresh_dir(directory, "builtin");
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", directory);
    editor_set_dirs(&editor, dirs, 1);
    editor_set_hooks(&editor, NULL, fake_ask, fake_prompt);
    CHECK(editor_startup(&editor, message, sizeof message) == 1);
    CHECK(editor.builtin_keys == 1);
    CHECK(strstr(message, "built-in keys") != NULL);
    CHECK(strstr(message, "lmsb.cb") != NULL);
    CHECK(strstr(message, directory) != NULL);
    CHECK(strstr(editor.message, "built-in keys") != NULL);
    CHECK(strlen(editor.message) < 60);
    CHECK(editor.message_is_error != 0);

    /* The keys work. */
    snprintf(target, sizeof target, "%s/made.txt", directory);
    CHECK(editor_open(&editor, target, message, sizeof message) ==
          FILES_NEW);
    type_text(&editor, "built in");
    press(&editor, "Enter");
    type_text(&editor, "keys");
    press(&editor, "Home");
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "built in\neys"));
    type_text(&editor, "k");
    press(&editor, "Home");
    press(&editor, "Ctrl-Left");
    CHECK(editor.view.line == 0);
    press(&editor, "Ctrl-End");
    CHECK(editor.view.line == 1 && editor.view.column == 4);
    press(&editor, "Backspace");
    press(&editor, "Left");
    press(&editor, "Del");
    CHECK(buffer_is(&editor, "built in\nke"));
    press(&editor, "Alt-w");
    CHECK(file_is(target, "built in\nke"));
    CHECK(editor.quit == 0);

    /* Alt-e asks for the name with the prompt of the editor. */
    snprintf(path, sizeof path, "%s/other.txt", directory);
    CHECK(put_file(path, "other \"q\"\n") == 0);
    prompt_answer = path;
    press(&editor, "Alt-e");
    CHECK(buffer_is(&editor, "other \"q\"\n"));
    prompt_answer = NULL;
    press(&editor, "Alt-e");
    CHECK(strstr(editor.message, "Cancelled") != NULL);
    CHECK(buffer_is(&editor, "other \"q\"\n"));
    type_text(&editor, "!");
    script("n");
    press(&editor, "Alt-x");
    CHECK(editor.quit == 1);
    CHECK(file_is(target, "built in\nke"));
    CHECK(asked_count == 1);
    editor_free(&editor);

    /* A start-up file with an error: the same, and the message says where. */
    snprintf(path, sizeof path, "%s/lmsb.cb", directory);
    CHECK(put_file(path, "module lmsb {\nvoid _init(void)\n{\n"
                   "    nothing_here(1);\n}\n}\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    editor_set_hooks(&editor, NULL, fake_ask, fake_prompt);
    CHECK(editor_startup(&editor, message, sizeof message) == 2);
    CHECK(editor.builtin_keys == 1);
    CHECK(strstr(message, "lmsb.cb:") != NULL);
    CHECK(strstr(message, "built-in keys") != NULL);
    CHECK(strstr(editor.message, "lmsb.cb:") != NULL);
    CHECK(strstr(editor.message, "built-in keys") != NULL);
    type_text(&editor, "ok");
    CHECK(buffer_is(&editor, "ok"));
    editor_free(&editor);

    /* A start-up file with a syntax error. */
    CHECK(put_file(path,
                   "module lmsb { void _init(void) { assign_to_key( } }\n")
          == 0);

    /* A start-up file with no module, or another module than lmsb. */
    CHECK(put_file(path, "void _init(void) { }\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 2);
    CHECK(strstr(message, "lmsb.cb:1:1") != NULL);
    editor_free(&editor);
    CHECK(put_file(path, "module other { }\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 2);
    CHECK(strstr(message, "must be named after the file") != NULL);
    editor_free(&editor);
    CHECK(put_file(path,
                   "module lmsb { void _init(void) { assign_to_key( } }\n")
          == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 2);
    CHECK(editor.builtin_keys == 1);
    editor_free(&editor);
}


/* A start-up file which assigns a macro of its module to <F9>. */
static void
put_startup(const char *directory, const char *name, const char *macro)
{
    char path[PATH_MAX];
    char text[600];

    snprintf(path, sizeof path, "%s/%s", directory, name);
    snprintf(text, sizeof text, "module lmsb {\n    void _init(void)\n    {\n"
             "        assign_to_key(\"<F9>\", \"%s\");\n    }\n}\n", macro);
    CHECK(put_file(path, text) == 0);
}


/* The key F9 of an editor which started up with these directories. */
static const char *
f9_of(struct editor *editor, char dirs[][PATH_MAX], size_t count,
      int expect_status)
{
    char message[EDITOR_MESSAGE];

    CHECK(editor_init(editor, 80, 10) == 0);
    editor_set_dirs(editor, dirs, count);
    CHECK(editor_startup(editor, message, sizeof message) == expect_status);

    return macro_key_command(editor->engine, "<F9>");
}


/* The action of a key with no assignment which makes text is the macro
 * lmsb::_invalid_key of the start-up file. */
static void
test_invalid_key(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    struct editor editor;
    char message[EDITOR_MESSAGE];
    char directory[600];
    char path[PATH_MAX];

    fresh_dir(directory, "invalid");
    snprintf(path, sizeof path, "%s/lmsb.cb", directory);
    CHECK(put_file(path, "module lmsb {\n    void _invalid_key(void)\n    {\n"
                   "        insert(\"#\");\n    }\n}\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", directory);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    type_text(&editor, "xy");
    CHECK(buffer_is(&editor, "##"));
    editor_free(&editor);

    /* With no such macro the key types its text. */
    CHECK(put_file(path, "module lmsb { }\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    type_text(&editor, "xy");
    CHECK(buffer_is(&editor, "xy"));
    editor_free(&editor);
}


/* The search path of the macros: the variable LMSB_MACRO_PATH. */
static void
test_search_path(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    struct editor editor;
    char first[600];
    char second[600];
    char third[600];
    char program[600];
    char shipped[PATH_MAX];
    char env[2400];
    char exe[PATH_MAX];
    const char *key;
    struct macro_value result;
    struct macro_error error;

    /* The defaults only. */
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", NULL, dirs, EDITOR_DIRS) == 2);
    CHECK_TEXT(dirs[0], "/opt/lmsb/bin/macros");
    CHECK_TEXT(dirs[1], "/opt/lmsb/bin/../share/lmsb/macros");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", "", dirs, EDITOR_DIRS) == 2);
    CHECK_TEXT(dirs[0], "/opt/lmsb/bin/macros");
    CHECK(macro_dirs("lmsb", NULL, dirs, EDITOR_DIRS) == 2);
    CHECK_TEXT(dirs[0], "./macros");
    CHECK_TEXT(dirs[1], "./../share/lmsb/macros");
    CHECK(macro_dirs("/lmsb", NULL, dirs, EDITOR_DIRS) == 2);
    CHECK_TEXT(dirs[0], "/macros");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", NULL, dirs, 1) == 1);
    CHECK_TEXT(dirs[0], "/opt/lmsb/bin/macros");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", NULL, dirs, 0) == 0);

    /* A list of directories, searched in order; the defaults come last. */
    fresh_dir(first, "first");
    fresh_dir(second, "second");
    fresh_dir(third, "third");
    snprintf(env, sizeof env, "%s:%s:%s", first, second, third);
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, EDITOR_DIRS) == 5);
    CHECK_TEXT(dirs[0], first);
    CHECK_TEXT(dirs[1], second);
    CHECK_TEXT(dirs[2], third);
    CHECK_TEXT(dirs[3], "/opt/lmsb/bin/macros");
    CHECK_TEXT(dirs[4], "/opt/lmsb/bin/../share/lmsb/macros");

    /* Empty entries and directories which do not exist are skipped. */
    snprintf(env, sizeof env, ":%s::/nowhere/at/all:%s:", first, second);
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, EDITOR_DIRS) == 4);
    CHECK_TEXT(dirs[0], first);
    CHECK_TEXT(dirs[1], second);
    CHECK_TEXT(dirs[2], "/opt/lmsb/bin/macros");
    snprintf(env, sizeof env, "/nowhere/a:/nowhere/b:::");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, EDITOR_DIRS) == 2);
    CHECK_TEXT(dirs[0], "/opt/lmsb/bin/macros");
    snprintf(env, sizeof env, "%s/lmsb.cb", first);
    CHECK(put_file(env, "module lmsb { }\n") == 0);
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, EDITOR_DIRS) == 2);

    /* A path which is too long for the table leaves the defaults. */
    snprintf(env, sizeof env, "%s:%s:%s", first, second, third);
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, 3) == 3);
    CHECK_TEXT(dirs[0], first);
    CHECK_TEXT(dirs[1], "/opt/lmsb/bin/macros");
    CHECK_TEXT(dirs[2], "/opt/lmsb/bin/../share/lmsb/macros");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, 2) == 2);
    CHECK_TEXT(dirs[0], "/opt/lmsb/bin/macros");
    CHECK_TEXT(dirs[1], "/opt/lmsb/bin/../share/lmsb/macros");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, 1) == 1);
    CHECK_TEXT(dirs[0], "/opt/lmsb/bin/macros");
    CHECK(macro_dirs("/opt/lmsb/bin/lmsb", env, dirs, 0) == 0);

    /* The first directory with the file wins; later ones are searched. */
    fresh_dir(first, "first");
    snprintf(dirs[0], PATH_MAX, "%s", first);
    snprintf(dirs[1], PATH_MAX, "%s", second);
    snprintf(dirs[2], PATH_MAX, "%s", third);
    put_startup(third, "lmsb.cb", "lmsb::from_third");
    key = f9_of(&editor, dirs, 3, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_third") == 0);
    editor_free(&editor);
    put_startup(second, "lmsb.cb", "lmsb::from_second");
    key = f9_of(&editor, dirs, 3, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_second") == 0);
    editor_free(&editor);
    put_startup(first, "lmsb.cb", "lmsb::from_first");
    key = f9_of(&editor, dirs, 3, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_first") == 0);
    editor_free(&editor);

    /* The same through macro_dirs and a variable of the environment. */
    snprintf(env, sizeof env, "%s:%s", third, second);
    fresh_dir(program, "prog");
    snprintf(exe, sizeof exe, "%s/lmsb", program);
    CHECK(macro_dirs(exe, env, dirs, EDITOR_DIRS) == 4);
    key = f9_of(&editor, dirs, 4, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_third") == 0);
    editor_free(&editor);
    CHECK(unlink(strcat(strcpy(env, third), "/lmsb.cb")) == 0);
    snprintf(env, sizeof env, "%s:%s", third, second);
    CHECK(macro_dirs(exe, env, dirs, EDITOR_DIRS) == 4);
    key = f9_of(&editor, dirs, 4, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_second") == 0);
    editor_free(&editor);

    /* The directory macros of the program, and the directory of the shared
     * macros, are searched after the path. */
    CHECK(unlink(strcat(strcpy(env, second), "/lmsb.cb")) == 0);
    snprintf(env, sizeof env, "%s:%s", third, second);
    CHECK(macro_dirs(exe, env, dirs, EDITOR_DIRS) == 4);
    /* A file beside the program is not found; the one in the directory
     * macros beside it is. */
    put_startup(program, "lmsb.cb", "lmsb::beside_program");
    snprintf(shipped, sizeof shipped, "%s/macros", program);
    CHECK(mkdir(shipped, 0755) == 0);
    put_startup(shipped, "lmsb.cb", "lmsb::from_program");
    key = f9_of(&editor, dirs, 4, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_program") == 0);
    editor_free(&editor);
    put_startup(second, "lmsb.cb", "lmsb::from_second");
    key = f9_of(&editor, dirs, 4, 0);
    CHECK(key != NULL && strcmp(key, "lmsb::from_second") == 0);
    editor_free(&editor);
    CHECK(unlink(strcat(strcpy(env, second), "/lmsb.cb")) == 0);
    CHECK(unlink(strcat(strcpy(env, program), "/lmsb.cb")) == 0);
    CHECK(unlink(strcat(strcpy(env, shipped), "/lmsb.cb")) == 0);
    {
        char shared[PATH_MAX];

        snprintf(shared, sizeof shared, "%s/share", program);
        CHECK(mkdir(shared, 0755) == 0);
        strcat(shared, "/lmsb");
        CHECK(mkdir(shared, 0755) == 0);
        strcat(shared, "/macros");
        CHECK(mkdir(shared, 0755) == 0);
        snprintf(exe, sizeof exe, "%s/bin/lmsb", program);
        snprintf(env, sizeof env, "%s/bin", program);
        CHECK(mkdir(env, 0755) == 0);
        CHECK(macro_dirs(exe, third, dirs, EDITOR_DIRS) == 3);
        CHECK_TEXT(dirs[2], strcat(strcpy(env, program),
                                   "/bin/../share/lmsb/macros"));
        put_startup(shared, "lmsb.cb", "lmsb::from_shared");
        key = f9_of(&editor, dirs, 3, 0);
        CHECK(key != NULL && strcmp(key, "lmsb::from_shared") == 0);
        editor_free(&editor);
    }

    /* A module is found by its name in the path: NAME.cb, the first file
     * of the path wins, and its macros are called by the full name. */
    snprintf(dirs[0], PATH_MAX, "%s", first);
    snprintf(dirs[1], PATH_MAX, "%s", second);
    snprintf(dirs[2], PATH_MAX, "%s", third);
    snprintf(env, sizeof env, "%s/mod.cb", third);
    CHECK(put_file(env, "module mod { int f() { return 3; } int only3() "
                   "{ return 33; } }\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 3);
    memset(&result, 0, sizeof result);
    CHECK(macro_call(editor.engine, "mod::f", NULL, 0, &result, &error) == 0);
    CHECK(result.i == 3);
    editor_free(&editor);
    snprintf(env, sizeof env, "%s/mod.cb", second);
    CHECK(put_file(env, "module mod { int f() { return 2; } }\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 3);
    CHECK(macro_call(editor.engine, "mod::f", NULL, 0, &result, &error) == 0);
    CHECK(result.i == 2);
    CHECK(macro_call(editor.engine, "mod::only3", NULL, 0, &result, &error) !=
          0);
    editor_free(&editor);
    snprintf(env, sizeof env, "%s/mod.cb", first);
    CHECK(put_file(env, "module mod { int f() { return 1; } }\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 3);
    CHECK(macro_call(editor.engine, "mod::f", NULL, 0, &result, &error) == 0);
    CHECK(result.i == 1);
    macro_value_clear(&result);

    /* A module which includes another: found in the path as well. */
    snprintf(env, sizeof env, "%s/user.cb", third);
    CHECK(put_file(env, "#include \"mod\"\nmodule user { int g() "
                   "{ return mod::f() + 10; } }\n") == 0);
    CHECK(macro_call(editor.engine, "user::g", NULL, 0, &result, &error) == 0);
    CHECK(result.i == 11);
    macro_value_clear(&result);
    editor_free(&editor);

    /* A module which is in no directory. */
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 3);
    CHECK(macro_call(editor.engine, "nowhere::f", NULL, 0, &result, &error) !=
          0);
    CHECK(strstr(error.message, "module 'nowhere' is not loaded") != NULL);
    editor_free(&editor);
}


/* The macro file of the user is run after lmsb.cb: a file which works has its
 * _init run, no file leaves the start as it was, and a file with an error is
 * shown with its file, line and column while the editor still works. */
static void
test_user_macro(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    struct editor editor;
    char message[EDITOR_MESSAGE];
    char directory[600];
    char path[PATH_MAX];
    char user[PATH_MAX];

    fresh_dir(directory, "usermacro");
    snprintf(path, sizeof path, "%s/lmsb.cb", directory);
    snprintf(user, sizeof user, "%s/user.cb", directory);
    CHECK(put_file(path, "module lmsb {\n    void _init(void)\n    {\n"
                   "        assign_to_key(\"<F9>\", \"first\");\n    }\n}\n") ==
          0);
    snprintf(dirs[0], PATH_MAX, "%s", directory);

    /* A file which works: its _init ran, after the one of lmsb.cb. */
    CHECK(put_file(user, "module user {\n    void _init(void)\n    {\n"
                   "        assign_to_key(\"<F9>\", \"second\");\n"
                   "        assign_to_key(\"<F8>\", \"third\");\n    }\n}\n") ==
          0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    editor_set_user_macro(&editor, user);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor_user_startup(&editor, message, sizeof message) == 0);
    CHECK(message[0] == '\0');
    CHECK(strcmp(macro_key_command(editor.engine, "<F9>"), "second") == 0);
    CHECK(strcmp(macro_key_command(editor.engine, "<F8>"), "third") == 0);
    editor_free(&editor);

    /* No file: nothing is said and the start is as it was. */
    CHECK(unlink(user) == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    editor_set_user_macro(&editor, user);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor_user_startup(&editor, message, sizeof message) == 0);
    CHECK(message[0] == '\0');
    CHECK(strcmp(macro_key_command(editor.engine, "<F9>"), "first") == 0);
    editor_free(&editor);

    /* No path at all (no configuration): the same. */
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor_user_startup(&editor, message, sizeof message) == 0);
    editor_free(&editor);

    /* A file with an error: the file, the line and the column are shown (also
     * when the path is long) and the editor works. */
    CHECK(put_file(user, "module user {\n    void _init(void)\n    {\n"
                   "        assign_to_key(\"<F9>\", \"second\");\n"
                   "        no_such_primitive(1);\n    }\n}\n") == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor_set_dirs(&editor, dirs, 1);
    editor_set_user_macro(&editor, user);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor_user_startup(&editor, message, sizeof message) != 0);
    CHECK(strstr(message, "user.cb:5:9:") != NULL);
    CHECK(strcmp(editor.message, message) == 0);
    CHECK(editor.message_is_error != 0);
    type_text(&editor, "ok");
    CHECK(buffer_is(&editor, "ok"));
    editor_free(&editor);
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char template[256];

    snprintf(template, sizeof template, "%s/beditXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(template) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    snprintf(root, sizeof root, "%s", template);

    test_key_table();
    test_typing();
    test_overwrite();
    test_cursor_keys();
    test_pages();
    test_save_and_exit();
    test_edit_another();
    test_macro_error();
    test_read_string();
    test_hooks();
    test_builtin_keys();
    test_invalid_key();
    test_search_path();
    test_user_macro();

    remove_tree(root);
    if (failures != 0) {
        printf("test_editor: %d checks failed\n", failures);

        return 1;
    }
    printf("test_editor: all checks passed\n");

    return 0;
}
