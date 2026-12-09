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
 * The error list and the parser of the output of tools.  See errors.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "errors.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The largest number which a line or a column may have; more is clamped. */
#define NUMBER_LIMIT 1000000000UL

#define PATTERN_MAX 1024


/* The error list. */

void
error_list_init(struct error_list *list)
{
    memset(list, 0, sizeof *list);
}


void
error_list_clear(struct error_list *list)
{
    size_t i;

    for (i = 0; i < list->count; i++) {
        free(list->entry[i].file);
        free(list->entry[i].text);
    }
    list->count = 0;
    list->position = 0;
    memset(list->found, 0, sizeof list->found);
}


void
error_list_free(struct error_list *list)
{
    error_list_clear(list);
    free(list->entry);
    error_list_init(list);
}


int
error_list_add(struct error_list *list, const char *file, size_t line,
               size_t column, enum error_kind kind, const char *text,
               size_t output_line)
{
    struct error_entry *entry;
    char *file_copy;
    char *text_copy;

    if (list->count == list->capacity) {
        size_t capacity = list->capacity != 0 ? list->capacity * 2 : 32;
        struct error_entry *grown = realloc(list->entry,
                                            capacity * sizeof *grown);

        if (grown == NULL) {
            return 1;
        }
        list->entry = grown;
        list->capacity = capacity;
    }
    file_copy = strdup(file);
    text_copy = strdup(text);
    if (file_copy == NULL || text_copy == NULL) {
        free(file_copy);
        free(text_copy);

        return 1;
    }
    entry = &list->entry[list->count];
    entry->file = file_copy;
    entry->line = line;
    entry->column = column;
    entry->kind = kind;
    entry->text = text_copy;
    entry->output_line = output_line;
    list->count++;

    return 0;
}


int
error_list_next(struct error_list *list)
{
    if (list->position < list->count) {
        list->position++;

        return 1;
    }

    return 0;
}


int
error_list_previous(struct error_list *list)
{
    if (list->position > 1) {
        list->position--;

        return 1;
    }

    return 0;
}


int
error_list_first(struct error_list *list)
{
    if (list->count == 0) {
        return 0;
    }
    list->position = 1;

    return 1;
}


const struct error_entry *
error_list_current(const struct error_list *list)
{
    if (list->position == 0 || list->position > list->count) {
        return NULL;
    }

    return &list->entry[list->position - 1];
}


const char *
error_kind_name(enum error_kind kind)
{
    switch (kind) {
    case ERROR_KIND_WARNING:
        return "warning";
    case ERROR_KIND_NOTE:
        return "note";
    case ERROR_KIND_ERROR:
        break;
    default:
        break;
    }

    return "error";
}


/* Paths. */

int
error_normalize_path(const char *path, char *result, size_t size)
{
    int absolute = path[0] == '/';
    size_t base = absolute != 0 ? 1 : 0;
    size_t length = base;
    const char *at = path;

    if (size < strlen(path) + 2) {
        return 1;
    }
    if (absolute != 0) {
        result[0] = '/';
    }
    while (*at != '\0') {
        size_t part;

        while (*at == '/') {
            at++;
        }
        part = strcspn(at, "/");
        if (part == 0) {
            break;
        }
        if (part == 1 && at[0] == '.') {
            /* The same directory: nothing to add. */
        } else if (part == 2 && at[0] == '.' && at[1] == '.') {
            size_t start = length;

            while (start > base && result[start - 1] != '/') {
                start--;
            }
            if (length == base ||
                (length - start == 2 && result[start] == '.' &&
                 result[start + 1] == '.')) {
                if (absolute == 0) {
                    if (length > base) {
                        result[length] = '/';
                        length++;
                    }
                    result[length] = '.';
                    result[length + 1] = '.';
                    length += 2;
                }
            } else {
                length = start > base ? start - 1 : base;
            }
        } else {
            if (length > base) {
                result[length] = '/';
                length++;
            }
            memcpy(result + length, at, part);
            length += part;
        }
        at += part;
    }
    if (length == 0) {
        result[0] = '.';
        length = 1;
    }
    result[length] = '\0';

    return 0;
}


