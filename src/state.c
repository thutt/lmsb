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

/*
 * The session state.  See state.h and docs/STATE-FORMAT.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "state.h"

#include "config.h"
#include "conv.h"
#include "unused.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TOKENS_MAX 8
#define NAME_MAX_LENGTH 32
#define POSITION_MAX 2000000000UL
#define SCRAP_CHUNK 2000

/* The sections which belong to this module. */
static const char *const reserved_sections[] = {
    "session", "files", "marks", "search", "history", "scrap"
};

/* Open a block of the given kind in an array which has "count" items in room
 * for "capacity"; "failed" is the statement to run if memory is short. */
#define ENSURE_ROOM(array, count, capacity, failed)                       \
    do {                                                                  \
        if ((count) == (capacity)) {                                      \
            size_t room_ = (capacity) * 2 + 8;                            \
            void *bigger_ = realloc((array), room_ * sizeof *(array));    \
                                                                          \
            if (bigger_ == NULL) {                                        \
                failed;                                                   \
            }                                                             \
            (array) = bigger_;                                            \
            (capacity) = room_;                                           \
        }                                                                 \
    } while (0)


/* ---- Small helpers ---- */

static char *
dup_text(const char *text, size_t length)
{
    char *copy = malloc(length + 1);

    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';

    return copy;
}


static char *
dup_string(const char *text)
{
    return dup_text(text, strlen(text));
}


/* Replace a text which a structure owns by a copy; returns nonzero if memory
 * is short (and then nothing changes). */
static int
replace_text(char **where, const char *text)
{
    char *copy = text != NULL ? dup_string(text) : NULL;

    if (text != NULL && copy == NULL) {
        return 1;
    }
    free(*where);
    *where = copy;

    return 0;
}


static int
list_add(struct state_list *list, const char *text, size_t length)
{
    char *copy;

    ENSURE_ROOM(list->items, list->count, list->capacity, return 1);
    copy = dup_text(text, length);
    if (copy == NULL) {
        return 1;
    }
    list->items[list->count] = copy;
    list->count++;

    return 0;
}


static void
list_remove(struct state_list *list, size_t index)
{
    free(list->items[index]);
    memmove(&list->items[index], &list->items[index + 1],
            (list->count - index - 1) * sizeof list->items[0]);
    list->count--;
}


static void
list_free(struct state_list *list)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        free(list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof *list);
}


static int
is_blank(char c)
{
    return c == ' ' || c == '\t';
}


static void
add_problem(struct session_state *state, int line, const char *format, ...)
    __attribute__((format(printf, 3, 4)));


static void
add_problem(struct session_state *state, int line, const char *format, ...)
{
    struct state_problem *problem;
    va_list arguments;

    ENSURE_ROOM(state->problems, state->problem_count,
                state->problem_capacity, return);
    problem = &state->problems[state->problem_count];
    problem->line = line;
    va_start(arguments, format);
    vsnprintf(problem->text, sizeof problem->text, format, arguments);
    va_end(arguments);
    state->problem_count++;
}


size_t
state_problem_count(const struct session_state *state)
{
    return state->problem_count;
}


const struct state_problem *
state_problem(const struct session_state *state, size_t index)
{
    return index < state->problem_count ? &state->problems[index] : NULL;
}


/* ---- Names ---- */

int
state_name_good(const char *name)
{
    size_t length = strlen(name);
    size_t i;

    if (length == 0 || length > NAME_MAX_LENGTH) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
              c == '-' || c == '_')) {
            return 0;
        }
    }

    return 1;
}


static int
contains_nocase(const char *text, const char *word)
{
    size_t length = strlen(word);
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        if (strncasecmp(text + i, word, length) == 0) {
            return 1;
        }
    }

    return 0;
}


int
state_name_secret(const char *name)
{
    return contains_nocase(name, "pass") != 0 ||
        contains_nocase(name, "secret") != 0 ||
        contains_nocase(name, "token") != 0 ||
        contains_nocase(name, "cred") != 0 ||
        contains_nocase(name, "auth") != 0;
}


static int
name_reserved(const char *name)
{
    size_t i;

    for (i = 0; i < sizeof reserved_sections / sizeof reserved_sections[0];
         i++) {
        if (strcmp(reserved_sections[i], name) == 0) {
            return 1;
        }
    }

    return 0;
}


/* ---- Life of the structure ---- */

void
state_init(struct session_state *state)
{
    memset(state, 0, sizeof *state);
}


static void
free_contents(struct session_state *state)
{
    size_t i;

    for (i = 0; i < state->file_count; i++) {
        free(state->files[i].path);
    }
    free(state->files);
    for (i = 0; i < state->mark_count; i++) {
        free(state->marks[i].path);
    }
    free(state->marks);
    free(state->last_path);
    free(state->search_pattern);
    free(state->search_replacement);
    for (i = 0; i < state->history_count; i++) {
        free(state->histories[i].name);
        list_free(&state->histories[i].entries);
    }
    free(state->histories);
    free(state->scrap_text);
    for (i = 0; i < state->section_count; i++) {
        free(state->sections[i].name);
        list_free(&state->sections[i].lines);
    }
    free(state->sections);
}


void
state_clear(struct session_state *state)
{
    char *project = state->project;
    struct state_problem *problems = state->problems;
    size_t problem_count = state->problem_count;
    size_t problem_capacity = state->problem_capacity;

    free_contents(state);
    memset(state, 0, sizeof *state);
    state->project = project;
    state->problems = problems;
    state->problem_count = problem_count;
    state->problem_capacity = problem_capacity;
}


void
state_free(struct session_state *state)
{
    free_contents(state);
    free(state->project);
    free(state->problems);
    memset(state, 0, sizeof *state);
}


int
state_set_project(struct session_state *state, const char *directory)
{
    size_t length = strlen(directory);
    char *copy;

    while (length > 1 && directory[length - 1] == '/') {
        length--;
    }
    copy = dup_text(directory, length);
    if (copy == NULL) {
        return 1;
    }
    free(state->project);
    state->project = copy;

    return 0;
}


/* ---- Where the file is ---- */

