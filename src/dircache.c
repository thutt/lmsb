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


#define _XOPEN_SOURCE 700

#include "dircache.h"
#include "conv.h"
#include "remdir.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static struct dircache_dir dirs[DIRCACHE_DIRS];
static unsigned long clock_count;
static unsigned long generation;
static unsigned long missed_at;
static int missed;
static dircache_want_fn want_function;
static void *want_context;


int
dircache_key(const char *path, char *key, size_t size)
{
    size_t length = strlen(path);
    size_t prefix = remdir_prefix(path);

    if (length >= size) {
        return 1;
    }
    memcpy(key, path, length + 1);
    while (length > prefix + 1 && key[length - 1] == '/') {
        length--;
        key[length] = '\0';
    }

    return 0;
}


static void
dir_clear(struct dircache_dir *dir)
{
    free(dir->path);
    free(dir->entry);
    memset(dir, 0, sizeof *dir);
}


static mode_t
type_bits(char type)
{
    switch (type) {
    case 'd':
        return S_IFDIR;
    case 'l':
        return S_IFLNK;
    case 'c':
        return S_IFCHR;
    case 'b':
        return S_IFBLK;
    case 'p':
        return S_IFIFO;
    case 's':
        return S_IFSOCK;
    default:
        break;
    }

    return S_IFREG;
}


/* Read the entry of one line: the fields are cut at the tabs, the name is
 * the rest.  Returns nonzero if the line is not good. */
static int
parse_line(char *line, struct dircache_entry *entry)
{
    char *field[7];
    char *at = line;
    size_t i;
    size_t length;

    memset(entry, 0, sizeof *entry);
    for (i = 0; i < 7; i++) {
        char *tab = strchr(at, '\t');

        if (tab == NULL) {
            return 1;
        }
        *tab = '\0';
        field[i] = at;
        at = tab + 1;
    }
    if (at[0] == '\0' || field[0][0] == '\0') {
        return 1;
    }
    snprintf(entry->name, sizeof entry->name, "%s", at);
    entry->type = field[0][0] == 'f' ? '-' : field[0][0];
    entry->mode = type_bits(entry->type) |
        conv_uint(strtol(field[1], NULL, 8) & 07777);
    length = strlen(field[2]);
    if (length >= sizeof entry->owner) {
        length = sizeof entry->owner - 1;
    }
    memcpy(entry->owner, field[2], length);
    entry->owner[length] = '\0';
    entry->size = strtoll(field[3], NULL, 10);
    entry->modified = strtoll(field[4], NULL, 10);
    snprintf(entry->target, sizeof entry->target, "%s", field[5]);
    entry->followed = field[6][0] == 'f' ? '-' : field[6][0];
    if (field[6][0] == '\0' || field[6][0] == 'N' || field[6][0] == 'L') {
        entry->followed = '?';
    }
    entry->known = field[2][0] != '?';

    return 0;
}


