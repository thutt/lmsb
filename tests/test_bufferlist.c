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
 * Unit test of the table of buffers (src/bufferlist.c): making, finding and
 * numbering buffers, the names, the order of use, the exchange of the slot
 * (every buffer keeps its own text, file, mark and history of undo), the
 * bookmarks, the proxies for autosave, and the freeing of everything.  The
 * editor is used as a whole, so that the slot is the one of the program.  No
 * display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "test_tmp.h"
#include "unused.h"

#include <stdlib.h>
#include <string.h>

static struct editor editor;
static int removed_count;
static char removed_path[256];
static struct buffer *removed_buffer;


static void
start(void)
{
    CHECK(editor_init(&editor, 80, 24) == 0);
}


static void
stop(void)
{
    editor_free(&editor);
}


static int
text_is(struct buffer *buffer, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    free(got);

    return same;
}


/* Make the entry current in the first window, as a primitive does. */
static void
show(struct bufent *entry)
{
    windows_attach(&editor.windows, editor.windows.current, entry);
}


static void
test_first_entry(void)
{
    struct bufent *first;

    start();
    CHECK(bufferlist_count(&editor.buffers) == 1);
    first = bufferlist_at(&editor.buffers, 0);
    CHECK(first != NULL && first == editor.buffers.active);
    CHECK(first->id == 1);
    CHECK(strcmp(first->name, "untitled") == 0);
    CHECK(first->scratch == 0 && first->titled == 0);
    CHECK(first->buffer == editor.buffer);
    CHECK(bufferlist_file(&editor.buffers, first) == &editor.file);
    CHECK(bufferlist_at(&editor.buffers, 1) == NULL);
    CHECK(bufferlist_find_id(&editor.buffers, 1) == first);
    CHECK(bufferlist_find_id(&editor.buffers, 2) == NULL);
    CHECK(bufferlist_find_id(&editor.buffers, 0) == NULL);
    CHECK(bufferlist_find_name(&editor.buffers, "untitled") == first);
    CHECK(bufferlist_find_name(&editor.buffers, "nothing") == NULL);

    /* With one buffer next and previous are the buffer itself. */
    CHECK(bufferlist_next(&editor.buffers, first) == first);
    CHECK(bufferlist_prev(&editor.buffers, first) == first);
    stop();
}


static void
test_add_and_names(void)
{
    struct bufent *a;
    struct bufent *b;
    struct bufent *c;
    struct bufent *d;

    start();
    a = bufferlist_add(&editor.buffers, "notes", 0);
    b = bufferlist_add(&editor.buffers, "notes", 0);
    c = bufferlist_add(&editor.buffers, "notes", 1);
    d = bufferlist_add(&editor.buffers, "", 0);
    CHECK(a != NULL && b != NULL && c != NULL && d != NULL);
    CHECK(a->id == 2 && b->id == 3 && c->id == 4 && d->id == 5);
    CHECK(strcmp(a->name, "notes") == 0);
    CHECK(strcmp(b->name, "notes<2>") == 0);
    CHECK(strcmp(c->name, "notes<3>") == 0);
    CHECK(strcmp(d->name, "untitled<2>") == 0);
    CHECK(a->titled == 1 && d->titled == 0);
    CHECK(a->scratch == 0 && c->scratch == 1);
    CHECK(bufferlist_count(&editor.buffers) == 5);
    CHECK(editor.buffers.active != a);
    CHECK(bufferlist_find_name(&editor.buffers, "notes<2>") == b);

    /* A name which is free again is used again. */
    bufferlist_rename(&editor.buffers, b, "other");
    CHECK(strcmp(b->name, "other") == 0);
    bufferlist_rename(&editor.buffers, c, "notes");
    CHECK(strcmp(c->name, "notes<2>") == 0);
    bufferlist_rename(&editor.buffers, a, "notes");
    CHECK(strcmp(a->name, "notes") == 0);

    /* The new buffers are empty and independent. */
    CHECK(buffer_size(a->buffer) == 0 && a->buffer != b->buffer);
    CHECK(a->undo != NULL && a->undo != b->undo);

    /* Next and previous go round in the order of the table. */
    CHECK(bufferlist_next(&editor.buffers, editor.buffers.active) == a);
    CHECK(bufferlist_next(&editor.buffers, a) == b);
    CHECK(bufferlist_next(&editor.buffers, d) ==
          bufferlist_at(&editor.buffers, 0));
    CHECK(bufferlist_prev(&editor.buffers,
                          bufferlist_at(&editor.buffers, 0)) == d);
    CHECK(bufferlist_prev(&editor.buffers, c) == b);
    stop();
}