static int
exists_as_marker(const char *directory, const char *name)
{
    char path[PATH_MAX];
    struct stat info;
    int length = snprintf(path, sizeof path, "%s/%s", directory, name);

    if (length < 0 || conv_size(length) >= sizeof path) {
        return 0;
    }
    if (stat(path, &info) != 0) {
        return 0;
    }

    return strcmp(name, ".b") != 0 || S_ISDIR(info.st_mode) != 0;
}


int
state_find_project(const char *start, char *project, size_t size)
{
    char path[PATH_MAX];
    size_t length = strlen(start);

    if (length == 0 || length >= sizeof path) {
        return 1;
    }
    memcpy(path, start, length + 1);
    while (length > 1 && path[length - 1] == '/') {
        length--;
        path[length] = '\0';
    }
    for (;;) {
        char *slash;

        if (exists_as_marker(path, ".b") != 0 ||
            exists_as_marker(path, ".git") != 0) {
            break;
        }
        slash = strrchr(path, '/');
        if (slash == NULL || slash == path) {
            /* No marker anywhere above: the start is the project. */
            memcpy(path, start, strlen(start) + 1);
            length = strlen(path);
            while (length > 1 && path[length - 1] == '/') {
                length--;
                path[length] = '\0';
            }

            break;
        }
        *slash = '\0';
    }
    if (strlen(path) >= size) {
        return 1;
    }
    memcpy(project, path, strlen(path) + 1);

    return 0;
}


int
state_default_path(const char *project, const char *override, char *path,
                   size_t size)
{
    int length;

    if (override != NULL && override[0] != '\0') {
        length = snprintf(path, size, "%s", override);
    } else {
        length = snprintf(path, size, "%s/.b/session",
                          strcmp(project, "/") == 0 ? "" : project);
    }

    return length < 0 || conv_size(length) >= size;
}


/* ---- The parts ---- */

int
state_file_note(struct session_state *state, const char *path,
                unsigned long top_line, unsigned long top_column,
                unsigned long line, unsigned long column)
{
    struct state_file entry;
    size_t i;
    char *copy = dup_string(path);

    if (copy == NULL) {
        return 1;
    }
    entry.path = copy;
    entry.top_line = top_line != 0 ? top_line : 1;
    entry.top_column = top_column != 0 ? top_column : 1;
    entry.line = line != 0 ? line : 1;
    entry.column = column != 0 ? column : 1;
    for (i = 0; i < state->file_count; i++) {
        if (strcmp(state->files[i].path, path) == 0) {
            free(state->files[i].path);
            memmove(&state->files[1], &state->files[0],
                    i * sizeof state->files[0]);
            state->files[0] = entry;

            return 0;
        }
    }
    ENSURE_ROOM(state->files, state->file_count, state->file_capacity,
                free(copy);
                return 1);
    if (state->file_count == STATE_MAX_FILES) {
        free(state->files[state->file_count - 1].path);
        state->file_count--;
    }
    memmove(&state->files[1], &state->files[0],
            state->file_count * sizeof state->files[0]);
    state->files[0] = entry;
    state->file_count++;

    return 0;
}


int
state_file_drop(struct session_state *state, const char *path)
{
    size_t i;

    for (i = 0; i < state->file_count; i++) {
        if (strcmp(state->files[i].path, path) == 0) {
            free(state->files[i].path);
            memmove(&state->files[i], &state->files[i + 1],
                    (state->file_count - i - 1) * sizeof state->files[0]);
            state->file_count--;

            return 0;
        }
    }

    return 1;
}


int
state_mark_set(struct session_state *state, int number, const char *path,
               unsigned long line, unsigned long column)
{
    size_t i;
    char *copy;

    if (number < 0 || number >= STATE_MAX_MARKS) {
        return 1;
    }
    copy = dup_string(path);
    if (copy == NULL) {
        return 1;
    }
    for (i = 0; i < state->mark_count; i++) {
        if (state->marks[i].number == number) {
            free(state->marks[i].path);
            state->marks[i].path = copy;
            state->marks[i].line = line != 0 ? line : 1;
            state->marks[i].column = column != 0 ? column : 1;

            return 0;
        }
    }
    ENSURE_ROOM(state->marks, state->mark_count, state->mark_capacity,
                free(copy);
                return 1);
    state->marks[state->mark_count].number = number;
    state->marks[state->mark_count].path = copy;
    state->marks[state->mark_count].line = line != 0 ? line : 1;
    state->marks[state->mark_count].column = column != 0 ? column : 1;
    state->mark_count++;

    return 0;
}


const struct state_mark *
state_mark_get(const struct session_state *state, int number)
{
    size_t i;

    for (i = 0; i < state->mark_count; i++) {
        if (state->marks[i].number == number) {
            return &state->marks[i];
        }
    }

    return NULL;
}


int
state_mark_clear(struct session_state *state, int number)
{
    size_t i;

    for (i = 0; i < state->mark_count; i++) {
        if (state->marks[i].number == number) {
            free(state->marks[i].path);
            memmove(&state->marks[i], &state->marks[i + 1],
                    (state->mark_count - i - 1) * sizeof state->marks[0]);
            state->mark_count--;

            return 0;
        }
    }

    return 1;
}


int
state_last_set(struct session_state *state, const char *path,
               unsigned long line, unsigned long column)
{
    if (replace_text(&state->last_path, path) != 0) {
        return 1;
    }
    state->has_last = 1;
    state->last_line = line != 0 ? line : 1;
    state->last_column = column != 0 ? column : 1;

    return 0;
}


int
state_search_set(struct session_state *state, const char *pattern,
                 const char *replacement, int regex, int case_sensitive,
                 int block, int backward)
{
    char *new_pattern = dup_string(pattern);
    char *new_replacement = dup_string(replacement);

    if (new_pattern == NULL || new_replacement == NULL) {
        free(new_pattern);
        free(new_replacement);

        return 1;
    }
    free(state->search_pattern);
    free(state->search_replacement);
    state->search_pattern = new_pattern;
    state->search_replacement = new_replacement;
    state->has_search = 1;
    state->search_regex = regex != 0;
    state->search_case = case_sensitive != 0;
    state->search_block = block != 0;
    state->search_backward = backward != 0;

    return 0;
}


static struct state_history *
find_history(const struct session_state *state, const char *name)
{
    size_t i;

    for (i = 0; i < state->history_count; i++) {
        if (strcmp(state->histories[i].name, name) == 0) {
            return &state->histories[i];
        }
    }

    return NULL;
}