/* The parser: rules. */

void
error_parser_init(struct error_parser *parser)
{
    memset(parser, 0, sizeof *parser);
    parser->open_stored = 0;
}


static void
forget_state(struct error_parser *parser)
{
    size_t i;

    for (i = 0; i < parser->directory_count; i++) {
        free(parser->directory[i]);
        parser->directory[i] = NULL;
    }
    parser->directory_count = 0;
    free(parser->base);
    parser->base = NULL;
    free(parser->prefix);
    parser->prefix = NULL;
    free(parser->held_text);
    parser->held_text = NULL;
    parser->held = 0;
    parser->open_stored = 0;
    parser->open_pending = 0;
}


void
error_parser_clear_rules(struct error_parser *parser)
{
    size_t i;

    for (i = 0; i < parser->rule_count; i++) {
        regfree(&parser->rule[i].regex);
    }
    parser->rule_count = 0;
}


void
error_parser_free(struct error_parser *parser)
{
    error_parser_clear_rules(parser);
    forget_state(parser);
    error_parser_init(parser);
}


/* The format files. */

/* The rule which is being read, until its last line is known. */
struct pending {
    struct error_rule rule;
    char pattern[PATTERN_MAX];
    int has_pattern;
    int has_action;
    size_t first_line;
    char tool[ERROR_NAME];
};


static void
pending_start(struct pending *pending, const char *tool, const char *name,
              size_t line)
{
    memset(pending, 0, sizeof *pending);
    snprintf(pending->tool, sizeof pending->tool, "%s", tool);
    snprintf(pending->rule.tool, sizeof pending->rule.tool, "%s", tool);
    snprintf(pending->rule.name, sizeof pending->rule.name, "%s", name);
    pending->rule.file = -1;
    pending->rule.line = -1;
    pending->rule.column = -1;
    pending->rule.kind = -1;
    pending->rule.text = -1;
    pending->rule.directory = -1;
    pending->rule.fixed_kind = -1;
    pending->first_line = line;
}


static void
set_message(char *message, size_t size, const char *name, size_t line,
            const char *what)
{
    snprintf(message, size, "%s:%zu: %s", name, line, what);
}


/* Whether a group number (or -1 for none) is beyond the groups of a regex. */
static int
group_too_large(int group, const regex_t *regex)
{
    size_t wanted = conv_size(group);

    return wanted > regex->re_nsub;
}


/* Check a finished rule and compile its expression into the parser.
 * Returns nonzero, with the message, if the rule is wrong. */
static int
pending_finish(struct error_parser *parser, struct pending *pending,
               const char *name, char *message, size_t size)
{
    struct error_rule *slot;
    struct error_rule *rule = &pending->rule;
    char text[200];
    int rc;

    if (pending->has_pattern == 0) {
        set_message(message, size, name, pending->first_line,
                    "the rule has no regex.");

        return 1;
    }
    if (pending->has_action == 0) {
        set_message(message, size, name, pending->first_line,
                    "the rule has no action.");

        return 1;
    }
    if (parser->rule_count >= ERROR_RULES) {
        set_message(message, size, name, pending->first_line,
                    "there are too many rules.");

        return 1;
    }
    if ((rule->action == ERROR_ACTION_EMIT ||
         rule->action == ERROR_ACTION_FINISH) &&
        (rule->file < 0 || rule->line < 0)) {
        set_message(message, size, name, pending->first_line,
                    "this action needs a file and a line.");

        return 1;
    }
    if (rule->action == ERROR_ACTION_ATTACH && rule->text < 0) {
        set_message(message, size, name, pending->first_line,
                    "attach needs a text.");

        return 1;
    }
    if ((rule->action == ERROR_ACTION_ENTER ||
         rule->action == ERROR_ACTION_LEAVE) && rule->directory < 0) {
        set_message(message, size, name, pending->first_line,
                    "enter and leave need a dir.");

        return 1;
    }
    slot = &parser->rule[parser->rule_count];
    *slot = *rule;
    rc = regcomp(&slot->regex, pending->pattern, REG_EXTENDED);
    if (rc != 0) {
        char reason[120];

        regerror(rc, &slot->regex, reason, sizeof reason);
        snprintf(text, sizeof text, "the regex is wrong: %s.", reason);
        set_message(message, size, name, pending->first_line, text);

        return 1;
    }
    if (group_too_large(rule->file, &slot->regex) != 0 ||
        group_too_large(rule->line, &slot->regex) != 0 ||
        group_too_large(rule->column, &slot->regex) != 0 ||
        group_too_large(rule->kind, &slot->regex) != 0 ||
        group_too_large(rule->text, &slot->regex) != 0 ||
        group_too_large(rule->directory, &slot->regex) != 0) {
        regfree(&slot->regex);
        set_message(message, size, name, pending->first_line,
                    "a group number is larger than the groups of the regex.");

        return 1;
    }
    parser->rule_count++;

    return 0;
}


