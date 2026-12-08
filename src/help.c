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
 * The data of the help system; see help.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "help.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ---- Small helpers ---- */

static char *
copy_bytes(const char *text, size_t length)
{
    char *copy = malloc(length + 1);

    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';

    return copy;
}


static int
is_blank(char c)
{
    return c == ' ' || c == '\t';
}


static char
lower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return conv_char(c - 'A' + 'a');
    }

    return c;
}


size_t
help_fold(const char *name, char *folded, size_t size)
{
    size_t length = 0;
    int gap = 0;

    if (size == 0) {
        return 0;
    }
    while (*name != '\0') {
        if (is_blank(*name)) {
            gap = length > 0;
        } else {
            if (gap != 0 && length + 1 < size) {
                folded[length] = ' ';
                length++;
            }
            gap = 0;
            if (length + 1 < size) {
                folded[length] = lower(*name);
                length++;
            }
        }
        name++;
    }
    folded[length] = '\0';

    return length;
}


/* ---- A growing text ---- */

struct text {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};


static void
text_add(struct text *text, const char *bytes, size_t length)
{
    if (text->failed != 0) {
        return;
    }
    if (text->length + length + 1 > text->capacity) {
        size_t wanted = (text->length + length + 1) * 2;
        char *grown = realloc(text->data, wanted);

        if (grown == NULL) {
            text->failed = 1;

            return;
        }
        text->data = grown;
        text->capacity = wanted;
    }
    memcpy(text->data + text->length, bytes, length);
    text->length += length;
    text->data[text->length] = '\0';
}


static void
text_add_string(struct text *text, const char *string)
{
    text_add(text, string, strlen(string));
}


/* ---- The tables ---- */

void
help_init(struct help *help)
{
    memset(help, 0, sizeof *help);
}


static void
references_free(struct help_reference *items, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(items[i].key);
    }
    free(items);
}


void
help_clear(struct help *help)
{
    size_t i;
    size_t k;

    for (i = 0; i < help->count; i++) {
        struct help_topic *topic = &help->topics[i];

        free(topic->name);
        free(topic->key);
        free(topic->title);
        free(topic->group);
        free(topic->search);
        free(topic->text);
        for (k = 0; k < topic->see_count; k++) {
            free(topic->see[k]);
        }
        free(topic->see);
    }
    free(help->topics);
    references_free(help->aliases, help->alias_count);
    references_free(help->commands, help->command_count);
    free(help->history);
    help_init(help);
}


void
help_free(struct help *help)
{
    help_clear(help);
}


static int
add_reference(struct help_reference **items, size_t *count, size_t *capacity,
              const char *key, size_t topic)
{
    if (*count == *capacity) {
        size_t wanted = *capacity == 0 ? 64 : *capacity * 2;
        struct help_reference *grown = realloc(*items,
                                               wanted * sizeof **items);

        if (grown == NULL) {
            return 1;
        }
        *items = grown;
        *capacity = wanted;
    }
    (*items)[*count].key = copy_bytes(key, strlen(key));
    if ((*items)[*count].key == NULL) {
        return 1;
    }
    (*items)[*count].topic = topic;
    (*count)++;

    return 0;
}


/* The topic with the folded name, or the count if there is none. */
static size_t
index_of(const struct help *help, const char *key)
{
    size_t i;

    for (i = 0; i < help->count; i++) {
        if (strcmp(help->topics[i].key, key) == 0) {
            return i;
        }
    }

    return help->count;
}


/* Find the topic with the name, or make it.  Returns nonzero if there is no
 * memory. */