int
state_history_add(struct session_state *state, const char *name,
                  const char *text)
{
    struct state_history *history;
    size_t i;

    if (state_name_good(name) == 0) {
        return 1;
    }
    if (state_name_secret(name) != 0 || strchr(text, '\n') != NULL ||
        strchr(text, '\r') != NULL) {
        return 2;
    }
    if (text[0] == '\0') {
        return 0;
    }
    history = find_history(state, name);
    if (history == NULL) {
        char *copy;

        if (state->history_count == STATE_MAX_HISTORIES) {
            return 3;
        }
        ENSURE_ROOM(state->histories, state->history_count,
                    state->history_capacity, return 3);
        copy = dup_string(name);
        if (copy == NULL) {
            return 3;
        }
        history = &state->histories[state->history_count];
        memset(history, 0, sizeof *history);
        history->name = copy;
        state->history_count++;
    }
    for (i = 0; i < history->entries.count; i++) {
        if (strcmp(history->entries.items[i], text) == 0) {
            list_remove(&history->entries, i);
            break;
        }
    }
    if (list_add(&history->entries, text, strlen(text)) != 0) {
        return 3;
    }
    while (history->entries.count > (state->history_limit != 0 ?
                                     state->history_limit :
                                     STATE_MAX_HISTORY)) {
        list_remove(&history->entries, 0);
    }

    return 0;
}


const struct state_list *
state_history_get(const struct session_state *state, const char *name)
{
    const struct state_history *history = find_history(state, name);

    return history != NULL ? &history->entries : NULL;
}


int
state_scrap_set(struct session_state *state, const char *type,
                const char *bytes, size_t length)
{
    char *copy;
    size_t kept = length;
    int truncated = 0;

    if (state_name_good(type) == 0 ||
        strlen(type) >= sizeof state->scrap_type) {
        return 1;
    }
    if (kept > STATE_SCRAP_LIMIT) {
        kept = STATE_SCRAP_LIMIT;
        truncated = 1;
        /* Do not cut a UTF-8 character in two: back up to its first byte. */
        while (kept > 0 && (bytes[kept] & 0xc0) == 0x80) {
            kept--;
        }
    }
    copy = dup_text(bytes, kept);
    if (copy == NULL) {
        return 1;
    }
    free(state->scrap_text);
    state->scrap_text = copy;
    state->scrap_length = kept;
    state->scrap_truncated = truncated;
    state->has_scrap = 1;
    snprintf(state->scrap_type, sizeof state->scrap_type, "%s", type);

    return 0;
}


void
state_scrap_clear(struct session_state *state)
{
    free(state->scrap_text);
    state->scrap_text = NULL;
    state->scrap_length = 0;
    state->scrap_truncated = 0;
    state->has_scrap = 0;
    state->scrap_type[0] = '\0';
}


static struct state_section *
find_section(const struct session_state *state, const char *name)
{
    size_t i;

    for (i = 0; i < state->section_count; i++) {
        if (strcmp(state->sections[i].name, name) == 0) {
            return &state->sections[i];
        }
    }

    return NULL;
}


const struct state_section *
state_section_get(const struct session_state *state, const char *name)
{
    return find_section(state, name);
}


/* Find or make a section; NULL if memory is short. */
static struct state_section *
make_section(struct session_state *state, const char *name)
{
    struct state_section *section = find_section(state, name);
    char *copy;

    if (section != NULL) {
        return section;
    }
    ENSURE_ROOM(state->sections, state->section_count,
                state->section_capacity, return NULL);
    copy = dup_string(name);
    if (copy == NULL) {
        return NULL;
    }
    section = &state->sections[state->section_count];
    memset(section, 0, sizeof *section);
    section->name = copy;
    state->section_count++;

    return section;
}


static void
remove_section(struct session_state *state, const char *name)
{
    size_t i;

    for (i = 0; i < state->section_count; i++) {
        if (strcmp(state->sections[i].name, name) == 0) {
            free(state->sections[i].name);
            list_free(&state->sections[i].lines);
            memmove(&state->sections[i], &state->sections[i + 1],
                    (state->section_count - i - 1) *
                    sizeof state->sections[0]);
            state->section_count--;

            return;
        }
    }
}


int
state_section_set(struct session_state *state, const char *name,
                  const char *const *lines, size_t count)
{
    struct state_section *section;
    struct state_list fresh;
    size_t i;

    if (state_name_good(name) == 0 || name_reserved(name) != 0) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        size_t length = strlen(lines[i]);

        size_t k;

        if (length == 0 || lines[i][0] == '[' ||
            is_blank(lines[i][length - 1]) != 0) {
            return 1;
        }
        /* The file stays plain ASCII text: tab and the printable ones. */
        for (k = 0; k < length; k++) {
            if ((lines[i][k] < 0x20 && lines[i][k] != '\t') ||
                lines[i][k] >= 0x7f) {
                return 1;
            }
        }
    }
    memset(&fresh, 0, sizeof fresh);
    for (i = 0; i < count; i++) {
        if (list_add(&fresh, lines[i], strlen(lines[i])) != 0) {
            list_free(&fresh);

            return 2;
        }
    }
    if (count == 0) {
        remove_section(state, name);

        return 0;
    }
    section = make_section(state, name);
    if (section == NULL) {
        list_free(&fresh);

        return 2;
    }
    list_free(&section->lines);
    section->lines = fresh;

    return 0;
}


/* ---- Writing ---- */

struct out {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};


static void
out_reserve(struct out *out, size_t more)
{
    if (out->failed != 0) {
        return;
    }
    if (out->length + more + 1 > out->capacity) {
        size_t capacity = (out->length + more + 1) * 2;
        char *bigger = realloc(out->data, capacity);

        if (bigger == NULL) {
            out->failed = 1;

            return;
        }
        out->data = bigger;
        out->capacity = capacity;
    }
}


static void
out_put(struct out *out, const char *text)
{
    size_t length = strlen(text);

    out_reserve(out, length);
    if (out->failed != 0) {
        return;
    }
    memcpy(out->data + out->length, text, length + 1);
    out->length += length;
}


