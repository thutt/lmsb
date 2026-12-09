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
 * The table of buffers.  See bufferlist.h.
 */

#define _XOPEN_SOURCE 700

#include "bufferlist.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


/* The observer of the current buffer, called by the state of the marks after
 * the mark and the history: the bookmarks of the current entry follow the
 * change, and the owner of the table is told. */
static void
chain_observe(void *context, const struct change *change)
{
    struct bufferlist *list = context;
    struct bufent *entry = list->active;
    size_t i;

    if (entry == NULL) {
        return;
    }
    for (i = 0; i < BUFFERLIST_BOOKMARKS; i++) {
        if (entry->bookmarks[i].set != 0) {
            marks_observe(&entry->bookmarks[i].mark, change);
        }
    }
    if (list->changed != NULL) {
        list->changed(list->changed_context, entry, change);
    }
}


static struct bufent *
entry_new(struct bufferlist *list)
{
    struct bufent *entry;

    if (list->count >= BUFFERLIST_MAX) {
        return NULL;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 8 : list->capacity * 2;
        struct bufent **grown = realloc(list->entries,
                                        capacity * sizeof *grown);

        if (grown == NULL) {
            return NULL;
        }
        list->entries = grown;
        list->capacity = capacity;
    }
    entry = calloc(1, sizeof *entry);
    if (entry == NULL) {
        return NULL;
    }
    entry->id = list->next_id;
    list->next_id++;
    list->serial++;
    entry->used = list->serial;

    return entry;
}


/* Whether another entry than "except" has the name. */
static int
name_taken(const struct bufferlist *list, const struct bufent *except,
           const char *name)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        if (list->entries[i] != except &&
            strcmp(list->entries[i]->name, name) == 0) {
            return 1;
        }
    }

    return 0;
}


static void
unique_name(const struct bufferlist *list, const struct bufent *except,
            const char *base, char *out, size_t size)
{
    char stem[BUFFERLIST_NAME - 16];
    char candidate[BUFFERLIST_NAME];
    int n = 2;

    snprintf(stem, sizeof stem, "%s", base[0] != '\0' ? base : "untitled");
    snprintf(candidate, sizeof candidate, "%s", stem);
    while (name_taken(list, except, candidate) != 0) {
        snprintf(candidate, sizeof candidate, "%s<%d>", stem, n);
        n++;
    }
    snprintf(out, size, "%s", candidate);
}


int
bufferlist_init(struct bufferlist *list, struct bufferlist_slot slot)
{
    struct bufent *entry;

    memset(list, 0, sizeof *list);
    list->slot = slot;
    list->next_id = 1;
    entry = entry_new(list);
    if (entry == NULL) {
        return 1;
    }
    snprintf(entry->name, sizeof entry->name, "untitled");
    entry->buffer = *slot.buffer;
    entry->last = *slot.view;
    list->entries[0] = entry;
    list->count = 1;
    list->active = entry;
    slot.marks->chain = chain_observe;
    slot.marks->chain_context = list;

    return 0;
}


static void
entry_free(struct bufent *entry, int owned)
{
    highlight_cache_free(entry->hl);
    if (owned != 0) {
        undo_free(entry->undo);
        file_release(&entry->file);
        buffer_free(entry->buffer);
    }
    free(entry);
}


void
bufferlist_free(struct bufferlist *list)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        struct bufent *entry = list->entries[i];

        if (list->removed != NULL && entry != list->active) {
            entry->proxy = entry->file;
            list->removed(list->removed_context, &entry->proxy);
        }
        entry_free(entry, entry != list->active);
    }
    for (i = 0; i < BUFFERLIST_BOOKMARKS; i++) {
        free(list->pending[i].path);
        list->pending[i].path = NULL;
    }
    free(list->entries);
    list->entries = NULL;
    list->count = 0;
    list->capacity = 0;
    list->active = NULL;
}


void
bufferlist_set_hooks(struct bufferlist *list, bufferlist_hook removed,
                     void *removed_context, bufferlist_change changed,
                     void *changed_context)
{
    list->removed = removed;
    list->removed_context = removed_context;
    list->changed = changed;
    list->changed_context = changed_context;
}


struct bufent *
bufferlist_add(struct bufferlist *list, const char *name, int scratch)
{
    struct bufent *entry = entry_new(list);

    if (entry == NULL) {
        return NULL;
    }
    entry->buffer = buffer_new();
    if (entry->buffer == NULL) {
        free(entry);

        return NULL;
    }
    file_init(&entry->file, entry->buffer);
    entry->file.backup = list->slot.file->backup;
    marks_init(&entry->marks, entry->buffer);
    entry->undo = undo_new(entry->buffer);
    if (entry->undo == NULL) {
        buffer_free(entry->buffer);
        free(entry);

        return NULL;
    }
    macro_marks_attach(list->slot.marks, entry->buffer);
    view_init(&entry->last, entry->buffer, 1, 1);
    entry->scratch = scratch != 0;
    entry->titled = name[0] != '\0';
    unique_name(list, NULL, name, entry->name, sizeof entry->name);
    list->entries[list->count] = entry;
    list->count++;
    if (list->lifetime != NULL) {
        list->lifetime(list->lifetime_context, entry->id, 1, "");
    }

    return entry;
}