/* The kind a word names, or -1. */
static int
kind_from_word(const char *word)
{
    if (strcmp(word, "error") == 0) {
        return ERROR_KIND_ERROR;
    }
    if (strcmp(word, "warning") == 0) {
        return ERROR_KIND_WARNING;
    }
    if (strcmp(word, "note") == 0) {
        return ERROR_KIND_NOTE;
    }

    return -1;
}


/* Set a group number from a word "0" to "9". */
static int
group_from_word(const char *word, int *group)
{
    if (word[0] < '0' || word[0] > '9' || word[1] != '\0') {
        return 1;
    }
    *group = word[0] - '0';

    return 0;
}


/* Apply one line "key value" of a rule.  Returns nonzero on a mistake, and
 * writes what is wrong into "what". */
static int
set_attribute(struct pending *pending, const char *key, const char *value,
              const char **what)
{
    struct error_rule *rule = &pending->rule;
    int *group = NULL;

    if (strcmp(key, "regex") == 0) {
        if (strlen(value) >= sizeof pending->pattern || value[0] == '\0') {
            *what = "the regex is empty or too long.";

            return 1;
        }
        strcpy(pending->pattern, value);
        pending->has_pattern = 1;

        return 0;
    }
    if (strcmp(key, "action") == 0) {
        static const struct {
            const char *word;
            enum error_action action;
        } actions[] = {
            { "emit", ERROR_ACTION_EMIT }, { "hold", ERROR_ACTION_HOLD },
            { "finish", ERROR_ACTION_FINISH },
            { "attach", ERROR_ACTION_ATTACH },
            { "enter", ERROR_ACTION_ENTER }, { "leave", ERROR_ACTION_LEAVE }
        };
        size_t i;

        for (i = 0; i < sizeof actions / sizeof actions[0]; i++) {
            if (strcmp(value, actions[i].word) == 0) {
                rule->action = actions[i].action;
                pending->has_action = 1;

                return 0;
            }
        }
        *what = "the action is not emit, hold, finish, attach, enter or "
            "leave.";

        return 1;
    }
    if (strcmp(key, "open") == 0) {
        if (strcmp(value, "true") != 0 && strcmp(value, "false") != 0) {
            *what = "open is true or false.";

            return 1;
        }
        rule->open = strcmp(value, "true") == 0;

        return 0;
    }
    if (strcmp(key, "kind") == 0 && kind_from_word(value) >= 0) {
        rule->fixed_kind = kind_from_word(value);
        rule->kind = -1;

        return 0;
    }
    if (strcmp(key, "file") == 0) {
        group = &rule->file;
    } else if (strcmp(key, "line") == 0) {
        group = &rule->line;
    } else if (strcmp(key, "column") == 0) {
        group = &rule->column;
    } else if (strcmp(key, "kind") == 0) {
        group = &rule->kind;
    } else if (strcmp(key, "text") == 0) {
        group = &rule->text;
    } else if (strcmp(key, "dir") == 0) {
        group = &rule->directory;
    }
    if (group == NULL) {
        *what = "the word at the start of the line is not known.";

        return 1;
    }
    if (group_from_word(value, group) != 0) {
        *what = "a group is a number from 0 to 9 (kind may also be "
            "error, warning or note).";

        return 1;
    }
    if (strcmp(key, "kind") == 0) {
        rule->fixed_kind = -1;
    }

    return 0;
}