static void
test_name_of_path(void)
{
    char name[64];

    bufferlist_name_of_path("/a/b/file.c", name, sizeof name);
    CHECK(strcmp(name, "file.c") == 0);
    bufferlist_name_of_path("file.c", name, sizeof name);
    CHECK(strcmp(name, "file.c") == 0);
    bufferlist_name_of_path("/a/b/", name, sizeof name);
    CHECK(strcmp(name, "/a/b/") == 0);
    bufferlist_name_of_path("/x", name, sizeof name);
    CHECK(strcmp(name, "x") == 0);
}


static void
test_order_of_use(void)
{
    struct bufent *a;
    struct bufent *b;
    struct bufent *order[8];
    struct bufent *first;

    start();
    first = editor.buffers.active;
    a = bufferlist_add(&editor.buffers, "a", 0);
    b = bufferlist_add(&editor.buffers, "b", 0);
    CHECK(bufferlist_order(&editor.buffers, order, 8) == 3);

    /* The current buffer is first, although both others were made later and
     * were never shown (P13); among the others the one made last leads. */
    CHECK(order[0] == first && order[1] == b && order[2] == a);
    show(a);
    CHECK(bufferlist_order(&editor.buffers, order, 8) == 3);
    CHECK(order[0] == a);
    show(b);
    bufferlist_order(&editor.buffers, order, 8);
    CHECK(order[0] == b && order[1] == a && order[2] == first);
    show(first);
    CHECK(order[0] == b);
    CHECK(bufferlist_order(&editor.buffers, order, 8) == 3);
    CHECK(order[0] == first && order[1] == b && order[2] == a);
    show(a);
    bufferlist_order(&editor.buffers, order, 8);
    CHECK(order[0] == a && order[1] == first && order[2] == b);

    /* A short array gets the first ones only. */
    CHECK(bufferlist_order(&editor.buffers, order, 2) == 2);
    CHECK(order[0] == a && order[1] == first);

    /* The table keeps its own order. */
    CHECK(bufferlist_at(&editor.buffers, 0) == first);
    CHECK(bufferlist_at(&editor.buffers, 1) == a);
    CHECK(bufferlist_at(&editor.buffers, 2) == b);
    stop();
}


/* Every buffer keeps its text, its mark, its history of undo and its file. */
static void
test_slot_exchange(void)
{
    struct bufent *first = editor.buffers.active;
    struct bufent *second;
    size_t line = 0;
    size_t column = 0;
    char message[256];
    int ok;

    start();
    first = editor.buffers.active;
    second = bufferlist_add(&editor.buffers, "second", 0);
    CHECK(second != NULL);

    CHECK(editor_command(&editor, "insert \"first text\"") == 0);
    CHECK(editor_command(&editor, "drop_anchor 1") == 0);
    CHECK(editor_command(&editor, "left") == 0);
    CHECK(text_is(editor.buffer, "first text"));
    file_set_path(&editor.file, "/tmp/first-name.txt", message,
                  sizeof message);

    show(second);
    CHECK(editor.buffers.active == second);
    CHECK(editor.buffer == second->buffer);
    CHECK(editor.file.buffer == second->buffer);
    CHECK(editor.file.path == NULL);
    CHECK(editor.marks.buffer == second->buffer);
    CHECK(text_is(editor.buffer, ""));
    CHECK(marks_kind(&editor.marks.marks) == MARK_NONE);
    CHECK(file_is_modified(&editor.file) == 0);
    CHECK(editor_command(&editor, "insert \"second text\\nline two\"") == 0);
    CHECK(file_is_modified(&editor.file) != 0);

    /* The first buffer is as it was, including the mark and the file. */
    CHECK(bufferlist_modified(&editor.buffers, first) != 0);
    CHECK(text_is(first->buffer, "first text"));
    CHECK(marks_kind(bufferlist_marks(&editor.buffers, first)) ==
          MARK_INCLUSIVE);
    CHECK(bufferlist_file(&editor.buffers, first) == &first->file);
    CHECK(first->file.path != NULL &&
          strcmp(first->file.path, "/tmp/first-name.txt") == 0);

    /* An undo in the second buffer does not touch the first. */
    CHECK(undo_undo_count(bufferlist_undo(&editor.buffers, second)) > 0);
    CHECK(editor_command(&editor, "undo 1") == 0);
    CHECK(text_is(second->buffer, ""));
    CHECK(text_is(first->buffer, "first text"));
    CHECK(undo_undo_count(bufferlist_undo(&editor.buffers, first)) > 0);

    /* Back: the undo of the first buffer works, and its mark is there. */
    show(first);
    CHECK(editor.buffers.active == first);
    CHECK(editor.buffer == first->buffer);
    CHECK(marks_anchor(&editor.marks.marks, &line, &column) == 0);
    CHECK(editor.file.path != NULL);
    CHECK(editor_command(&editor, "undo 1") == 0);
    CHECK(text_is(editor.buffer, ""));
    CHECK(text_is(second->buffer, ""));
    ok = editor_command(&editor, "redo 1");
    CHECK(ok == 0);
    CHECK(text_is(editor.buffer, "first text"));

    /* The saved state of the file is per buffer. */
    CHECK(file_is_modified(bufferlist_file(&editor.buffers, second)) == 0);
    stop();
}