void
bufferlist_set_lifetime(struct bufferlist *list, bufferlist_lifetime lifetime,
                        void *context)
{
    list->lifetime = lifetime;
    list->lifetime_context = context;
}


void
bufferlist_activate(struct bufferlist *list, struct bufent *entry)
{
    struct bufent *current = list->active;

    if (entry == current) {
        return;
    }
    current->file = *list->slot.file;
    current->marks = list->slot.marks->marks;
    current->undo = list->slot.marks->undo;
    *list->slot.file = entry->file;
    list->slot.marks->marks = entry->marks;
    list->slot.marks->undo = entry->undo;
    list->slot.marks->buffer = entry->buffer;
    *list->slot.buffer = entry->buffer;
    list->active = entry;
    bufferlist_touch(list, entry);
}


int
bufferlist_remove(struct bufferlist *list, struct bufent *entry)
{
    size_t i;

    if (entry == list->active) {
        return 1;
    }
    for (i = 0; i < list->count; i++) {
        if (list->entries[i] == entry) {
            break;
        }
    }
    if (i == list->count) {
        return 1;
    }
    if (list->lifetime != NULL) {
        list->lifetime(list->lifetime_context, entry->id, 0,
                       entry->file.path != NULL ? entry->file.path : "");
    }
    if (list->removed != NULL) {
        entry->proxy = entry->file;
        list->removed(list->removed_context, &entry->proxy);
    }
    for (; i + 1 < list->count; i++) {
        list->entries[i] = list->entries[i + 1];
    }
    list->count--;
    entry_free(entry, 1);

    return 0;
}


size_t
bufferlist_count(const struct bufferlist *list)
{
    return list->count;
}


struct bufent *
bufferlist_at(const struct bufferlist *list, size_t index)
{
    return index < list->count ? list->entries[index] : NULL;
}


struct bufent *
bufferlist_find_id(const struct bufferlist *list, int id)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        if (list->entries[i]->id == id) {
            return list->entries[i];
        }
    }

    return NULL;
}


struct bufent *
bufferlist_find_name(const struct bufferlist *list, const char *name)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        if (strcmp(list->entries[i]->name, name) == 0) {
            return list->entries[i];
        }
    }

    return NULL;
}


/* The whole path of a name: resolved when the file exists, else made absolute
 * with the working directory. */
static void
whole_path(const char *path, char *out, size_t size)
{
    char resolved[PATH_MAX];
    char directory[PATH_MAX];

    if (realpath(path, resolved) != NULL) {
        snprintf(out, size, "%s", resolved);
    } else if (path[0] == '/' || getcwd(directory, sizeof directory) == NULL) {
        snprintf(out, size, "%s", path);
    } else {
        snprintf(out, size, "%s/%s", directory, path);
    }
}


struct bufent *
bufferlist_find_path(const struct bufferlist *list, const char *path)
{
    char wanted[PATH_MAX * 2];
    size_t i;

    whole_path(path, wanted, sizeof wanted);
    for (i = 0; i < list->count; i++) {
        struct file *file = bufferlist_file(list, list->entries[i]);
        char have[PATH_MAX * 2];

        if (file->path == NULL) {
            continue;
        }
        whole_path(file->path, have, sizeof have);
        if (strcmp(have, wanted) == 0) {
            return list->entries[i];
        }
    }

    return NULL;
}


static size_t
index_of(const struct bufferlist *list, const struct bufent *entry)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        if (list->entries[i] == entry) {
            return i;
        }
    }

    return 0;
}


struct bufent *
bufferlist_next(const struct bufferlist *list, const struct bufent *entry)
{
    return list->entries[(index_of(list, entry) + 1) % list->count];
}


struct bufent *
bufferlist_prev(const struct bufferlist *list, const struct bufent *entry)
{
    return list->entries[(index_of(list, entry) + list->count - 1) %
                         list->count];
}


size_t
bufferlist_order(const struct bufferlist *list, struct bufent **out,
                 size_t max)
{
    size_t count = list->count < max ? list->count : max;
    size_t i;
    size_t j;

    for (i = 0; i < count; i++) {
        out[i] = list->entries[i];
    }
    for (i = 1; i < count; i++) {
        struct bufent *entry = out[i];

        for (j = i; j > 0 && out[j - 1]->used < entry->used; j--) {
            out[j] = out[j - 1];
        }
        out[j] = entry;
    }

    /* The current buffer is first, also when a buffer which was made later
     * and never shown has a newer stamp. */
    for (i = 1; i < count; i++) {
        if (out[i] == list->active) {
            for (j = i; j > 0; j--) {
                out[j] = out[j - 1];
            }
            out[0] = list->active;
        }
    }

    return count;
}


struct file *
bufferlist_file(const struct bufferlist *list, struct bufent *entry)
{
    return entry == list->active ? list->slot.file : &entry->file;
}


struct marks *
bufferlist_marks(const struct bufferlist *list, struct bufent *entry)
{
    return entry == list->active ? &list->slot.marks->marks : &entry->marks;
}