static int
topic_get(struct help *help, const char *name, size_t *index)
{
    char key[HELP_NAME_MAX + 1];
    struct help_topic *topic;

    help_fold(name, key, sizeof key);
    *index = index_of(help, key);
    if (*index < help->count) {
        return 0;
    }
    if (help->count == help->capacity) {
        size_t wanted = help->capacity == 0 ? 64 : help->capacity * 2;
        struct help_topic *grown = realloc(help->topics,
                                           wanted * sizeof *grown);

        if (grown == NULL) {
            return 1;
        }
        help->topics = grown;
        help->capacity = wanted;
    }
    topic = &help->topics[help->count];
    memset(topic, 0, sizeof *topic);
    topic->name = copy_bytes(name, strlen(name));
    topic->key = copy_bytes(key, strlen(key));
    topic->title = copy_bytes("", 0);
    topic->group = copy_bytes("", 0);
    topic->text = copy_bytes("", 0);
    if (topic->name == NULL || topic->key == NULL || topic->title == NULL ||
        topic->group == NULL || topic->text == NULL) {
        free(topic->name);
        free(topic->key);
        free(topic->title);
        free(topic->group);
        free(topic->text);

        return 1;
    }
    *index = help->count;
    help->count++;
    help->finished = 0;

    return 0;
}


/* ---- Reading a help file ---- */

static void
set_error(char *error, size_t size, const char *label, size_t line,
          const char *text)
{
    snprintf(error, size, "%s:%zu: %s", label, line, text);
}


static int
replace_string(char **field, const char *text, size_t length)
{
    char *copy = copy_bytes(text, length);

    if (copy == NULL) {
        return 1;
    }
    free(*field);
    *field = copy;

    return 0;
}


static int
append_text(struct help_topic *topic, const char *line, size_t length,
            int gap)
{
    size_t extra = length + 1 + (gap != 0 ? 1 : 0);
    char *grown = realloc(topic->text, topic->text_length + extra + 1);

    if (grown == NULL) {
        return 1;
    }
    topic->text = grown;
    if (gap != 0) {
        topic->text[topic->text_length] = '\n';
        topic->text_length++;
    }
    memcpy(topic->text + topic->text_length, line, length);
    topic->text_length += length;
    topic->text[topic->text_length] = '\n';
    topic->text_length++;
    topic->text[topic->text_length] = '\0';

    return 0;
}


/* The first problem of a line, or NULL. */
static const char *
line_problem(const char *line, size_t length)
{
    size_t i;

    if (length > HELP_LINE_MAX) {
        return "the line is longer than 80 columns";
    }
    for (i = 0; i < length; i++) {
        if (line[i] == '\t') {
            return "the line has a tab";
        }
        if (line[i] < ' ' || line[i] > '~') {
            return "the line has a character which is not printable ASCII";
        }
    }

    return NULL;
}


static void
trim_text(struct help_topic *topic);


/* Copy the text of a directive into the buffer. */
static void
copy_text(char *to, size_t size, const char *from, size_t length)
{
    if (length >= size) {
        length = size - 1;
    }
    memcpy(to, from, length);
    to[length] = '\0';
}


