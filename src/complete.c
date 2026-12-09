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

#define _POSIX_C_SOURCE 200809L

#include "complete.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>


void
completion_free(struct completion *completion)
{
    size_t i;

    for (i = 0; i < completion->count; i++) {
        free(completion->items[i]);
    }
    free(completion->items);
    completion->items = NULL;
    completion->count = 0;
}


int
completion_add(struct completion *completion, const char *text,
               const char *suffix)
{
    char **items;
    char *copy;

    items = realloc(completion->items,
                    (completion->count + 1) * sizeof *items);
    if (items == NULL) {
        return 1;
    }
    completion->items = items;
    copy = malloc(strlen(text) + strlen(suffix) + 1);
    if (copy == NULL) {
        return 1;
    }
    strcpy(copy, text);
    strcat(copy, suffix);
    completion->items[completion->count] = copy;
    completion->count++;

    return 0;
}


static int
compare_strings(const void *a, const void *b)
{
    const char *const *first = a;
    const char *const *second = b;

    return strcmp(*first, *second);
}


/* The byte with the capital letters of ASCII made small. */
static char
fold_byte(char c)
{
    static const char lower[] = "abcdefghijklmnopqrstuvwxyz";

    if (c >= 'A' && c <= 'Z') {
        return lower[c - 'A'];
    }

    return c;
}


static int
is_name_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}


static int
is_name_part(char c)
{
    return is_name_start(c) != 0 || (c >= '0' && c <= '9');
}


/* Append the text to the output if there is room.  Returns nonzero if not. */
static int
append_text(char *out, size_t size, size_t *used, const char *text,
            size_t length)
{
    if (*used + length + 1 > size) {
        return 1;
    }
    memcpy(out + *used, text, length);
    *used += length;
    out[*used] = '\0';

    return 0;
}


int
complete_expand(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t at = 0;
    const char *home = getenv("HOME");

    if (size == 0) {
        return 1;
    }
    out[0] = '\0';
    if (text[0] == '~' && (text[1] == '/' || text[1] == '\0') &&
        home != NULL && home[0] != '\0') {
        if (append_text(out, size, &used, home, strlen(home)) != 0) {
            return 1;
        }
        at = 1;
    }
    while (text[at] != '\0') {
        const char *value = NULL;
        char name[256];
        size_t name_length = 0;
        size_t span = 0;

        if (text[at] == '$') {
            if (text[at + 1] == '{') {
                while (text[at + 2 + name_length] != '}' &&
                       text[at + 2 + name_length] != '\0') {
                    name_length++;
                }
                if (text[at + 2 + name_length] == '}' && name_length != 0 &&
                    name_length < sizeof name) {
                    memcpy(name, text + at + 2, name_length);
                    span = name_length + 3;
                }
            } else if (is_name_start(text[at + 1]) != 0) {
                while (is_name_part(text[at + 1 + name_length]) != 0 &&
                       name_length + 1 < sizeof name) {
                    name[name_length] = text[at + 1 + name_length];
                    name_length++;
                }
                span = name_length + 1;
            }
            if (span != 0) {
                name[name_length] = '\0';
                value = getenv(name);
            }
        }
        if (value != NULL) {
            if (append_text(out, size, &used, value, strlen(value)) != 0) {
                return 1;
            }
            at += span;
        } else {
            if (append_text(out, size, &used, text + at, 1) != 0) {
                return 1;
            }
            at++;
        }
    }

    return 0;
}


/* Whether the path names a directory (a link to one counts). */
static int
is_directory(const char *path)
{
    struct stat info;

    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}


/* The text is "~" or "$NAME" without a slash: it completes to the directory
 * it names, with a slash. */
static int
complete_bare(const char *text, struct completion *completion)
{
    char expanded[PATH_MAX];

    if (complete_expand(text, expanded, sizeof expanded) != 0 ||
        strcmp(expanded, text) == 0 || is_directory(expanded) == 0) {
        return 0;
    }

    return completion_add(completion, text, "/");
}


/* Whether the name starts with the base. */
static int
starts_with(const char *name, const char *base, int ignore_case)
{
    size_t length = strlen(base);

    if (ignore_case != 0) {
        return strncasecmp(name, base, length) == 0;
    }

    return strncmp(name, base, length) == 0;
}


static complete_remote_fn remote_function;
static void *remote_context;


void
complete_set_remote(complete_remote_fn function, void *context)
{
    remote_function = function;
    remote_context = context;
}