int
dircache_put(const char *path, const char *text, char *message, size_t size)
{
    char key[PATH_MAX * 2];
    char *copy;
    char *at;
    struct dircache_entry *entry = NULL;
    size_t count = 0;
    size_t capacity = 0;
    struct dircache_dir *slot = NULL;
    size_t i;

    if (dircache_key(path, key, sizeof key) != 0) {
        snprintf(message, size, "the name of the directory is too long.");

        return 1;
    }
    if (text[0] == '!') {
        struct dircache_dir *place = NULL;

        dircache_forget(key);
        for (i = 0; place == NULL && i < DIRCACHE_DIRS; i++) {
            if (dirs[i].path == NULL) {
                place = &dirs[i];
            }
        }
        if (place == NULL) {
            place = &dirs[0];
            dir_clear(place);
        }
        place->path = malloc(strlen(key) + 1);
        if (place->path == NULL) {
            snprintf(message, size, "out of memory.");

            return 1;
        }
        memcpy(place->path, key, strlen(key) + 1);
        snprintf(place->error, sizeof place->error, "%s", text + 1);
        place->error[strcspn(place->error, "\n")] = '\0';
        clock_count++;
        place->used = clock_count;
        generation++;

        return 0;
    }
    copy = malloc(strlen(text) + 1);
    if (copy == NULL) {
        snprintf(message, size, "out of memory.");

        return 1;
    }
    memcpy(copy, text, strlen(text) + 1);
    at = copy;
    while (*at != '\0') {
        char *end = strchr(at, '\n');

        if (end != NULL) {
            *end = '\0';
        }
        if (at[0] != '\0') {
            if (count == capacity) {
                size_t more = capacity == 0 ? 64 : capacity * 2;
                struct dircache_entry *bigger =
                    realloc(entry, more * sizeof *bigger);

                if (bigger == NULL) {
                    free(entry);
                    free(copy);
                    snprintf(message, size, "out of memory.");

                    return 1;
                }
                entry = bigger;
                capacity = more;
            }
            if (parse_line(at, &entry[count]) == 0) {
                count++;
            }
        }
        if (end == NULL) {
            break;
        }
        at = end + 1;
    }
    free(copy);
    for (i = 0; i < DIRCACHE_DIRS; i++) {
        if (dirs[i].path != NULL && strcmp(dirs[i].path, key) == 0) {
            slot = &dirs[i];
        }
    }
    for (i = 0; slot == NULL && i < DIRCACHE_DIRS; i++) {
        if (dirs[i].path == NULL) {
            slot = &dirs[i];
        }
    }
    if (slot == NULL) {
        slot = &dirs[0];
        for (i = 1; i < DIRCACHE_DIRS; i++) {
            if (dirs[i].used < slot->used) {
                slot = &dirs[i];
            }
        }
    }
    dir_clear(slot);
    slot->path = malloc(strlen(key) + 1);
    if (slot->path == NULL) {
        free(entry);
        snprintf(message, size, "out of memory.");

        return 1;
    }
    memcpy(slot->path, key, strlen(key) + 1);
    slot->entry = entry;
    slot->count = count;
    clock_count++;
    slot->used = clock_count;
    generation++;

    return 0;
}


const struct dircache_dir *
dircache_get(const char *path)
{
    char key[PATH_MAX * 2];
    size_t i;

    if (dircache_key(path, key, sizeof key) != 0) {
        return NULL;
    }
    for (i = 0; i < DIRCACHE_DIRS; i++) {
        if (dirs[i].path != NULL && strcmp(dirs[i].path, key) == 0) {
            clock_count++;
            dirs[i].used = clock_count;

            return &dirs[i];
        }
    }

    return NULL;
}


void
dircache_forget(const char *path)
{
    char key[PATH_MAX * 2];
    size_t i;

    if (dircache_key(path, key, sizeof key) != 0) {
        return;
    }
    for (i = 0; i < DIRCACHE_DIRS; i++) {
        if (dirs[i].path != NULL && strcmp(dirs[i].path, key) == 0) {
            dir_clear(&dirs[i]);
        }
    }
}


void
dircache_forget_all(void)
{
    size_t i;

    for (i = 0; i < DIRCACHE_DIRS; i++) {
        dir_clear(&dirs[i]);
    }
}


/* The place of the slash which ends the directory of a name, or NULL. */
static const char *
parent_slash(const char *key)
{
    size_t prefix = remdir_prefix(key);
    const char *slash = strrchr(key, '/');

    if (slash == NULL || slash < key + prefix || slash == key + prefix) {
        return NULL;
    }

    return slash;
}


void
dircache_forget_parent(const char *path)
{
    char key[PATH_MAX * 2];
    const char *slash;

    if (dircache_key(path, key, sizeof key) != 0) {
        return;
    }
    slash = parent_slash(key);
    if (slash == NULL) {
        return;
    }
    key[slash - key] = '\0';
    dircache_forget(key);
}


static const struct dircache_entry *
find_entry(const struct dircache_dir *dir, const char *name)
{
    size_t i;

    for (i = 0; i < dir->count; i++) {
        if (strcmp(dir->entry[i].name, name) == 0) {
            return &dir->entry[i];
        }
    }

    return NULL;
}


