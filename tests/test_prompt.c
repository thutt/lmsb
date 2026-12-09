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
 * Unit test of the prompt: the editing of a line (the cursor keys, Del,
 * Backspace, Ctrl-U, words, Enter and Esc, the keys which are ignored,
 * UTF-8, the limit of the length), the answers of one key, the history, the
 * completion of file names and of command names, the session which joins
 * them, the message line, and the widgets which show a line or a question
 * on the bottom row (their keys, the mouse and the menu of the choices).
 * The files for the completion are made in a directory which mkdtemp makes
 * inside TMPDIR, and it is removed at the end.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "complete.h"
#include "dircache.h"
#include "events.h"
#include "layer.h"
#include "prompt.h"
#include "unused.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Type the keys into a line which starts with "initial". */
static enum prompt_state
type(struct prompt_line *line, const char *initial, const char *keys)
{
    prompt_start(line, initial);

    return prompt_keys(line, keys);
}


static void
test_line(void)
{
    struct prompt_line line;

    CHECK(type(&line, "", "abc\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "abc");
    CHECK(line.length == 3);

    /* Enter at once gives an empty line. */
    CHECK(type(&line, "", "\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "");

    /* Backspace removes the last character, and stops at the start. */
    CHECK(type(&line, "", "abc\b\bx\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "ax");
    CHECK(type(&line, "", "\b\b\bq\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "q");
    CHECK(type(&line, "ab", "\b\b\b\b\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "");
    CHECK(line.length == 0);

    /* Esc gives up, whatever was typed; keys after it are not read. */
    CHECK(type(&line, "", "abc\033def\n") == PROMPT_CANCELLED);
    CHECK(type(&line, "", "\033") == PROMPT_CANCELLED);

    /* No end yet. */
    CHECK(type(&line, "", "abc") == PROMPT_EDITING);
    CHECK_TEXT(line.text, "abc");
    CHECK(type(&line, "", "") == PROMPT_EDITING);

    /* The text which the prompt starts with is edited. */
    CHECK(type(&line, "name.txt", "\b\b\bc\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "name.c");
    CHECK(type(&line, "keep", "\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "keep");

    /* Spaces and punctuation are text. */
    CHECK(type(&line, "", "a b/c.d-e_f\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "a b/c.d-e_f");

    /* A character of several bytes goes with one Backspace. */
    CHECK(type(&line, "", "a\xc3\xa9\xe2\x82\xac\b\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "a\xc3\xa9");
    CHECK(type(&line, "", "a\xc3\xa9\xe2\x82\xac\b\b\b\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "");
    CHECK(type(&line, "\xf0\x9f\x98\x80", "\b\n") == PROMPT_DONE);
    CHECK_TEXT(line.text, "");

    /* A key with a modifier, and a key which makes no text, is ignored. */
    CHECK(type(&line, "", "ab") == PROMPT_EDITING);
    CHECK(prompt_key(&line, "Alt-x", "x") == PROMPT_EDITING);
    CHECK(prompt_key(&line, "Ctrl-a", "\001") == PROMPT_EDITING);
    CHECK(prompt_key(&line, "Left", "") == PROMPT_EDITING);
    CHECK(prompt_key(&line, "F5", "") == PROMPT_EDITING);
    CHECK(prompt_key(&line, "Tab", "\t") == PROMPT_EDITING);
    CHECK_TEXT(line.text, "ab");
    CHECK(prompt_key(&line, "Keypad-Enter", "\r") == PROMPT_DONE);
    CHECK(prompt_key(&line, "Enter", "\r") == PROMPT_DONE);
    CHECK(prompt_key(&line, "Esc", "\033") == PROMPT_CANCELLED);
    CHECK_TEXT(line.text, "ab");
}


static void
test_limit(void)
{
    struct prompt_line line;
    char keys[PROMPT_MAX + 100];
    char initial[PROMPT_MAX + 100];
    size_t i;

    /* Too many characters are not added, the text stays a string. */
    for (i = 0; i < sizeof keys - 2; i++) {
        keys[i] = 'k';
    }
    keys[sizeof keys - 2] = '\n';
    keys[sizeof keys - 1] = '\0';
    CHECK(type(&line, "", keys) == PROMPT_DONE);
    CHECK(line.length == PROMPT_MAX - 1);
    CHECK(strlen(line.text) == PROMPT_MAX - 1);

    /* A multibyte character which does not fit is not cut. */
    CHECK(type(&line, "", "") == PROMPT_EDITING);
    for (i = 0; i < PROMPT_MAX - 2; i++) {
        CHECK(prompt_key(&line, "k", "k") == PROMPT_EDITING);
    }
    CHECK(prompt_key(&line, "\xc3\xa9", "\xc3\xa9") == PROMPT_EDITING);
    CHECK(line.length == PROMPT_MAX - 2);
    CHECK(prompt_key(&line, "k", "k") == PROMPT_EDITING);
    CHECK(line.length == PROMPT_MAX - 1);

    /* A start text which is too long is cut. */
    for (i = 0; i < sizeof initial - 1; i++) {
        initial[i] = 'i';
    }
    initial[sizeof initial - 1] = '\0';
    prompt_start(&line, initial);
    CHECK(line.length == PROMPT_MAX - 1);
    CHECK(strlen(line.text) == PROMPT_MAX - 1);
}


static void
test_choice(void)
{
    CHECK(prompt_choice("yn", "y", "y") == 'y');
    CHECK(prompt_choice("yn", "n", "n") == 'n');
    CHECK(prompt_choice("yn", "Y", "Y") == 'y');
    CHECK(prompt_choice("yn", "N", "N") == 'n');
    CHECK(prompt_choice("yn", "Esc", "\033") == 0);
    CHECK(prompt_choice("yn", "x", "x") == -1);
    CHECK(prompt_choice("yn", "Enter", "\r") == -1);
    CHECK(prompt_choice("yn", "space", " ") == -1);
    CHECK(prompt_choice("yn", "Left", "") == -1);
    CHECK(prompt_choice("yn", "Alt-y", "y") == -1);
    CHECK(prompt_choice("yn", "Ctrl-y", "y") == -1);
    CHECK(prompt_choice("yn", "yn", "yn") == -1);
    CHECK(prompt_choice("", "y", "y") == -1);
    CHECK(prompt_choice("w", "W", "W") == 'w');
}


/* A short name for the keys of a line. */
static enum prompt_state
press(struct prompt_line *line, const char *name)
{
    return prompt_key(line, name, "");
}


static void
test_edit_keys(void)
{
    struct prompt_line line;

    /* No text at all is an empty line, with the cursor at its start. */
    prompt_start(&line, NULL);
    CHECK_TEXT(line.text, "");
    CHECK(line.length == 0 && line.cursor == 0);

    /* The cursor starts at the end, and a character goes in at the cursor. */
    prompt_start(&line, "abcd");
    CHECK(line.cursor == 4);
    press(&line, "Left");
    press(&line, "Left");
    CHECK(line.cursor == 2);
    prompt_key(&line, "X", "X");
    CHECK_TEXT(line.text, "abXcd");
    CHECK(line.cursor == 3 && line.length == 5);
    prompt_key(&line, "space", " ");
    CHECK_TEXT(line.text, "abX cd");

    /* Home, End, Right. */
    press(&line, "Home");
    CHECK(line.cursor == 0);
    press(&line, "Left");
    CHECK(line.cursor == 0);
    press(&line, "Right");
    CHECK(line.cursor == 1);
    press(&line, "End");
    CHECK(line.cursor == line.length);
    press(&line, "Right");
    CHECK(line.cursor == line.length);
    press(&line, "Keypad-Home");
    CHECK(line.cursor == 0);
    press(&line, "Keypad-Right");
    CHECK(line.cursor == 1);
    press(&line, "Keypad-End");
    CHECK(line.cursor == 6);
    press(&line, "Keypad-Left");
    CHECK(line.cursor == 5);

    /* Del removes the character at the cursor, Backspace the one before. */
    prompt_start(&line, "abcd");
    press(&line, "Home");
    press(&line, "Del");
    CHECK_TEXT(line.text, "bcd");
    CHECK(line.cursor == 0 && line.length == 3);
    press(&line, "Backspace");
    CHECK_TEXT(line.text, "bcd");
    press(&line, "Right");
    press(&line, "Backspace");
    CHECK_TEXT(line.text, "cd");
    CHECK(line.cursor == 0);
    press(&line, "End");
    press(&line, "Del");
    CHECK_TEXT(line.text, "cd");
    press(&line, "Keypad-Del");
    press(&line, "Left");
    press(&line, "Keypad-Del");
    CHECK_TEXT(line.text, "c");
    press(&line, "Keypad-Backspace");
    CHECK_TEXT(line.text, "");
    CHECK(line.cursor == 0 && line.length == 0);

    /* Characters of several bytes are one step. */
    prompt_start(&line, "a\xc3\xa9\xe2\x82\xac" "z");
    press(&line, "Left");
    CHECK(line.cursor == 6);
    press(&line, "Left");
    CHECK(line.cursor == 3);
    press(&line, "Left");
    CHECK(line.cursor == 1);
    press(&line, "Right");
    CHECK(line.cursor == 3);
    press(&line, "Del");
    CHECK_TEXT(line.text, "a\xc3\xa9z");
    press(&line, "Backspace");
    CHECK_TEXT(line.text, "az");
    CHECK(line.cursor == 1);
    prompt_key(&line, "\xf0\x9f\x98\x80", "\xf0\x9f\x98\x80");
    CHECK_TEXT(line.text, "a\xf0\x9f\x98\x80z");
    CHECK(line.cursor == 5);

    /* Ctrl-U removes what is before the cursor. */
    prompt_start(&line, "hello world");
    press(&line, "Left");
    press(&line, "Left");
    prompt_key(&line, "Ctrl-u", "\025");
    CHECK_TEXT(line.text, "ld");
    CHECK(line.cursor == 0 && line.length == 2);
    prompt_key(&line, "Ctrl-u", "\025");
    CHECK_TEXT(line.text, "ld");
    press(&line, "End");
    prompt_key(&line, "Ctrl-U", "\025");
    CHECK_TEXT(line.text, "");

    /* Words. */
    prompt_start(&line, "one two_2  three/four");
    press(&line, "Home");
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 4);
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 11);
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 17);
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 21);
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 21);
    prompt_key(&line, "Ctrl-Left", "");
    CHECK(line.cursor == 17);
    prompt_key(&line, "Ctrl-Left", "");
    CHECK(line.cursor == 11);
    prompt_key(&line, "Ctrl-Left", "");
    CHECK(line.cursor == 4);
    prompt_key(&line, "Ctrl-Left", "");
    CHECK(line.cursor == 0);
    prompt_key(&line, "Ctrl-Left", "");
    CHECK(line.cursor == 0);
    prompt_key(&line, "Ctrl-Keypad-Right", "");
    CHECK(line.cursor == 4);
    prompt_key(&line, "Ctrl-Keypad-Left", "");
    CHECK(line.cursor == 0);
    prompt_start(&line, "caf\xc3\xa9 au lait");
    press(&line, "Home");
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 6);

    /* A byte 0x80 is part of a character, so it is part of a word. */
    prompt_start(&line, "\xc4\x80" "b c");
    press(&line, "Home");
    prompt_key(&line, "Ctrl-Right", "");
    CHECK(line.cursor == 4);
    prompt_key(&line, "Ctrl-Left", "");
    CHECK(line.cursor == 0);

    /* The text goes in at the cursor, and not past the limit. */
    prompt_start(&line, "ab");
    press(&line, "Home");
    prompt_keys(&line, "xy");
    CHECK_TEXT(line.text, "xyab");
    {
        char big[PROMPT_MAX];

        memset(big, 'k', sizeof big);
        big[PROMPT_MAX - 1] = '\0';
        prompt_start(&line, big);
        press(&line, "Home");
        prompt_key(&line, "z", "z");
        CHECK(line.length == PROMPT_MAX - 1 && line.text[0] == 'k');
        press(&line, "Del");
        prompt_key(&line, "z", "z");
        CHECK(line.text[0] == 'z' && line.length == PROMPT_MAX - 1);
        CHECK(line.cursor == 1);
    }

    /* The cursor is placed by a column: both columns of a wide character are
     * before it, and a combining mark has none. */
    prompt_start(&line, "a\xe4\xb8\x96" "e\xcc\x81z");
    prompt_line_place(&line, 2);
    CHECK(line.cursor == 1);
    prompt_line_place(&line, 3);
    CHECK(line.cursor == 4);
    prompt_line_place(&line, 4);
    CHECK(line.cursor == 7);
    prompt_start(&line, "a\xc3\xa9z");
    prompt_line_place(&line, 0);
    CHECK(line.cursor == 0);
    prompt_line_place(&line, 2);
    CHECK(line.cursor == 3);
    prompt_line_place(&line, 3);
    CHECK(line.cursor == 4);
    prompt_line_place(&line, 99);
    CHECK(line.cursor == 4);
    prompt_line_place(&line, -3);
    CHECK(line.cursor == 0);

    /* Enter and Esc do not change the cursor or the text. */
    prompt_start(&line, "ab");
    press(&line, "Left");
    CHECK(prompt_key(&line, "Enter", "\r") == PROMPT_DONE);
    CHECK(prompt_key(&line, "Esc", "\033") == PROMPT_CANCELLED);
    CHECK_TEXT(line.text, "ab");
    CHECK(line.cursor == 1);
}


static void
test_history(void)
{
    struct history history;
    char name[100];
    size_t i;

    history_init(&history, 3);
    CHECK(history_count(&history, "file") == 0);
    CHECK(history_entry(&history, "file", 0) == NULL);
    CHECK(history_kind_count(&history) == 0);
    CHECK(history_kind_name(&history, 0) == NULL);

    /* An empty line is not kept. */
    CHECK(history_add(&history, "file", "") == 0);
    CHECK(history_count(&history, "file") == 0);
    CHECK(history_kind_count(&history) == 0);

    CHECK(history_add(&history, "file", "a") == 0);
    CHECK(history_add(&history, "file", "b") == 0);
    CHECK(history_add(&history, "search", "x") == 0);
    CHECK(history_count(&history, "file") == 2);
    CHECK(history_count(&history, "search") == 1);
    CHECK(history_count(&history, "other") == 0);
    CHECK_TEXT(history_entry(&history, "file", 0), "a");
    CHECK_TEXT(history_entry(&history, "file", 1), "b");
    CHECK(history_entry(&history, "file", 2) == NULL);
    CHECK(history_entry(&history, "other", 0) == NULL);
    CHECK(history_kind_count(&history) == 2);
    CHECK_TEXT(history_kind_name(&history, 0), "file");
    CHECK_TEXT(history_kind_name(&history, 1), "search");
    CHECK(history_kind_name(&history, 2) == NULL);

    /* A line which is there goes to the end. */
    CHECK(history_add(&history, "file", "a") == 0);
    CHECK(history_count(&history, "file") == 2);
    CHECK_TEXT(history_entry(&history, "file", 0), "b");
    CHECK_TEXT(history_entry(&history, "file", 1), "a");
    CHECK(history_add(&history, "file", "a") == 0);
    CHECK(history_count(&history, "file") == 2);

    /* The oldest goes at the limit. */
    CHECK(history_add(&history, "file", "c") == 0);
    CHECK(history_add(&history, "file", "d") == 0);
    CHECK(history_count(&history, "file") == 3);
    CHECK_TEXT(history_entry(&history, "file", 0), "a");
    CHECK_TEXT(history_entry(&history, "file", 1), "c");
    CHECK_TEXT(history_entry(&history, "file", 2), "d");
    CHECK(history_add(&history, "file", "e") == 0);
    CHECK_TEXT(history_entry(&history, "file", 0), "c");
    CHECK_TEXT(history_entry(&history, "search", 0), "x");

    /* A line which is there goes to the end also at the limit. */
    CHECK(history_add(&history, "file", "c") == 0);
    CHECK_TEXT(history_entry(&history, "file", 0), "d");
    CHECK_TEXT(history_entry(&history, "file", 2), "c");

    /* A name which is too long is cut, and is the same list. */
    memset(name, 'n', sizeof name);
    name[sizeof name - 1] = '\0';
    CHECK(history_add(&history, name, "q") == 0);
    CHECK(strlen(history_kind_name(&history, 2)) == HISTORY_NAME - 1);
    CHECK(history_count(&history, name) == 1);
    CHECK(history_add(&history, name, "r") == 0);
    CHECK(history_count(&history, name) == 2);
    history_free(&history);

    /* Too many kinds. */
    history_init(&history, 5);
    for (i = 0; i < HISTORY_KINDS; i++) {
        char kind[16];

        snprintf(kind, sizeof kind, "kind%zu", i);
        CHECK(history_add(&history, kind, "x") == 0);
    }
    CHECK(history_add(&history, "one more", "x") != 0);
    CHECK(history_add(&history, "kind3", "y") == 0);
    CHECK(history_count(&history, "kind3") == 2);
    CHECK(history_kind_count(&history) == HISTORY_KINDS);
    history_free(&history);

    /* A limit of zero keeps one line. */
    history_init(&history, 0);
    history_add(&history, "k", "1");
    history_add(&history, "k", "2");
    CHECK(history_count(&history, "k") == 1);
    CHECK_TEXT(history_entry(&history, "k", 0), "2");
    history_free(&history);
}


static char root[PATH_MAX];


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
make_directory(const char *name)
{
    char path[PATH_MAX * 2];

    snprintf(path, sizeof path, "%s/%s", root, name);
    CHECK(mkdir(path, 0700) == 0);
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


static void
make_tree(void)
{
    make_file("alpha.txt");
    make_file("alpha.c");
    make_file("beta");
    make_file(".hidden");
    make_file("caf\xc3\xa9.txt");
    make_file("caf\xc3\xa8.txt");
    make_directory("dir1");
    make_directory("dir2");
    make_file("dir1/inner.txt");
    make_file("dir1/inner.c");
    make_directory("empty");
}


/* The completion of "root/" followed by the text. */
static void
files(const char *text, struct completion *completion)
{
    char path[PATH_MAX * 2];

    snprintf(path, sizeof path, "%s/%s", root, text);
    CHECK(completion_files(path, completion) == 0);
}


static void
check_item(const struct completion *completion, size_t index, const char *name,
           const char *suffix)
{
    char expected[PATH_MAX * 2];

    snprintf(expected, sizeof expected, "%s/%s%s", root, name, suffix);
    CHECK(index < completion->count);
    if (index < completion->count) {
        CHECK_TEXT(completion->items[index], expected);
    }
}


static void
test_completion_files(void)
{
    struct completion c;
    char path[PATH_MAX * 2];
    char saved[PATH_MAX];

    files("al", &c);
    CHECK(c.count == 2);
    check_item(&c, 0, "alpha.c", "");
    check_item(&c, 1, "alpha.txt", "");
    snprintf(path, sizeof path, "%s/alpha.", root);
    CHECK(completion_common(&c) == strlen(path));
    completion_free(&c);
    CHECK(c.count == 0 && c.items == NULL);

    /* A single file, a directory with a slash. */
    files("be", &c);
    CHECK(c.count == 1);
    check_item(&c, 0, "beta", "");
    snprintf(path, sizeof path, "%s/beta", root);
    CHECK(completion_common(&c) == strlen(path));
    completion_free(&c);
    files("di", &c);
    CHECK(c.count == 2);
    check_item(&c, 0, "dir1", "/");
    check_item(&c, 1, "dir2", "/");
    snprintf(path, sizeof path, "%s/dir", root);
    CHECK(completion_common(&c) == strlen(path));
    completion_free(&c);
    files("dir1", &c);
    CHECK(c.count == 1);
    check_item(&c, 0, "dir1", "/");
    completion_free(&c);

    /* Everything in the directory, but not the names with a dot first. */
    files("", &c);
    CHECK(c.count == 8);
    check_item(&c, 0, "alpha.c", "");
    check_item(&c, 3, "caf\xc3\xa8.txt", "");
    check_item(&c, 4, "caf\xc3\xa9.txt", "");
    check_item(&c, 5, "dir1", "/");
    check_item(&c, 7, "empty", "/");
    completion_free(&c);
    files(".", &c);
    CHECK(c.count == 2);
    check_item(&c, 0, "../", "");
    check_item(&c, 1, ".hidden", "");
    completion_free(&c);

    /* A directory below. */
    files("dir1/", &c);
    CHECK(c.count == 2);
    check_item(&c, 0, "dir1/inner.c", "");
    check_item(&c, 1, "dir1/inner.txt", "");
    completion_free(&c);
    files("dir1/inner.t", &c);
    CHECK(c.count == 1);
    completion_free(&c);
    files("empty/", &c);
    CHECK(c.count == 0);
    completion_free(&c);
    files("nothing/", &c);
    CHECK(c.count == 0);
    completion_free(&c);
    files("zzz", &c);
    CHECK(c.count == 0);
    CHECK(completion_common(&c) == 0);
    completion_free(&c);

    /* A common part is cut at the start of a character. */
    files("caf", &c);
    CHECK(c.count == 2);
    snprintf(path, sizeof path, "%s/caf", root);
    CHECK(completion_common(&c) == strlen(path));
    completion_free(&c);
    files("caf\xc3\xa9", &c);
    CHECK(c.count == 1);
    completion_free(&c);

    /* The home directory, with ~/. */
    {
        const char *home = getenv("HOME");
        char old[PATH_MAX];

        snprintf(old, sizeof old, "%s", home != NULL ? home : "");
        setenv("HOME", root, 1);
        CHECK(completion_files("~/al", &c) == 0);
        CHECK(c.count == 2);
        CHECK_TEXT(c.items[0], "~/alpha.c");
        completion_free(&c);
        CHECK(completion_files("~/dir1/in", &c) == 0);
        CHECK(c.count == 2);
        CHECK_TEXT(c.items[1], "~/dir1/inner.txt");
        completion_free(&c);
        if (home != NULL) {
            setenv("HOME", old, 1);
        } else {
            unsetenv("HOME");
        }
    }

    /* A name with no directory is looked for in the working directory. */
    CHECK(getcwd(saved, sizeof saved) != NULL);
    CHECK(chdir(root) == 0);
    CHECK(completion_files("al", &c) == 0);
    CHECK(c.count == 2);
    CHECK_TEXT(c.items[0], "alpha.c");
    completion_free(&c);
    CHECK(completion_files("", &c) == 0);
    CHECK(c.count == 8);
    completion_free(&c);
    CHECK(chdir(saved) == 0);
}


static void
test_completion_names(void)
{
    static char n1[] = "edit_file";
    static char n2[] = "exit";
    static char n3[] = "edit_buffer";
    static char n4[] = "write_buffer";
    static char n5[] = "exit";
    static char n6[] = "Edit_x";
    char *names[] = { n1, n2, n3, n4, n5, n6 };
    struct completion c;
    char text[16];

    CHECK(completion_names("e", names, 6, &c) == 0);
    CHECK(c.count == 3);
    CHECK_TEXT(c.items[0], "edit_buffer");
    CHECK_TEXT(c.items[1], "edit_file");
    CHECK_TEXT(c.items[2], "exit");
    CHECK(completion_common(&c) == 1);
    completion_free(&c);

    CHECK(completion_names("ed", names, 6, &c) == 0);
    CHECK(c.count == 2);
    CHECK(completion_common(&c) == strlen("edit_"));
    completion_free(&c);

    CHECK(completion_names("", names, 6, &c) == 0);
    CHECK(c.count == 5);
    CHECK_TEXT(c.items[0], "Edit_x");
    completion_free(&c);

    /* Case matters. */
    CHECK(completion_names("Ed", names, 6, &c) == 0);
    CHECK(c.count == 1);
    completion_free(&c);
    CHECK(completion_names("q", names, 6, &c) == 0);
    CHECK(c.count == 0 && c.items == NULL);
    completion_free(&c);
    CHECK(completion_names("e", names, 0, &c) == 0);
    CHECK(c.count == 0);
    completion_free(&c);

    /* A name which is the text itself is the only choice of a full name. */
    snprintf(text, sizeof text, "exit");
    CHECK(completion_names(text, names, 6, &c) == 0);
    CHECK(c.count == 1);
    CHECK(completion_common(&c) == 4);
    completion_free(&c);
}


static enum prompt_state
session_run(struct prompt_session *session, const char *initial,
            struct history *history, const char *keys)
{
    prompt_session_start(session, initial, history, "kind",
                         PROMPT_COMPLETE_NONE, NULL, 0);

    return prompt_session_keys(session, keys);
}


static void
test_session_history(void)
{
    struct history history;
    struct prompt_session session;

    history_init(&history, 10);

    /* An accepted line is kept, a line which was given up is not. */
    CHECK(session_run(&session, "", &history, "one\n") == PROMPT_DONE);
    CHECK(history_count(&history, "kind") == 1);
    CHECK(session_run(&session, "", &history, "two\033") ==
          PROMPT_CANCELLED);
    CHECK(history_count(&history, "kind") == 1);
    CHECK(session_run(&session, "", &history, "\n") == PROMPT_DONE);
    CHECK(history_count(&history, "kind") == 1);
    CHECK(session_run(&session, "", &history, "two\n") == PROMPT_DONE);
    CHECK(session_run(&session, "", &history, "three\n") == PROMPT_DONE);
    CHECK(history_count(&history, "kind") == 3);
    prompt_session_free(&session);

    /* Up goes back, Down forward, and Down at the end gives back the text. */
    prompt_session_start(&session, "", &history, "kind",
                         PROMPT_COMPLETE_NONE, NULL, 0);
    prompt_session_keys(&session, "typed");
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "three");
    CHECK(session.line.cursor == 5);
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "two");
    prompt_session_key(&session, "Keypad-Up", "");
    CHECK_TEXT(session.line.text, "one");
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "one");
    prompt_session_key(&session, "Down", "");
    CHECK_TEXT(session.line.text, "two");
    prompt_session_key(&session, "Keypad-Down", "");
    CHECK_TEXT(session.line.text, "three");
    prompt_session_key(&session, "Down", "");
    CHECK_TEXT(session.line.text, "typed");
    prompt_session_key(&session, "Down", "");
    CHECK_TEXT(session.line.text, "typed");

    /* An edit ends the walk: Up starts again with the edited text kept. */
    prompt_session_key(&session, "Up", "");
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "two");
    prompt_session_keys(&session, "!");
    CHECK_TEXT(session.line.text, "two!");
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "three");
    prompt_session_key(&session, "Down", "");
    CHECK_TEXT(session.line.text, "two!");

    /* The cursor keys do not end the walk. */
    prompt_session_key(&session, "Up", "");
    prompt_session_key(&session, "Home", "");
    prompt_session_key(&session, "Right", "");
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "two");
    CHECK(session.line.cursor == 3);

    /* A recalled line which is accepted goes to the end of the history. */
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    CHECK_TEXT(history_entry(&history, "kind", 2), "two");
    CHECK_TEXT(history_entry(&history, "kind", 1), "three");
    prompt_session_free(&session);

    /* Other kinds have their own lines. */
    prompt_session_start(&session, "", &history, "search",
                         PROMPT_COMPLETE_NONE, NULL, 0);
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "");
    prompt_session_keys(&session, "pattern\n");
    CHECK(history_count(&history, "search") == 1);
    CHECK(history_count(&history, "kind") == 3);
    prompt_session_free(&session);

    /* No history: Up and Down do nothing. */
    prompt_session_start(&session, "abc", NULL, "kind",
                         PROMPT_COMPLETE_NONE, NULL, 0);
    prompt_session_key(&session, "Up", "");
    prompt_session_key(&session, "Down", "");
    CHECK_TEXT(session.line.text, "abc");
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    prompt_session_free(&session);

    /* An empty history for the kind. */
    prompt_session_start(&session, "abc", &history, "none yet",
                         PROMPT_COMPLETE_NONE, NULL, 0);
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "abc");
    prompt_session_key(&session, "Down", "");
    CHECK_TEXT(session.line.text, "abc");
    prompt_session_free(&session);
    history_free(&history);
}


static void
test_session_files(void)
{
    struct prompt_session session;
    char full[PROMPT_MAX];

    /* One file is completed. */
    prompt_session_start(&session, "be", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    CHECK(prompt_session_keys(&session, "\t") == PROMPT_EDITING);
    CHECK_TEXT(session.line.text, "beta");
    CHECK(session.line.cursor == 4);
    CHECK(session.want_menu == 0 && session.tabbed == 0);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "beta");
    CHECK(session.want_menu == 0);
    prompt_session_free(&session);

    /* Several are completed as far as they agree; a second Tab asks for the
     * menu. */
    prompt_session_start(&session, "al", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "alpha.");
    CHECK(session.want_menu == 0 && session.tabbed == 1);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1);
    CHECK(session.choices.count == 2);
    CHECK_TEXT(session.line.text, "alpha.");
    CHECK_TEXT(session.choices.items[0], "alpha.c");
    CHECK_TEXT(session.choices.items[1], "alpha.txt");

    /* The choice is put in. */
    prompt_session_choose(&session, session.choices.items[1]);
    CHECK_TEXT(session.line.text, "alpha.txt");
    CHECK(session.line.cursor == 9);
    CHECK(session.tabbed == 0);
    prompt_session_free(&session);

    /* After another key a Tab which can add nothing shows the menu at once. */
    prompt_session_start(&session, "al", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_keys(&session, "\t");
    prompt_session_key(&session, "Left", "");
    prompt_session_key(&session, "Right", "");
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1);
    prompt_session_free(&session);

    /* A directory is completed with its slash, and the next Tab goes in. */
    prompt_session_start(&session, "di", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "dir");
    CHECK(session.want_menu == 0);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 2);
    prompt_session_keys(&session, "1");
    CHECK(session.want_menu == 0 && session.choices.count == 0);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "dir1/");
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "dir1/inner.");
    prompt_session_free(&session);

    /* Nothing to complete: the line stays. */
    prompt_session_start(&session, "zzz", NULL, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    prompt_session_keys(&session, "\t\t");
    CHECK_TEXT(session.line.text, "zzz");
    CHECK(session.want_menu == 0 && session.tabbed == 0);
    prompt_session_free(&session);

    /* The text after the cursor stays. */
    prompt_session_start(&session, "beXX", NULL, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    prompt_session_key(&session, "Left", "");
    prompt_session_key(&session, "Left", "");
    prompt_session_key(&session, "Tab", "\t");
    CHECK_TEXT(session.line.text, "betaXX");
    CHECK(session.line.cursor == 4);
    prompt_session_free(&session);

    /* No completion: Tab does nothing. */
    prompt_session_start(&session, "be", NULL, "file", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "be");
    prompt_session_free(&session);

    /* A line which is full does not take a longer text; one which has room
     * does. */
    memset(full, 'y', sizeof full);
    full[0] = 'b';
    full[1] = 'e';
    full[PROMPT_MAX - 2] = '\0';
    prompt_session_start(&session, full, NULL, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    prompt_line_place(&session.line, 2);
    prompt_session_key(&session, "Tab", "\t");
    CHECK(strncmp(session.line.text, "beyy", 4) == 0);
    CHECK(session.line.length == PROMPT_MAX - 2);
    prompt_session_free(&session);
    full[PROMPT_MAX - 3] = '\0';
    prompt_session_start(&session, full, NULL, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    prompt_line_place(&session.line, 2);
    prompt_session_key(&session, "Tab", "\t");
    CHECK(strncmp(session.line.text, "betayy", 6) == 0);
    CHECK(session.line.length == PROMPT_MAX - 1);
    CHECK(session.line.cursor == 4);
    prompt_session_free(&session);
}


static void
test_session_names(void)
{
    static char n1[] = "edit_file";
    static char n2[] = "edit_buffer";
    static char n3[] = "exit";
    char *names[] = { n1, n2, n3 };
    struct prompt_session session;

    prompt_session_start(&session, "ed", NULL, "command",
                         PROMPT_COMPLETE_NAMES, names, 3);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "edit_");
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 2);
    CHECK_TEXT(session.choices.items[0], "edit_buffer");
    prompt_session_choose(&session, session.choices.items[0]);
    CHECK_TEXT(session.line.text, "edit_buffer");
    prompt_session_free(&session);

    /* One name is completed whole. */
    prompt_session_start(&session, "ex", NULL, "command",
                         PROMPT_COMPLETE_NAMES, names, 3);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "exit");
    prompt_session_free(&session);

    /* Only the first word is a name. */
    prompt_session_start(&session, "edit_file ex", NULL, "command",
                         PROMPT_COMPLETE_NAMES, names, 3);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "edit_file ex");
    prompt_session_free(&session);

    /* An unknown name stays. */
    prompt_session_start(&session, "zz", NULL, "command",
                         PROMPT_COMPLETE_NAMES, names, 3);
    prompt_session_keys(&session, "\t\t");
    CHECK_TEXT(session.line.text, "zz");
    CHECK(session.want_menu == 0);
    prompt_session_free(&session);

    /* An empty line offers every name. */
    prompt_session_start(&session, "", NULL, "command",
                         PROMPT_COMPLETE_NAMES, names, 3);
    prompt_session_keys(&session, "\t\t");
    CHECK(session.want_menu == 1 && session.choices.count == 3);
    prompt_session_free(&session);
}


static void
test_message_line(void)
{
    struct message_line line;
    struct screen *screen = screen_new(20, 3);
    char row[40];
    const struct cell *cell;

    memset(&line, 0, sizeof line);
    CHECK(message_line_key(&line) == 0);
    message_line_draw(&line, screen, 1, ROLE_STATUS);
    screen_row_text(screen, 1, 0, 20, row, sizeof row);
    CHECK_TEXT(row, "                    ");
    cell = screen_cell(screen, 5, 1);
    CHECK(cell->role == ROLE_STATUS);

    message_line_set(&line, 0, "Wrote 12 bytes.");
    message_line_draw(&line, screen, 1, ROLE_STATUS);
    screen_row_text(screen, 1, 0, 20, row, sizeof row);
    CHECK_TEXT(row, "  Wrote 12 bytes.   ");
    cell = screen_cell(screen, 2, 1);
    CHECK(cell->role == ROLE_STATUS);

    /* The message stays until the next key. */
    message_line_draw(&line, screen, 1, ROLE_STATUS);
    CHECK_TEXT(line.text, "Wrote 12 bytes.");
    CHECK(message_line_key(&line) == 1);
    CHECK_TEXT(line.text, "");
    CHECK(message_line_key(&line) == 0);
    message_line_draw(&line, screen, 1, ROLE_STATUS);
    screen_row_text(screen, 1, 0, 20, row, sizeof row);
    CHECK_TEXT(row, "                    ");

    /* An error is marked. */
    message_line_set(&line, 1, "No such file");
    CHECK(line.is_error == 1);
    message_line_draw(&line, screen, 1, ROLE_STATUS);
    screen_row_text(screen, 1, 0, 20, row, sizeof row);
    CHECK_TEXT(row, "! No such file      ");
    cell = screen_cell(screen, 0, 1);
    /* The error mark has the foreground of the role error on the
     * background of the row. */
    CHECK(colors_active()->role_fg[cell->role] ==
          colors_active()->role_fg[ROLE_ERROR] &&
          colors_active()->role_bg[cell->role] ==
          colors_active()->role_bg[ROLE_STATUS]);
    cell = screen_cell(screen, 4, 1);
    CHECK(colors_active()->role_fg[cell->role] ==
          colors_active()->role_fg[ROLE_ERROR]);
    CHECK(message_line_key(&line) == 1);
    CHECK(line.is_error == 0);

    /* A message which is too long is cut by the screen, and a long text
     * is cut at the size of the line. */
    {
        char big[PROMPT_MESSAGE * 2];

        memset(big, 'm', sizeof big);
        big[sizeof big - 1] = '\0';
        message_line_set(&line, 0, big);
        CHECK(strlen(line.text) == PROMPT_MESSAGE - 1);
        message_line_draw(&line, screen, 2, ROLE_STATUS);
        screen_row_text(screen, 2, 0, 20, row, sizeof row);
        CHECK_TEXT(row, "  mmmmmmmmmmmmmmmmmm");
    }
    screen_free(screen);
}


/* The widgets. */

struct widget_fixture {
    struct screen *screen;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
};


static void
widget_setup(struct widget_fixture *fx)
{
    fx->screen = screen_new(SCREEN_COLUMNS, SCREEN_ROWS);
    layer_stack_init(&fx->stack);
    script_host(&fx->host, &fx->stack, &fx->script);
    script_reset(&fx->script);
}


static void
widget_row(struct widget_fixture *fx, int row, char *out, size_t size)
{
    screen_fill(fx->screen, 0, 0, SCREEN_COLUMNS, SCREEN_ROWS, '.', ROLE_TEXT);
    layer_stack_compose(&fx->stack, fx->screen);
    screen_row_text(fx->screen, row, 0, SCREEN_COLUMNS, out, size);
}


static void
test_widget_line(void)
{
    struct widget_fixture fx;
    struct prompt_session session;
    struct prompt_widget *widget;
    struct layer *layer;
    char row[100];
    const struct cell *cell;

    widget_setup(&fx);
    prompt_session_start(&session, "ab", NULL, "k", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    widget = prompt_widget_line(&session, "Edit file: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    CHECK(widget != NULL);
    layer = prompt_widget_layer(widget);
    CHECK(layer->y == SCREEN_ROWS - 1 && layer->x == 0);
    CHECK(layer->surface->columns == SCREEN_COLUMNS);
    CHECK(layer->surface->rows == 1);
    CHECK(prompt_widget_state(widget) == PROMPT_EDITING);

    /* The text is drawn after the question, the cursor is a cell with the
     * colours turned. */
    layer_stack_push(&fx.stack, layer);
    widget_row(&fx, SCREEN_ROWS - 1, row, sizeof row);
    CHECK(strncmp(row, " Edit file: ab ", 15) == 0);
    cell = screen_cell(layer->surface, 14, 0);
    CHECK(cell->role == colors_reverse_role(LAYER_PROMPT));
    cell = screen_cell(layer->surface, 12, 0);
    CHECK(cell->role == LAYER_PROMPT);
    widget_row(&fx, SCREEN_ROWS - 2, row, sizeof row);
    CHECK(row[0] == '.' && row[79] == '.');
    layer_stack_remove(&fx.stack, layer);

    /* Typing through the host. */
    script_type(&fx.script, "cd");
    script_key(&fx.script, "Left", "", 0);
    script_key(&fx.script, "Left", "", 0);
    script_key(&fx.script, "Del", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(layer_host_run(&fx.host, layer) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "abd");
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* Esc gives up. */
    script_reset(&fx.script);
    prompt_session_start(&session, "ab", NULL, "k", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    widget = prompt_widget_line(&session, "Q: ", SCREEN_COLUMNS, SCREEN_ROWS);
    script_type(&fx.script, "x");
    script_key(&fx.script, "Esc", "\033", 0);
    script_key(&fx.script, "y", "y", 0);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_CANCELLED);
    CHECK(fx.script.next == 2);
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* The window closes. */
    script_reset(&fx.script);
    prompt_session_start(&session, "", NULL, "k", PROMPT_COMPLETE_NONE, NULL,
                         0);
    widget = prompt_widget_line(&session, "Q: ", SCREEN_COLUMNS, SCREEN_ROWS);
    script_close(&fx.script);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_CANCELLED);
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* The events end: the widget is not done. */
    script_reset(&fx.script);
    prompt_session_start(&session, "", NULL, "k", PROMPT_COMPLETE_NONE, NULL,
                         0);
    widget = prompt_widget_line(&session, "Q: ", SCREEN_COLUMNS, SCREEN_ROWS);
    script_type(&fx.script, "abc");
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_EDITING);
    CHECK_TEXT(session.line.text, "abc");
    prompt_widget_free(widget);
    prompt_session_free(&session);
    screen_free(fx.screen);
}


static void
test_widget_scroll_and_mouse(void)
{
    struct widget_fixture fx;
    struct prompt_session session;
    struct prompt_widget *widget;
    struct layer *layer;
    struct history history;
    char row[100];
    char text[200];
    int i;

    widget_setup(&fx);

    /* A line which is longer than the row: the end is shown. */
    for (i = 0; i < 100; i++) {
        text[i] = "0123456789"[i % 10];
    }
    text[100] = '\0';
    prompt_session_start(&session, text, NULL, "k", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    widget = prompt_widget_line(&session, "Name: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    layer = prompt_widget_layer(widget);
    layer_stack_push(&fx.stack, layer);
    widget_row(&fx, SCREEN_ROWS - 1, row, sizeof row);
    CHECK(strncmp(row, " Name: ", 7) == 0);
    CHECK(row[76] == '8' && row[77] == '9');
    CHECK(row[78] == ' ' && row[79] == ' ');
    CHECK(row[7] == '9' && row[8] == '0');

    /* Home shows the start. */
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_KEY;
        snprintf(event.name, sizeof event.name, "Home");
        layer_stack_event(&fx.stack, &event);
    }
    widget_row(&fx, SCREEN_ROWS - 1, row, sizeof row);
    CHECK(strncmp(row, " Name: 0123456789", 17) == 0);

    /* A click puts the cursor before the character. */
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_MOUSE;
        event.action = LAYER_PRESS;
        event.button = 1;
        event.column = 7 + 5;
        event.row = SCREEN_ROWS - 1;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 5);
        event.column = 3;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 5);
        event.column = 7;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 0);
        event.column = 7 + 5;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 5);
        event.column = 7 + 70;
        event.row = 3;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 5);
        event.row = SCREEN_ROWS - 1;
        event.button = 3;
        event.column = 7 + 8;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 5);
        event.button = 1;
        event.action = LAYER_RELEASE;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 5);
        event.action = LAYER_PRESS;
        event.column = 7 + 500;
        layer_stack_event(&fx.stack, &event);
        CHECK(session.line.cursor == 100);
    }
    layer_stack_remove(&fx.stack, layer);
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* The wheel walks the history. */
    history_init(&history, 10);
    history_add(&history, "k", "first");
    history_add(&history, "k", "second");
    prompt_session_start(&session, "", &history, "k", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    widget = prompt_widget_line(&session, "Q: ", SCREEN_COLUMNS, SCREEN_ROWS);
    layer = prompt_widget_layer(widget);
    layer_stack_push(&fx.stack, layer);
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_MOUSE;
        event.action = LAYER_PRESS;
        event.button = 4;
        layer_stack_event(&fx.stack, &event);
        CHECK_TEXT(session.line.text, "second");
        layer_stack_event(&fx.stack, &event);
        CHECK_TEXT(session.line.text, "first");
        event.button = 5;
        layer_stack_event(&fx.stack, &event);
        CHECK_TEXT(session.line.text, "second");
        event.action = LAYER_RELEASE;
        layer_stack_event(&fx.stack, &event);
        CHECK_TEXT(session.line.text, "second");
    }
    layer_stack_remove(&fx.stack, layer);
    prompt_widget_free(widget);
    prompt_session_free(&session);
    history_free(&history);
    screen_free(fx.screen);
}


