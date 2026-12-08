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
 * Unit test of the word commands (delete_next_word and delete_previous_word
 * of src/macro_ui.c, the module words of macros/words.cb and their keys):
 * words in the middle of a line, at the ends of a line and of the buffer,
 * punctuation, UTF-8, a cursor beyond the end of a line, undo, and the keys
 * Alt-Backspace and Ctrl-Backspace of the default key table.  No display is
 * needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "keynames.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct editor editor;


static void
start(const char *text, size_t line, size_t column, int with_keys)
{
    CHECK(editor_init(&editor, 80, 10) == 0);
    if (with_keys != 0) {
        char dirs[EDITOR_DIRS][PATH_MAX];
        char message[EDITOR_MESSAGE];

        snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
        editor_set_dirs(&editor, dirs, 1);
        CHECK(editor_startup(&editor, message, sizeof message) == 0);
    }
    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
    view_goto(&editor.view, line, column);
}


static void
stop(void)
{
    editor_free(&editor);
}


/* Run a command and give its int result. */
static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value;

    memset(&result, 0, sizeof result);
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    }
    value = result.type == MACRO_INT ? result.i : -1;
    macro_value_clear(&result);

    return value;
}


/* Whether the text of the buffer is as given. */
static int
text_is(const char *want)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &length);
    int same = bytes != NULL && length == strlen(want) &&
        memcmp(bytes, want, length) == 0;

    if (same == 0) {
        printf("  text is \"%s\", wanted \"%s\"\n",
               bytes != NULL ? bytes : "(null)", want);
    }
    free(bytes);

    return same;
}


static int
cursor_is(size_t line, size_t column)
{
    if (editor.view.line != line || editor.view.column != column) {
        printf("  cursor at %zu,%zu, wanted %zu,%zu\n", editor.view.line,
               editor.view.column, line, column);

        return 0;
    }

    return 1;
}


static void
test_next(void)
{
    /* At the start of a word: the word and the blanks after it go. */
    start("one two three\n", 0, 0, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("two three\n"));
    CHECK(cursor_is(0, 0));
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("three\n"));

    /* The last word: to the end of the line. */
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("\n"));
    CHECK(cursor_is(0, 0));
    stop();

    /* In the middle of a word: the rest of it and the blanks go. */
    start("one two three\n", 0, 5, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("one tthree\n"));
    CHECK(cursor_is(0, 5));
    stop();

    /* On blanks between words. */
    start("one   two\n", 0, 3, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("onetwo\n"));
    CHECK(cursor_is(0, 3));
    stop();

    /* Punctuation is between words: it goes with the blanks. */
    start("foo(bar) baz\n", 0, 0, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("bar) baz\n"));
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("baz\n"));
    stop();

    /* UTF-8: a word of letters with accents is one word. */
    start("caf\xc3\xa9 au lait\n", 0, 0, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("au lait\n"));
    CHECK(cursor_is(0, 0));
    stop();

    /* The end of a line: the line end and the blanks go, so the next line
     * joins; the cursor stays. */
    start("abc\n   def\n", 0, 3, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("abcdef\n"));
    CHECK(cursor_is(0, 3));
    stop();

    /* The cursor beyond the end of the line. */
    start("abc\ndef\n", 0, 9, 0);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("abcdef\n"));
    CHECK(cursor_is(0, 9));
    stop();

    /* The end of the buffer: nothing. */
    start("abc\n", 0, 3, 0);
    CHECK(run("delete_next_word") == 0);
    CHECK(text_is("abc\n"));
    stop();
    start("abc", 0, 3, 0);
    CHECK(run("delete_next_word") == 0);
    CHECK(text_is("abc"));
    stop();

    /* An empty buffer. */
    start("", 0, 0, 0);
    CHECK(run("delete_next_word") == 0);
    CHECK(text_is(""));
    stop();
}


static void
test_previous(void)
{
    /* At the start of a word: the word before it and the blanks go. */
    start("one two three\n", 0, 8, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("one three\n"));
    CHECK(cursor_is(0, 4));
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("three\n"));
    CHECK(cursor_is(0, 0));
    CHECK(run("delete_previous_word") == 0);
    CHECK(text_is("three\n"));
    stop();

    /* In the middle of a word: the start of that word to the cursor. */
    start("one two three\n", 0, 6, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("one o three\n"));
    CHECK(cursor_is(0, 4));
    stop();

    /* The manual's example: the cursor on the r of rights deletes All. */
    start(" All rights reserved.\n", 0, 5, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is(" rights reserved.\n"));
    CHECK(cursor_is(0, 1));
    stop();

    /* At the end of a word. */
    start("one two\n", 0, 7, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("one \n"));
    CHECK(cursor_is(0, 4));
    stop();

    /* Punctuation. */
    start("foo(bar)\n", 0, 8, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("foo(\n"));
    CHECK(cursor_is(0, 4));
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("\n"));
    stop();

    /* UTF-8. */
    start("au caf\xc3\xa9\n", 0, 7, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("au \n"));
    CHECK(cursor_is(0, 3));
    stop();

    /* The start of a line: the line end before goes too, so the line
     * joins to the one above. */
    start("abc   \ndef\n", 1, 0, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("def\n"));
    CHECK(cursor_is(0, 0));
    stop();

    /* The cursor beyond the end of the line. */
    start("one two\n", 0, 20, 0);
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("one \n"));
    CHECK(cursor_is(0, 4));
    stop();

    /* The start of the buffer, and an empty buffer: nothing. */
    start("abc\n", 0, 0, 0);
    CHECK(run("delete_previous_word") == 0);
    CHECK(text_is("abc\n"));
    stop();
    start("", 0, 0, 0);
    CHECK(run("delete_previous_word") == 0);
    stop();
}


static void
test_undo(void)
{
    start("one two three\n", 0, 4, 1);
    CHECK(run("delete_next_word") == 1);
    CHECK(text_is("one three\n"));
    CHECK(run("undo 1") == 1);
    CHECK(text_is("one two three\n"));
    CHECK(run("delete_previous_word") == 1);
    CHECK(text_is("two three\n"));
    CHECK(run("undo 1") == 1);
    CHECK(text_is("one two three\n"));
    stop();
}


static void
test_keys(void)
{
    start("one two three\n", 0, 4, 1);
    editor_key(&editor, "Alt-Backspace", "", MOD_ALT);
    CHECK(text_is("one three\n"));
    CHECK(cursor_is(0, 4));
    editor_key(&editor, "Ctrl-Backspace", "", MOD_CTRL);
    CHECK(text_is("three\n"));
    CHECK(cursor_is(0, 0));

    /* The macros of the module can be called by name. */
    run("words::delete_next");
    CHECK(text_is("\n"));
    stop();

    start("one two three\n", 0, 8, 1);
    run("words::delete_previous");
    CHECK(text_is("one three\n"));
    stop();
}


int
main(void)
{
    test_next();
    test_previous();
    test_undo();
    test_keys();
    if (failures != 0) {
        printf("test_words: %d checks failed\n", failures);

        return 1;
    }
    printf("test_words: all checks passed\n");

    return 0;
}