int
complete_path(const char *text, int dirs_only, int ignore_case,
              struct completion *completion)
{
    const char *slash = strrchr(text, '/');
    size_t prefix = slash != NULL ? strlen(text) - strlen(slash) + 1 : 0;
    const char *base = text + prefix;
    char directory[PATH_MAX];
    char shown[PATH_MAX];
    char path[PATH_MAX * 2];
    char full[PATH_MAX * 2];
    struct dirent *entry;
    DIR *stream;

    if (strncmp(text, "/ssh:", 5) == 0 && remote_function != NULL) {
        return remote_function(remote_context, text, dirs_only, ignore_case,
                               completion);
    }
    completion->items = NULL;
    completion->count = 0;
    completion->fold = ignore_case != 0;
    if (prefix >= sizeof shown) {
        return 0;
    }
    memcpy(shown, text, prefix);
    shown[prefix] = '\0';
    if (prefix == 0) {
        if (text[0] == '~' || text[0] == '$') {
            return complete_bare(text, completion);
        }
        snprintf(directory, sizeof directory, ".");
    } else if (complete_expand(shown, directory, sizeof directory) != 0) {
        return 0;
    }
    stream = opendir(directory);
    if (stream == NULL) {
        return 0;
    }
    if (strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
        snprintf(full, sizeof full, "%s../", shown);
        if (completion_add(completion, full, "") != 0) {
            closedir(stream);

            return 1;
        }
    }
    while ((entry = readdir(stream)) != NULL) {
        const char *name = entry->d_name;
        const char *suffix = "";

        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
            (name[0] == '.' && base[0] != '.') ||
            starts_with(name, base, ignore_case) == 0) {
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", directory, name);
        if (is_directory(path) != 0) {
            suffix = "/";
        } else if (dirs_only != 0) {
            continue;
        }
        snprintf(full, sizeof full, "%s%s", shown, name);
        if (completion_add(completion, full, suffix) != 0) {
            closedir(stream);
            completion_free(completion);

            return 1;
        }
    }
    closedir(stream);
    if (completion->count > 1) {
        qsort(completion->items, completion->count,
              sizeof *completion->items, compare_strings);
    }

    return 0;
}


int
completion_files(const char *text, struct completion *completion)
{
    return complete_path(text, 0, 0, completion);
}


int
completion_names(const char *text, char *const *names, size_t count,
                 struct completion *completion)
{
    size_t length = strlen(text);
    size_t i;
    size_t kept = 0;

    completion->items = NULL;
    completion->count = 0;
    completion->fold = 0;
    for (i = 0; i < count; i++) {
        if (strncmp(names[i], text, length) == 0 &&
            completion_add(completion, names[i], "") != 0) {
            completion_free(completion);

            return 1;
        }
    }
    if (completion->count > 1) {
        qsort(completion->items, completion->count,
              sizeof *completion->items, compare_strings);
    }
    for (i = 0; i < completion->count; i++) {
        if (kept > 0 && strcmp(completion->items[kept - 1],
                               completion->items[i]) == 0) {
            free(completion->items[i]);
        } else {
            completion->items[kept] = completion->items[i];
            kept++;
        }
    }
    completion->count = kept;

    return 0;
}


/* Whether two bytes are the same, with case ignored if asked. */
static int
same_byte(char a, char b, int fold)
{
    if (fold != 0) {
        return fold_byte(a) == fold_byte(b);
    }

    return a == b;
}


/* Shorten the length until it is at the start of a UTF-8 character. */
static size_t
cut_character(const char *text, size_t length)
{
    while (length > 0 && (text[length] & 0xc0) == 0x80) {
        length--;
    }

    return length;
}


size_t
completion_common(const struct completion *completion)
{
    size_t common;
    size_t i;

    if (completion->count == 0) {
        return 0;
    }
    common = strlen(completion->items[0]);
    for (i = 1; i < completion->count; i++) {
        size_t same = 0;

        while (same < common &&
               same_byte(completion->items[0][same],
                         completion->items[i][same], completion->fold) != 0) {
            same++;
        }
        common = same;
    }

    return cut_character(completion->items[0], common);
}


/* Whether the hay contains the needle, with case ignored. */
static int
contains_fold(const char *hay, const char *needle)
{
    size_t length = strlen(needle);

    if (length == 0) {
        return 1;
    }
    for (; hay[0] != '\0'; hay++) {
        if (strncasecmp(hay, needle, length) == 0) {
            return 1;
        }
    }

    return 0;
}