static void
out_quoted(struct out *out, const char *bytes, size_t length)
{
    size_t needed = config_quote(bytes, length, 1, NULL, 0);

    out_reserve(out, needed);
    if (out->failed != 0) {
        return;
    }
    config_quote(bytes, length, 1, out->data + out->length, needed + 1);
    out->length += needed;
}


static void
out_number(struct out *out, unsigned long long number)
{
    char text[32];

    snprintf(text, sizeof text, "%llu", number);
    out_put(out, text);
}


static void
out_header(struct out *out, const char *name)
{
    if (out->length > 0) {
        out_put(out, "\n");
    }
    out_put(out, "[");
    out_put(out, name);
    out_put(out, "]\n");
}


/* The path as the file holds it: relative to the project where it lies
 * inside the project. */
static const char *
stored_path(const struct session_state *state, const char *path)
{
    size_t length;

    if (state->project == NULL) {
        return path;
    }
    length = strlen(state->project);
    if (length > 1 && strncmp(path, state->project, length) == 0 &&
        path[length] == '/' && path[length + 1] != '\0' &&
        path[length + 1] != '/') {
        return path + length + 1;
    }

    return path;
}


static void
out_path_item(struct out *out, const char *key,
              const struct session_state *state, const char *path)
{
    out_put(out, key);
    out_put(out, "=");
    out_quoted(out, stored_path(state, path), strlen(stored_path(state, path)));
}


static void
out_pair(struct out *out, const char *key, unsigned long first,
         unsigned long second)
{
    out_put(out, " ");
    out_put(out, key);
    out_put(out, "=");
    out_number(out, first);
    out_put(out, ",");
    out_number(out, second);
}


/* Write the lines which lmsb did not understand in a known section. */
static void
out_extras(struct out *out, const struct session_state *state, const char *name)
{
    const struct state_section *section = find_section(state, name);
    size_t i;

    if (section == NULL) {
        return;
    }
    for (i = 0; i < section->lines.count; i++) {
        out_put(out, section->lines.items[i]);
        out_put(out, "\n");
    }
}


static int
has_extras(const struct session_state *state, const char *name)
{
    const struct state_section *section = find_section(state, name);

    return section != NULL && section->lines.count > 0;
}


static void
write_scrap(struct out *out, const struct session_state *state)
{
    size_t start = 0;

    out_header(out, "scrap");
    out_put(out, "type=");
    out_put(out, state->scrap_type);
    out_put(out, "\n");
    if (state->scrap_truncated != 0) {
        out_put(out, "truncated=1\n");
    }
    while (start < state->scrap_length) {
        size_t end = start;

        while (end < state->scrap_length && end - start < SCRAP_CHUNK &&
               state->scrap_text[end] != '\n') {
            end++;
        }
        if (end < state->scrap_length && state->scrap_text[end] == '\n') {
            end++;
        }
        out_put(out, "text=");
        out_quoted(out, state->scrap_text + start, end - start);
        out_put(out, "\n");
        start = end;
    }
    out_extras(out, state, "scrap");
}


char *
state_text_parts(const struct session_state *state, long long now,
                 unsigned int parts, size_t *length)
{
    struct out out = { NULL, 0, 0, 0 };
    size_t i;
    size_t j;
    int wrote;
    int bookmarks = (parts & STATE_PART_BOOKMARKS) != 0 ? 1 : 0;
    int last = (parts & STATE_PART_LAST) != 0 ? 1 : 0;

    out_header(&out, "session");
    out_put(&out, "version=");
    out_number(&out, STATE_VERSION);
    out_put(&out, "\nsaved=");
    out_number(&out, now < 0 ? 0 : conv_ull(now));
    out_put(&out, "\n");
    if ((parts & STATE_PART_PROJECT) != 0 && state->project != NULL) {
        out_put(&out, "project=");
        out_quoted(&out, state->project, strlen(state->project));
        out_put(&out, "\n");
    }
    if ((parts & STATE_PART_FILES) != 0) {
        out_extras(&out, state, "session");
    }

    if ((parts & STATE_PART_FILES) != 0 &&
        (state->file_count > 0 || has_extras(state, "files") != 0)) {
        out_header(&out, "files");
        for (i = 0; i < state->file_count; i++) {
            out_path_item(&out, "file", state, state->files[i].path);
            if ((parts & STATE_PART_PLACES) != 0) {
                out_pair(&out, "top", state->files[i].top_line,
                         state->files[i].top_column);
                out_pair(&out, "cursor", state->files[i].line,
                         state->files[i].column);
            }
            out_put(&out, "\n");
        }
        out_extras(&out, state, "files");
    }
    if ((bookmarks != 0 && state->mark_count > 0) ||
        (last != 0 && state->has_last != 0) ||
        ((bookmarks != 0 || last != 0) && has_extras(state, "marks") != 0)) {
        out_header(&out, "marks");
        for (i = 0; bookmarks != 0 && i < state->mark_count; i++) {
            out_put(&out, "bookmark=");
            out_number(&out, conv_ull(state->marks[i].number));
            out_put(&out, " path=");
            out_quoted(&out, stored_path(state, state->marks[i].path),
                       strlen(stored_path(state, state->marks[i].path)));
            out_pair(&out, "at", state->marks[i].line,
                     state->marks[i].column);
            out_put(&out, "\n");
        }
        if (last != 0 && state->has_last != 0) {
            out_path_item(&out, "last", state, state->last_path);
            out_pair(&out, "at", state->last_line, state->last_column);
            out_put(&out, "\n");
        }
        out_extras(&out, state, "marks");
    }
    if ((parts & STATE_PART_SEARCH) != 0 &&
        (state->has_search != 0 || has_extras(state, "search") != 0)) {
        out_header(&out, "search");
        if (state->has_search != 0) {
            out_put(&out, "pattern=");
            out_quoted(&out, state->search_pattern,
                       strlen(state->search_pattern));
            out_put(&out, " replacement=");
            out_quoted(&out, state->search_replacement,
                       strlen(state->search_replacement));
            out_put(&out, state->search_regex != 0 ? " regex=1" : " regex=0");
            out_put(&out, state->search_case != 0 ? " case=1" : " case=0");
            out_put(&out, state->search_block != 0 ? " block=1" : " block=0");
            out_put(&out, state->search_backward != 0 ? " backward=1" :
                    " backward=0");
            out_put(&out, "\n");
        }
        out_extras(&out, state, "search");
    }
    wrote = 0;
    for (i = 0; (parts & STATE_PART_HISTORY) != 0 &&
             i < state->history_count; i++) {
        const struct state_history *history = &state->histories[i];

        if (state_name_secret(history->name) != 0 ||
            history->entries.count == 0) {
            continue;
        }
        if (wrote == 0) {
            out_header(&out, "history");
            wrote = 1;
        }
        for (j = 0; j < history->entries.count; j++) {
            out_put(&out, history->name);
            out_put(&out, "=");
            out_quoted(&out, history->entries.items[j],
                       strlen(history->entries.items[j]));
            out_put(&out, "\n");
        }
    }
    if (wrote == 0 && (parts & STATE_PART_HISTORY) != 0 &&
        has_extras(state, "history") != 0) {
        out_header(&out, "history");
        wrote = 1;
    }
    if (wrote != 0) {
        out_extras(&out, state, "history");
    }
    if ((parts & STATE_PART_SCRAP) == 0) {
        /* The scrap is not part of this file. */
    } else if (state->has_scrap != 0) {
        write_scrap(&out, state);
    } else if (has_extras(state, "scrap") != 0) {
        out_header(&out, "scrap");
        out_extras(&out, state, "scrap");
    }
    for (i = 0; (parts & STATE_PART_SECTIONS) != 0 &&
             i < state->section_count; i++) {
        if (name_reserved(state->sections[i].name) != 0 ||
            state->sections[i].lines.count == 0) {
            continue;
        }
        out_header(&out, state->sections[i].name);
        for (j = 0; j < state->sections[i].lines.count; j++) {
            out_put(&out, state->sections[i].lines.items[j]);
            out_put(&out, "\n");
        }
    }
    if (out.failed != 0) {
        free(out.data);

        return NULL;
    }
    *length = out.length;

    return out.data;
}


