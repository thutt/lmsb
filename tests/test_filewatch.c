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
 * Unit test of the look at the files which change on disk
 * (src/filewatch.c): a buffer with no changes is read again with its cursor
 * at its line, a changed buffer asks and keeps the text on n, the question is
 * not repeated for the same disk state, a removed file and a buffer with no
 * file are left alone, a buffer which is not current is read again, and the
 * timer works with a time which the test gives.  Nothing depends on the
 * clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "test_tmp.h"
#include "conv.h"

#include <sys/stat.h>

struct asked {
    int count;
    int answer;
    char question[PATH_MAX + 200];
    char choices[8];
};


static int
ask_hook(void *context, const char *question, const char *choices)
{
    struct asked *asked = context;

    asked->count++;
    snprintf(asked->question, sizeof asked->question, "%s", question);
    snprintf(asked->choices, sizeof asked->choices, "%s", choices);

    return asked->answer;
}


static void
write_file(const char *path, const char *text)
{
    FILE *stream = fopen(path, "w");

    if (stream == NULL) {
        printf("FAILED: cannot write %s\n", path);
        failures++;

        return;
    }
    fputs(text, stream);
    fclose(stream);
}


/* The text of the current buffer. */
static void
text_of(struct editor *editor, char *out, size_t size)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor->buffer, &length);

    snprintf(out, size, "%.*s", conv_uint_to_int(length),
             bytes != NULL ? bytes : "");
    free(bytes);
}


static void
setup(struct editor *editor, struct asked *asked)
{
    if (editor_init(editor, 60, 20) != 0) {
        printf("FAILED: editor_init\n");
        exit(1);
    }
    memset(asked, 0, sizeof *asked);
    editor_set_hooks(editor, asked, ask_hook, NULL);
}


static void
test_unmodified_is_reloaded(void)
{
    struct editor ed;
    struct asked asked;
    struct filewatch watch;
    char path[PATH_MAX + 64];
    char message[300];
    char text[200];

    setup(&ed, &asked);
    filewatch_init(&watch);
    snprintf(path, sizeof path, "%s/a.txt", root);
    write_file(path, "one\ntwo\nthree\nfour\n");
    CHECK(editor_open(&ed, path, message, sizeof message) == FILES_OK);

    /* Nothing changed: nothing happens. */
    CHECK(filewatch_check(&watch, &ed) == 0);
    CHECK(asked.count == 0);

    ed.view.line = 2;
    ed.view.column = 1;
    write_file(path, "one\ntwo\nthree\nfour\nfive\nsix\n");
    CHECK(filewatch_check(&watch, &ed) == 1);
    text_of(&ed, text, sizeof text);
    CHECK_TEXT(text, "one\ntwo\nthree\nfour\nfive\nsix\n");
    CHECK(ed.view.line == 2);
    CHECK(ed.view.column == 1);
    CHECK_TEXT(ed.message, "File changed on disk: reloaded a.txt");
    CHECK(ed.message_is_error == 0);
    CHECK(asked.count == 0);
    CHECK(buffer_modified(ed.buffer) == 0);

    /* The identity is the new one: no second reload. */
    CHECK(filewatch_check(&watch, &ed) == 0);

    /* The file got shorter than the line of the cursor. */
    ed.view.line = 5;
    write_file(path, "x\ny\n");
    CHECK(filewatch_check(&watch, &ed) == 1);
    text_of(&ed, text, sizeof text);
    CHECK_TEXT(text, "x\ny\n");
    CHECK(ed.view.line <= buffer_line_count(ed.buffer));
    CHECK(ed.view.line >= 1);

    /* A file which was removed is left alone, and so is the text. */
    remove(path);
    CHECK(filewatch_check(&watch, &ed) == 0);
    text_of(&ed, text, sizeof text);
    CHECK_TEXT(text, "x\ny\n");
    editor_free(&ed);
}