/* Do one directive.  Returns nonzero with a message for a problem. */
static const char *
directive(struct help *help, size_t *current, int *has_topic, int *gap,
          const char *line, size_t length)
{
    size_t word = 1;
    size_t rest;
    size_t end = length;
    char name[HELP_COMMAND_MAX + 8];
    char raw[HELP_COMMAND_MAX + 8];

    while (word < length && !is_blank(line[word])) {
        word++;
    }
    rest = word;
    while (rest < length && is_blank(line[rest])) {
        rest++;
    }
    while (end > rest && is_blank(line[end - 1])) {
        end--;
    }
    if (word == 6 && strncmp(line, "%topic", 6) == 0) {
        size_t before = help->count;

        if (end == rest || end - rest > HELP_NAME_MAX) {
            return "a topic name has 1 to 80 bytes";
        }
        copy_text(name, sizeof name, line + rest, end - rest);
        if (strstr(name, "[[") != NULL || strstr(name, "]]") != NULL) {
            return "a topic name has no double brackets";
        }
        if (topic_get(help, name, current) != 0) {
            return "out of memory";
        }
        *has_topic = 1;
        trim_text(&help->topics[*current]);
        *gap = *current < before && help->topics[*current].text_length > 0;

        return NULL;
    }
    if (*has_topic == 0) {
        return "a directive comes before the first %topic";
    }
    if (end == rest) {
        return "the directive has no text";
    }
    if (end - rest > HELP_COMMAND_MAX) {
        return "the directive text is too long";
    }
    if (word == 6 && strncmp(line, "%title", 6) == 0) {
        if (help->topics[*current].title[0] != '\0') {
            return NULL;
        }
        if (replace_string(&help->topics[*current].title, line + rest,
                           end - rest) != 0) {
            return "out of memory";
        }

        return NULL;
    }
    if (word == 6 && strncmp(line, "%group", 6) == 0) {
        if (help->topics[*current].group[0] != '\0') {
            return NULL;
        }
        if (replace_string(&help->topics[*current].group, line + rest,
                           end - rest) != 0) {
            return "out of memory";
        }

        return NULL;
    }
    if (word == 6 && strncmp(line, "%alias", 6) == 0) {
        copy_text(raw, sizeof raw, line + rest, end - rest);
        help_fold(raw, name, sizeof name);
        if (add_reference(&help->aliases, &help->alias_count,
                          &help->alias_capacity, name, *current) != 0) {
            return "out of memory";
        }
        help->finished = 0;

        return NULL;
    }
    if (word == 8 && strncmp(line, "%command", 8) == 0) {
        copy_text(name, sizeof name, line + rest, end - rest);
        if (add_reference(&help->commands, &help->command_count,
                          &help->command_capacity, name, *current) != 0) {
            return "out of memory";
        }
        help->finished = 0;

        return NULL;
    }
    if (word == 4 && strncmp(line, "%see", 4) == 0) {
        struct help_topic *topic = &help->topics[*current];
        char **grown = realloc(topic->see,
                               (topic->see_count + 1) * sizeof *grown);

        if (grown == NULL) {
            return "out of memory";
        }
        topic->see = grown;
        topic->see[topic->see_count] = copy_bytes(line + rest, end - rest);
        if (topic->see[topic->see_count] == NULL) {
            return "out of memory";
        }
        topic->see_count++;

        return NULL;
    }

    return "this directive is not known";
}


int
help_load(struct help *help, const char *label, const char *text,
          size_t length, char *error, size_t error_size)
{
    size_t at = 0;
    size_t number = 0;
    size_t current = 0;
    int has_topic = 0;
    int gap = 0;

    help->finished = 0;
    while (at < length) {
        size_t end = at;
        size_t line_length;
        const char *line = text + at;
        const char *problem;

        while (end < length && text[end] != '\n') {
            end++;
        }
        line_length = end - at;
        at = end < length ? end + 1 : end;
        number++;
        problem = line_problem(line, line_length);
        if (problem != NULL) {
            set_error(error, error_size, label, number, problem);

            return 1;
        }
        if (line_length > 0 && line[0] == '#') {
            continue;
        }
        if (line_length > 0 && line[0] == '%') {
            problem = directive(help, &current, &has_topic, &gap, line,
                                line_length);
            if (problem != NULL) {
                set_error(error, error_size, label, number, problem);

                return 1;
            }
            continue;
        }
        if (line_length > 1 && line[0] == '\\' &&
            (line[1] == '%' || line[1] == '#')) {
            line++;
            line_length--;
        }
        if (line_length == 0 && (has_topic == 0 ||
                                 help->topics[current].text_length == 0)) {
            continue;
        }
        if (has_topic == 0) {
            set_error(error, error_size, label, number,
                      "text comes before the first %topic");

            return 1;
        }
        if (append_text(&help->topics[current], line, line_length,
                        gap) != 0) {
            set_error(error, error_size, label, number, "out of memory");

            return 1;
        }
        gap = 0;
    }

    return 0;
}


/* ---- Finishing ---- */

struct sort_item {
    const char *key;
    size_t old;
};


static int
compare_items(const void *a, const void *b)
{
    const struct sort_item *x = a;
    const struct sort_item *y = b;

    return strcmp(x->key, y->key);
}


static void
trim_text(struct help_topic *topic)
{
    while (topic->text_length > 1 &&
           topic->text[topic->text_length - 1] == '\n' &&
           topic->text[topic->text_length - 2] == '\n') {
        topic->text_length--;
        topic->text[topic->text_length] = '\0';
    }
    if (topic->text_length == 1 && topic->text[0] == '\n') {
        topic->text_length = 0;
        topic->text[0] = '\0';
    }
}