char *
state_text(const struct session_state *state, long long now, size_t *length)
{
    return state_text_parts(state, now, STATE_PART_ALL, length);
}


enum state_status
state_save(struct session_state *state, const char *path, long long now,
           char *message, size_t size)
{
    size_t length = 0;
    char *text;
    int result;

    message[0] = '\0';
    if (state->newer != 0) {
        snprintf(message, size, "%s: the state file has a newer version and "
                 "is not overwritten.", path);

        return STATE_NEWER;
    }
    text = state_text(state, now, &length);
    if (text == NULL) {
        snprintf(message, size, "%s: out of memory", path);

        return STATE_ERROR;
    }
    result = config_write_atomic(path, text, length, message, size);
    free(text);
    if (result != 0) {
        return STATE_ERROR;
    }
    state->has_time = 1;
    state->saved = now;

    return STATE_OK;
}


/* ---- Reading ---- */

struct token {
    char key[40];
    char *value;
    size_t length;
};


static void
free_tokens(struct token *tokens, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(tokens[i].value);
    }
}


static int
key_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
        c == '-' || c == '_';
}


/*
 * Split a line into tokens "key=value".  A value is a quoted string or a run
 * of characters up to a blank.  Returns zero on success, 1 with a sentence in
 * "why" for a line which is not of that form, and 2 if memory is short.
 */
static int
tokenize(const char *line, struct token *tokens, size_t *count, char *why,
         size_t why_size)
{
    const char *p = line;

    *count = 0;
    for (;;) {
        struct token *token;
        size_t key_length = 0;

        while (is_blank(*p) != 0) {
            p++;
        }
        if (*p == '\0') {
            return 0;
        }
        if (*count == TOKENS_MAX) {
            snprintf(why, why_size, "too many items on the line");
            free_tokens(tokens, *count);
            *count = 0;

            return 1;
        }
        token = &tokens[*count];
        while (key_char(p[key_length]) != 0 && key_length < sizeof token->key -
               1) {
            token->key[key_length] = p[key_length];
            key_length++;
        }
        token->key[key_length] = '\0';
        if (key_length == 0 || p[key_length] != '=') {
            snprintf(why, why_size, "an item is not of the form key=value");
            free_tokens(tokens, *count);
            *count = 0;

            return 1;
        }
        p += key_length + 1;
        token->value = NULL;
        if (*p == '"') {
            const char *end = NULL;
            int result = config_unquote(p, &token->value, &token->length,
                                        &end);

            if (result != 0) {
                snprintf(why, why_size, result == 1 ?
                         "a quoted string is not well formed" :
                         "out of memory");
                free_tokens(tokens, *count);
                *count = 0;

                return result;
            }
            if (*end != '\0' && is_blank(*end) == 0) {
                free(token->value);
                snprintf(why, why_size, "text follows a quoted string");
                free_tokens(tokens, *count);
                *count = 0;

                return 1;
            }
            p = end;
        } else {
            size_t length = 0;

            while (p[length] != '\0' && is_blank(p[length]) == 0) {
                length++;
            }
            token->value = dup_text(p, length);
            if (token->value == NULL) {
                free_tokens(tokens, *count);
                *count = 0;

                return 2;
            }
            token->length = length;
            p += length;
        }
        (*count)++;
    }
}


static const struct token *
find_token(const struct token *tokens, size_t count, const char *key)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (strcmp(tokens[i].key, key) == 0) {
            return &tokens[i];
        }
    }

    return NULL;
}


/* A text value, with no NUL byte in it. */
static int
token_is_text(const struct token *token)
{
    return strlen(token->value) == token->length;
}


/* "LINE,COLUMN", both at least one; returns nonzero if it is not that. */
static int
parse_pair(const char *text, unsigned long *first, unsigned long *second)
{
    char *end = NULL;
    unsigned long a;
    unsigned long b;

    if (text[0] < '0' || text[0] > '9') {
        return 1;
    }
    errno = 0;
    a = strtoul(text, &end, 10);
    if (errno != 0 || *end != ',' || end[1] < '0' || end[1] > '9') {
        return 1;
    }
    b = strtoul(end + 1, &end, 10);
    if (errno != 0 || *end != '\0' || a == 0 || b == 0 || a > POSITION_MAX ||
        b > POSITION_MAX) {
        return 1;
    }
    *first = a;
    *second = b;

    return 0;
}


