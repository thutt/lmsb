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
 * The symbol list.  See session_routines.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "session_routines.h"

#include "config.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


void
srout_rules_init(struct srout_rules *rules)
{
    memset(rules, 0, sizeof *rules);
    rules->mask = SROUT_MASK_ALL;
}


void
srout_rules_free(struct srout_rules *rules)
{
    size_t i;

    for (i = 0; i < rules->count; i++) {
        re_free(rules->rules[i].pattern);
        rules->rules[i].pattern = NULL;
    }
    rules->count = 0;
    rules->fold = 0;
    rules->join_same = 0;
    rules->mask = SROUT_MASK_ALL;
    rules->container_count = 0;
    rules->outside_count = 0;
}


/* Describe a bad line, unless an earlier one was described. */
static void
describe(char *message, size_t size, size_t number, const char *what)
{
    if (message[0] == '\0') {
        snprintf(message, size, "line %zu: %s", number, what);
    }
}


/* The words of a line "mask": the roles to mask; "none" masks nothing. */
static int
parse_mask(struct srout_rules *rules, const char *words, size_t number,
           char *message, size_t size)
{
    int mask = 0;

    for (;;) {
        size_t length;

        while (*words == ' ' || *words == '\t') {
            words++;
        }
        if (*words == '\0') {
            break;
        }
        length = strcspn(words, " \t");
        if (length == 7 && strncmp(words, "comment", 7) == 0) {
            mask |= SROUT_MASK_COMMENT;
        } else if (length == 6 && strncmp(words, "string", 6) == 0) {
            mask |= SROUT_MASK_STRING;
        } else if (length == 9 && strncmp(words, "character", 9) == 0) {
            mask |= SROUT_MASK_CHARACTER;
        } else if (length != 4 || strncmp(words, "none", 4) != 0) {
            describe(message, size, number,
                     "mask is comment, string, character or none");

            return 1;
        }
        words += length;
    }
    rules->mask = mask;

    return 0;
}


/* The words of a line "container" or "outside-bodies": kinds, added to the
 * list. */
static int
parse_kinds(char list[][SROUT_KIND_MAX], size_t *count, const char *words,
            size_t number, char *message, size_t size)
{
    for (;;) {
        size_t length;

        while (*words == ' ' || *words == '\t') {
            words++;
        }
        if (*words == '\0') {
            return 0;
        }
        length = strcspn(words, " \t");
        if (length >= SROUT_KIND_MAX || *count >= SROUT_KINDS_MAX) {
            describe(message, size, number, "a kind is too long or too many");

            return 1;
        }
        memcpy(list[*count], words, length);
        list[*count][length] = '\0';
        (*count)++;
        words += length;
    }
}


/* One line of the rules file, without its end. */
static int
parse_line(struct srout_rules *rules, char *line, size_t number,
           char *message, size_t size)
{
    struct re_options options;
    struct re_error error;
    struct re_pattern *pattern;
    char *kind;
    char *expression;
    size_t length;

    while (*line == ' ' || *line == '\t') {
        line++;
    }
    if (*line == '\0' || *line == '#') {
        return 0;
    }
    if (strncmp(line, "fold ", 5) == 0) {
        const char *word = line + 5;

        while (*word == ' ' || *word == '\t') {
            word++;
        }
        if (strcmp(word, "true") != 0 && strcmp(word, "false") != 0) {
            describe(message, size, number, "fold is true or false");

            return 1;
        }
        rules->fold = strcmp(word, "true") == 0;

        return 0;
    }
    if (strncmp(line, "join-same ", 10) == 0) {
        const char *word = line + 10;

        while (*word == ' ' || *word == '\t') {
            word++;
        }
        if (strcmp(word, "true") != 0 && strcmp(word, "false") != 0) {
            describe(message, size, number, "join-same is true or false");

            return 1;
        }
        rules->join_same = strcmp(word, "true") == 0;

        return 0;
    }
    if (strncmp(line, "mask ", 5) == 0 || strcmp(line, "mask") == 0) {
        return parse_mask(rules, line + 4, number, message, size);
    }
    if (strncmp(line, "container ", 10) == 0) {
        return parse_kinds(rules->container, &rules->container_count,
                           line + 10, number, message, size);
    }
    if (strncmp(line, "outside-bodies ", 15) == 0) {
        return parse_kinds(rules->outside, &rules->outside_count, line + 15,
                           number, message, size);
    }
    if (strncmp(line, "rule", 4) != 0 || (line[4] != ' ' && line[4] != '\t')) {
        describe(message, size, number, "not a rule");

        return 1;
    }
    kind = line + 4;
    while (*kind == ' ' || *kind == '\t') {
        kind++;
    }
    length = strcspn(kind, " \t");
    if (length == 0 || length >= SROUT_KIND_MAX) {
        describe(message, size, number, "the kind is missing or too long");

        return 1;
    }
    expression = kind + length;
    while (*expression == ' ' || *expression == '\t') {
        expression++;
    }
    if (*expression == '\0') {
        describe(message, size, number, "the expression is missing");

        return 1;
    }
    if (rules->count >= SROUT_RULES_MAX) {
        describe(message, size, number, "too many rules");

        return 1;
    }
    memset(&options, 0, sizeof options);
    options.syntax = RE_POSIX;
    options.fold = rules->fold;
    pattern = re_compile(expression, strlen(expression), &options, &error);
    if (pattern == NULL) {
        char what[RE_MESSAGE + 32];

        snprintf(what, sizeof what, "bad expression: %s", error.message);
        describe(message, size, number, what);

        return 1;
    }
    if (re_tag_count(pattern) < 2) {
        re_free(pattern);
        describe(message, size, number, "the expression has no group");

        return 1;
    }
    memcpy(rules->rules[rules->count].kind, kind, length);
    rules->rules[rules->count].kind[length] = '\0';
    rules->rules[rules->count].pattern = pattern;
    rules->count++;

    return 0;
}