static void
test_remove(void)
{
    struct bufent *a;
    struct bufent *b;
    struct bufent *first;

    start();
    first = editor.buffers.active;
    a = bufferlist_add(&editor.buffers, "a", 0);
    b = bufferlist_add(&editor.buffers, "b", 0);
    CHECK(bufferlist_remove(&editor.buffers, first) != 0);
    CHECK(bufferlist_remove(&editor.buffers, a) == 0);
    CHECK(bufferlist_count(&editor.buffers) == 2);
    CHECK(bufferlist_find_name(&editor.buffers, "a") == NULL);
    CHECK(bufferlist_at(&editor.buffers, 1) == b);

    /* The number of a removed buffer is not used again. */
    a = bufferlist_add(&editor.buffers, "a", 0);
    CHECK(a->id == 4);
    CHECK(strcmp(a->name, "a") == 0);
    stop();
}


static void
test_limit(void)
{
    int i;
    struct bufent *entry = NULL;

    start();
    for (i = 1; i < BUFFERLIST_MAX; i++) {
        entry = bufferlist_add(&editor.buffers, "x", 0);
        CHECK(entry != NULL);
    }
    CHECK(bufferlist_count(&editor.buffers) == BUFFERLIST_MAX);
    CHECK(bufferlist_add(&editor.buffers, "x", 0) == NULL);
    stop();
}


static void
test_bookmarks(void)
{
    struct bufent *first;
    struct bufent *second;
    size_t line = 99;
    size_t column = 99;

    start();
    first = editor.buffers.active;
    second = bufferlist_add(&editor.buffers, "second", 0);
    CHECK(editor_command(&editor, "insert \"one\\ntwo\\nthree\\n\"") == 0);
    CHECK(bufferlist_bookmark_drop(&editor.buffers, first, 3, 1, 2) == 0);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 3, &line, &column) ==
          first);
    CHECK(line == 1 && column == 2);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 4, &line, &column) ==
          NULL);
    CHECK(bufferlist_bookmark_drop(&editor.buffers, first, -1, 0, 0) != 0);
    CHECK(bufferlist_bookmark_drop(&editor.buffers, first, 100, 0, 0) != 0);
    CHECK(bufferlist_bookmark_drop(&editor.buffers, first, 99, 0, 0) == 0);

    /* The bookmark follows the text: a line inserted before it. */
    view_goto(&editor.view, 0, 0);
    CHECK(editor_command(&editor, "insert \"new\\n\"") == 0);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 3, &line, &column) ==
          first);
    CHECK(line == 2 && column == 2);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 99, &line, &column) ==
          first);
    CHECK(line == 0 && column == 0);

    /* The same number in another buffer moves it. */
    CHECK(bufferlist_bookmark_drop(&editor.buffers, second, 3, 0, 0) == 0);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 3, &line, &column) ==
          second);
    CHECK(first->bookmarks[3].set == 0);

    /* Bookmarks of a buffer which is not current follow no edit, and the
     * ones of the current buffer do. */
    show(second);
    CHECK(editor_command(&editor, "insert \"x\\ny\\n\"") == 0);
    CHECK(bufferlist_bookmark_drop(&editor.buffers, second, 3, 1, 0) == 0);
    view_goto(&editor.view, 0, 0);
    CHECK(editor_command(&editor, "insert \"abc\\n\"") == 0);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 3, &line, &column) ==
          second);
    CHECK(line == 2 && column == 0);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 99, &line, &column) ==
          first);
    CHECK(line == 0);

    /* Clearing. */
    bufferlist_bookmark_clear(&editor.buffers, 3);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 3, &line, &column) ==
          NULL);
    CHECK(editor.buffers.cleared[3] == 1);

    /* A deletion which covers the bookmark puts it at the start. */
    show(first);
    view_goto(&editor.view, 0, 0);
    CHECK(editor_command(&editor, "delete_char 12") == 0);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 99, &line, &column) ==
          first);
    stop();
}