/* Remove the blanks at the end of a line. */
static void
trim_end(char *line)
{
    size_t used = strlen(line);

    while (used > 0 && (line[used - 1] == '\r' || line[used - 1] == ' ' ||
                        line[used - 1] == '\t')) {
        used--;
        line[used] = '\0';
    }
}


/*
 * Read the next line of a format file into "line".  A line which ends with a
 * backslash goes on in the next line (the backslash is dropped, and so are
 * the blanks in front of the next line), so that a long expression can be
 * written in parts; a backslash at the end is never part of an expression.
 * "number" is the number of the last physical line which was read.  Returns
 * 1 if the line is too long.
 */
static int
read_line(const char *text, size_t length, size_t *at, size_t *number,
          char *line, size_t size)
{
    size_t used = 0;
    int continued;

    do {
        size_t end = *at;
        size_t part;
        size_t skip = 0;

        while (end < length && text[end] != '\n') {
            end++;
        }
        (*number)++;
        part = end - *at;
        if (used > 0) {
            while (skip < part && (text[*at + skip] == ' ' ||
                                   text[*at + skip] == '\t')) {
                skip++;
            }
        }
        if (used + part - skip >= size) {
            *at = end < length ? end + 1 : end;

            return 1;
        }
        memcpy(line + used, text + *at + skip, part - skip);
        used += part - skip;
        line[used] = '\0';
        *at = end < length ? end + 1 : end;
        trim_end(line);
        used = strlen(line);
        continued = used > 0 && line[used - 1] == '\\' && *at < length;
        if (continued != 0) {
            used--;
            line[used] = '\0';
        }
    } while (continued != 0);

    return 0;
}


int
error_parser_load(struct error_parser *parser, const char *name,
                  const char *text, size_t length, char *message,
                  size_t size)
{
    struct pending pending;
    char tool[ERROR_NAME];
    char line[PATTERN_MAX + 64];
    size_t at = 0;
    size_t number = 0;
    int open_rule = 0;

    message[0] = '\0';
    snprintf(tool, sizeof tool, "%s", name);
    while (at < length) {
        size_t first_number = number + 1;
        char *key;
        char *value;

        if (read_line(text, length, &at, &number, line, sizeof line) != 0) {
            set_message(message, size, name, first_number,
                        "the line is too long.");

            return 1;
        }
        key = line;
        while (*key == ' ' || *key == '\t') {
            key++;
        }
        if (*key == '\0' || *key == '#') {
            continue;
        }
        value = key + strcspn(key, " \t");
        if (*value != '\0') {
            *value = '\0';
            value++;
            while (*value == ' ' || *value == '\t') {
                value++;
            }
        }
        if (strcmp(key, "tool") == 0 || strcmp(key, "rule") == 0) {
            if (open_rule != 0 &&
                pending_finish(parser, &pending, name, message, size) != 0) {
                return 1;
            }
            open_rule = 0;
            if (value[0] == '\0' || strlen(value) >= ERROR_NAME) {
                set_message(message, size, name, first_number,
                            "a name is needed (at most 31 bytes).");

                return 1;
            }
            if (strcmp(key, "tool") == 0) {
                snprintf(tool, sizeof tool, "%s", value);
            } else {
                pending_start(&pending, tool, value, first_number);
                open_rule = 1;
            }
        } else {
            const char *what = NULL;

            if (open_rule == 0) {
                set_message(message, size, name, first_number,
                            "a line of a rule comes before any rule.");

                return 1;
            }
            if (set_attribute(&pending, key, value, &what) != 0) {
                set_message(message, size, name, first_number, what);

                return 1;
            }
        }
    }
    if (open_rule != 0 &&
        pending_finish(parser, &pending, name, message, size) != 0) {
        return 1;
    }

    return 0;
}