int
srout_rules_parse(struct srout_rules *rules, const char *text, size_t length,
                  char *message, size_t size)
{
    size_t at = 0;
    size_t number = 0;
    size_t first = 0;
    size_t used = 0;
    char line[1024];
    int bad = 0;

    message[0] = '\0';
    while (at < length) {
        size_t end = at;
        size_t count;
        int more = 0;

        while (end < length && text[end] != '\n') {
            end++;
        }
        number++;
        count = end - at;
        if (count > 0 && text[at + count - 1] == '\r') {
            count--;
        }
        if (used == 0) {
            first = number;
        } else {
            /* The lines which continue start after their blanks. */
            while (count > 0 && (text[at] == ' ' || text[at] == '\t')) {
                at++;
                count--;
            }
        }
        if (count >= 2 && text[at + count - 1] == '\\' &&
            (text[at + count - 2] == ' ' || text[at + count - 2] == '\t') &&
            (used != 0 || text[at] != '#')) {
            more = 1;
            count -= 2;
        }
        if (used + count + 2 >= sizeof line) {
            describe(message, size, first, "the line is too long");
            bad++;
            used = 0;
        } else {
            memcpy(line + used, text + at, count);
            used += count;
            line[used] = '\0';
            if (more == 0) {
                bad += parse_line(rules, line, first, message, size);
                used = 0;
            }
        }
        at = end + 1;
    }
    if (used != 0) {
        bad += parse_line(rules, line, first, message, size);
    }

    return bad;
}


int
srout_rules_load(struct srout_rules *rules, char dirs[][PATH_MAX],
                 size_t dir_count, const char *language, char *message,
                 size_t size)
{
    size_t i;

    message[0] = '\0';
    if (language[0] == '\0' || strchr(language, '/') != NULL) {
        return 1;
    }
    for (i = 0; i < dir_count; i++) {
        char path[PATH_MAX + 64];
        char *bytes = NULL;
        size_t length = 0;
        int written = snprintf(path, sizeof path, "%s/lang/%s.routines",
                               dirs[i], language);

        if (written < 0 || conv_size(written) >= sizeof path ||
            config_read_file(path, &bytes, &length) != 0) {
            continue;
        }
        srout_rules_parse(rules, bytes, length, message, size);
        free(bytes);

        return 0;
    }

    return 1;
}


struct line_source {
    const char *text;
    size_t length;
};


static const char *
source_line(void *context, size_t index, size_t *length)
{
    const struct line_source *source = context;

    LMSB_UNUSED(index);
    *length = source->length;

    return source->text;
}


static int
source_has_end(void *context, size_t index)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(index);

    return 0;
}


/* The name which the rule finds in the line, copied into "name"; zero if the
 * rule matches and the group is not empty. */