int
dircache_stat(const char *path, struct dircache_entry *entry, char *message,
              size_t size)
{
    char key[PATH_MAX * 2];
    const struct dircache_dir *dir;
    const char *slash;
    const struct dircache_entry *found;
    size_t prefix;

    message[0] = '\0';
    if (dircache_key(path, key, sizeof key) != 0) {
        snprintf(message, size, "the name is too long.");

        return 2;
    }
    prefix = remdir_prefix(key);
    dir = dircache_get(key);
    if (dir != NULL && dir->error[0] != '\0') {
        snprintf(message, size, "%s", dir->error);

        return 2;
    }
    if (dir != NULL) {
        found = find_entry(dir, ".");
        if (found != NULL) {
            *entry = *found;
            snprintf(entry->name, sizeof entry->name, "%s",
                     key[prefix + 1] == '\0' ? "/" :
                     strrchr(key, '/') + 1);

            return 0;
        }
    }
    slash = parent_slash(key);
    if (slash != NULL) {
        char parent[PATH_MAX * 2];

        snprintf(parent, sizeof parent, "%.*s", conv_int(slash - key), key);
        dir = dircache_get(parent);
        if (dir != NULL && dir->error[0] == '\0') {
            found = find_entry(dir, slash + 1);
            if (found == NULL) {
                snprintf(message, size, "No such file or directory");

                return 2;
            }
            *entry = *found;

            return 0;
        }
    }
    memset(entry, 0, sizeof *entry);
    snprintf(entry->name, sizeof entry->name, "%s",
             slash != NULL ? slash + 1 : "/");
    entry->type = '-';
    entry->mode = S_IFREG | 0644;
    entry->followed = '-';

    return 1;
}


int
dircache_take_ready(void)
{
    if (missed != 0 && generation != missed_at) {
        missed = 0;

        return 1;
    }

    return 0;
}


void
dircache_miss(const char *directory)
{
    if (want_function != NULL) {
        want_function(want_context, directory);
        missed = 1;
        missed_at = generation;
    }
}


void
dircache_set_want(dircache_want_fn function, void *context)
{
    want_function = function;
    want_context = context;
}


/* Whether the name starts with the text; with the case of the letters
 * ignored if asked. */
static int
starts_with(const char *name, const char *text, int fold)
{
    size_t length = strlen(text);
    size_t i;

    if (strlen(name) < length) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        char a = name[i];
        char b = text[i];

        if (fold != 0) {
            a = a >= 'A' && a <= 'Z' ? conv_char(a + 32) : a;
            b = b >= 'A' && b <= 'Z' ? conv_char(b + 32) : b;
        }
        if (a != b) {
            return 0;
        }
    }

    return 1;
}


static int
compare_names(const void *left, const void *right)
{
    char *const *a = left;
    char *const *b = right;

    return strcmp(*a, *b);
}


int
dircache_complete(void *context, const char *text, int dirs_only,
                  int ignore_case, struct completion *completion)
{
    const char *slash = strrchr(text, '/');
    size_t prefix = slash != NULL ? conv_size(slash - text) + 1 : 0;
    const char *base = text + prefix;
    char directory[PATH_MAX * 2];
    const struct dircache_dir *dir;
    size_t i;

    LMSB_UNUSED(context);
    completion->items = NULL;
    completion->count = 0;
    completion->fold = ignore_case != 0;

    /* A lone tilde completes to the home directory (the part after it is
     * listed when the person goes on). */
    if (remdir_prefix(text) != 0 &&
        strcmp(text + remdir_prefix(text), "~") == 0) {
        if (completion_add(completion, text, "/") != 0) {
            completion_free(completion);

            return 1;
        }

        return 0;
    }
    if (prefix == 0 || prefix >= sizeof directory ||
        prefix <= remdir_prefix(text)) {
        return 0;
    }
    memcpy(directory, text, prefix);
    directory[prefix] = '\0';
    dir = dircache_get(directory);
    if (dir != NULL && dir->error[0] != '\0') {
        return 0;
    }
    if (dir == NULL) {
        if (want_function != NULL) {
            want_function(want_context, directory);
            missed = 1;
            missed_at = generation;
        }

        return 0;
    }
    for (i = 0; i < dir->count; i++) {
        const struct dircache_entry *entry = &dir->entry[i];
        char full[PATH_MAX * 3];
        int is_dir = entry->type == 'd' ||
            (entry->type == 'l' && entry->followed == 'd');

        if (strcmp(entry->name, ".") == 0 || strcmp(entry->name, "..") == 0) {
            continue;
        }
        if (entry->name[0] == '.' && base[0] != '.') {
            continue;
        }
        if (starts_with(entry->name, base, ignore_case) == 0) {
            continue;
        }
        if (is_dir == 0 && dirs_only != 0) {
            continue;
        }
        snprintf(full, sizeof full, "%s%s", directory, entry->name);
        if (completion_add(completion, full, is_dir != 0 ? "/" : "") != 0) {
            completion_free(completion);

            return 1;
        }
    }
    if (completion->count > 1) {
        qsort(completion->items, completion->count,
              sizeof *completion->items, compare_names);
    }

    return 0;
}