static void
test_widget_menu(void)
{
    struct widget_fixture fx;
    struct prompt_session session;
    struct prompt_widget *widget;
    char row[100];

    widget_setup(&fx);

    /* Tab, Tab: the menu of the choices over the row; Down and Enter choose
     * the second one. */
    prompt_session_start(&session, "al", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    widget = prompt_widget_line(&session, "File: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "alpha.txt");
    CHECK(fx.stack.count == 0);
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* The menu is above the row, and Esc leaves the line as it is. */
    script_reset(&fx.script);
    prompt_session_start(&session, "al", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    widget = prompt_widget_line(&session, "File: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    layer_stack_push(&fx.stack, prompt_widget_layer(widget));
    {
        struct layer_event event;
        struct layer *top;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_KEY;
        snprintf(event.name, sizeof event.name, "Tab");
        snprintf(event.text, sizeof event.text, "\t");
        layer_stack_event(&fx.stack, &event);
        CHECK(fx.stack.count == 1);
        layer_stack_event(&fx.stack, &event);
        CHECK(fx.stack.count == 2);
        top = layer_stack_top(&fx.stack);
        CHECK(top->y + top->surface->rows == SCREEN_ROWS - 1);
        CHECK(top->surface->rows == 4);
        CHECK(top->x == 7);
        widget_row(&fx, top->y + 1, row, sizeof row);
        CHECK(strstr(row, "alpha.c") != NULL);
        widget_row(&fx, top->y + 2, row, sizeof row);
        CHECK(strstr(row, "alpha.txt") != NULL);
        snprintf(event.name, sizeof event.name, "Esc");
        snprintf(event.text, sizeof event.text, "\033");
        layer_stack_event(&fx.stack, &event);
        CHECK(fx.stack.count == 1);
        CHECK(prompt_widget_state(widget) == PROMPT_EDITING);
        CHECK_TEXT(session.line.text, "alpha.");

        /* Tab opens the menu again, and a click on an entry chooses it. */
        snprintf(event.name, sizeof event.name, "Tab");
        snprintf(event.text, sizeof event.text, "\t");
        layer_stack_event(&fx.stack, &event);
        CHECK(fx.stack.count == 2);
        top = layer_stack_top(&fx.stack);
        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_MOUSE;
        event.action = LAYER_PRESS;
        event.button = 1;
        event.column = top->x + 3;
        event.row = top->y + 1;
        layer_stack_event(&fx.stack, &event);
        CHECK(fx.stack.count == 1);
        CHECK_TEXT(session.line.text, "alpha.c");
    }
    layer_stack_remove(&fx.stack, prompt_widget_layer(widget));
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* The menu is not opened when the layer is on no stack. */
    prompt_session_start(&session, "al", NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    widget = prompt_widget_line(&session, "File: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    {
        struct layer_event event;
        struct layer *layer = prompt_widget_layer(widget);

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_KEY;
        snprintf(event.name, sizeof event.name, "Tab");
        snprintf(event.text, sizeof event.text, "\t");
        layer->ops->key(layer, &event);
        layer->ops->key(layer, &event);
        CHECK(fx.stack.count == 0);
        CHECK(session.want_menu == 1);
    }
    prompt_widget_free(widget);
    prompt_session_free(&session);
    screen_free(fx.screen);
}


static void
test_widget_choice(void)
{
    struct widget_fixture fx;
    struct prompt_widget *widget;
    char row[100];

    widget_setup(&fx);
    widget = prompt_widget_choice("Write changes? (y/n/Esc)", "yn",
                                  SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(widget != NULL);
    layer_stack_push(&fx.stack, prompt_widget_layer(widget));
    widget_row(&fx, SCREEN_ROWS - 1, row, sizeof row);
    CHECK(strncmp(row, " Write changes? (y/n/Esc)  ", 26) == 0);
    layer_stack_remove(&fx.stack, prompt_widget_layer(widget));

    /* Other keys are ignored until a choice. */
    script_key(&fx.script, "x", "x", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Alt-y", "y", MOD_ALT);
    script_key(&fx.script, "N", "N", 0);
    script_key(&fx.script, "y", "y", 0);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_DONE);
    CHECK(prompt_widget_answer(widget) == 'n');
    CHECK(fx.script.next == 4);
    prompt_widget_free(widget);

    /* Esc answers with zero. */
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    widget = prompt_widget_choice("Q?", "yn", SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_CANCELLED);
    CHECK(prompt_widget_answer(widget) == 0);
    prompt_widget_free(widget);

    /* The window closes. */
    script_reset(&fx.script);
    script_close(&fx.script);
    widget = prompt_widget_choice("Q?", "yn", SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_CANCELLED);
    CHECK(prompt_widget_answer(widget) == 0);
    prompt_widget_free(widget);

    /* The mouse does nothing to a question. */
    script_reset(&fx.script);
    script_click(&fx.script, 5, SCREEN_ROWS - 1);
    script_key(&fx.script, "y", "y", 0);
    widget = prompt_widget_choice("Q?", "yn", SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_answer(widget) == 'y');
    prompt_widget_free(widget);
    screen_free(fx.screen);
}


static int asked_count;

static void
note_want(void *context, const char *directory)
{
    LMSB_UNUSED(directory);
    LMSB_UNUSED(context);
    asked_count++;
}


/* The completion of a name of another computer: the first Tab asks for the
 * directory and completes nothing, dircache_take_ready tells when the
 * directory has been given, and the key which the editor then sends
 * completes the name. */
static void
test_completion_remote(void)
{
    struct prompt_session session;
    char message[256];
    static const char listing[] =
        "d\t755\tu\t4096\t1700000000.0\t\td\t.\n"
        "f\t644\tu\t6\t1700000001.0\t\tf\talpha.txt\n"
        "f\t644\tu\t6\t1700000001.0\t\tf\tbeta.txt\n";

    dircache_forget_all();
    asked_count = 0;
    complete_set_remote(dircache_complete, NULL);
    dircache_set_want(note_want, NULL);
    prompt_session_start(&session, "/ssh:h:/d/al", NULL, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "/ssh:h:/d/al");
    CHECK(asked_count == 1);
    CHECK(dircache_take_ready() == 0);
    CHECK(dircache_put("/ssh:h:/d", listing, message, sizeof message) == 0);
    CHECK(dircache_take_ready() != 0);
    CHECK(dircache_take_ready() == 0);
    prompt_session_key(&session, "Complete-Again", "");
    CHECK_TEXT(session.line.text, "/ssh:h:/d/alpha.txt");
    prompt_session_free(&session);
    complete_set_remote(NULL, NULL);
    dircache_set_want(NULL, NULL);
    dircache_forget_all();
}


int
main(void)
{
    const char *base = getenv("TMPDIR");
    char saved[PATH_MAX];

    snprintf(root, sizeof root, "%s/bprompXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(root) == NULL) {
        printf("FAILED: mkdtemp: %s\n", strerror(errno));

        return 1;
    }
    make_tree();

    test_line();
    test_limit();
    test_choice();
    test_edit_keys();
    test_history();
    test_completion_files();
    test_completion_names();
    test_session_history();
    test_message_line();
    test_widget_choice();
    test_completion_remote();

    /* The tests which use relative names run in the directory. */
    CHECK(getcwd(saved, sizeof saved) != NULL);
    CHECK(chdir(root) == 0);
    test_session_files();
    test_session_names();
    test_widget_line();
    test_widget_scroll_and_mouse();
    test_widget_menu();
    CHECK(chdir(saved) == 0);

    remove_tree(root);
    if (failures != 0) {
        printf("test_prompt: %d checks failed\n", failures);

        return 1;
    }
    printf("test_prompt: all checks passed\n");

    return 0;
}