static int
rule_name(const struct srout_rule *rule, struct line_source *source,
          char *name, size_t size)
{
    struct re_text text;
    struct re_region region;
    struct re_pos from;
    struct re_match match;
    const struct re_tag *tag;
    size_t length;

    memset(&text, 0, sizeof text);
    text.context = source;
    text.lines = 1;
    text.line = source_line;
    text.has_end = source_has_end;
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = 1;
    region.last.offset = 0;
    from.line = 0;
    from.offset = 0;
    if (re_exec(rule->pattern, &text, &region, from, 0, &match) != RE_FOUND) {
        return 1;
    }
    tag = &match.tags[1];
    if (tag->set == 0 || tag->start.line != 0 || tag->end.line != 0 ||
        tag->end.offset <= tag->start.offset) {
        return 1;
    }
    length = tag->end.offset - tag->start.offset;
    if (length >= size) {
        length = size - 1;
    }
    memcpy(name, source->text + tag->start.offset, length);
    name[length] = '\0';

    return 0;
}


/* Whether the role of a byte is one the rules do not see. */
static int
masked(int mask, unsigned char role)
{
    return (role == LANG_COMMENT && (mask & SROUT_MASK_COMMENT) != 0) ||
        (role == LANG_STRING && (mask & SROUT_MASK_STRING) != 0) ||
        (role == LANG_CHARACTER && (mask & SROUT_MASK_CHARACTER) != 0);
}


/* The line as the rules see it: the text with every masked byte replaced by
 * a blank, in "scratch" (grown as needed).  Returns nonzero if memory is
 * short. */
static int
mask_line(const struct srout_rules *rules, struct lang_an *an, size_t line,
          struct line_source *source, char **scratch, size_t *capacity)
{
    const unsigned char *roles = NULL;
    char *out;
    size_t length;
    size_t i;

    if (an == NULL || rules->mask == 0) {
        return 0;
    }
    length = lang_an_roles(an, line, &roles);
    if (roles == NULL || length != source->length) {
        return 0;
    }
    if (length + 1 > *capacity) {
        char *grown = realloc(*scratch, length + 1);

        if (grown == NULL) {
            return 1;
        }
        *scratch = grown;
        *capacity = length + 1;
    }
    out = *scratch;
    if (out == NULL) {
        return 1;
    }
    for (i = 0; i < length; i++) {
        if (masked(rules->mask, roles[i]) != 0) {
            out[i] = ' ';
        } else {
            out[i] = source->text[i];
        }
    }
    source->text = out;

    return 0;
}


/* Whether the kind is in the list. */
static int
kind_in(const char list[][SROUT_KIND_MAX], size_t count, const char *kind)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (strcmp(list[i], kind) == 0) {
            return 1;
        }
    }

    return 0;
}


/* The braces of a scanned line: "{" opens a scope of declarations when the
 * line before it asked for one ("pending"), else a body of code; "}" closes
 * the innermost.  "bodies" counts the bodies which are open.  The stack is
 * grown as needed; returns nonzero if memory is short. */
struct scopes {
    unsigned char *stack;       /* One byte for each open brace: 1 is code. */
    size_t depth;
    size_t capacity;
    size_t bodies;
    int pending;
};


static int
scopes_line(struct scopes *scopes, struct lang_an *an, size_t line,
            const char *text, size_t length)
{
    const unsigned char *roles = NULL;
    size_t i;

    if (an != NULL && lang_an_roles(an, line, &roles) != length) {
        roles = NULL;
    }
    for (i = 0; i < length; i++) {
        if (roles != NULL && roles[i] == LANG_PREPROCESSOR) {
            continue;
        }
        if (text[i] == ';') {
            scopes->pending = 0;
        } else if (text[i] == '{') {
            if (scopes->depth == scopes->capacity) {
                size_t wanted = scopes->capacity == 0 ? 32 :
                    scopes->capacity * 2;
                unsigned char *grown = realloc(scopes->stack, wanted);

                if (grown == NULL) {
                    return 1;
                }
                scopes->stack = grown;
                scopes->capacity = wanted;
            }
            if (scopes->pending == 0) {
                scopes->stack[scopes->depth] = 1;
                scopes->bodies++;
            } else {
                scopes->stack[scopes->depth] = 0;
            }
            scopes->depth++;
            scopes->pending = 0;
        } else if (text[i] == '}' && scopes->depth > 0) {
            scopes->depth--;
            if (scopes->stack[scopes->depth] != 0) {
                scopes->bodies--;
            }
        }
    }

    return 0;
}