struct undo *
bufferlist_undo(const struct bufferlist *list, struct bufent *entry)
{
    return entry == list->active ? list->slot.marks->undo : entry->undo;
}


int
bufferlist_modified(const struct bufferlist *list, struct bufent *entry)
{
    return file_is_modified(bufferlist_file(list, entry));
}


void
bufferlist_rename(struct bufferlist *list, struct bufent *entry,
                  const char *name)
{
    unique_name(list, entry, name, entry->name, sizeof entry->name);
}


void
bufferlist_name_of_path(const char *path, char *name, size_t size)
{
    const char *slash = strrchr(path, '/');

    snprintf(name, size, "%s", slash != NULL && slash[1] != '\0' ?
             slash + 1 : path);
}


void
bufferlist_sync_name(struct bufferlist *list)
{
    struct bufent *entry = list->active;
    char base[BUFFERLIST_NAME];

    if (entry->titled != 0 || list->slot.file->path == NULL) {
        return;
    }
    bufferlist_name_of_path(list->slot.file->path, base, sizeof base);
    if (strcmp(base, entry->base) != 0) {
        snprintf(entry->base, sizeof entry->base, "%s", base);
        bufferlist_rename(list, entry, base);
    }
}


void
bufferlist_touch(struct bufferlist *list, struct bufent *entry)
{
    list->serial++;
    entry->used = list->serial;
}


size_t
bufferlist_files(struct bufferlist *list, struct file **out, size_t max)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < list->count && count < max; i++) {
        struct bufent *entry = list->entries[i];

        entry->proxy = *bufferlist_file(list, entry);
        if (entry == list->active) {
            memmove(out + 1, out, count * sizeof *out);
            out[0] = &entry->proxy;
        } else {
            out[count] = &entry->proxy;
        }
        count++;
    }

    return count;
}


int
bufferlist_bookmark_drop(struct bufferlist *list, struct bufent *entry,
                         int number, size_t line, size_t column)
{
    struct bookmark *bookmark;

    if (number < 0 || number >= BUFFERLIST_BOOKMARKS) {
        return 1;
    }
    bufferlist_bookmark_clear(list, number);
    list->cleared[number] = 0;
    bookmark = &entry->bookmarks[number];
    marks_init(&bookmark->mark, entry->buffer);
    if (marks_drop(&bookmark->mark, MARK_INCLUSIVE, line, column) != 0) {
        return 1;
    }
    bookmark->set = 1;

    return 0;
}


struct bufent *
bufferlist_bookmark_find(const struct bufferlist *list, int number,
                         size_t *line, size_t *column)
{
    size_t i;

    if (number < 0 || number >= BUFFERLIST_BOOKMARKS) {
        return NULL;
    }
    for (i = 0; i < list->count; i++) {
        struct bookmark *bookmark = &list->entries[i]->bookmarks[number];

        if (bookmark->set != 0 &&
            marks_anchor(&bookmark->mark, line, column) == 0) {
            return list->entries[i];
        }
    }

    return NULL;
}


void
bufferlist_bookmark_clear(struct bufferlist *list, int number)
{
    size_t i;

    if (number < 0 || number >= BUFFERLIST_BOOKMARKS) {
        return;
    }
    for (i = 0; i < list->count; i++) {
        list->entries[i]->bookmarks[number].set = 0;
    }
    free(list->pending[number].path);
    list->pending[number].path = NULL;
    list->cleared[number] = 1;
}


int
bufferlist_bookmark_pend(struct bufferlist *list, int number, const char *path,
                         size_t line, size_t column)
{
    char *copy;

    if (number < 0 || number >= BUFFERLIST_BOOKMARKS) {
        return 1;
    }
    copy = malloc(strlen(path) + 1);
    if (copy == NULL) {
        return 1;
    }
    strcpy(copy, path);
    bufferlist_bookmark_clear(list, number);
    list->cleared[number] = 0;
    list->pending[number].path = copy;
    list->pending[number].line = line;
    list->pending[number].column = column;

    return 0;
}


const struct bookmark_pending *
bufferlist_bookmark_pending(const struct bufferlist *list, int number)
{
    if (number < 0 || number >= BUFFERLIST_BOOKMARKS ||
        list->pending[number].path == NULL) {
        return NULL;
    }

    return &list->pending[number];
}


void
bufferlist_bookmark_claim(struct bufferlist *list, struct bufent *entry)
{
    int number;

    for (number = 0; number < BUFFERLIST_BOOKMARKS; number++) {
        char *path = list->pending[number].path;
        struct file *file = bufferlist_file(list, entry);
        char have[PATH_MAX * 2];
        char want[PATH_MAX * 2];
        size_t line = list->pending[number].line;
        size_t column = list->pending[number].column;

        if (path == NULL || file->path == NULL) {
            continue;
        }
        whole_path(file->path, have, sizeof have);
        whole_path(path, want, sizeof want);
        if (strcmp(have, want) == 0) {
            bufferlist_bookmark_drop(list, entry, number, line, column);
        }
    }
}