static void
test_pending_bookmarks(void)
{
    struct bufent *first;
    const struct bookmark_pending *pending;
    char message[256];
    size_t line = 0;
    size_t column = 0;

    start();
    first = editor.buffers.active;
    CHECK(bufferlist_bookmark_pend(&editor.buffers, 5, "/tmp/one.txt", 4, 1) ==
          0);
    CHECK(bufferlist_bookmark_pend(&editor.buffers, 100, "/tmp/one.txt", 4,
                                   1) != 0);
    pending = bufferlist_bookmark_pending(&editor.buffers, 5);
    CHECK(pending != NULL && strcmp(pending->path, "/tmp/one.txt") == 0);
    CHECK(pending->line == 4 && pending->column == 1);
    CHECK(bufferlist_bookmark_pending(&editor.buffers, 6) == NULL);

    /* A buffer of another file does not take it. */
    file_set_path(&editor.file, "/tmp/two.txt", message, sizeof message);
    CHECK(editor_command(&editor, "insert \"1\\n2\\n3\\n4\\n5\\n6\\n\"") == 0);
    bufferlist_bookmark_claim(&editor.buffers, first);
    CHECK(bufferlist_bookmark_pending(&editor.buffers, 5) != NULL);

    /* The buffer of the file does. */
    file_set_path(&editor.file, "/tmp/one.txt", message, sizeof message);
    bufferlist_bookmark_claim(&editor.buffers, first);
    CHECK(bufferlist_bookmark_pending(&editor.buffers, 5) == NULL);
    CHECK(bufferlist_bookmark_find(&editor.buffers, 5, &line, &column) ==
          first);
    CHECK(line == 4 && column == 1);

    /* A pending bookmark is replaced by a drop of the number. */
    CHECK(bufferlist_bookmark_pend(&editor.buffers, 7, "/tmp/x.txt", 1, 1) ==
          0);
    CHECK(bufferlist_bookmark_drop(&editor.buffers, first, 7, 0, 0) == 0);
    CHECK(bufferlist_bookmark_pending(&editor.buffers, 7) == NULL);
    stop();
}


static void
test_sync_name(void)
{
    struct bufent *first;
    char message[256];

    start();
    first = editor.buffers.active;
    file_set_path(&editor.file, "/some/dir/report.txt", message,
                  sizeof message);
    bufferlist_sync_name(&editor.buffers);
    CHECK(strcmp(first->name, "report.txt") == 0);

    /* Another buffer takes the name; this one gets the suffix. */
    bufferlist_add(&editor.buffers, "later", 0);
    file_set_path(&editor.file, "/other/place.txt", message, sizeof message);
    bufferlist_sync_name(&editor.buffers);
    CHECK(strcmp(first->name, "place.txt") == 0);

    /* A name which was given stays. */
    first->titled = 1;
    file_set_path(&editor.file, "/other/changed.txt", message, sizeof message);
    bufferlist_sync_name(&editor.buffers);
    CHECK(strcmp(first->name, "place.txt") == 0);
    stop();
}


static void
test_proxies(void)
{
    struct bufent *a;
    struct bufent *first;
    struct file *files[8];
    struct file *again[8];
    size_t count;

    start();
    first = editor.buffers.active;
    a = bufferlist_add(&editor.buffers, "a", 0);
    count = bufferlist_files(&editor.buffers, files, 8);
    CHECK(count == 2);
    CHECK(files[0] == &first->proxy && files[1] == &a->proxy);
    CHECK(files[0]->buffer == first->buffer);
    CHECK(files[1]->buffer == a->buffer);

    /* The pointers stay when another buffer is current; it comes first. */
    show(a);
    CHECK(bufferlist_files(&editor.buffers, again, 8) == 2);
    CHECK(again[0] == &a->proxy && again[1] == &first->proxy);

    /* A short array. */
    CHECK(bufferlist_files(&editor.buffers, again, 1) == 1);
    stop();
}