static void
build_search(struct help *help)
{
    size_t i;

    for (i = 0; i < help->count; i++) {
        struct help_topic *topic = &help->topics[i];
        struct text text;
        size_t k;

        memset(&text, 0, sizeof text);
        text_add_string(&text, topic->key);
        text_add_string(&text, "\n");
        for (k = 0; topic->title[k] != '\0'; k++) {
            char c = lower(topic->title[k]);

            text_add(&text, &c, 1);
        }
        for (k = 0; k < help->alias_count; k++) {
            if (help->aliases[k].topic == i) {
                text_add_string(&text, "\n");
                text_add_string(&text, help->aliases[k].key);
            }
        }
        free(topic->search);
        topic->search = text.data;
        if (topic->search == NULL) {
            topic->search = copy_bytes(topic->key, strlen(topic->key));
        }
        trim_text(topic);
    }
}


void
help_finish(struct help *help)
{
    struct sort_item *items;
    struct help_topic *sorted;
    size_t *rank;
    size_t i;

    free(help->history);
    help->history = NULL;
    help->history_count = 0;
    help->history_capacity = 0;
    help->history_at = 0;
    if (help->count == 0) {
        help->finished = 1;

        return;
    }
    items = malloc(help->count * sizeof *items);
    sorted = malloc(help->count * sizeof *sorted);
    rank = malloc(help->count * sizeof *rank);
    if (items == NULL || sorted == NULL || rank == NULL) {
        free(items);
        free(sorted);
        free(rank);

        return;
    }
    for (i = 0; i < help->count; i++) {
        items[i].key = help->topics[i].key;
        items[i].old = i;
    }
    qsort(items, help->count, sizeof *items, compare_items);
    for (i = 0; i < help->count; i++) {
        sorted[i] = help->topics[items[i].old];
        rank[items[i].old] = i;
    }
    memcpy(help->topics, sorted, help->count * sizeof *sorted);
    for (i = 0; i < help->alias_count; i++) {
        help->aliases[i].topic = rank[help->aliases[i].topic];
    }
    for (i = 0; i < help->command_count; i++) {
        help->commands[i].topic = rank[help->commands[i].topic];
    }
    free(items);
    free(sorted);
    free(rank);
    build_search(help);
    help->finished = 1;
}


size_t
help_count(const struct help *help)
{
    return help->count;
}


const struct help_topic *
help_topic(const struct help *help, size_t number)
{
    if (number >= help->count) {
        return NULL;
    }

    return &help->topics[number];
}


/* ---- Lookup ---- */

int
help_find(const struct help *help, const char *name, size_t *number)
{
    char key[HELP_NAME_MAX + 1];
    size_t i;

    if (help_fold(name, key, sizeof key) == 0) {
        return 1;
    }
    i = index_of(help, key);
    if (i < help->count) {
        *number = i;

        return 0;
    }
    for (i = 0; i < help->alias_count; i++) {
        if (strcmp(help->aliases[i].key, key) == 0) {
            *number = help->aliases[i].topic;

            return 0;
        }
    }

    return 1;
}


static int
find_command(const struct help *help, const char *command, size_t length,
             size_t *number)
{
    size_t i;

    for (i = 0; i < help->command_count; i++) {
        const char *key = help->commands[i].key;

        if (strlen(key) == length && strncmp(key, command, length) == 0) {
            *number = help->commands[i].topic;

            return 0;
        }
    }

    return 1;
}


int
help_for_command(const struct help *help, const char *command,
                 size_t *number)
{
    size_t length;
    size_t word;

    while (is_blank(*command)) {
        command++;
    }
    length = strlen(command);
    while (length > 0 && is_blank(command[length - 1])) {
        length--;
    }
    if (length == 0) {
        return 1;
    }
    if (find_command(help, command, length, number) == 0) {
        return 0;
    }
    word = 0;
    while (word < length && !is_blank(command[word])) {
        word++;
    }
    if (word < length && find_command(help, command, word, number) == 0) {
        return 0;
    }

    return 1;
}


int
help_command_of(const struct help *help, size_t number, size_t index,
                const char **command)
{
    size_t i;

    for (i = 0; i < help->command_count; i++) {
        if (help->commands[i].topic == number) {
            if (index == 0) {
                *command = help->commands[i].key;

                return 0;
            }
            index--;
        }
    }

    return 1;
}