static void
test_modified_asks(void)
{
    struct editor ed;
    struct asked asked;
    struct filewatch watch;
    char path[PATH_MAX + 64];
    char message[300];
    char text[200];

    setup(&ed, &asked);
    filewatch_init(&watch);
    snprintf(path, sizeof path, "%s/b.txt", root);
    write_file(path, "alpha\nbeta\n");
    CHECK(editor_open(&ed, path, message, sizeof message) == FILES_OK);
    editor_command(&ed, "insert \"mine \"");
    CHECK(buffer_modified(ed.buffer) != 0);

    write_file(path, "alpha\nbeta\ngamma\n");
    asked.answer = 'n';
    CHECK(filewatch_check(&watch, &ed) == 0);
    CHECK(asked.count == 1);
    CHECK_TEXT(asked.question, "b.txt changed on disk; reload (y/n)?");
    CHECK_TEXT(asked.choices, "yn");
    text_of(&ed, text, sizeof text);
    CHECK_TEXT(text, "mine alpha\nbeta\n");

    /* The same disk state is not asked about again. */
    CHECK(filewatch_check(&watch, &ed) == 0);
    CHECK(asked.count == 1);

    /* Esc is a no too. */
    write_file(path, "alpha\nbeta\ngamma\ndelta\n");
    asked.answer = 0;
    CHECK(filewatch_check(&watch, &ed) == 0);
    CHECK(asked.count == 2);
    CHECK(filewatch_check(&watch, &ed) == 0);
    CHECK(asked.count == 2);

    /* Another change asks again; y reads the file and loses the changes. */
    write_file(path, "alpha\nbeta\ngamma\ndelta\nepsilon\n");
    asked.answer = 'y';
    CHECK(filewatch_check(&watch, &ed) == 1);
    CHECK(asked.count == 3);
    text_of(&ed, text, sizeof text);
    CHECK_TEXT(text, "alpha\nbeta\ngamma\ndelta\nepsilon\n");
    CHECK(buffer_modified(ed.buffer) == 0);
    CHECK_TEXT(ed.message, "File changed on disk: reloaded b.txt");
    CHECK(filewatch_check(&watch, &ed) == 0);
    CHECK(asked.count == 3);

    /* With no way to ask the text is kept. */
    editor_set_hooks(&ed, NULL, NULL, NULL);
    ed.macros.ask = NULL;
    editor_command(&ed, "insert \"x\"");
    write_file(path, "one more line\n");
    CHECK(filewatch_check(&watch, &ed) == 0);
    editor_free(&ed);
}


static void
test_other_buffers(void)
{
    struct editor ed;
    struct asked asked;
    struct filewatch watch;
    char path_a[PATH_MAX + 64];
    char path_b[PATH_MAX + 64];
    char message[300];
    char text[200];
    struct bufent *first;
    struct bufent *second;
    size_t length;
    char *bytes;

    setup(&ed, &asked);
    filewatch_init(&watch);
    snprintf(path_a, sizeof path_a, "%s/c.txt", root);
    snprintf(path_b, sizeof path_b, "%s/d.txt", root);
    write_file(path_a, "a1\na2\n");
    write_file(path_b, "b1\nb2\n");
    CHECK(editor_open(&ed, path_a, message, sizeof message) == FILES_OK);
    first = ed.buffers.active;
    second = bufferlist_add(&ed.buffers, "second", 0);
    windows_attach(&ed.windows, ed.windows.current, second);
    CHECK(editor_open(&ed, path_b, message, sizeof message) == FILES_OK);
    CHECK(ed.buffers.active == second);

    /* The first buffer is not current now; its file changes. */
    write_file(path_a, "a1\na2\na3\na4\n");
    CHECK(filewatch_check(&watch, &ed) == 1);
    bytes = buffer_to_bytes(first->buffer, &length);
    CHECK(bytes != NULL);
    CHECK(bytes != NULL && length == 12 &&
          memcmp(bytes, "a1\na2\na3\na4\n", 12) == 0);
    free(bytes);
    CHECK_TEXT(ed.message, "File changed on disk: reloaded c.txt");
    text_of(&ed, text, sizeof text);
    CHECK_TEXT(text, "b1\nb2\n");

    /* A buffer with no file is not looked at. */
    bufferlist_add(&ed.buffers, "scratch", 1);
    CHECK(filewatch_check(&watch, &ed) == 0);
    editor_free(&ed);
}


static void
test_timer(void)
{
    struct editor ed;
    struct asked asked;
    struct filewatch watch;
    char path[PATH_MAX + 64];
    char message[300];

    setup(&ed, &asked);
    filewatch_init(&watch);
    snprintf(path, sizeof path, "%s/e.txt", root);
    write_file(path, "e\n");
    CHECK(editor_open(&ed, path, message, sizeof message) == FILES_OK);
    CHECK(filewatch_wait_ms(&watch, 100) == FILEWATCH_INTERVAL_MS);

    /* The first call sets the time. */
    write_file(path, "e1\n");
    CHECK(filewatch_poll(&watch, &ed, 1000) == 0);
    CHECK(filewatch_wait_ms(&watch, 1000) == FILEWATCH_INTERVAL_MS);
    CHECK(filewatch_wait_ms(&watch, 2500) == FILEWATCH_INTERVAL_MS - 1500);
    CHECK(filewatch_poll(&watch, &ed, 2999) == 0);
    CHECK(filewatch_wait_ms(&watch, 2999) == 1);
    CHECK(filewatch_poll(&watch, &ed, 3000) == 1);
    CHECK(filewatch_wait_ms(&watch, 3000) == FILEWATCH_INTERVAL_MS);
    CHECK(filewatch_wait_ms(&watch, 9000) == 0);

    /* The next look is two seconds after the last. */
    write_file(path, "e22\n");
    CHECK(filewatch_poll(&watch, &ed, 4999) == 0);
    CHECK(filewatch_poll(&watch, &ed, 5000) == 1);
    editor_free(&ed);
}


int
main(void)
{
    if (tmp_make_root("lmsb-filewatch-") != 0) {
        return 1;
    }
    test_unmodified_is_reloaded();
    test_modified_asks();
    test_other_buffers();
    test_timer();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_filewatch: all checks passed\n");

    return 0;
}