static void
note_removed(void *context, const struct file *proxy)
{
    LMSB_UNUSED(context);
    removed_count++;
    removed_buffer = proxy->buffer;
    snprintf(removed_path, sizeof removed_path, "%s",
             proxy->path != NULL ? proxy->path : "");
}


static void
test_removed_hook(void)
{
    struct bufent *a;
    struct bufent *b;
    struct file *files[8];
    char message[256];

    start();
    removed_count = 0;
    removed_buffer = NULL;
    removed_path[0] = '\0';
    bufferlist_set_hooks(&editor.buffers, note_removed, NULL, windows_changed,
                         &editor.windows);
    a = bufferlist_add(&editor.buffers, "a", 0);
    b = bufferlist_add(&editor.buffers, "b", 0);
    bufferlist_files(&editor.buffers, files, 8);
    file_set_path(&a->file, "/tmp/a-file.txt", message, sizeof message);
    bufferlist_remove(&editor.buffers, a);
    CHECK(removed_count == 1);
    CHECK(removed_buffer != NULL);
    CHECK(strcmp(removed_path, "/tmp/a-file.txt") == 0);
    LMSB_UNUSED(b);

    /* The freeing of the table tells about the buffers which remain, except
     * the current one. */
    stop();
    CHECK(removed_count == 2);
}


static int changes_seen;
static struct bufent *changes_entry;


static void
note_change(void *context, struct bufent *entry, const struct change *change)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(change);
    changes_seen++;
    changes_entry = entry;
}


static void
test_change_hook(void)
{
    struct bufent *a;
    struct bufent *first;

    start();
    first = editor.buffers.active;
    a = bufferlist_add(&editor.buffers, "a", 0);
    changes_seen = 0;
    bufferlist_set_hooks(&editor.buffers, NULL, NULL, note_change, NULL);
    CHECK(editor_command(&editor, "insert \"x\"") == 0);
    CHECK(changes_seen == 1 && changes_entry == first);
    show(a);
    CHECK(editor_command(&editor, "insert \"yz\"") == 0);
    CHECK(changes_seen == 2 && changes_entry == a);
    stop();
}


static void
test_file_in_buffers(void)
{
    char path[PATH_MAX * 2];
    char message[PATH_MAX * 2];
    struct bufent *entry;
    FILE *stream;

    CHECK(tmp_make_root("g1-buffers-") == 0);
    snprintf(path, sizeof path, "%s/data.txt", root);
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("hello\nworld\n", stream);
        fclose(stream);
    }
    start();
    entry = bufferlist_add(&editor.buffers, "", 0);
    show(entry);
    CHECK(file_open(&editor.file, path, message, sizeof message) ==
          FILES_OK);
    bufferlist_sync_name(&editor.buffers);
    CHECK(strcmp(entry->name, "data.txt") == 0);
    CHECK(bufferlist_find_path(&editor.buffers, path) == entry);
    snprintf(message, sizeof message, "%s/./data.txt", root);
    CHECK(bufferlist_find_path(&editor.buffers, message) == entry);
    snprintf(message, sizeof message, "%s/nothing.txt", root);
    CHECK(bufferlist_find_path(&editor.buffers, message) == NULL);

    /* Also when the buffer is not the current one. */
    show(bufferlist_at(&editor.buffers, 0));
    CHECK(bufferlist_find_path(&editor.buffers, path) == entry);
    CHECK(text_is(entry->buffer, "hello\nworld\n"));
    CHECK(bufferlist_modified(&editor.buffers, entry) == 0);
    stop();
    tmp_remove_tree(root);
}


int
main(void)
{
    test_first_entry();
    test_add_and_names();
    test_name_of_path();
    test_order_of_use();
    test_slot_exchange();
    test_remove();
    test_limit();
    test_bookmarks();
    test_pending_bookmarks();
    test_sync_name();
    test_proxies();
    test_removed_hook();
    test_change_hook();
    test_file_in_buffers();
    if (failures != 0) {
        printf("test_bufferlist: %d checks failed\n", failures);

        return 1;
    }
    printf("test_bufferlist: all checks passed\n");

    return 0;
}