/* ---- The filter ---- */

struct hit {
    unsigned int rank;
    size_t number;
};


static int
compare_hits(const void *a, const void *b)
{
    const struct hit *x = a;
    const struct hit *y = b;

    if (x->rank != y->rank) {
        return x->rank < y->rank ? -1 : 1;
    }
    if (x->number != y->number) {
        return x->number < y->number ? -1 : 1;
    }

    return 0;
}


/* Whether every word of the folded query is in the text. */
static int
has_all_words(const char *search, const char *query)
{
    const char *at = query;

    while (*at != '\0') {
        char word[HELP_NAME_MAX + 1];
        size_t length = strcspn(at, " ");

        if (length > 0) {
            if (length > HELP_NAME_MAX) {
                length = HELP_NAME_MAX;
            }
            memcpy(word, at, length);
            word[length] = '\0';
            if (strstr(search, word) == NULL) {
                return 0;
            }
        }
        at += strcspn(at, " ");
        while (*at == ' ') {
            at++;
        }
    }

    return 1;
}


size_t
help_filter(const struct help *help, const char *text, size_t *numbers,
            size_t size)
{
    char query[HELP_NAME_MAX + 1];
    size_t length = help_fold(text, query, sizeof query);
    struct hit *hits;
    size_t count = 0;
    size_t i;

    if (help->count == 0) {
        return 0;
    }
    hits = malloc(help->count * sizeof *hits);
    if (hits == NULL) {
        return 0;
    }
    for (i = 0; i < help->count; i++) {
        const struct help_topic *topic = &help->topics[i];

        if (has_all_words(topic->search, query) == 0) {
            continue;
        }
        hits[count].number = i;
        hits[count].rank = 3;
        if (length == 0) {
            hits[count].rank = 2;
        } else if (strcmp(topic->key, query) == 0) {
            hits[count].rank = 0;
        } else if (strncmp(topic->key, query, length) == 0) {
            hits[count].rank = 1;
        } else if (strstr(topic->key, query) != NULL) {
            hits[count].rank = 2;
        }
        count++;
    }
    qsort(hits, count, sizeof *hits, compare_hits);
    for (i = 0; i < count && i < size; i++) {
        numbers[i] = hits[i].number;
    }
    free(hits);

    return count;
}


/* ---- The page ---- */

static void
add_see_also(const struct help *help, struct text *page,
             const struct help_topic *topic)
{
    size_t used = 0;
    size_t i;

    for (i = 0; i < topic->see_count; i++) {
        size_t number;
        const char *shown = topic->see[i];
        size_t width;

        if (help_find(help, topic->see[i], &number) == 0) {
            shown = help->topics[number].name;
        }
        width = strlen(shown) + 4;
        if (i == 0) {
            text_add_string(page, "See also: ");
            used = 10;
        } else if (used + 2 + width > HELP_LINE_MAX) {
            text_add_string(page, "\n          ");
            used = 10;
        } else {
            text_add_string(page, "  ");
            used += 2;
        }
        text_add_string(page, "[[");
        text_add_string(page, shown);
        text_add_string(page, "]]");
        used += width;
    }
    if (topic->see_count > 0) {
        text_add_string(page, "\n");
    }
}


char *
help_page(const struct help *help, size_t number)
{
    const struct help_topic *topic = help_topic(help, number);
    struct text page;
    size_t i;
    size_t group;

    if (topic == NULL) {
        return NULL;
    }
    memset(&page, 0, sizeof page);
    text_add_string(&page, topic->name);
    text_add_string(&page, "\n");
    for (i = 0; topic->name[i] != '\0'; i++) {
        text_add_string(&page, "=");
    }
    text_add_string(&page, "\n");
    if (topic->title[0] != '\0') {
        text_add_string(&page, topic->title);
        text_add_string(&page, "\n");
    }
    if (topic->group[0] != '\0') {
        text_add_string(&page, "Group: ");
        if (help_find(help, topic->group, &group) == 0) {
            text_add_string(&page, "[[");
            text_add_string(&page, help->topics[group].name);
            text_add_string(&page, "]]");
        } else {
            text_add_string(&page, topic->group);
        }
        text_add_string(&page, "\n");
    }
    text_add_string(&page, "\n");
    if (topic->text_length > 0) {
        text_add(&page, topic->text, topic->text_length);
        text_add_string(&page, "\n");
    }
    add_see_also(help, &page, topic);
    if (page.failed != 0) {
        free(page.data);

        return NULL;
    }

    return page.data;
}