/* Applying the rules. */

int
error_parser_start(struct error_parser *parser, const char *base,
                   int warnings_only)
{
    forget_state(parser);
    parser->warnings_only = warnings_only != 0;
    if (base != NULL && base[0] != '\0') {
        parser->base = strdup(base);
        if (parser->base == NULL) {
            return 1;
        }
    }

    return 0;
}


/* A copy of group "index" of a match, "" if there is none. */
static char *
group_copy(const char *line, const regmatch_t *groups, int index)
{
    size_t length;
    char *copy;

    if (index < 0 || groups[index].rm_so < 0) {
        return strdup("");
    }
    length = conv_size(groups[index].rm_eo - groups[index].rm_so);
    copy = malloc(length + 1);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, line + groups[index].rm_so, length);
    copy[length] = '\0';

    return copy;
}


/* The number in group "index" of a match, 0 if there is none. */
static size_t
group_number(const char *line, const regmatch_t *groups, int index)
{
    size_t number = 0;
    regoff_t at;

    if (index < 0 || groups[index].rm_so < 0) {
        return 0;
    }
    for (at = groups[index].rm_so; at < groups[index].rm_eo; at++) {
        if (line[at] < '0' || line[at] > '9') {
            break;
        }
        number = number * 10 + conv_size(line[at] - '0');
        if (number > NUMBER_LIMIT) {
            return NUMBER_LIMIT;
        }
    }

    return number;
}


static int
lower(char letter)
{
    return letter >= 'A' && letter <= 'Z' ? letter - 'A' + 'a' : letter;
}


/* The kind which the words of a message name. */
static enum error_kind
classify(const char *text)
{
    static const struct {
        const char *prefix;
        enum error_kind kind;
    } words[] = {
        { "warn", ERROR_KIND_WARNING }, { "note", ERROR_KIND_NOTE },
        { "info", ERROR_KIND_NOTE }, { "remark", ERROR_KIND_NOTE },
        { "help", ERROR_KIND_NOTE }, { "hint", ERROR_KIND_NOTE }
    };
    size_t i;

    for (i = 0; i < sizeof words / sizeof words[0]; i++) {
        size_t length = strlen(words[i].prefix);
        size_t k;

        for (k = 0; k < length; k++) {
            if (lower(text[k]) != words[i].prefix[k]) {
                break;
            }
        }
        if (k == length) {
            return words[i].kind;
        }
    }

    return ERROR_KIND_ERROR;
}


/* The kind a rule gives to a line, with "other" when it says nothing. */
static enum error_kind
rule_kind(const struct error_rule *rule, const char *line,
          const regmatch_t *groups, enum error_kind other, int *failed)
{
    char *word;
    enum error_kind kind = other;

    if (rule->fixed_kind >= 0) {
        switch (rule->fixed_kind) {
        case ERROR_KIND_WARNING:
            return ERROR_KIND_WARNING;
        case ERROR_KIND_NOTE:
            return ERROR_KIND_NOTE;
        default:
            return ERROR_KIND_ERROR;
        }
    }
    if (rule->kind >= 0 && groups[rule->kind].rm_so >= 0) {
        word = group_copy(line, groups, rule->kind);
        if (word == NULL) {
            *failed = 1;

            return other;
        }
        kind = classify(word);
        free(word);
    }

    return kind;
}


