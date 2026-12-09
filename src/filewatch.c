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
 * Files which change on disk.  See filewatch.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "filewatch.h"

#include "editor.h"
#include "conv.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>


void
filewatch_init(struct filewatch *watch)
{
    memset(watch, 0, sizeof *watch);
}


/* The identity of the file on the disk now. */
static int
disk_identity(const char *path, struct file_identity *identity)
{
    struct stat info;

    memset(identity, 0, sizeof *identity);
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return 1;
    }
    identity->exists = 1;
    identity->device = info.st_dev;
    identity->inode = info.st_ino;
    identity->size = info.st_size;
    identity->modified = info.st_mtim;

    return 0;
}


static int
same_identity(const struct file_identity *a, const struct file_identity *b)
{
    return a->exists == b->exists && a->device == b->device &&
        a->inode == b->inode && a->size == b->size &&
        a->modified.tv_sec == b->modified.tv_sec &&
        a->modified.tv_nsec == b->modified.tv_nsec;
}


static struct filewatch_declined *
declined_for(struct filewatch *watch, int id, int create)
{
    size_t i;
    struct filewatch_declined *free_slot = NULL;

    for (i = 0; i < FILEWATCH_DECLINED_MAX; i++) {
        if (watch->declined[i].id == id) {
            return &watch->declined[i];
        }
        if (watch->declined[i].id == 0 && free_slot == NULL) {
            free_slot = &watch->declined[i];
        }
    }
    if (create != 0 && free_slot != NULL) {
        free_slot->id = id;

        return free_slot;
    }

    return NULL;
}


/* Read the file of an entry again.  The cursor of the current buffer and the
 * views of the windows stay at their lines.  Returns zero on success. */
static int
reload(struct editor *editor, struct bufent *entry)
{
    struct file *file = bufferlist_file(&editor->buffers, entry);
    char path[PATH_MAX];
    char message[PATH_MAX + 200];
    int current = entry == editor->buffers.active;
    size_t line = editor->view.line;
    size_t column = editor->view.column;
    size_t count;
    size_t i;

    snprintf(path, sizeof path, "%s", file->path);
    if (file->backend != NULL) {
        macro_editor_restore_view(&editor->macros, path, line, column);
    }
    if (file_open(file, path, message, sizeof message) == FILES_ERROR) {
        editor->macros.restore = 0;
        editor_message(editor, 1, message);

        return 1;
    }
    editor->macros.restore = 0;
    if (current != 0) {
        size_t last = buffer_line_count(editor->buffer);

        view_goto(&editor->view, line < last ? line : last - 1, column);
    } else {
        view_validate(&entry->last);
    }
    count = windows_count(&editor->windows);
    for (i = 0; i < count; i++) {
        struct window *window = windows_at(&editor->windows, i);

        if (window->entry == entry && window != editor->windows.current) {
            view_validate(&window->view);
        }
    }

    return 0;
}


/* The look at the files.  A file of a back end is asked for through it
 * (without waiting: the answer comes with a later look); new questions are
 * started only when "start" is not zero. */
static int
look(struct filewatch *watch, struct editor *editor, int start)
{
    size_t count = bufferlist_count(&editor->buffers);
    size_t i;
    int reloaded = 0;

    for (i = 0; i < count; i++) {
        struct bufent *entry = bufferlist_at(&editor->buffers, i);
        struct file *file = bufferlist_file(&editor->buffers, entry);
        struct file_identity now;
        struct filewatch_declined *declined;
        char text[BUFFERLIST_NAME + PATH_MAX + 100];

        if (file->path == NULL || file->identity.exists == 0) {
            continue;
        }
        if (file->backend != NULL) {
            if (file->backend->identity == NULL ||
                file->backend->identity(file->backend_context, file,
                                        entry->id, start, &now) != 0) {
                continue;
            }
        } else if (disk_identity(file->path, &now) != 0) {
            continue;
        }
        if (same_identity(&now, &file->identity) != 0) {
            declined = declined_for(watch, entry->id, 0);
            if (declined != NULL) {
                declined->id = 0;
            }
            continue;
        }
        if (file_is_modified(file) != 0 ||
            bufferlist_modified(&editor->buffers, entry) != 0) {
            int answer = 0;

            declined = declined_for(watch, entry->id, 0);
            if (declined != NULL && same_identity(&declined->seen, &now)) {
                continue;
            }
            if (editor->macros.ask != NULL) {
                snprintf(text, sizeof text,
                         "%s changed on disk; reload (y/n)?", entry->name);
                answer = editor->macros.ask(editor->macros.hook_context, text,
                                            "yn");
            }
            if (answer != 'y') {
                declined = declined_for(watch, entry->id, 1);
                if (declined != NULL) {
                    declined->seen = now;
                }
                continue;
            }
        }
        if (reload(editor, entry) == 0) {
            reloaded++;
            declined = declined_for(watch, entry->id, 0);
            if (declined != NULL) {
                declined->id = 0;
            }
            snprintf(text, sizeof text, "File changed on disk: reloaded %s",
                     entry->name);
            editor_message(editor, 0, text);
        }
    }

    return reloaded;
}


int
filewatch_check(struct filewatch *watch, struct editor *editor)
{
    return look(watch, editor, 1);
}


int
filewatch_collect(struct filewatch *watch, struct editor *editor)
{
    return look(watch, editor, 0);
}


int
filewatch_poll(struct filewatch *watch, struct editor *editor,
               long long now_ms)
{
    if (watch->started == 0) {
        watch->started = 1;
        watch->next = now_ms + FILEWATCH_INTERVAL_MS;

        return 0;
    }
    if (now_ms < watch->next) {
        return 0;
    }
    watch->next = now_ms + FILEWATCH_INTERVAL_MS;

    return filewatch_check(watch, editor);
}


int
filewatch_wait_ms(const struct filewatch *watch, long long now_ms)
{
    long long wait;

    if (watch->started == 0) {
        return FILEWATCH_INTERVAL_MS;
    }
    wait = watch->next - now_ms;
    if (wait < 0) {
        return 0;
    }

    return wait > FILEWATCH_INTERVAL_MS ? FILEWATCH_INTERVAL_MS :
        conv_int(wait);
}