static int
parse_whole(const char *text, unsigned long long limit,
            unsigned long long *out)
{
    char *end = NULL;
    unsigned long long number;

    if (text[0] < '0' || text[0] > '9') {
        return 1;
    }
    errno = 0;
    number = strtoull(text, &end, 10);
    if (errno != 0 || *end != '\0' || number > limit) {
        return 1;
    }
    *out = number;

    return 0;
}


/* The whole path of a stored one. */
static char *
whole_path(const struct session_state *state, const char *stored)
{
    size_t length = strlen(stored);
    size_t project;
    char *path;

    if (stored[0] == '/' || state->project == NULL) {
        return dup_text(stored, length);
    }
    project = strlen(state->project);
    path = malloc(project + length + 2);
    if (path == NULL) {
        return NULL;
    }
    memcpy(path, state->project, project);
    path[project] = '/';
    if (project == 1 && state->project[0] == '/') {
        project = 0;
        path[0] = '/';
    }
    memcpy(path + project + 1, stored, length + 1);

    return path;
}


/* Keep a line which lmsb does not understand, in the section of the same name.
 * Returns nonzero if memory is short. */
static int
keep_line(struct session_state *state, const char *section, const char *line)
{
    struct state_section *kept = make_section(state, section);

    if (kept == NULL) {
        return 1;
    }

    return list_add(&kept->lines, line, strlen(line));
}


/*
 * Handle one line of a known section.  Result: 0 for done (also for a line
 * which was bad and was reported), 1 for a line of a kind which lmsb does not
 * know (the caller keeps it), 2 if memory is short.
 */
typedef int (*line_handler)(struct session_state *state,
                            const struct token *tokens, size_t count,
                            int number);


static int
handle_session(struct session_state *state, const struct token *tokens,
               size_t count, int number)
{
    unsigned long long value = 0;

    if (strcmp(tokens[0].key, "version") == 0 && count == 1) {
        if (parse_whole(tokens[0].value, 1000000, &value) != 0) {
            add_problem(state, number, "the version is not a number; version "
                        "%d is assumed", STATE_VERSION);

            return 0;
        }
        if (value > STATE_VERSION) {
            state->newer = 1;
        }

        return 0;
    }
    if (strcmp(tokens[0].key, "project") == 0 && count == 1) {
        /* The name of the project is only there to find a collision of the
         * hash in the name of the file; the state directory checks it. */
        return 0;
    }
    if (strcmp(tokens[0].key, "saved") == 0 && count == 1) {
        if (parse_whole(tokens[0].value, 99999999999ULL, &value) != 0) {
            add_problem(state, number, "the time of saving is not a number");

            return 0;
        }
        state->has_time = 1;
        state->saved = conv_i64(value);

        return 0;
    }

    return 1;
}


static int
handle_files(struct session_state *state, const struct token *tokens,
             size_t count, int number)
{
    unsigned long top_line = 1;
    unsigned long top_column = 1;
    unsigned long line = 1;
    unsigned long column = 1;
    const struct token *item;
    char *path;

    if (strcmp(tokens[0].key, "file") != 0) {
        return 1;
    }
    if (token_is_text(&tokens[0]) == 0 || tokens[0].value[0] == '\0') {
        add_problem(state, number, "the file name is empty or holds a NUL "
                    "byte; the line is skipped");

        return 0;
    }
    item = find_token(tokens, count, "top");
    if (item != NULL && parse_pair(item->value, &top_line, &top_column) != 0) {
        add_problem(state, number, "'top' is not LINE,COLUMN; the line is "
                    "skipped");

        return 0;
    }
    item = find_token(tokens, count, "cursor");
    if (item != NULL && parse_pair(item->value, &line, &column) != 0) {
        add_problem(state, number, "'cursor' is not LINE,COLUMN; the line "
                    "is skipped");

        return 0;
    }
    if (state->file_count >= STATE_MAX_FILES) {
        add_problem(state, number, "there are more than %d files; the line "
                    "is skipped", STATE_MAX_FILES);

        return 0;
    }
    path = whole_path(state, tokens[0].value);
    if (path == NULL) {
        return 2;
    }
    /* The file lists the current file first; add at the end to keep that. */
    ENSURE_ROOM(state->files, state->file_count, state->file_capacity,
                free(path);
                return 2);
    state->files[state->file_count].path = path;
    state->files[state->file_count].top_line = top_line;
    state->files[state->file_count].top_column = top_column;
    state->files[state->file_count].line = line;
    state->files[state->file_count].column = column;
    state->file_count++;

    return 0;
}


static int
handle_marks(struct session_state *state, const struct token *tokens,
             size_t count, int number)
{
    unsigned long line = 1;
    unsigned long column = 1;
    unsigned long long which = 0;
    const struct token *item;
    const struct token *path_item;
    char *path;
    int result;

    if (strcmp(tokens[0].key, "bookmark") != 0 &&
        strcmp(tokens[0].key, "last") != 0) {
        return 1;
    }
    item = find_token(tokens, count, "at");
    if (item == NULL || parse_pair(item->value, &line, &column) != 0) {
        add_problem(state, number, "the place 'at=LINE,COLUMN' is missing or "
                    "bad; the line is skipped");

        return 0;
    }
    if (strcmp(tokens[0].key, "last") == 0) {
        path_item = &tokens[0];
    } else {
        path_item = find_token(tokens, count, "path");
        if (parse_whole(tokens[0].value, STATE_MAX_MARKS - 1, &which) != 0) {
            add_problem(state, number, "the bookmark number is not from 0 to "
                        "%d; the line is skipped", STATE_MAX_MARKS - 1);

            return 0;
        }
    }
    if (path_item == NULL || token_is_text(path_item) == 0 ||
        path_item->value[0] == '\0') {
        add_problem(state, number, "the path is missing or bad; the line is "
                    "skipped");

        return 0;
    }
    path = whole_path(state, path_item->value);
    if (path == NULL) {
        return 2;
    }
    if (strcmp(tokens[0].key, "last") == 0) {
        result = state_last_set(state, path, line, column);
    } else {
        result = state_mark_set(state, conv_uint_to_int(which), path, line,
                                column);
    }
    free(path);

    return result != 0 ? 2 : 0;
}