/* The first rule which gives an entry for the line: its index, or the number
 * of rules if none.  A rule of the kind outside-bodies is passed over while
 * a body of code is open. */
static size_t
first_rule(const struct srout_rules *rules, struct line_source *source,
           size_t bodies, struct srout_item *item)
{
    size_t i;

    for (i = 0; i < rules->count; i++) {
        if (bodies != 0 && kind_in(rules->outside, rules->outside_count,
                                   rules->rules[i].kind) != 0) {
            continue;
        }
        if (rule_name(&rules->rules[i], source, item->name,
                      sizeof item->name) == 0) {
            return i;
        }
    }

    return rules->count;
}


int
srout_scan(const struct srout_rules *rules, const struct buffer *buffer,
           struct lang_an *an, struct srout_list *list)
{
    size_t lines = buffer_line_count(buffer);
    size_t capacity = 0;
    char *scratch = NULL;
    size_t scratch_size = 0;
    struct scopes scopes;
    size_t line;
    int failed = 0;

    memset(&scopes, 0, sizeof scopes);
    list->items = NULL;
    list->count = 0;
    for (line = 0; line < lines && failed == 0; line++) {
        struct line_source source;
        struct srout_item item;
        size_t found;

        source.text = buffer_line_text(buffer, line, &source.length);
        failed = mask_line(rules, an, line, &source, &scratch, &scratch_size);
        if (failed != 0) {
            break;
        }
        found = first_rule(rules, &source, scopes.bodies, &item);
        if (found < rules->count &&
            strcmp(rules->rules[found].kind, "skip") != 0 &&
            strcmp(rules->rules[found].kind, "scope") != 0 &&
            (rules->join_same == 0 || list->count == 0 ||
             strcmp(list->items[list->count - 1].name, item.name) != 0 ||
             strcmp(list->items[list->count - 1].kind,
                    rules->rules[found].kind) != 0)) {
            if (list->count == capacity) {
                size_t wanted = capacity == 0 ? 64 : capacity * 2;
                struct srout_item *grown = realloc(list->items,
                                                   wanted * sizeof *grown);

                if (grown == NULL) {
                    failed = 1;
                    break;
                }
                list->items = grown;
                capacity = wanted;
            }
            memcpy(item.kind, rules->rules[found].kind, SROUT_KIND_MAX);
            item.line = line;
            list->items[list->count] = item;
            list->count++;
        }
        if (rules->outside_count != 0) {
            if (found < rules->count) {
                const char *kind = rules->rules[found].kind;

                if (strcmp(kind, "scope") == 0 ||
                    kind_in(rules->container, rules->container_count,
                            kind) != 0) {
                    scopes.pending = 1;
                } else {
                    scopes.pending = 0;
                }
            }
            failed = scopes_line(&scopes, an, line, source.text,
                                 source.length);
        }
    }
    free(scratch);
    free(scopes.stack);
    if (failed != 0) {
        srout_list_free(list);
    }

    return failed;
}


void
srout_list_free(struct srout_list *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
}


void
srout_cache_init(struct srout_cache *cache)
{
    memset(cache, 0, sizeof *cache);
}


void
srout_cache_free(struct srout_cache *cache)
{
    srout_list_free(&cache->list);
    memset(cache, 0, sizeof *cache);
}


const struct srout_list *
srout_cache_get(struct srout_cache *cache, const struct srout_rules *rules,
                const char *key, const struct buffer *buffer,
                struct lang_an *an)
{
    unsigned long changes = buffer_change_count(buffer);

    if (cache->valid != 0 && cache->buffer == buffer &&
        cache->changes == changes && strcmp(cache->key, key) == 0) {
        return &cache->list;
    }
    srout_list_free(&cache->list);
    cache->valid = 0;
    if (srout_scan(rules, buffer, an, &cache->list) != 0) {
        return NULL;
    }
    cache->scans++;
    cache->buffer = buffer;
    cache->changes = changes;
    snprintf(cache->key, sizeof cache->key, "%s", key);
    cache->valid = 1;

    return &cache->list;
}


long
srout_next(const struct srout_list *list, size_t line)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        if (list->items[i].line > line) {
            return conv_i64(i);
        }
    }

    return -1;
}


long
srout_prev(const struct srout_list *list, size_t line)
{
    size_t i;

    for (i = list->count; i > 0; i--) {
        if (list->items[i - 1].line < line) {
            return conv_i64(i) - 1;
        }
    }

    return -1;
}