/* The name resolved against the directory make is in, or the base. */
static char *
resolve(const struct error_parser *parser, const char *name)
{
    const char *directory = NULL;
    char *joined;
    char *plain;
    size_t size;

    if (name[0] != '/') {
        if (parser->directory_count > 0) {
            directory = parser->directory[parser->directory_count - 1];
        } else {
            directory = parser->base;
        }
    }
    size = strlen(name) + (directory != NULL ? strlen(directory) : 0) + 4;
    joined = malloc(size);
    plain = malloc(size);
    if (joined == NULL || plain == NULL) {
        free(joined);
        free(plain);

        return NULL;
    }
    if (directory != NULL) {
        snprintf(joined, size, "%s/%s", directory, name);
    } else {
        snprintf(joined, size, "%s", name);
    }
    if (error_normalize_path(joined, plain, size) != 0) {
        snprintf(plain, size, "%s", joined);
    }
    free(joined);

    return plain;
}


/* The name of a file as the list keeps it: with the prefix of the other
 * computer when the build ran there. */
static char *
resolve_file(const struct error_parser *parser, const char *name)
{
    char *plain = resolve(parser, name);
    char *joined;
    size_t size;

    if (plain == NULL || parser->prefix == NULL || plain[0] != '/') {
        return plain;
    }
    size = strlen(parser->prefix) + strlen(plain) + 1;
    joined = malloc(size);
    if (joined == NULL) {
        free(plain);

        return NULL;
    }
    snprintf(joined, size, "%s%s", parser->prefix, plain);
    free(plain);

    return joined;
}


int
error_parser_set_prefix(struct error_parser *parser, const char *prefix)
{
    free(parser->prefix);
    parser->prefix = NULL;
    if (prefix != NULL && prefix[0] != '\0') {
        parser->prefix = strdup(prefix);
        if (parser->prefix == NULL) {
            return 1;
        }
    }

    return 0;
}


/* Count a new error and keep it in the list if the mode wants it. */
static int
add_entry(struct error_parser *parser, struct error_list *list,
          const char *file, size_t line, size_t column, enum error_kind kind,
          const char *text, size_t output_line, int open)
{
    list->found[kind]++;
    parser->open_stored = 0;
    parser->open_pending = open != 0;
    if (parser->warnings_only != 0 && kind != ERROR_KIND_WARNING) {
        return 0;
    }
    if (error_list_add(list, file, line, column, kind, text, output_line) !=
        0) {
        return 1;
    }
    if (open != 0) {
        parser->open_index = list->count - 1;
        parser->open_stored = 1;
    }

    return 0;
}


static int
apply_emit(struct error_parser *parser, struct error_list *list,
           const struct error_rule *rule, const char *line,
           const regmatch_t *groups, size_t output_line)
{
    char *file = group_copy(line, groups, rule->file);
    char *text = group_copy(line, groups, rule->text);
    char *whole = file != NULL ? resolve_file(parser, file) : NULL;
    int failed = 0;
    int rc = 1;
    enum error_kind kind = rule_kind(rule, line, groups, ERROR_KIND_ERROR,
                                     &failed);

    if (whole != NULL && text != NULL && failed == 0) {
        rc = add_entry(parser, list, whole,
                       group_number(line, groups, rule->line),
                       group_number(line, groups, rule->column), kind, text,
                       output_line, rule->open);
    }
    free(file);
    free(text);
    free(whole);

    return rc;
}


static int
apply_hold(struct error_parser *parser, const struct error_rule *rule,
           const char *line, const regmatch_t *groups)
{
    char *text = group_copy(line, groups, rule->text);
    int failed = 0;
    enum error_kind kind = rule_kind(rule, line, groups, ERROR_KIND_ERROR,
                                     &failed);

    if (text == NULL || failed != 0) {
        free(text);

        return 1;
    }
    free(parser->held_text);
    parser->held_text = text;
    parser->held_kind = kind;
    parser->held = 1;

    return 0;
}