static int
handle_search(struct session_state *state, const struct token *tokens,
              size_t count, int number)
{
    static const char *const known[] = {
        "pattern", "replacement", "regex", "case", "block", "backward"
    };
    const struct token *pattern = find_token(tokens, count, "pattern");
    const struct token *replacement = find_token(tokens, count,
                                                 "replacement");
    int flags[4] = { 0, 1, 0, 0 };
    static const char *const flag_names[4] = {
        "regex", "case", "block", "backward"
    };
    size_t i;
    int result;
    int is_known = 0;

    for (i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (strcmp(tokens[0].key, known[i]) == 0) {
            is_known = 1;
        }
    }
    if (is_known == 0) {
        return 1;
    }
    if (pattern == NULL || token_is_text(pattern) == 0 ||
        (replacement != NULL && token_is_text(replacement) == 0)) {
        add_problem(state, number, "the search line has no good pattern; the "
                    "line is skipped");

        return 0;
    }
    for (i = 0; i < 4; i++) {
        const struct token *flag = find_token(tokens, count, flag_names[i]);

        if (flag == NULL) {
            continue;
        }
        if (strcmp(flag->value, "0") != 0 && strcmp(flag->value, "1") != 0) {
            add_problem(state, number, "'%s' must be 0 or 1; the line is "
                        "skipped", flag_names[i]);

            return 0;
        }
        flags[i] = flag->value[0] == '1';
    }
    result = state_search_set(state, pattern->value,
                              replacement != NULL ? replacement->value : "",
                              flags[0], flags[1], flags[2], flags[3]);

    return result != 0 ? 2 : 0;
}


static int
handle_history(struct session_state *state, const struct token *tokens,
               size_t count, int number)
{
    int result;

    if (count != 1) {
        return 1;
    }
    if (state_name_secret(tokens[0].key) != 0) {
        add_problem(state, number, "the history '%s' may hold secrets and is "
                    "dropped", tokens[0].key);

        return 0;
    }
    if (token_is_text(&tokens[0]) == 0) {
        add_problem(state, number, "a history entry holds a NUL byte; the "
                    "line is skipped");

        return 0;
    }
    result = state_history_add(state, tokens[0].key, tokens[0].value);
    if (result == 3) {
        return 2;
    }
    if (result != 0) {
        add_problem(state, number, "the history entry is not accepted; the "
                    "line is skipped");
    }

    return 0;
}


static int
handle_scrap(struct session_state *state, const struct token *tokens,
             size_t count, int number)
{
    LMSB_UNUSED(count);
    if (strcmp(tokens[0].key, "type") == 0) {
        if (state_name_good(tokens[0].value) == 0 ||
            strlen(tokens[0].value) >= sizeof state->scrap_type) {
            add_problem(state, number, "the scrap type is not a good word; "
                        "the line is skipped");

            return 0;
        }
        snprintf(state->scrap_type, sizeof state->scrap_type, "%s",
                 tokens[0].value);
        state->has_scrap = 1;

        return 0;
    }
    if (strcmp(tokens[0].key, "truncated") == 0) {
        state->scrap_truncated = strcmp(tokens[0].value, "1") == 0;

        return 0;
    }
    if (strcmp(tokens[0].key, "text") == 0) {
        char *bigger;

        if (state->scrap_length + tokens[0].length > STATE_SCRAP_LIMIT * 2) {
            add_problem(state, number, "the scrap is too long; the line is "
                        "skipped");

            return 0;
        }
        bigger = realloc(state->scrap_text,
                         state->scrap_length + tokens[0].length + 1);
        if (bigger == NULL) {
            return 2;
        }
        memcpy(bigger + state->scrap_length, tokens[0].value,
               tokens[0].length);
        state->scrap_length += tokens[0].length;
        bigger[state->scrap_length] = '\0';
        state->scrap_text = bigger;
        if (state->has_scrap == 0) {
            state->has_scrap = 1;
            snprintf(state->scrap_type, sizeof state->scrap_type, "stream");
        }

        return 0;
    }

    return 1;
}


static line_handler
handler_for(const char *section)
{
    if (strcmp(section, "session") == 0) {
        return handle_session;
    }
    if (strcmp(section, "files") == 0) {
        return handle_files;
    }
    if (strcmp(section, "marks") == 0) {
        return handle_marks;
    }
    if (strcmp(section, "search") == 0) {
        return handle_search;
    }
    if (strcmp(section, "history") == 0) {
        return handle_history;
    }
    if (strcmp(section, "scrap") == 0) {
        return handle_scrap;
    }

    return NULL;
}


/* One line of text; "section" is the current section, or NULL before the first
 * header, and "skip" is nonzero in a section whose header was bad. */
static int
parse_one(struct session_state *state, char *line, int number, char *section,
          size_t section_size, int *skip)
{
    char *start = line;
    size_t length;

    while (is_blank(*start) != 0) {
        start++;
    }
    length = strlen(start);
    while (length > 0 && is_blank(start[length - 1]) != 0) {
        length--;
    }
    start[length] = '\0';
    if (start[0] == '[') {
        char name[NAME_MAX_LENGTH + 2];

        if (start[length - 1] != ']' || length < 3 ||
            length - 2 > NAME_MAX_LENGTH) {
            add_problem(state, number, "a section header is not well "
                        "formed; the section is skipped");
            *skip = 1;
            section[0] = '\0';

            return 0;
        }
        memcpy(name, start + 1, length - 2);
        name[length - 2] = '\0';
        if (state_name_good(name) == 0) {
            add_problem(state, number, "the name of a section is not good; "
                        "the section is skipped");
            *skip = 1;
            section[0] = '\0';

            return 0;
        }
        *skip = 0;
        snprintf(section, section_size, "%s", name);

        return 0;
    }
    if (*skip != 0) {
        return 0;
    }
    if (section[0] == '\0') {
        if (start[0] != '\0' && start[0] != '#' && start[0] != ';') {
            add_problem(state, number, "the line is outside any section; it "
                        "is skipped");
        }

        return 0;
    }
    if (handler_for(section) == NULL) {
        /* A section of another module: every line is kept as it is. */
        struct state_section *kept = make_section(state, section);

        if (kept == NULL) {
            return 1;
        }

        return list_add(&kept->lines, line, strlen(line)) != 0;
    }
    if (start[0] == '\0' || start[0] == '#' || start[0] == ';') {
        return 0;
    }
    {
        struct token tokens[TOKENS_MAX];
        size_t count = 0;
        char why[80];
        int result = tokenize(start, tokens, &count, why, sizeof why);

        if (result == 2) {
            return 1;
        }
        if (result != 0) {
            add_problem(state, number, "%s; the line is skipped", why);

            return 0;
        }
        if (count == 0) {
            return 0;
        }
        result = handler_for(section)(state, tokens, count, number);
        free_tokens(tokens, count);
        if (result == 1) {
            return keep_line(state, section, start);
        }

        return result;
    }
}