enum complete_class
complete_buffer_class(const char *typed, const struct complete_buffer *buffer)
{
    if (strncasecmp(buffer->name, typed, strlen(typed)) == 0) {
        return COMPLETE_PREFIX;
    }
    if (contains_fold(buffer->name, typed) != 0) {
        return COMPLETE_SUBSTRING;
    }
    if (buffer->path != NULL && contains_fold(buffer->path, typed) != 0) {
        return COMPLETE_PATH;
    }

    return COMPLETE_NONE;
}


struct ranked {
    int class;
    int exact;
    int current;
    unsigned long order;
    size_t index;
};


static int
compare_ranked(const void *a, const void *b)
{
    const struct ranked *first = a;
    const struct ranked *second = b;

    if (first->class != second->class) {
        return first->class < second->class ? -1 : 1;
    }
    if (first->exact != second->exact) {
        return first->exact > second->exact ? -1 : 1;
    }
    if (first->current != second->current) {
        return first->current < second->current ? -1 : 1;
    }
    if (first->order != second->order) {
        return first->order < second->order ? -1 : 1;
    }
    if (first->index != second->index) {
        return first->index < second->index ? -1 : 1;
    }

    return 0;
}


size_t
complete_buffers(const char *typed, const struct complete_buffer *buffers,
                 size_t count, size_t *out)
{
    struct ranked *list = malloc((count + 1) * sizeof *list);
    size_t found = 0;
    size_t i;

    if (list == NULL) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        enum complete_class class = complete_buffer_class(typed, &buffers[i]);

        if (class != COMPLETE_NONE) {
            list[found].class = class;
            list[found].exact = typed[0] != '\0' &&
                                strcmp(buffers[i].name, typed) == 0;
            list[found].current = buffers[i].current != 0;
            list[found].order = buffers[i].order;
            list[found].index = i;
            found++;
        }
    }
    qsort(list, found, sizeof *list, compare_ranked);
    for (i = 0; i < found; i++) {
        out[i] = list[i].index;
    }
    free(list);

    return found;
}


int
complete_buffer_text(const char *typed, const struct complete_buffer *buffers,
                     const size_t *ranked, size_t matches, char *out,
                     size_t size)
{
    size_t typed_length = strlen(typed);
    size_t first = matches;
    size_t common = 0;
    size_t i;

    if (size == 0) {
        return 1;
    }
    out[0] = '\0';
    for (i = 0; i < matches; i++) {
        const char *name = buffers[ranked[i]].name;

        if (strncasecmp(name, typed, typed_length) != 0) {
            continue;
        }
        if (first == matches) {
            first = i;
            common = strlen(name);
        } else {
            const char *start = buffers[ranked[first]].name;
            size_t same = 0;

            while (same < common && same_byte(start[same], name[same], 1)) {
                same++;
            }
            common = same;
        }
    }
    if (first == matches) {
        if (matches != 1) {
            return 0;
        }
        first = 0;
        common = strlen(buffers[ranked[0]].name);
    }
    common = cut_character(buffers[ranked[first]].name, common);
    if (common <= typed_length) {
        return 0;
    }
    if (common + 1 > size) {
        return 1;
    }
    memcpy(out, buffers[ranked[first]].name, common);
    out[common] = '\0';

    return 0;
}


void
complete_status_name(const char *name, const char *path, const char *cwd,
                     char *out, size_t size)
{
    char whole[PATH_MAX * 2];
    size_t length;
    size_t cwd_length = strlen(cwd);

    snprintf(out, size, "%s", name);
    if (path == NULL || path[0] == '\0') {
        return;
    }
    if (path[0] == '/') {
        snprintf(whole, sizeof whole, "%s", path);
    } else {
        snprintf(whole, sizeof whole, "%s/%s", cwd, path);
    }
    length = strlen(whole);
    while (length > 0 && whole[length - 1] != '/') {
        length--;
    }
    while (length > 1 && whole[length - 1] == '/') {
        length--;
    }
    whole[length] = '\0';
    while (cwd_length > 1 && cwd[cwd_length - 1] == '/') {
        cwd_length--;
    }
    if (length == cwd_length && strncmp(whole, cwd, length) == 0) {
        return;
    }
    snprintf(out, size, "%s  (%s)", name, whole);
}