/* ---- Links ---- */

/* The first link which starts at or after the position of the line. */
static int
scan_link(const char *line, size_t from, size_t *start, size_t *end,
          size_t *name_length)
{
    size_t length = strlen(line);
    size_t p;

    for (p = from; p + 4 <= length; p++) {
        if (line[p] == '[' && line[p + 1] == '[') {
            size_t q = p + 2;

            while (q + 1 < length && line[q] != ']' && line[q] != '[') {
                q++;
            }
            if (q + 1 < length && line[q] == ']' && line[q + 1] == ']' &&
                q > p + 2 && q - p - 2 <= HELP_NAME_MAX) {
                *start = p;
                *end = q + 2;
                *name_length = q - p - 2;

                return 0;
            }
        }
    }

    return 1;
}


static void
give_name(const char *line, size_t start, size_t length, char *name,
          size_t size)
{
    if (size == 0) {
        return;
    }
    if (length >= size) {
        length = size - 1;
    }
    memcpy(name, line + start + 2, length);
    name[length] = '\0';
}


int
help_link_at(const char *line, size_t column, size_t *start, char *name,
             size_t size)
{
    size_t from = 0;
    size_t end;
    size_t length;

    while (scan_link(line, from, start, &end, &length) == 0) {
        if (*start <= column && column < end) {
            give_name(line, *start, length, name, size);

            return 0;
        }
        if (*start > column) {
            break;
        }
        from = *start + 1;
    }

    return 1;
}


int
help_link_next(const char *line, size_t column, size_t *start, char *name,
               size_t size)
{
    size_t from = 0;
    size_t end;
    size_t length;

    while (scan_link(line, from, start, &end, &length) == 0) {
        if (*start >= column) {
            give_name(line, *start, length, name, size);

            return 0;
        }
        from = *start + 1;
    }

    return 1;
}


int
help_link_prev(const char *line, size_t column, size_t *start, char *name,
               size_t size)
{
    size_t from = 0;
    size_t found = 0;
    size_t found_length = 0;
    size_t first;
    size_t end;
    size_t length;
    int any = 0;

    while (scan_link(line, from, &first, &end, &length) == 0 &&
           first < column) {
        any = 1;
        found = first;
        found_length = length;
        from = first + 1;
    }
    if (any == 0) {
        return 1;
    }
    *start = found;
    give_name(line, found, found_length, name, size);

    return 0;
}


/* ---- The history ---- */

void
help_visit(struct help *help, size_t number)
{
    if (help->history_count > 0 &&
        help->history[help->history_at] == number) {
        return;
    }
    if (help->history_count > 0) {
        help->history_count = help->history_at + 1;
    }
    if (help->history_count == help->history_capacity) {
        size_t wanted = help->history_capacity == 0 ? 16 :
            help->history_capacity * 2;
        size_t *grown = realloc(help->history, wanted * sizeof *grown);

        if (grown == NULL) {
            return;
        }
        help->history = grown;
        help->history_capacity = wanted;
    }
    help->history[help->history_count] = number;
    help->history_at = help->history_count;
    help->history_count++;
}


int
help_back(struct help *help, size_t *number)
{
    if (help->history_count == 0 || help->history_at == 0) {
        return 1;
    }
    help->history_at--;
    *number = help->history[help->history_at];

    return 0;
}


int
help_forward(struct help *help, size_t *number)
{
    if (help->history_count == 0 ||
        help->history_at + 1 >= help->history_count) {
        return 1;
    }
    help->history_at++;
    *number = help->history[help->history_at];

    return 0;
}


size_t
help_history_count(const struct help *help)
{
    return help->history_count;
}


int
help_history_get(const struct help *help, size_t place, size_t *number)
{
    if (place >= help->history_count) {
        return 1;
    }
    *number = help->history[place];

    return 0;
}


size_t
help_history_place(const struct help *help)
{
    return help->history_at;
}