/* Drop the blank lines at the end of every kept section: the writer puts one
 * before each header, and they are not part of the section. */
static void
trim_sections(struct session_state *state)
{
    size_t i;

    for (i = 0; i < state->section_count; i++) {
        struct state_list *lines = &state->sections[i].lines;

        while (lines->count > 0 &&
               lines->items[lines->count - 1][0] == '\0') {
            list_remove(lines, lines->count - 1);
        }
    }
    i = 0;
    while (i < state->section_count) {
        if (state->sections[i].lines.count == 0) {
            char name[NAME_MAX_LENGTH + 2];

            snprintf(name, sizeof name, "%s", state->sections[i].name);
            remove_section(state, name);
        } else {
            i++;
        }
    }
}


int
state_parse(struct session_state *state, const char *text, size_t length)
{
    size_t start = 0;
    int number = 1;
    char section[NAME_MAX_LENGTH + 2];
    int skip = 0;

    section[0] = '\0';
    while (start < length) {
        size_t end = start;
        size_t next;
        size_t line_length;
        char *line;
        int result;

        while (end < length && text[end] != '\n') {
            end++;
        }
        next = end < length ? end + 1 : end;
        line_length = end - start;
        if (line_length > 0 && text[end - 1] == '\r') {
            line_length--;
        }
        line = dup_text(text + start, line_length);
        if (line == NULL) {
            return 1;
        }
        if (strlen(line) != line_length) {
            add_problem(state, number, "the line holds a NUL byte; it is "
                        "skipped");
            free(line);
        } else {
            result = parse_one(state, line, number, section, sizeof section,
                               &skip);
            free(line);
            if (result != 0) {
                return 1;
            }
        }
        number++;
        start = next;
    }
    trim_sections(state);

    return 0;
}


enum state_status
state_load(struct session_state *state, const char *path, char *message,
           size_t size)
{
    char *bytes = NULL;
    size_t length = 0;
    int result;

    message[0] = '\0';
    result = config_read_file(path, &bytes, &length);
    if (result == 1) {
        return STATE_MISSING;
    }
    if (result != 0) {
        snprintf(message, size, "%s: %s", path,
                 errno != 0 ? strerror(errno) : "cannot be read");

        return STATE_ERROR;
    }
    result = state_parse(state, bytes, length);
    free(bytes);
    if (result != 0) {
        snprintf(message, size, "%s: out of memory", path);

        return STATE_ERROR;
    }
    if (state->newer != 0) {
        state_clear(state);
        state->newer = 1;
        snprintf(message, size, "%s: the state file has a newer version than "
                 "this lmsb understands; it is not read and not overwritten.",
                 path);

        return STATE_NEWER;
    }

    return STATE_OK;
}


/* ---- Comparison ---- */

static int
same_text(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return a == b;
    }

    return strcmp(a, b) == 0;
}


static int
lists_equal(const struct state_list *a, const struct state_list *b)
{
    size_t i;

    if (a->count != b->count) {
        return 0;
    }
    for (i = 0; i < a->count; i++) {
        if (strcmp(a->items[i], b->items[i]) != 0) {
            return 0;
        }
    }

    return 1;
}


int
state_equal(const struct session_state *a, const struct session_state *b)
{
    size_t i;

    if (a->file_count != b->file_count || a->mark_count != b->mark_count ||
        a->history_count != b->history_count ||
        a->section_count != b->section_count ||
        a->has_last != b->has_last || a->has_search != b->has_search ||
        a->has_scrap != b->has_scrap) {
        return 0;
    }
    for (i = 0; i < a->file_count; i++) {
        if (strcmp(a->files[i].path, b->files[i].path) != 0 ||
            a->files[i].top_line != b->files[i].top_line ||
            a->files[i].top_column != b->files[i].top_column ||
            a->files[i].line != b->files[i].line ||
            a->files[i].column != b->files[i].column) {
            return 0;
        }
    }
    for (i = 0; i < a->mark_count; i++) {
        if (a->marks[i].number != b->marks[i].number ||
            strcmp(a->marks[i].path, b->marks[i].path) != 0 ||
            a->marks[i].line != b->marks[i].line ||
            a->marks[i].column != b->marks[i].column) {
            return 0;
        }
    }
    if (a->has_last != 0 &&
        (strcmp(a->last_path, b->last_path) != 0 ||
         a->last_line != b->last_line || a->last_column != b->last_column)) {
        return 0;
    }
    if (a->has_search != 0 &&
        (same_text(a->search_pattern, b->search_pattern) == 0 ||
         same_text(a->search_replacement, b->search_replacement) == 0 ||
         a->search_regex != b->search_regex ||
         a->search_case != b->search_case ||
         a->search_block != b->search_block ||
         a->search_backward != b->search_backward)) {
        return 0;
    }
    for (i = 0; i < a->history_count; i++) {
        if (strcmp(a->histories[i].name, b->histories[i].name) != 0 ||
            lists_equal(&a->histories[i].entries,
                        &b->histories[i].entries) == 0) {
            return 0;
        }
    }
    if (a->has_scrap != 0 &&
        (strcmp(a->scrap_type, b->scrap_type) != 0 ||
         a->scrap_length != b->scrap_length ||
         a->scrap_truncated != b->scrap_truncated ||
         (a->scrap_length != 0 &&
          memcmp(a->scrap_text, b->scrap_text, a->scrap_length) != 0))) {
        return 0;
    }
    for (i = 0; i < a->section_count; i++) {
        if (strcmp(a->sections[i].name, b->sections[i].name) != 0 ||
            lists_equal(&a->sections[i].lines, &b->sections[i].lines) == 0) {
            return 0;
        }
    }

    return 1;
}
