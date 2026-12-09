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


/* Buffers for files and for network text.  See netbuf.h. */

#define _POSIX_C_SOURCE 200809L

#include "netbuf.h"

#include "editor.h"

#include <stdio.h>
#include <string.h>


enum files_status
netbuf_open(struct bufferlist *list, struct windows *windows,
            struct net *net, const char *typed, int show,
            struct bufent **result, int *existing, char *text, size_t size)
{
    struct bufent *old = list->active;
    struct bufent *entry;
    enum files_status status;
    char path[PATH_MAX + HOST_MAX + 8];

    *existing = 0;

    /* A tilde of a remote name is expanded first, so that the buffer has the
     * name of the file and the same file is never open twice.  A name which a
     * macro handler serves is expanded by the handler, when it reads. */
    if (net->claimed != NULL &&
        net->claimed(net->claimed_context, typed) != 0) {
        snprintf(path, sizeof path, "%s", typed);
    } else if (remote_expand(net, typed, path, sizeof path, text, size) !=
               0) {
        return FILES_ERROR;
    }
    entry = bufferlist_find_path(list, path);
    if (entry != NULL) {
        *existing = 1;
        *result = entry;
        if (show != 0) {
            windows_attach(windows, windows->current, entry);
        }
        snprintf(text, size, "%s is open already.", path);

        return FILES_OK;
    }
    entry = bufferlist_add(list, "", 0);
    if (entry == NULL) {
        snprintf(text, size, "Out of memory, or too many buffers.");

        return FILES_ERROR;
    }
    windows_attach(windows, windows->current, entry);
    view_other_command(list->slot.view);
    status = file_open(list->slot.file, path, text, size);
    view_validate(list->slot.view);
    view_goto(list->slot.view, 0, 0);
    if (status == FILES_PENDING) {
        char name[BUFFERLIST_NAME];

        bufferlist_name_of_path(path, name, sizeof name);
        entry->titled = 1;
        bufferlist_rename(list, entry, name);
    } else if (status == FILES_OK || status == FILES_NEW) {
        entry->titled = 0;
        bufferlist_sync_name(list);
        bufferlist_bookmark_claim(list, entry);
    }
    if (show == 0 || status == FILES_ERROR) {
        windows_attach(windows, windows->current, old);
    }
    if (status == FILES_ERROR) {
        bufferlist_remove(list, entry);

        return FILES_ERROR;
    }
    *result = entry;

    return status;
}


/* ---- The hooks of the network jobs ---- */

static int
hook_owner(void *context, const struct file *file)
{
    struct editor *editor = context;
    size_t i;

    if (file == &editor->file) {
        return editor->buffers.active->id;
    }
    for (i = 0; i < bufferlist_count(&editor->buffers); i++) {
        struct bufent *entry = bufferlist_at(&editor->buffers, i);

        if (entry != editor->buffers.active && file == &entry->file) {
            return entry->id;
        }
    }

    return 0;
}


static int
hook_lookup(void *context, int id, struct buffer **buffer, struct file **file)
{
    struct editor *editor = context;
    struct bufent *entry = bufferlist_find_id(&editor->buffers, id);

    if (entry == NULL) {
        return 1;
    }
    *buffer = entry->buffer;
    *file = bufferlist_file(&editor->buffers, entry);

    return 0;
}


static int
hook_create(void *context, const char *name)
{
    struct editor *editor = context;
    struct bufent *entry = bufferlist_add(&editor->buffers, name, 1);

    return entry != NULL ? entry->id : 0;
}


static void
hook_show(void *context, int id)
{
    struct editor *editor = context;
    struct bufent *entry = bufferlist_find_id(&editor->buffers, id);

    if (entry != NULL) {
        windows_attach(&editor->windows, editor->windows.current, entry);
    }
}


/* The cursors of every view of the buffer go to the start of the new text. */
static void
hook_loaded(void *context, int id)
{
    struct editor *editor = context;
    struct windows *windows = &editor->windows;
    struct bufent *entry = bufferlist_find_id(&editor->buffers, id);
    size_t i;

    if (entry == NULL) {
        return;
    }
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);

        if (window->entry == entry) {
            struct view *view = windows_view(windows, window);

            view_validate(view);
            view_goto(view, 0, 0);
        }
    }
    view_validate(&entry->last);
    view_goto(&entry->last, 0, 0);
    if (entry == editor->buffers.active) {
        view_validate(&editor->view);
        view_goto(&editor->view, 0, 0);
    }
}


/* Put the cursor of the views of a buffer back where it was (the buffer
 * was read again). */
static void
hook_restore(void *context, int id, size_t line, size_t column)
{
    struct editor *editor = context;
    struct windows *windows = &editor->windows;
    struct bufent *entry = bufferlist_find_id(&editor->buffers, id);
    size_t last;
    size_t i;

    if (entry == NULL) {
        return;
    }
    last = buffer_line_count(entry->buffer);
    line = line < last ? line : last - 1;
    for (i = 0; i < windows_count(windows); i++) {
        struct window *window = windows_at(windows, i);

        if (window->entry == entry) {
            struct view *view = windows_view(windows, window);

            view_validate(view);
            view_goto(view, line, column);
        }
    }
    view_validate(&entry->last);
    view_goto(&entry->last, line, column);
    if (entry == editor->buffers.active) {
        view_validate(&editor->view);
        view_goto(&editor->view, line, column);
    }
}


/* Where the cursor goes after a read: the place which the session or the
 * reload of the C layer asked for, or, for a file which is read again, the
 * place of the person. */
static int
hook_view(void *context, int id, int reload, size_t *line, size_t *column)
{
    struct editor *editor = context;
    struct bufent *entry = bufferlist_find_id(&editor->buffers, id);

    if (editor->net.restore != 0) {
        *line = editor->net.restore_line;
        *column = editor->net.restore_column;
        editor->net.restore = 0;

        return 1;
    }
    if (reload == 0 || entry == NULL) {
        return 0;
    }
    if (entry == editor->buffers.active) {
        *line = editor->view.line;
        *column = editor->view.column;
    } else {
        *line = entry->last.line;
        *column = entry->last.column;
    }

    return 1;
}


/* Whether a macro handler serves the name of a file. */
static int
hook_claimed(void *context, const char *name)
{
    struct editor *editor = context;

    return macro_filehandler_claims(&editor->core, name);
}


void
netbuf_attach(struct editor *editor)
{
    struct net_buffers hooks;

    hooks.owner = hook_owner;
    hooks.lookup = hook_lookup;
    hooks.create = hook_create;
    hooks.show = hook_show;
    hooks.loaded = hook_loaded;
    hooks.restore = hook_restore;
    hooks.view = hook_view;
    hooks.context = editor;
    net_set_buffers(&editor->net, &hooks);
    editor->net.claimed = hook_claimed;
    editor->net.claimed_context = editor;
}