static int
apply_finish(struct error_parser *parser, struct error_list *list,
             const struct error_rule *rule, const char *line,
             const regmatch_t *groups, size_t output_line)
{
    char *file;
    char *whole;
    int rc = 1;

    if (parser->held == 0) {
        return 0;
    }
    file = group_copy(line, groups, rule->file);
    whole = file != NULL ? resolve_file(parser, file) : NULL;
    if (whole != NULL) {
        rc = add_entry(parser, list, whole,
                       group_number(line, groups, rule->line),
                       group_number(line, groups, rule->column),
                       parser->held_kind, parser->held_text, output_line, 0);
    }
    parser->held = 0;
    free(file);
    free(whole);

    return rc;
}


static int
apply_attach(struct error_parser *parser, struct error_list *list,
             const struct error_rule *rule, const char *line,
             const regmatch_t *groups)
{
    char *text;
    int failed = 0;
    enum error_kind kind;

    if (parser->open_pending == 0) {
        return 0;
    }
    text = group_copy(line, groups, rule->text);
    kind = rule_kind(rule, line, groups, ERROR_KIND_ERROR, &failed);
    if (text == NULL || failed != 0) {
        free(text);

        return 1;
    }
    list->found[ERROR_KIND_NOTE]--;
    list->found[kind]++;
    if (parser->open_stored != 0) {
        struct error_entry *entry = &list->entry[parser->open_index];

        free(entry->text);
        entry->text = text;
        entry->kind = kind;
    } else {
        free(text);
    }
    parser->open_stored = 0;
    parser->open_pending = 0;

    return 0;
}


static int
apply_enter(struct error_parser *parser, const struct error_rule *rule,
            const char *line, const regmatch_t *groups)
{
    char *name = group_copy(line, groups, rule->directory);
    char *whole = name != NULL ? resolve(parser, name) : NULL;

    free(name);
    if (whole == NULL) {
        return 1;
    }
    if (parser->directory_count >= ERROR_DIRECTORIES) {
        free(whole);

        return 0;
    }
    parser->directory[parser->directory_count] = whole;
    parser->directory_count++;

    return 0;
}


static void
apply_leave(struct error_parser *parser)
{
    if (parser->directory_count > 0) {
        parser->directory_count--;
        free(parser->directory[parser->directory_count]);
        parser->directory[parser->directory_count] = NULL;
    }
}


int
error_parser_line(struct error_parser *parser, struct error_list *list,
                  const char *line, size_t output_line)
{
    char probe[ERROR_LINE_MAX + 1];
    regmatch_t groups[ERROR_GROUPS];
    size_t length = strlen(line);
    size_t i;

    if (length == 0 || length > ERROR_LINE_MAX) {
        return 0;
    }
    /* Bytes above 127 are made question marks for the match only, so that a
     * line which is not valid UTF-8 is matched in any locale; the groups are
     * then cut from the original line, which has the same length. */
    for (i = 0; i < length; i++) {
        probe[i] = (line[i] & 0x80) != 0 ? '?' : line[i];
    }
    probe[length] = '\0';
    for (i = 0; i < parser->rule_count; i++) {
        const struct error_rule *rule = &parser->rule[i];

        if (regexec(&rule->regex, probe, ERROR_GROUPS, groups, 0) != 0) {
            continue;
        }
        switch (rule->action) {
        case ERROR_ACTION_EMIT:
            return apply_emit(parser, list, rule, line, groups, output_line);
        case ERROR_ACTION_HOLD:
            return apply_hold(parser, rule, line, groups);
        case ERROR_ACTION_FINISH:
            return apply_finish(parser, list, rule, line, groups,
                                output_line);
        case ERROR_ACTION_ATTACH:
            return apply_attach(parser, list, rule, line, groups);
        case ERROR_ACTION_ENTER:
            return apply_enter(parser, rule, line, groups);
        case ERROR_ACTION_LEAVE:
            apply_leave(parser);

            return 0;
        default:
            break;
        }

        return 0;
    }

    return 0;
}
