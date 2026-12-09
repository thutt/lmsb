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

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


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
