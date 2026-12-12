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
 * The data of a language: the reader of the data files, the sets of
 * languages, and the scanner.  See lang.h and docs/LANGUAGE-DATA.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "lang.h"
#include "conv.h"
#include "lang_forms.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ARGS 160
#define MAX_DATA_FILE 200000


/* ---- Small helpers ---- */

static int
is_digit(int c)
{
    return c >= '0' && c <= '9';
}


static int
is_alpha(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}


static int
is_hex_digit(int c)
{
    return is_digit(c) != 0 || (c >= 'a' && c <= 'f') ||
        (c >= 'A' && c <= 'F');
}


static int
fold(int c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 'a';
    }

    return c;
}


/* Whether a byte can be part of a word of the language. */
static int
is_word_byte(const struct language *lang, int c)
{
    if (is_alpha(c) || is_digit(c) || c == '_' || c >= 0x80) {
        return 1;
    }

    return c != 0 && lang->word_chars != NULL &&
        strchr(lang->word_chars, c) != NULL;
}


static char *
copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }

    return copy;
}


/* ---- Sets of words ---- */

static int
compare_words(const char *a, const char *b, int case_sensitive)
{
    size_t i = 0;

    while (a[i] != '\0' && b[i] != '\0') {
        int x = conv_uchar(a[i]);
        int y = conv_uchar(b[i]);

        if (case_sensitive == 0) {
            x = fold(x);
            y = fold(y);
        }
        if (x != y) {
            return x < y ? -1 : 1;
        }
        i++;
    }
    if (a[i] == b[i]) {
        return 0;
    }

    return a[i] == '\0' ? -1 : 1;
}


/* The same, with the length of the first text given. */
static int
compare_counted(const char *a, size_t length, const char *b,
                int case_sensitive)
{
    size_t i;

    for (i = 0; i < length; i++) {
        int x = conv_uchar(a[i]);
        int y = conv_uchar(b[i]);

        if (b[i] == '\0') {
            return 1;
        }
        if (case_sensitive == 0) {
            x = fold(x);
            y = fold(y);
        }
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }

    return b[length] == '\0' ? 0 : -1;
}


static int
words_add(struct lang_words *words, const char *text)
{
    char *copy;

    if (words->count == words->capacity) {
        size_t capacity = words->capacity == 0 ? 8 : words->capacity * 2;
        char **items = realloc(words->items, capacity * sizeof *items);

        if (items == NULL) {
            return 1;
        }
        words->items = items;
        words->capacity = capacity;
    }
    copy = copy_text(text);
    if (copy == NULL) {
        return 1;
    }
    words->items[words->count] = copy;
    words->count++;
    words->sorted = 0;

    return 0;
}


static void
words_free(struct lang_words *words)
{
    size_t i;

    for (i = 0; i < words->count; i++) {
        free(words->items[i]);
    }
    free(words->items);
    memset(words, 0, sizeof *words);
}


static void
words_sort(struct lang_words *words, int case_sensitive)
{
    size_t i;

    /* An insertion sort is enough: the lists hold a few hundred words. */
    for (i = 1; i < words->count; i++) {
        char *item = words->items[i];
        size_t j = i;

        while (j > 0 && compare_words(words->items[j - 1], item,
                                      case_sensitive) > 0) {
            words->items[j] = words->items[j - 1];
            j--;
        }
        words->items[j] = item;
    }
    words->sorted = case_sensitive != 0 ? 1 : 2;
}


int
lang_words_has(const struct lang_words *words, const char *text, size_t length,
               int case_sensitive)
{
    size_t low = 0;
    size_t high = words->count;

    if (words->sorted != (case_sensitive != 0 ? 1 : 2)) {
        size_t i;

        for (i = 0; i < words->count; i++) {
            if (compare_counted(text, length, words->items[i],
                                case_sensitive) == 0) {
                return 1;
            }
        }

        return 0;
    }
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = compare_counted(text, length, words->items[middle],
                                    case_sensitive);

        if (order == 0) {
            return 1;
        }
        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }

    return 0;
}


/* ---- Freeing ---- */

void
lang_free(struct language *lang)
{
    size_t i;

    if (lang == NULL) {
        return;
    }
    free(lang->title);
    free(lang->tab_columns);
    free(lang->word_chars);
    words_free(&lang->extensions);
    words_free(&lang->filenames);
    words_free(&lang->patterns);
    words_free(&lang->interpreters);
    words_free(&lang->first_line_extensions);
    words_free(&lang->unless_starts);
    words_free(&lang->include_names);
    for (i = 0; i < FIRST_KINDS; i++) {
        words_free(&lang->first_line[i]);
    }
    words_free(&lang->aliases);
    words_free(&lang->indent_after_unmatched);
    free(lang->hook);
    for (i = 0; i < lang->match_count; i++) {
        words_free(&lang->matches[i].openers);
    }
    free(lang->matches);
    words_free(&lang->line_comments);
    words_free(&lang->keywords);
    words_free(&lang->embed_open);
    words_free(&lang->embed_not);
    words_free(&lang->member_marks);
    words_free(&lang->name_after);
    words_free(&lang->continue_after);
    words_free(&lang->continue_after_value);
    words_free(&lang->continue_before);
    words_free(&lang->continue_aligned);
    words_free(&lang->quote_words);
    words_free(&lang->quote_pairs);
    words_free(&lang->regex_words);
    words_free(&lang->once_words);
    words_free(&lang->quote_literal);
    words_free(&lang->quote_patterns);
    words_free(&lang->quote_list);
    words_free(&lang->quote_names);
    words_free(&lang->separators);
    words_free(&lang->escape_marks);
    words_free(&lang->condition_words);
    words_free(&lang->condition_prefix);
    words_free(&lang->condition_unary);
    words_free(&lang->condition_binary);
    words_free(&lang->label_words);
    words_free(&lang->label_colon_words);
    words_free(&lang->text_commands);
    words_free(&lang->text_command_words);
    words_free(&lang->setting_commands);
    words_free(&lang->chain_words);
    words_free(&lang->modifier_words);
    for (i = 0; i < lang->after_count; i++) {
        words_free(&lang->afters[i].openers);
    }
    free(lang->afters);
    free(lang->text_blocks);
    words_free(&lang->void_elements);
    words_free(&lang->indent_after_end);
    words_free(&lang->indent_after_start);
    words_free(&lang->dedent_after_start);
    words_free(&lang->outdent_words);
    words_free(&lang->control_words);
    words_free(&lang->statement_end);
    words_free(&lang->electric);
    words_free(&lang->template_keys);
    words_free(&lang->routine_words);
    words_free(&lang->routine_exclude);
    words_free(&lang->routine_not_after);
    words_free(&lang->directives_indented);
    words_free(&lang->continue_not_after);
    words_free(&lang->continue_level_after);
    words_free(&lang->list_after);
    words_free(&lang->declare_words);
    words_free(&lang->header_words);
    words_free(&lang->begin_words);
    words_free(&lang->continue_wide);
    free(lang->block_comments);
    free(lang->regions);
    free(lang->strings);
    free(lang->characters);
    for (i = 0; i < lang->suffix_count; i++) {
        words_free(&lang->suffixes[i].follow);
    }
    free(lang->suffixes);
    for (i = 0; i < lang->align_count; i++) {
        words_free(&lang->aligns[i].openers);
    }
    free(lang->aligns);
    for (i = 0; i < lang->middle_count; i++) {
        words_free(&lang->middles[i].openers);
    }
    free(lang->middles);
    for (i = 0; i < LANG_RULE_KINDS; i++) {
        size_t j;

        for (j = 0; j < lang->rules[i].count; j++) {
            words_free(&lang->rules[i].items[j].openers);
        }
        free(lang->rules[i].items);
    }
    words_free(&lang->directive_lines);
    words_free(&lang->bare_words);
    words_free(&lang->hanging_blocks);
    words_free(&lang->header_body);
    words_free(&lang->goes_on);
    words_free(&lang->clause_words);
    words_free(&lang->opens_part);
    words_free(&lang->skip_closed);
    words_free(&lang->align_first);
    words_free(&lang->body_chain);
    words_free(&lang->nested_blocks);
    words_free(&lang->comma_level);
    for (i = 0; i < lang->template_count; i++) {
        size_t j;

        for (j = 0; j < lang->templates[i].count; j++) {
            free(lang->templates[i].lines[j]);
        }
    }
    free(lang->templates);
    free(lang);
}


/* ---- The reader ---- */

struct reader {
    struct language *lang;
    size_t line;                /* The number of the line, from one. */
    char *error;
    size_t error_size;
    struct lang_template *open_template;
};


#ifdef __GNUC__
#define LANG_PRINTF __attribute__((format(printf, 2, 3)))
#else
#define LANG_PRINTF
#endif

static int
fail(struct reader *reader, const char *format, ...) LANG_PRINTF;


static int
fail(struct reader *reader, const char *format, ...)
{
    size_t used = conv_size(snprintf(reader->error, reader->error_size,
                                    "line %lu: ",
                                    reader->line));
    va_list args;

    if (used < reader->error_size) {
        va_start(args, format);
        vsnprintf(reader->error + used, reader->error_size - used, format,
                  args);
        va_end(args);
    }

    return 1;
}


/* Split a line into words in place; a word may be in double quotes, with
 * the escapes \\ \" \n \t and \xHH.  Returns the number of words, or
 * (size_t) -1 and a message in "problem". */
static size_t
split_line(char *text, char **args, size_t max, const char **problem)
{
    size_t count = 0;
    char *in = text;

    while (*in != '\0') {
        char *out;
        int more;

        while (*in == ' ' || *in == '\t' || *in == '\r') {
            in++;
        }
        if (*in == '\0') {
            break;
        }
        if (count == max) {
            *problem = "too many words on the line";

            return conv_size(-1);
        }
        args[count] = in;
        out = in;
        if (*in == '"') {
            in++;
            while (*in != '"') {
                if (*in == '\0') {
                    *problem = "a quote is not closed";

                    return conv_size(-1);
                }
                if (*in == '\\') {
                    in++;
                    if (*in == 'n') {
                        *out = '\n';
                    } else if (*in == 't') {
                        *out = '\t';
                    } else if (*in == 'x') {
                        int value = 0;
                        int digits = 0;

                        while (digits < 2) {
                            int c = fold(conv_uchar(in[1]));

                            if (is_digit(c)) {
                                value = value * 16 + (c - '0');
                            } else if (c >= 'a' && c <= 'f') {
                                value = value * 16 + (c - 'a' + 10);
                            } else {
                                break;
                            }
                            in++;
                            digits++;
                        }
                        if (digits == 0 || value == 0) {
                            *problem = "bad \\x escape";

                            return conv_size(-1);
                        }
                        *out = conv_char(value);
                    } else if (*in == '\\' || *in == '"') {
                        *out = *in;
                    } else {
                        *problem = "unknown escape in a quoted word";

                        return conv_size(-1);
                    }
                } else {
                    *out = *in;
                }
                in++;
                out++;
            }
            in++;
            if (*in != '\0' && *in != ' ' && *in != '\t' && *in != '\r') {
                *problem = "text follows a quoted word";

                return conv_size(-1);
            }
        } else {
            while (*in != '\0' && *in != ' ' && *in != '\t' &&
                   *in != '\r') {
                if (*in == '"') {
                    *problem = "a quote inside a word";

                    return conv_size(-1);
                }
                *out = *in;
                in++;
                out++;
            }
        }
        more = *in != '\0';
        *out = '\0';
        if (more != 0) {
            in++;
        }
        count++;
    }

    return count;
}


static int
parse_boolean(struct reader *reader, const char *word, int *value)
{
    if (strcmp(word, "true") == 0) {
        *value = 1;

        return 0;
    }
    if (strcmp(word, "false") == 0) {
        *value = 0;

        return 0;
    }

    return fail(reader, "expected true or false, not \"%s\"", word);
}


static int
parse_number(struct reader *reader, const char *word, size_t *value)
{
    size_t result = 0;
    size_t i;

    if (word[0] == '\0') {
        return fail(reader, "expected a number, not \"%s\"", word);
    }
    for (i = 0; word[i] != '\0'; i++) {
        if (is_digit(word[i]) == 0 || result > 100000) {
            return fail(reader, "expected a number, not \"%s\"", word);
        }
        result = result * 10 + conv_size(word[i] - '0');
    }
    *value = result;

    return 0;
}


/* The words of a mark must be ASCII, not empty and not too long. */
static int
check_mark(struct reader *reader, const char *mark)
{
    size_t i;

    if (mark[0] == '\0' || strlen(mark) >= LANG_MARK) {
        return fail(reader, "bad length of the mark \"%s\"", mark);
    }
    for (i = 0; mark[i] != '\0'; i++) {
        if (conv_uchar(mark[i]) >= 0x80 || mark[i] == '\n') {
            return fail(reader, "the mark \"%s\" is not plain ASCII", mark);
        }
    }

    return 0;
}


static int
check_word(struct reader *reader, const char *word)
{
    if (word[0] == '\0' || strlen(word) >= LANG_WORD) {
        return fail(reader, "bad length of the word \"%s\"", word);
    }

    return 0;
}


static int
add_all(struct reader *reader, struct lang_words *words, char **args,
        size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (check_word(reader, args[i]) != 0) {
            return 1;
        }
        if (words_add(words, args[i]) != 0) {
            return fail(reader, "out of memory%s", "");
        }
    }

    return 0;
}


static void *
grow(void *array, size_t count, size_t item)
{
    return realloc(array, (count + 1) * item);
}


/* One quote form: string or character. */
static int
parse_quote(struct reader *reader, char **args, size_t count, int character,
            struct lang_quote *quote)
{
    size_t i;

    memset(quote, 0, sizeof *quote);
    if (count < 2) {
        return fail(reader, "%s needs an opening and a closing mark",
                    character != 0 ? "character" : "string");
    }
    if (check_mark(reader, args[0]) != 0 || check_mark(reader, args[1]) != 0) {
        return 1;
    }
    strcpy(quote->open, args[0]);
    strcpy(quote->close, args[1]);
    for (i = 2; i < count; i++) {
        if (strcmp(args[i], "escape") == 0 && i + 1 < count) {
            i++;
            if (strlen(args[i]) != 1) {
                return fail(reader, "the escape \"%s\" is not one byte",
                            args[i]);
            }
            quote->escape = conv_uchar(args[i][0]);
        } else if (strcmp(args[i], "multiline") == 0 && character == 0) {
            quote->multiline = 1;
        } else if (strcmp(args[i], "raw") == 0 && character == 0) {
            quote->raw = 1;
        } else if (strcmp(args[i], "wrapped") == 0 && character == 0) {
            quote->wrapped = 1;
        } else if (strcmp(args[i], "verbatim") == 0 && character == 0) {
            quote->verbatim = 1;
            quote->multiline = 1;
            quote->raw = 1;
        } else if (strcmp(args[i], "doubled") == 0 && character == 0) {
            quote->doubled = 1;
        } else if (strcmp(args[i], "repeat") == 0 && character == 0) {
            quote->repeat = 1;
        } else if (strcmp(args[i], "dashes") == 0 && character == 0) {
            quote->dashes = 1;
        } else if (strcmp(args[i], "regex") == 0 && character == 0) {
            quote->regex = 1;
        } else if (strcmp(args[i], "nested") == 0 && character == 0) {
            quote->nested = 1;
        } else if (strcmp(args[i], "format") == 0 && i + 1 < count &&
                   character == 0 && strlen(args[i + 1]) == 1) {
            i++;
            quote->format = conv_uchar(args[i][0]);
        } else if (strcmp(args[i], "variables") == 0) {
            quote->variables = 1;
        } else if (strcmp(args[i], "tick") == 0 && character != 0) {
            quote->tick = 1;
        } else if (strcmp(args[i], "code") == 0 && character != 0) {
            quote->code = 1;
        } else if (strcmp(args[i], "max") == 0 && i + 1 < count &&
                   character != 0) {
            i++;
            if (parse_number(reader, args[i], &quote->max) != 0) {
                return 1;
            }
        } else if (strcmp(args[i], "interpolate") == 0 && i + 1 < count &&
                   character == 0 && strlen(args[i + 1]) == 1) {
            i++;
            quote->interpolate = conv_uchar(args[i][0]);
        } else if (strcmp(args[i], "subexpression") == 0 && i + 1 < count &&
                   character == 0) {
            i++;
            if (check_mark(reader, args[i]) != 0) {
                return 1;
            }
            strcpy(quote->subexpression, args[i]);
        } else {
            return fail(reader, "unknown option \"%s\"", args[i]);
        }
    }

    return 0;
}


/* A list of bytes which fits in a small array of the language. */
static int
parse_bytes(struct reader *reader, const char *name, const char *bytes,
            char *to, size_t size)
{
    if (bytes[0] == '\0' || strlen(bytes) >= size) {
        return fail(reader, "%s needs from one to %lu bytes", name,
                    size - 1);
    }
    strcpy(to, bytes);

    return 0;
}


/* The directive "region OPEN CLOSE [nest BYTE]". */
static int
parse_region(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    struct lang_region *grown;
    struct lang_region *region;

    int attribute = count > 2 && strcmp(args[count - 1], "attribute") == 0;

    count -= attribute != 0 ? 1 : 0;
    if (check_mark(reader, args[0]) != 0 || check_mark(reader, args[1]) != 0 ||
        (count == 4 && (strcmp(args[2], "nest") != 0 ||
                        strlen(args[3]) != 1))) {
        return fail(reader, "bad region%s", "");
    }
    grown = grow(lang->regions, lang->region_count, sizeof *grown);
    if (grown == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    lang->regions = grown;
    region = &grown[lang->region_count];
    memset(region, 0, sizeof *region);
    strcpy(region->open, args[0]);
    strcpy(region->close, args[1]);
    if (count == 4) {
        region->nest = conv_uchar(args[3][0]);
    }
    region->attribute = attribute;
    lang->region_count++;

    return 0;
}


/* The directive "heredoc MARK [indented BYTE] [follow] [interpolate]". */
static int
parse_heredoc(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    size_t i;

    if (check_mark(reader, args[0]) != 0) {
        return 1;
    }
    strcpy(lang->heredoc_open, args[0]);
    lang->heredoc_indent = 0;
    lang->heredoc_follow = 0;
    for (i = 1; i < count; i++) {
        if (strcmp(args[i], "indented") == 0 && i + 1 < count &&
            strlen(args[i + 1]) == 1) {
            i++;
            lang->heredoc_indent = conv_uchar(args[i][0]);
        } else if (strcmp(args[i], "follow") == 0) {
            lang->heredoc_follow = 1;
        } else if (strcmp(args[i], "interpolate") == 0) {
            lang->heredoc_interpolate = 1;
        } else if (strcmp(args[i], "quoted") == 0) {
            lang->heredoc_quoted = 1;
        } else if (strcmp(args[i], "queue") == 0) {
            lang->heredoc_queue = 1;
        } else if (strcmp(args[i], "close") == 0 && i + 1 < count) {
            i++;
            if (check_mark(reader, args[i]) != 0) {
                return 1;
            }
            strcpy(lang->heredoc_close, args[i]);
        } else {
            return fail(reader, "unknown option \"%s\"", args[i]);
        }
    }

    return 0;
}


/* The directive "template NAME": the lines follow, up to "end". */
static int
begin_template(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    struct lang_template *list;

    if (count != 1 || check_word(reader, args[0]) != 0) {
        return fail(reader, "template needs one name%s", "");
    }
    list = grow(lang->templates, lang->template_count, sizeof *list);
    if (list == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    lang->templates = list;
    reader->open_template = &list[lang->template_count];
    memset(reader->open_template, 0, sizeof *reader->open_template);
    strcpy(reader->open_template->name, args[0]);
    lang->template_count++;

    return 0;
}


static int
add_pair(struct reader *reader, const char *open, const char *close,
         int is_word, int block)
{
    struct language *lang = reader->lang;
    struct lang_pair *pair;

    if (lang->pair_count == LANG_MAX_PAIRS) {
        return fail(reader, "too many pairs of brackets and words%s", "");
    }
    if (strlen(open) >= LANG_WORD || strlen(close) >= LANG_WORD ||
        open[0] == '\0' || close[0] == '\0') {
        return fail(reader, "bad pair \"%s\"", open);
    }
    pair = &lang->pairs[lang->pair_count];
    memset(pair, 0, sizeof *pair);
    strcpy(pair->open, open);
    strcpy(pair->close, close);
    pair->is_word = is_word;
    pair->block = block;
    lang->pair_count++;

    return 0;
}


/* The role which a name of the data stands for, or -1. */
static int
role_of_name(const char *name)
{
    static const char *const names[] = {
        "normal", "comment", "string", "character", "keyword", "number",
        "directive"
    };
    int i;

    for (i = 0; i < 7; i++) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }

    return -1;
}


/* "align-with WORD OPENER..." (kind 0), "middle WORD OPENER..." (kind 1),
 * "block-match WORD OPENER..." (kind 2) or "block-end WORD OPENER..."
 * (kind 3, kept with the words of align-with), or "command-after"
 * (kind 4). */
static int
parse_align(struct reader *reader, char **args, size_t count, int kind)
{
    struct language *lang = reader->lang;
    struct lang_align **table = kind == 1 ? &lang->middles :
        kind == 2 ? &lang->matches : kind == 4 ? &lang->afters :
        &lang->aligns;
    size_t *size = kind == 1 ? &lang->middle_count :
        kind == 2 ? &lang->match_count : kind == 4 ? &lang->after_count :
        &lang->align_count;
    struct lang_align *list;
    struct lang_align *entry;

    if (count < 2 || check_word(reader, args[0]) != 0) {
        return fail(reader, "%s needs a word and its openers",
                    kind == 1 ? "middle" :
                    kind == 2 ? "block-match" :
                    kind == 3 ? "block-end" :
                    kind == 4 ? "command-after" : "align-with");
    }
    list = grow(*table, *size, sizeof *list);
    if (list == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    *table = list;
    entry = &list[*size];
    memset(entry, 0, sizeof *entry);
    strcpy(entry->word, args[0]);
    entry->block_end = kind == 3;
    (*size)++;

    return add_all(reader, &entry->openers, args + 1, count - 1);
}


/* The rules of enum lang_rule: "NAME WORD WORD...".  The result is
 * negative if the name is not one of them, else as the other parsers. */
static int
parse_rule(struct reader *reader, const char *name, char **args, size_t count)
{
    static const char *const names[LANG_RULE_KINDS] = {
        "opens-not-after", "opens-not-before", "opens-only-with",
        "opens-only-in", "opens-section", "closes-with", "header",
        "goes-on-with", "align-declaration", "level-with"
    };
    size_t kind;

    for (kind = 0; kind < LANG_RULE_KINDS; kind++) {
        struct lang_rules *rules = &reader->lang->rules[kind];
        struct lang_align *list;
        struct lang_align *entry;

        if (strcmp(name, names[kind]) != 0) {
            continue;
        }
        if (count < 2 || check_word(reader, args[0]) != 0) {
            return fail(reader, "%s needs a word and its words", name);
        }
        list = grow(rules->items, rules->count, sizeof *list);
        if (list == NULL) {
            return fail(reader, "out of memory%s", "");
        }
        rules->items = list;
        entry = &list[rules->count];
        memset(entry, 0, sizeof *entry);
        strcpy(entry->word, args[0]);
        rules->count++;

        return add_all(reader, &entry->openers, args + 1, count - 1);
    }

    return -1;
}


/* "text-block OPEN CLOSE [last BYTE] [fields BYTES]". */
static int
parse_text_block(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    struct lang_text_block *grown;
    struct lang_text_block *block;
    size_t i;

    if (count < 2 || count % 2 != 0 || check_mark(reader, args[0]) != 0 ||
        check_mark(reader, args[1]) != 0) {
        return fail(reader, "bad text-block%s", "");
    }
    grown = grow(lang->text_blocks, lang->block_count, sizeof *grown);
    if (grown == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    lang->text_blocks = grown;
    block = &grown[lang->block_count];
    memset(block, 0, sizeof *block);
    strcpy(block->open, args[0]);
    strcpy(block->close, args[1]);
    for (i = 2; i < count; i += 2) {
        if (strcmp(args[i], "last") == 0 && strlen(args[i + 1]) == 1) {
            block->last = conv_uchar(args[i + 1][0]);
        } else if (strcmp(args[i], "fields") == 0 &&
                   strlen(args[i + 1]) < sizeof block->fields) {
            strcpy(block->fields, args[i + 1]);
        } else {
            return fail(reader, "unknown option \"%s\"", args[i]);
        }
    }
    lang->block_count++;

    return 0;
}


/* Add words to a kind of the first line of a language (the first-line
 * directive).  A kind of bytes takes only words of one byte each; the other
 * kinds take words of any length. */
static int
first_line_add(struct reader *reader, struct language *lang, const char *kind,
               char **words, size_t count)
{
    static const struct {
        const char *name;
        enum first_line_kind kind;
        int bytes;
    } kinds[] = {
        { "make-stop", FIRST_MAKE_STOP, 1 },
        { "make-comment", FIRST_MAKE_COMMENT, 0 },
        { "clause-start", FIRST_CLAUSE_START, 0 },
        { "clause-comment", FIRST_CLAUSE_COMMENT, 0 },
        { "clause-mark", FIRST_CLAUSE_MARK, 0 },
        { "clause-exclude", FIRST_CLAUSE_EXCLUDE, 1 },
        { "clause-quote", FIRST_CLAUSE_QUOTE, 1 },
        { "clause-stop", FIRST_CLAUSE_STOP, 1 },
        { "clause-end", FIRST_CLAUSE_END, 1 },
        { "include-start", FIRST_INCLUDE_START, 0 },
        { "include-word", FIRST_INCLUDE_WORD, 0 }
    };
    size_t k;
    size_t i;

    for (k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        if (strcmp(kind, kinds[k].name) == 0) {
            break;
        }
    }
    if (k == sizeof kinds / sizeof kinds[0]) {
        return fail(reader, "unknown kind of first line \"%s\"", kind);
    }
    if (kinds[k].bytes != 0) {
        for (i = 0; i < count; i++) {
            if (strlen(words[i]) != 1) {
                return fail(reader, "first-line %s takes bytes, not \"%s\"",
                            kind, words[i]);
            }
        }
    }

    return add_all(reader, &lang->first_line[kinds[k].kind], words, count);
}


/* The directives of the forms of lang_forms.c which are not lists.  Returns
 * minus one for another name. */
static int
parse_form(struct reader *reader, const char *name, char **rest, size_t n)
{
    struct language *lang = reader->lang;

    if (strcmp(name, "quote-multiline") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->quote_multiline);
    }
    if (strcmp(name, "regex-after-word") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->regex_after_word);
    }
    if (strcmp(name, "label-lines") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->label_lines);
    }
    if (strcmp(name, "once-pattern") == 0 && n >= 1) {
        if (n > 1 && add_all(reader, &lang->once_words, rest + 1, n - 1) !=
            0) {
            return 1;
        }

        return parse_bytes(reader, name, rest[0], lang->once,
                           sizeof lang->once);
    }
    if (strcmp(name, "attribute-mark") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->attribute_marks,
                           sizeof lang->attribute_marks);
    }
    if (strcmp(name, "character-name") == 0 && n == 1) {
        if (check_mark(reader, rest[0]) != 0) {
            return 1;
        }
        strcpy(lang->character_name, rest[0]);

        return 0;
    }
    if (strcmp(name, "symbol-mark") == 0 && n == 2) {
        int role = role_of_name(rest[1]);

        if (strlen(rest[0]) != 1 || conv_uchar(rest[0][0]) >= 0x80 ||
            role < 0) {
            return fail(reader, "bad symbol-mark \"%s\"", rest[0]);
        }
        if (lang->symbol_mark_count >= sizeof lang->symbol_marks - 1) {
            return fail(reader, "too many symbol-mark lines%s", "");
        }
        lang->symbol_marks[lang->symbol_mark_count] = rest[0][0];
        lang->symbol_roles[lang->symbol_mark_count] = role;
        lang->symbol_mark_count++;

        return 0;
    }
    if (strcmp(name, "first-line") == 0 && n >= 2) {
        return first_line_add(reader, lang, rest[0], rest + 1, n - 1);
    }
    if (strcmp(name, "unless-first-line") == 0 && n == 1) {
        if (strcmp(rest[0], "make-rule") != 0) {
            return fail(reader, "unknown kind of first line \"%s\"",
                        rest[0]);
        }
        lang->unless_make_rule = 1;

        return 0;
    }
    if (strcmp(name, "unless-first-line") == 0 && n >= 2) {
        if (strcmp(rest[0], "starts") != 0) {
            return fail(reader, "unknown kind of first line \"%s\"",
                        rest[0]);
        }

        return add_all(reader, &lang->unless_starts, rest + 1, n - 1);
    }
    if (strcmp(name, "extensions-if-first-line") == 0 && n >= 2) {
        if (strcmp(rest[0], "clause") != 0) {
            return fail(reader, "unknown kind of first line \"%s\"",
                        rest[0]);
        }

        return add_all(reader, &lang->first_line_extensions, rest + 1,
                       n - 1);
    }
    if (strcmp(name, "needs-first-lines") == 0 && n >= 2) {
        if (strcmp(rest[0], "include") != 0) {
            return fail(reader, "unknown kind of first lines \"%s\"",
                        rest[0]);
        }
        lang->needs_include = 1;

        return add_all(reader, &lang->include_names, rest + 1, n - 1);
    }
    if (strcmp(name, "key-mark") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->key_mark,
                           sizeof lang->key_mark);
    }
    if (strcmp(name, "quote-variables") == 0 && n == 2) {
        lang->variables_role = role_of_name(rest[1]);
        if (lang->variables_role < 0) {
            return fail(reader, "unknown role \"%s\"", rest[1]);
        }

        return parse_bytes(reader, name, rest[0], lang->variables,
                           sizeof lang->variables);
    }
    if (strcmp(name, "dos-variables") == 0 && (n == 2 || n == 3) &&
        strlen(rest[0]) == 1 && (n == 2 || strlen(rest[2]) == 1)) {
        lang->percent = conv_uchar(rest[0][0]);
        lang->percent_role = role_of_name(rest[1]);
        lang->delayed = n == 3 ? conv_uchar(rest[2][0]) : 0;

        return lang->percent_role < 0 ?
            fail(reader, "unknown role \"%s\"", rest[1]) : 0;
    }
    if (strcmp(name, "text-block") == 0) {
        return parse_text_block(reader, rest, n);
    }
    if (strcmp(name, "command-after") == 0) {
        return parse_align(reader, rest, n, 4);
    }
    if (strcmp(name, "text-command") == 0 && n >= 1) {
        if (n > 1 && add_all(reader, &lang->text_command_words, rest + 1,
                             n - 1) != 0) {
            return 1;
        }

        return add_all(reader, &lang->text_commands, rest, 1);
    }
    if (strcmp(name, "setting-command") == 0 && n == 3 &&
        strlen(rest[1]) == 1 && strlen(rest[2]) == 1) {
        lang->setting_separator = fold(conv_uchar(rest[1][0]));
        lang->setting_escape = fold(conv_uchar(rest[2][0]));

        return add_all(reader, &lang->setting_commands, rest, 1);
    }
    if (strcmp(name, "jp4nt-separator") == 0 && n == 1 &&
        strlen(rest[0]) == 1) {
        lang->jp4nt_separator = conv_uchar(rest[0][0]);

        return 0;
    }
    if (strcmp(name, "setting-parameter") == 0 && n == 1 &&
        strlen(rest[0]) == 1) {
        lang->setting_parameter = fold(conv_uchar(rest[0][0]));

        return 0;
    }
    if (strcmp(name, "setting-off") == 0 && n == 5 && strlen(rest[0]) == 1) {
        size_t k;

        lang->setting_off = fold(conv_uchar(rest[0][0]));
        for (k = 0; k < 4; k++) {
            if (strlen(rest[k + 1]) >= sizeof lang->off_digits[k]) {
                return fail(reader, "too many digits in setting-off%s", "");
            }
            strcpy(lang->off_digits[k], rest[k + 1]);
        }

        return 0;
    }

    return -1;
}


/* "based-number PREFIX BASES SIGNS FILL". */
static int
parse_based(struct reader *reader, char **args)
{
    struct language *lang = reader->lang;

    if (parse_bytes(reader, "based-number", args[0], lang->based_prefix,
                    sizeof lang->based_prefix) != 0 ||
        parse_bytes(reader, "based-number", args[1], lang->based_letters,
                    sizeof lang->based_letters) != 0 ||
        parse_bytes(reader, "based-number", args[2], lang->based_signs,
                    sizeof lang->based_signs) != 0) {
        return 1;
    }

    return parse_bytes(reader, "based-number", args[3], lang->based_fill,
                       sizeof lang->based_fill);
}


/* "align-also WORD OPENER...": more openers for the "align-with" of a word
 * which stands above. */
static int
parse_align_also(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    size_t i;

    for (i = 0; count >= 2 && i < lang->align_count; i++) {
        if (strcmp(lang->aligns[i].word, args[0]) == 0) {
            return add_all(reader, &lang->aligns[i].openers, args + 1,
                           count - 1);
        }
    }

    return fail(reader, "align-also needs the word of an align-with%s", "");
}


static int
parse_suffix(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    struct lang_suffix *list;
    struct lang_suffix *entry;

    if (count < 2 || check_word(reader, args[0]) != 0) {
        return fail(reader, "suffix needs a word and what may follow it%s",
                    "");
    }
    list = grow(lang->suffixes, lang->suffix_count, sizeof *list);
    if (list == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    lang->suffixes = list;
    entry = &list[lang->suffix_count];
    memset(entry, 0, sizeof *entry);
    strcpy(entry->word, args[0]);
    lang->suffix_count++;

    return add_all(reader, &entry->follow, args + 1, count - 1);
}


static int
parse_tab_columns(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    size_t *columns;
    size_t i;

    if (count < 2) {
        return fail(reader, "tab-columns needs at least two columns%s", "");
    }
    columns = malloc(count * sizeof *columns);
    if (columns == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    for (i = 0; i < count; i++) {
        size_t column = 0;

        if (parse_number(reader, args[i], &column) != 0 || column == 0 ||
            (i > 0 && column <= columns[i - 1] + 1)) {
            free(columns);

            return fail(reader, "tab columns must rise from one: \"%s\"",
                        args[i]);
        }
        columns[i] = column - 1;
    }
    free(lang->tab_columns);
    lang->tab_columns = columns;
    lang->tab_column_count = count;

    return 0;
}


/* The list of the language which a directive adds to, or NULL. */
static struct lang_words *
list_of(struct language *lang, const char *name)
{
    static const char *const names[] = {
        "extensions", "filenames", "line-comment", "keywords",
        "void-elements", "indent-after-end", "indent-after-start",
        "dedent-after-start", "outdent-words", "control-words",
        "statement-end", "electric", "template-keys", "routine-words",
        "routine-exclude", "patterns", "interpreters", "aliases",
        "indent-after-unmatched", "quote-words", "quote-pairs",
        "regex-words", "member-marks", "name-after", "continue-after",
        "continue-after-value", "continue-before", "embedded-not",
        "continue-aligned", "directive-line", "opens-not-in-brackets",
        "hanging-block", "header-body", "goes-on", "clause-words",
        "opens-part", "align-skip-closed", "body-chain",
        "nested-blocks", "comma-level",
        "quote-literal",
        "quote-patterns",
        "quote-list",
        "quote-names",
        "command-separator",
        "escape-mark",
        "condition-words",
        "condition-prefix",
        "condition-unary",
        "condition-binary",
        "label-words",
        "label-colon-words",
        "chain-words", "modifier-words", "routine-not-after",
        "directive-indented", "continue-not-after", "continue-level-after",
        "list-after", "declare-words", "header-words", "begin-words",
        "align-first"
    };
    struct lang_words *lists[sizeof names / sizeof names[0]];
    size_t i;

    lists[0] = &lang->extensions;
    lists[1] = &lang->filenames;
    lists[2] = &lang->line_comments;
    lists[3] = &lang->keywords;
    lists[4] = &lang->void_elements;
    lists[5] = &lang->indent_after_end;
    lists[6] = &lang->indent_after_start;
    lists[7] = &lang->dedent_after_start;
    lists[8] = &lang->outdent_words;
    lists[9] = &lang->control_words;
    lists[10] = &lang->statement_end;
    lists[11] = &lang->electric;
    lists[12] = &lang->template_keys;
    lists[13] = &lang->routine_words;
    lists[14] = &lang->routine_exclude;
    lists[15] = &lang->patterns;
    lists[16] = &lang->interpreters;
    lists[17] = &lang->aliases;
    lists[18] = &lang->indent_after_unmatched;
    lists[19] = &lang->quote_words;
    lists[20] = &lang->quote_pairs;
    lists[21] = &lang->regex_words;
    lists[22] = &lang->member_marks;
    lists[23] = &lang->name_after;
    lists[24] = &lang->continue_after;
    lists[25] = &lang->continue_after_value;
    lists[26] = &lang->continue_before;
    lists[27] = &lang->embed_not;
    lists[28] = &lang->continue_aligned;
    lists[29] = &lang->directive_lines;
    lists[30] = &lang->bare_words;
    lists[31] = &lang->hanging_blocks;
    lists[32] = &lang->header_body;
    lists[33] = &lang->goes_on;
    lists[34] = &lang->clause_words;
    lists[35] = &lang->opens_part;
    lists[36] = &lang->skip_closed;
    lists[37] = &lang->body_chain;
    lists[38] = &lang->nested_blocks;
    lists[39] = &lang->comma_level;
    lists[40] = &lang->quote_literal;
    lists[41] = &lang->quote_patterns;
    lists[42] = &lang->quote_list;
    lists[43] = &lang->quote_names;
    lists[44] = &lang->separators;
    lists[45] = &lang->escape_marks;
    lists[46] = &lang->condition_words;
    lists[47] = &lang->condition_prefix;
    lists[48] = &lang->condition_unary;
    lists[49] = &lang->condition_binary;
    lists[50] = &lang->label_words;
    lists[51] = &lang->label_colon_words;
    lists[52] = &lang->chain_words;
    lists[53] = &lang->modifier_words;
    lists[54] = &lang->routine_not_after;
    lists[55] = &lang->directives_indented;
    lists[56] = &lang->continue_not_after;
    lists[57] = &lang->continue_level_after;
    lists[58] = &lang->list_after;
    lists[59] = &lang->declare_words;
    lists[60] = &lang->header_words;
    lists[61] = &lang->begin_words;
    lists[62] = &lang->align_first;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (strcmp(name, names[i]) == 0) {
            return lists[i];
        }
    }

    return NULL;
}


const char *const lang_brace_style_names[LANG_BRACE_STYLE_COUNT] = {
    "default", "knr", "allman", "whitesmiths"
};

const char *const lang_class_names[LANG_CLASS_COUNT] = {
    "comment", "string", "character", "keyword", "number", "preprocessor"
};


/* The bit of a role of the scanner in a set of classes. */
static unsigned
role_bit(int role)
{
    switch (role) {
    case LANG_COMMENT:
        return 1u << LANG_CLASS_COMMENT;
    case LANG_STRING:
        return 1u << LANG_CLASS_STRING;
    case LANG_CHARACTER:
        return 1u << LANG_CLASS_CHARACTER;
    case LANG_KEYWORD:
        return 1u << LANG_CLASS_KEYWORD;
    case LANG_NUMBER:
        return 1u << LANG_CLASS_NUMBER;
    case LANG_PREPROCESSOR:
        return 1u << LANG_CLASS_PREPROCESSOR;
    default:
        return 0;
    }
}


unsigned
lang_classes(const struct language *lang)
{
    unsigned set = 0;
    size_t i;

    if (strcmp(lang->name, LANG_PLAIN_NAME) == 0) {
        return 0;
    }
    if (lang->line_comments.count > 0 || lang->comment_column != 0 ||
        lang->text_end != 0) {
        set |= role_bit(LANG_COMMENT);
    }
    if (lang->cells != 0) {
        set |= role_bit(lang->field_head) | role_bit(lang->field_tail) |
            role_bit(lang->cell_text) | role_bit(lang->cell_title);

        return set;
    }
    if (lang->fields != 0) {
        set |= role_bit(lang->field_head) | role_bit(lang->field_tail);

        return set;
    }
    for (i = 0; i < lang->block_comment_count; i++) {
        set |= role_bit(lang->block_comments[i].directive != 0 ?
                        LANG_PREPROCESSOR : LANG_COMMENT);
    }
    if (lang->string_count > 0 || lang->line_string[0] != '\0' ||
        lang->quote_words.count > 0 || lang->quote_pairs.count > 0 ||
        lang->heredoc_open[0] != '\0') {
        set |= role_bit(LANG_STRING);
    }
    if (lang->character_count > 0 || lang->character_codes[0] != '\0' ||
        lang->character_name[0] != '\0' || lang->escapes[0] != '\0' ||
        lang->escape_marks.count > 0 || lang->word_numbers != 0) {
        set |= role_bit(LANG_CHARACTER);
    }
    for (i = 0; i < lang->symbol_mark_count; i++) {
        set |= role_bit(lang->symbol_roles[i]);
    }
    if (lang->keywords.count > 0) {
        set |= role_bit(LANG_KEYWORD);
    }
    if (lang->directive_lines.count > 0 || lang->preprocessor != 0 ||
        lang->attribute_marks[0] != '\0' || lang->region_count > 0 ||
        lang->label_words.count > 0 || lang->embed_close[0] != '\0') {
        set |= role_bit(LANG_PREPROCESSOR);
    }
    if (lang->percent != 0) {
        set |= role_bit(lang->percent_role);
    }
    set |= role_bit(LANG_NUMBER);

    return set;
}


const char *const lang_indent_flag_names[LANG_INDENT_FLAG_COUNT] = {
    "indent-open-brace", "indent-close-brace", "indent-function-braces",
    "indent-begin-end", "indent-block-contents", "indent-block-end",
    "indent-declarations"
};


static int
parse_directive(struct reader *reader, char **args, size_t count)
{
    struct language *lang = reader->lang;
    const char *name = args[0];
    char **rest = args + 1;
    size_t n = count - 1;
    struct lang_words *list = list_of(lang, name);
    size_t number;

    if (list != NULL) {
        size_t k;

        if (n == 0) {
            return fail(reader, "%s needs at least one word", name);
        }
        if (strcmp(name, "line-comment") == 0) {
            for (k = 0; k < n; k++) {
                if (check_mark(reader, rest[k]) != 0) {
                    return 1;
                }
            }
        }

        return add_all(reader, list, rest, n);
    }

    if (strcmp(name, "title") == 0) {
        if (n != 1) {
            return fail(reader, "title needs one text%s", "");
        }
        free(lang->title);
        lang->title = copy_text(rest[0]);

        return lang->title == NULL ? fail(reader, "out of memory%s", "") : 0;
    }
    if (strcmp(name, "case-sensitive") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->case_sensitive);
    }
    if (strcmp(name, "tabs") == 0 && n == 1) {
        if (parse_number(reader, rest[0], &lang->tabs) != 0) {
            return 1;
        }

        return lang->tabs == 0 || lang->tabs > 32 ?
            fail(reader, "tabs must be from 1 to 32, not %s", rest[0]) : 0;
    }
    if (strcmp(name, "indent-width") == 0 && n == 1) {
        if (parse_number(reader, rest[0], &lang->indent_width) != 0) {
            return 1;
        }

        return lang->indent_width == 0 || lang->indent_width > 32 ?
            fail(reader, "indent-width must be from 1 to 32, not %s",
                 rest[0]) : 0;
    }
    if (strcmp(name, "trim-on-save") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->trim_on_save);
    }
    if (strcmp(name, "brace-styles") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->brace_styles);
    }
    if (strcmp(name, "sample") == 0 && n == 1) {
        if (lang->sample_count == LANG_SAMPLE_LINES) {
            return fail(reader, "a sample has at most %d lines",
                        LANG_SAMPLE_LINES);
        }
        if (strlen(rest[0]) >= LANG_SAMPLE_WIDTH) {
            return fail(reader, "a sample line has at most %d bytes",
                        LANG_SAMPLE_WIDTH - 1);
        }
        strcpy(lang->sample[lang->sample_count], rest[0]);
        lang->sample_count++;

        return 0;
    }
    for (number = 0; number < LANG_INDENT_FLAG_COUNT; number++) {
        if (strcmp(name, lang_indent_flag_names[number]) == 0 && n == 1) {
            return parse_boolean(reader, rest[0],
                                 &lang->indent_flag[number]);
        }
    }
    if (strcmp(name, "hook") == 0 && n == 1) {
        free(lang->hook);
        lang->hook = copy_text(rest[0]);

        return lang->hook == NULL ? fail(reader, "out of memory%s", "") : 0;
    }
    if (strcmp(name, "tab-columns") == 0) {
        return parse_tab_columns(reader, rest, n);
    }
    if (strcmp(name, "use-tabs") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->use_tabs);
    }
    if (strcmp(name, "indent-mode") == 0 && n == 1) {
        if (strcmp(rest[0], "none") == 0) {
            lang->indent_mode = LANG_INDENT_NONE;
        } else if (strcmp(rest[0], "regular") == 0) {
            lang->indent_mode = LANG_INDENT_REGULAR;
        } else if (strcmp(rest[0], "smart") == 0) {
            lang->indent_mode = LANG_INDENT_SMART;
        } else {
            return fail(reader, "unknown indent mode \"%s\"", rest[0]);
        }

        return 0;
    }
    if (strcmp(name, "word-chars") == 0 && n == 1) {
        free(lang->word_chars);
        lang->word_chars = copy_text(rest[0]);

        return lang->word_chars == NULL ?
            fail(reader, "out of memory%s", "") : 0;
    }
    if (strcmp(name, "sigil") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->sigils,
                           sizeof lang->sigils);
    }
    if (strcmp(name, "escape-char") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->escapes,
                           sizeof lang->escapes);
    }
    if (strcmp(name, "block-comment") == 0 && n >= 2 && n <= 4) {
        struct lang_block_comment *comments;
        int nested = 0;
        int directive = 0;
        int column1 = 0;
        int keep = 0;
        size_t k;

        if (check_mark(reader, rest[0]) != 0 ||
            check_mark(reader, rest[1]) != 0) {
            return fail(reader, "bad block-comment%s", "");
        }
        for (k = 2; k < n; k++) {
            if (strcmp(rest[k], "nested") == 0 && nested == 0) {
                nested = 1;
            } else if (strcmp(rest[k], "directive") == 0 && directive == 0) {
                directive = 1;
            } else if (strcmp(rest[k], "column1") == 0 && column1 == 0) {
                column1 = 1;
            } else if (strcmp(rest[k], "keep") == 0 && keep == 0) {
                keep = 1;
            } else {
                return fail(reader, "bad block-comment option \"%s\"",
                            rest[k]);
            }
        }
        comments = grow(lang->block_comments, lang->block_comment_count,
                        sizeof *comments);
        if (comments == NULL) {
            return fail(reader, "out of memory%s", "");
        }
        lang->block_comments = comments;
        strcpy(comments[lang->block_comment_count].open, rest[0]);
        strcpy(comments[lang->block_comment_count].close, rest[1]);
        comments[lang->block_comment_count].nested = nested;
        comments[lang->block_comment_count].directive = directive;
        comments[lang->block_comment_count].column1 = column1;
        comments[lang->block_comment_count].keep = keep;
        lang->block_comment_count++;

        return 0;
    }
    if (strcmp(name, "heredoc") == 0 && n >= 1) {
        return parse_heredoc(reader, rest, n);
    }
    if (strcmp(name, "embedded") == 0 && n >= 2) {
        size_t k;

        if (check_mark(reader, rest[0]) != 0) {
            return 1;
        }
        for (k = 1; k < n; k++) {
            if (check_mark(reader, rest[k]) != 0) {
                return 1;
            }
        }
        strcpy(lang->embed_close, rest[0]);

        return add_all(reader, &lang->embed_open, rest + 1, n - 1);
    }
    if (strcmp(name, "region") == 0 &&
        (n == 2 || n == 4 ||
         ((n == 3 || n == 5) && strcmp(rest[n - 1], "attribute") == 0))) {
        return parse_region(reader, rest, n);
    }
    if (strcmp(name, "character-code") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->character_codes,
                           sizeof lang->character_codes);
    }
    if (strcmp(name, "number-prefix") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->number_prefix,
                           sizeof lang->number_prefix);
    }
    if (strcmp(name, "number-chars") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->number_chars,
                           sizeof lang->number_chars);
    }
    if (strcmp(name, "exponent-letters") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->exponent_letters,
                           sizeof lang->exponent_letters);
    }
    if (strcmp(name, "string") == 0 || strcmp(name, "character") == 0) {
        int character = name[0] == 'c';
        struct lang_quote quote;
        struct lang_quote *grown;
        size_t *quote_count = character != 0 ? &lang->character_count :
            &lang->string_count;
        struct lang_quote **quotes = character != 0 ? &lang->characters :
            &lang->strings;

        if (parse_quote(reader, rest, n, character, &quote) != 0) {
            return 1;
        }
        grown = grow(*quotes, *quote_count, sizeof *grown);
        if (grown == NULL) {
            return fail(reader, "out of memory%s", "");
        }
        *quotes = grown;
        grown[*quote_count] = quote;
        (*quote_count)++;

        return 0;
    }
    if ((strcmp(name, "preprocessor") == 0 ||
         strcmp(name, "continuation") == 0) && n == 1) {
        if (strlen(rest[0]) != 1) {
            return fail(reader, "%s needs one byte", name);
        }
        if (name[0] == 'p') {
            lang->preprocessor = conv_uchar(rest[0][0]);
        } else {
            lang->continuation = conv_uchar(rest[0][0]);
        }

        return 0;
    }
    if (strcmp(name, "fields") == 0 && n == 2) {
        int head = role_of_name(rest[0]);
        int tail = role_of_name(rest[1]);

        if (head < 0 || tail < 0) {
            return fail(reader, "bad role in fields \"%s\"", rest[0]);
        }
        lang->fields = 1;
        lang->field_head = head;
        lang->field_tail = tail;

        return 0;
    }
    if (strcmp(name, "cells") == 0 && n == 4) {
        int roles[4];
        int k;

        for (k = 0; k < 4; k++) {
            roles[k] = role_of_name(rest[k]);
            if (roles[k] < 0) {
                return fail(reader, "bad role in cells \"%s\"", rest[k]);
            }
        }
        lang->fields = 1;
        lang->cells = 1;
        lang->field_head = roles[0];
        lang->field_tail = roles[1];
        lang->cell_text = roles[2];
        lang->cell_title = roles[3];

        return 0;
    }
    if (strcmp(name, "bracket") == 0 && (n == 2 || n == 3)) {
        if (strlen(rest[0]) != 1 || strlen(rest[1]) != 1 ||
            (n == 3 && strcmp(rest[2], "block") != 0)) {
            return fail(reader, "bad bracket \"%s\"", rest[0]);
        }

        return add_pair(reader, rest[0], rest[1], 0, n == 3);
    }
    if (strcmp(name, "block") == 0 && n == 2) {
        return add_pair(reader, rest[0], rest[1], 1, 1);
    }
    if (strcmp(name, "suffix") == 0) {
        return parse_suffix(reader, rest, n);
    }
    if (strcmp(name, "markup") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->markup);
    }
    {
        int rc = parse_rule(reader, name, rest, n);

        if (rc >= 0) {
            return rc;
        }
    }
    if (strcmp(name, "labels") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->labels);
    }
    if (strcmp(name, "based-number") == 0 && n == 4) {
        return parse_based(reader, rest);
    }
    if (strcmp(name, "align-with") == 0) {
        return parse_align(reader, rest, n, 0);
    }
    if (strcmp(name, "align-also") == 0) {
        return parse_align_also(reader, rest, n);
    }
    if (strcmp(name, "middle") == 0) {
        return parse_align(reader, rest, n, 1);
    }
    if (strcmp(name, "block-match") == 0) {
        return parse_align(reader, rest, n, 2);
    }
    if (strcmp(name, "block-end") == 0) {
        return parse_align(reader, rest, n, 3);
    }
    if (strcmp(name, "outer-language") == 0 && n == 1) {
        if (strlen(rest[0]) >= sizeof lang->outer_name) {
            return fail(reader, "bad outer-language \"%s\"", rest[0]);
        }
        strcpy(lang->outer_name, rest[0]);

        return 0;
    }
    if (strcmp(name, "comment-not-in-word") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->comment_not_in_word);
    }
    if (strcmp(name, "word-numbers") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->word_numbers);
    }
    if (strcmp(name, "number-break") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->number_break,
                           sizeof lang->number_break);
    }
    if (strcmp(name, "routine-skip") == 0 && n == 1) {
        return parse_bytes(reader, name, rest[0], lang->routine_skip,
                           sizeof lang->routine_skip);
    }
    if (strcmp(name, "continuation-indent") == 0 && n == 1) {
        if (strcmp(rest[0], "top") == 0) {
            lang->continuation_indent = 2;

            return 0;
        }

        return parse_boolean(reader, rest[0], &lang->continuation_indent);
    }
    if (strcmp(name, "comment-start") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->comment_start);
    }
    if (strcmp(name, "comment-block") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->comment_block);
    }
    if (strcmp(name, "template") == 0) {
        return begin_template(reader, rest, n);
    }
    if (strcmp(name, "code-column") == 0 && n == 1) {
        return parse_number(reader, rest[0], &lang->code_column);
    }
    if (strcmp(name, "text-end") == 0 && n == 1) {
        return parse_number(reader, rest[0], &lang->text_end);
    }
    if (strcmp(name, "sequence-end") == 0 && n == 1) {
        return parse_number(reader, rest[0], &lang->sequence_end);
    }
    if (strcmp(name, "comment-column") == 0 && n == 2) {
        if (parse_number(reader, rest[0], &lang->comment_column) != 0) {
            return 1;
        }
        if (strlen(rest[1]) >= sizeof lang->comment_marks) {
            return fail(reader, "too many comment marks%s", "");
        }
        strcpy(lang->comment_marks, rest[1]);

        return 0;
    }
    if (strcmp(name, "routine-c") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->routine_c);
    }
    if (strcmp(name, "routine-depth") == 0 && n == 2) {
        return parse_number(reader, rest[0], &lang->routine_min_depth) != 0 ||
            parse_number(reader, rest[1], &lang->routine_max_depth) != 0;
    }
    if (strcmp(name, "routine-receiver") == 0 && n == 1) {
        int flag = 1;

        if (parse_boolean(reader, rest[0], &flag) != 0) {
            return 1;
        }
        lang->routine_no_receiver = flag == 0;

        return 0;
    }
    if (strcmp(name, "control-bare") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->control_bare);
    }
    if (strcmp(name, "control-in-brackets") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->control_in_brackets);
    }
    if (strcmp(name, "control-anywhere") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->control_anywhere);
    }
    if (strcmp(name, "string-statements") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->string_statements);
    }
    if (strcmp(name, "continue-width") == 0 && n >= 2) {
        if (parse_number(reader, rest[0], &lang->continue_width) != 0 ||
            lang->continue_width > 32) {
            return fail(reader, "bad continue-width \"%s\"", rest[0]);
        }

        return add_all(reader, &lang->continue_wide, rest + 1, n - 1);
    }
    if (strcmp(name, "line-string") == 0 && n == 1) {
        if (check_mark(reader, rest[0]) != 0) {
            return 1;
        }
        strcpy(lang->line_string, rest[0]);

        return 0;
    }
    if (strcmp(name, "routine-scope") == 0 && n == 1) {
        return parse_boolean(reader, rest[0], &lang->routine_scope);
    }

    {
        int form = parse_form(reader, name, rest, n);

        if (form >= 0) {
            return form;
        }
    }

    return fail(reader, "unknown directive or wrong arguments: %s", name);
}


/* A line of a template: "|", optional ">" for the indent steps, one optional
 * blank, and the text. */
static int
template_line(struct reader *reader, const char *text)
{
    struct lang_template *template = reader->open_template;
    const char *at = text;
    size_t steps = 0;
    char *copy;
    size_t length;
    size_t i;

    if (template->count == LANG_TEMPLATE_LINES) {
        return fail(reader, "too many lines in the template %s",
                    template->name);
    }
    at++;
    while (*at == '>') {
        steps++;
        at++;
    }
    if (*at == ' ') {
        at++;
    }
    length = strlen(at);
    while (length > 0 && (at[length - 1] == '\r' || at[length - 1] == ' ')) {
        length--;
    }
    copy = malloc(steps + length + 1);
    if (copy == NULL) {
        return fail(reader, "out of memory%s", "");
    }
    for (i = 0; i < steps; i++) {
        copy[i] = '>';
    }
    memcpy(copy + steps, at, length);
    copy[steps + length] = '\0';
    template->lines[template->count] = copy;
    template->count++;

    return 0;
}


/* Sort the lists so that lang_words_has can search them. */
static void
sort_all(struct language *lang)
{
    int mode = lang->case_sensitive;
    size_t i;

    words_sort(&lang->extensions, 0);
    words_sort(&lang->first_line_extensions, 0);
    words_sort(&lang->filenames, 0);
    words_sort(&lang->template_keys, 0);
    words_sort(&lang->keywords, mode);
    words_sort(&lang->quote_words, mode);
    words_sort(&lang->quote_pairs, mode);
    words_sort(&lang->regex_words, mode);
    words_sort(&lang->once_words, mode);
    words_sort(&lang->quote_literal, mode);
    words_sort(&lang->quote_patterns, mode);
    words_sort(&lang->quote_list, mode);
    words_sort(&lang->quote_names, mode);
    words_sort(&lang->condition_words, mode);
    words_sort(&lang->condition_prefix, mode);
    words_sort(&lang->condition_unary, mode);
    words_sort(&lang->condition_binary, mode);
    words_sort(&lang->label_words, mode);
    words_sort(&lang->label_colon_words, mode);
    words_sort(&lang->text_commands, mode);
    words_sort(&lang->text_command_words, mode);
    words_sort(&lang->setting_commands, mode);
    words_sort(&lang->chain_words, mode);
    words_sort(&lang->modifier_words, mode);
    for (i = 0; i < lang->after_count; i++) {
        words_sort(&lang->afters[i].openers, mode);
    }
    words_sort(&lang->control_words, mode);
    words_sort(&lang->outdent_words, mode);
    words_sort(&lang->indent_after_start, mode);
    words_sort(&lang->dedent_after_start, mode);
    words_sort(&lang->indent_after_end, mode);
    words_sort(&lang->statement_end, mode);
    words_sort(&lang->routine_words, mode);
    words_sort(&lang->routine_exclude, mode);
    words_sort(&lang->routine_not_after, mode);
    words_sort(&lang->directives_indented, mode);
    words_sort(&lang->continue_not_after, mode);
    words_sort(&lang->continue_level_after, mode);
    words_sort(&lang->list_after, mode);
    words_sort(&lang->declare_words, mode);
    words_sort(&lang->header_words, mode);
    words_sort(&lang->begin_words, mode);
    words_sort(&lang->continue_wide, mode);
    words_sort(&lang->void_elements, mode);
    words_sort(&lang->electric, 1);
    for (i = 0; i < lang->align_count; i++) {
        words_sort(&lang->aligns[i].openers, mode);
    }
    for (i = 0; i < lang->middle_count; i++) {
        words_sort(&lang->middles[i].openers, mode);
    }
    for (i = 0; i < lang->suffix_count; i++) {
        words_sort(&lang->suffixes[i].follow, mode);
    }
    for (i = 0; i < LANG_RULE_KINDS; i++) {
        size_t j;

        for (j = 0; j < lang->rules[i].count; j++) {
            words_sort(&lang->rules[i].items[j].openers, mode);
        }
    }
    words_sort(&lang->directive_lines, mode);
    words_sort(&lang->bare_words, mode);
    words_sort(&lang->hanging_blocks, mode);
    words_sort(&lang->header_body, mode);
    words_sort(&lang->goes_on, mode);
    words_sort(&lang->clause_words, mode);
    words_sort(&lang->opens_part, mode);
    words_sort(&lang->skip_closed, mode);
    words_sort(&lang->align_first, mode);
    words_sort(&lang->body_chain, mode);
    words_sort(&lang->nested_blocks, mode);
    words_sort(&lang->comma_level, mode);
}


static int
finish(struct reader *reader)
{
    struct language *lang = reader->lang;

    if (lang->name[0] == '\0') {
        reader->line = 1;

        return fail(reader, "the data has no language line%s", "");
    }
    if (lang->tabs == 0) {
        lang->tabs = 4;
    }
    if (lang->code_column == 0) {
        lang->code_column = 1;
    }
    if (lang->routine_c != 0 &&
        lang->routine_max_depth < lang->routine_min_depth) {
        reader->line = 1;

        return fail(reader, "routine-depth: the maximum is below the minimum");
    }
    if (lang->markup != 0) {
        if (add_pair(reader, "<", ">", 0, 1) != 0) {
            return 1;
        }
        lang->pairs[lang->pair_count - 1].markup = 1;
    }
    sort_all(lang);

    return 0;
}


struct language *
lang_parse(const char *text, size_t length, char *error, size_t size)
{
    struct reader reader;
    struct language *lang = calloc(1, sizeof *lang);
    char *work;
    size_t at = 0;
    char *args[MAX_ARGS];

    if (size > 0) {
        error[0] = '\0';
    }
    if (lang == NULL) {
        snprintf(error, size, "out of memory");

        return NULL;
    }
    memset(&reader, 0, sizeof reader);
    reader.lang = lang;
    reader.error = error;
    reader.error_size = size;
    lang->case_sensitive = 1;
    lang->indent_mode = LANG_INDENT_REGULAR;
    work = malloc(length + 1);
    if (work == NULL) {
        lang_free(lang);
        snprintf(error, size, "out of memory");

        return NULL;
    }
    while (at < length) {
        size_t end = at;
        const char *problem = "";
        size_t count;
        char *start;

        while (end < length && text[end] != '\n') {
            end++;
        }
        memcpy(work, text + at, end - at);
        work[end - at] = '\0';
        at = end + 1;
        reader.line++;
        start = work;
        while (*start == ' ' || *start == '\t') {
            start++;
        }
        if (reader.open_template != NULL) {
            if (*start == '|') {
                if (template_line(&reader, start) != 0) {
                    free(work);
                    lang_free(lang);

                    return NULL;
                }

                continue;
            }
            if (strncmp(start, "end", 3) == 0 &&
                (start[3] == '\0' || start[3] == ' ' || start[3] == '\r')) {
                reader.open_template = NULL;

                continue;
            }
            if (*start == '\0' || *start == '#' || *start == '\r') {
                continue;
            }
            fail(&reader, "only | lines and end can stand in a template%s",
                 "");
            free(work);
            lang_free(lang);

            return NULL;
        }
        if (*start == '\0' || *start == '#' || *start == '\r') {
            continue;
        }
        count = split_line(start, args, MAX_ARGS, &problem);
        if (count == conv_size(-1)) {
            fail(&reader, "%s", problem);
            free(work);
            lang_free(lang);

            return NULL;
        }
        if (strcmp(args[0], "language") == 0) {
            if (count != 2 || strlen(args[1]) >= LANG_NAME) {
                fail(&reader, "language needs one name%s", "");
                free(work);
                lang_free(lang);

                return NULL;
            }
            strcpy(lang->name, args[1]);

            continue;
        }
        if (parse_directive(&reader, args, count) != 0) {
            free(work);
            lang_free(lang);

            return NULL;
        }
    }
    free(work);
    if (reader.open_template != NULL) {
        reader.line++;
        fail(&reader, "the template %s has no end", reader.open_template->name);
        lang_free(lang);

        return NULL;
    }
    if (finish(&reader) != 0) {
        lang_free(lang);

        return NULL;
    }

    return lang;
}


/* ---- Tabs ---- */

size_t
lang_next_tab_stop(const struct language *lang, size_t column)
{
    size_t i;

    if (lang->tab_column_count > 0) {
        size_t last = lang->tab_columns[lang->tab_column_count - 1];
        size_t step = last - lang->tab_columns[lang->tab_column_count - 2];

        for (i = 0; i < lang->tab_column_count; i++) {
            if (lang->tab_columns[i] > column) {
                return lang->tab_columns[i];
            }
        }

        return last + ((column - last) / step + 1) * step;
    }

    return (column / lang->tabs + 1) * lang->tabs;
}


void
lang_apply_tabs(const struct language *lang, struct buffer *buffer)
{
    /* The Tab key follows use-tabs: blanks when it is false. */
    buffer_set_tab_blanks(buffer, lang->use_tabs == 0);
    if (lang->tab_column_count > 0) {
        buffer_set_tab_stops(buffer, lang->tab_columns,
                                    lang->tab_column_count);
    } else {
        buffer_set_tab_interval(buffer, lang->tabs);
    }
}


/* ---- The scanner ---- */

static void
paint(unsigned char *roles, size_t from, size_t to, int role)
{
    if (roles != NULL && to > from) {
        memset(roles + from, role, to - from);
    }
}


static int
starts_with(const char *text, size_t length, size_t at, const char *mark)
{
    size_t n = strlen(mark);

    return n > 0 && at + n <= length && memcmp(text + at, mark, n) == 0;
}


/* Whether a mark stands at the place, with the case of the letters ignored
 * if "ignore" is set.  A mark which starts or ends with a letter (REM) must
 * not be part of a longer word. */
static int
mark_at_case(const struct language *lang, const char *text, size_t length,
             size_t at, const char *mark, int ignore)
{
    size_t n = strlen(mark);
    size_t k;

    if (n == 0 || at + n > length) {
        return 0;
    }
    for (k = 0; k < n; k++) {
        int a = conv_uchar(text[at + k]);
        int b = conv_uchar(mark[k]);

        if (a != b && (ignore == 0 || fold(a) != fold(b))) {
            return 0;
        }
    }
    if (is_word_byte(lang, conv_uchar(mark[0])) != 0 && at > 0 &&
        is_word_byte(lang, conv_uchar(text[at - 1])) != 0) {
        return 0;
    }
    if (is_word_byte(lang, conv_uchar(mark[n - 1])) != 0 &&
        at + n < length &&
        is_word_byte(lang, conv_uchar(text[at + n])) != 0) {
        return 0;
    }

    return 1;
}


static int
mark_at(const struct language *lang, const char *text, size_t length,
        size_t at, const char *mark)
{
    return mark_at_case(lang, text, length, at, mark, 0);
}


/* The byte offset of the character that covers a screen column, counted
 * from the start of the line; the length if the line ends before. */
static size_t
offset_of_column(const struct language *lang, const char *text,
                 size_t length, size_t column)
{
    size_t offset = 0;
    size_t at = 0;

    while (offset < length) {
        unsigned char c = conv_uchar(text[offset]);
        size_t next = at + 1;

        if (c == '\t') {
            next = lang_next_tab_stop(lang, at);
        } else if (c >= 0x80 && c < 0xc0) {
            next = at;
        }
        if (next > column) {
            return offset;
        }
        at = next;
        offset++;
    }

    return length;
}


size_t
lang_code_offset(const struct language *lang, const char *text,
                 size_t length)
{
    if (lang->sequence_end == 0) {
        return 0;
    }

    return offset_of_column(lang, text, length, lang->sequence_end);
}


int
lang_column_comment(const struct language *lang, const char *text,
                    size_t length)
{
    size_t mark;

    if (lang->comment_column == 0) {
        return 0;
    }
    mark = offset_of_column(lang, text, length, lang->comment_column - 1);

    return mark < length && conv_uchar(text[mark]) != 0 &&
        strchr(lang->comment_marks, text[mark]) != NULL;
}


static size_t
scan_block(const struct language *lang, struct lang_state *state,
           const char *text, size_t length, size_t at, unsigned char *roles)
{
    const struct lang_block_comment *comment =
        &lang->block_comments[state->index];
    size_t open_length = strlen(comment->open);
    size_t close_length = strlen(comment->close);
    int role = comment->directive != 0 ? LANG_PREPROCESSOR : LANG_COMMENT;
    size_t start = at;

    while (at < length) {
        if (comment->nested != 0 &&
            starts_with(text, length, at, comment->open) != 0) {
            state->depth++;
            at += open_length;

            continue;
        }
        if (starts_with(text, length, at, comment->close) != 0 &&
            (comment->column1 == 0 || at == 0)) {
            at += close_length;
            if (state->depth > 1) {
                state->depth--;

                continue;
            }
            state->depth = 0;
            state->mode = LANG_MODE_NORMAL;
            paint(roles, start, at, role);

            return at;
        }
        at++;
    }
    paint(roles, start, length, role);

    return length;
}


/* The block comment whose opening mark stands at the place (the longest
 * one), or the count of the forms if none does. */
static size_t
block_comment_at(const struct language *lang, const char *text, size_t length,
                 size_t at)
{
    size_t best = lang->block_comment_count;
    size_t i;

    for (i = 0; i < lang->block_comment_count; i++) {
        if (mark_at(lang, text, length, at, lang->block_comments[i].open) !=
            0 && (lang->block_comments[i].column1 == 0 || at == 0) &&
            (best == lang->block_comment_count ||
             strlen(lang->block_comments[i].open) >
             strlen(lang->block_comments[best].open))) {
            best = i;
        }
    }

    return best;
}


/* Whether the closing mark of a "doubled" string stands twice at the place:
 * both marks are then a part of the text. */
static int
doubled_at(const struct lang_quote *quote, const char *text, size_t length,
           size_t at)
{
    return quote->doubled != 0 &&
        starts_with(text, length, at, quote->close) != 0 &&
        starts_with(text, length, at + strlen(quote->close),
                    quote->close) != 0;
}


/* Whether the bytes from "from" to "to" are all blanks. */
static int
all_blank(const char *text, size_t from, size_t to)
{
    while (from < to) {
        if (text[from] != ' ' && text[from] != '\t' && text[from] != '\r') {
            return 0;
        }
        from++;
    }

    return 1;
}


/* A quoted text which opens at a place: the bytes of the opening mark and
 * the count of a "repeat" or "dashes" form. */
struct opening {
    size_t index;
    size_t size;
    size_t extra;
};


static const struct lang_quote *
quote_at(const struct language *lang, const struct lang_quote *quotes,
         size_t count, const char *text, size_t length, size_t at,
         struct opening *opening);


static size_t
string_end(const struct language *lang, const struct lang_quote *quote,
           const char *text, size_t length, size_t at, size_t extra,
           size_t nesting);


/* The count of the same byte from a place. */
static size_t
byte_run(const char *text, size_t length, size_t at, int c)
{
    size_t n = 0;

    while (at + n < length && conv_uchar(text[at + n]) == c) {
        n++;
    }

    return n;
}


/* The bytes of the closing mark which stands at the place, or zero. */
static size_t
close_at(const struct lang_quote *quote, const char *text, size_t length,
         size_t at, size_t extra)
{
    size_t size = strlen(quote->close);
    int first = conv_uchar(quote->close[0]);

    if (quote->dashes != 0) {
        if (at >= length || conv_uchar(text[at]) != first ||
            byte_run(text, length, at + 1, '-') != extra ||
            starts_with(text, length, at + 1 + extra,
                        quote->close + 1) == 0) {
            return 0;
        }

        return size + extra;
    }
    if (starts_with(text, length, at, quote->close) == 0) {
        return 0;
    }
    if (quote->repeat != 0 &&
        byte_run(text, length, at + size, first) < extra) {
        return 0;
    }

    return size + (quote->repeat != 0 ? extra : 0);
}


/* The count of the opening brackets which the mark of a hole ends in: 2
 * for "{{", 1 for "$(" and "${". */
static size_t
hole_depth(const struct lang_quote *quote)
{
    size_t size = strlen(quote->subexpression);
    char open = quote->subexpression[size - 1];
    size_t n = 0;

    while (n < size && quote->subexpression[size - 1 - n] == open) {
        n++;
    }

    return n;
}


/* The bytes which are plain text although the mark of a hole fits: a
 * brace which is written twice ("{{" in an interpolated string of C#). */
static size_t
hole_literal(const struct lang_quote *quote, const char *text, size_t length,
             size_t at)
{
    size_t size = strlen(quote->subexpression);

    if (quote->subexpression[0] != '{' ||
        byte_run(text, length, at, '{') <= size) {
        return 0;
    }

    return size == 1 ? 2 : 1;
}


/* The longest nesting of strings in holes which is followed. */
#define HOLE_NESTING 8


/* Set the marks of bytes. */
static void
mark_bytes(unsigned char *marks, size_t from, size_t to, int mark)
{
    while (marks != NULL && from < to) {
        marks[from] = conv_uchar(marks[from] | mark);
        from++;
    }
}


static int
is_name_start(int c)
{
    return is_alpha(c) || c == '_' || c >= 0x80;
}


static size_t
name_run(const char *text, size_t length, size_t at)
{
    while (at < length && (is_name_start(conv_uchar(text[at])) != 0 ||
                           is_digit(conv_uchar(text[at])) != 0)) {
        at++;
    }

    return at;
}


/* The end of a quoted text which starts at the place, in code which stands
 * in a string, or zero if no quote starts there. */
static size_t
inner_string_end(const struct language *lang, const char *text, size_t length,
                 size_t at)
{
    struct opening opening;
    const struct lang_quote *quote = quote_at(lang, lang->strings,
                                              lang->string_count, text,
                                              length, at, &opening);

    if (quote == NULL) {
        quote = quote_at(lang, lang->characters, lang->character_count, text,
                         length, at, &opening);
    }
    if (quote == NULL) {
        return 0;
    }

    return string_end(lang, quote, text, length, at + opening.size,
                      opening.extra, 0);
}


/* The byte after the bracket which closes the one at "at", with the quoted
 * texts skipped; zero if the line ends first. */
static size_t
closing_end(const struct language *lang, const char *text, size_t length,
            size_t at)
{
    char open = text[at];
    char close = open == '{' ? '}' : ']';
    size_t depth = 0;

    while (at < length) {
        size_t end = inner_string_end(lang, text, length, at);

        if (end != 0) {
            at = end;

            continue;
        }
        if (text[at] == open) {
            depth++;
        } else if (text[at] == close) {
            depth--;
            if (depth == 0) {
                return at + 1;
            }
        }
        at++;
    }

    return 0;
}


/* The end of a variable inside a string which starts at the place: $name,
 * $name->member, $name[key], ${name} and {$expression}.  Zero if there is
 * none. */
static size_t
variable_end(const struct language *lang, int sigil, const char *text,
             size_t length, size_t at)
{
    int c = conv_uchar(text[at]);
    int next = at + 1 < length ? conv_uchar(text[at + 1]) : 0;
    size_t end;

    if (c == '{' && next == sigil) {
        return closing_end(lang, text, length, at);
    }
    if (c != sigil) {
        return 0;
    }
    if (next == '{') {
        end = closing_end(lang, text, length, at + 1);

        return end;
    }
    if (is_name_start(next) == 0) {
        return 0;
    }
    end = name_run(text, length, at + 1);
    if (end + 2 < length && text[end] == '-' && text[end + 1] == '>' &&
        is_name_start(conv_uchar(text[end + 2])) != 0) {
        return name_run(text, length, end + 2);
    }
    if (end < length && text[end] == '[') {
        size_t after = closing_end(lang, text, length, end);

        if (after != 0) {
            return after;
        }
    }

    return end;
}


/* Color code which stands in a string: quoted texts as strings, the rest as
 * the scanner colors it on its own. */
static void
paint_code(const struct language *lang, const char *text, size_t from,
           size_t to, unsigned char *roles, unsigned char *marks)
{
    size_t at = from;

    mark_bytes(marks, from, to, LANG_MARK_CODE);
    if (roles == NULL) {
        return;
    }
    while (from < to) {
        struct lang_state state;
        size_t end = 0;

        while (at < to) {
            end = inner_string_end(lang, text, to, at);
            if (end != 0) {
                break;
            }
            at++;
        }
        memset(&state, 0, sizeof state);
        state.inside = 1;
        if (at > from) {
            lang_scan_line(lang, &state, text + from, at - from,
                           roles + from);
        }
        if (at < to) {
            paint(roles, at, end, LANG_STRING);
            at = end;
        }
        from = at;
    }
}


/* Code of a hole of a string from "at": up to the bracket which brings the
 * depth in "state" to zero, or the end of the line.  A "format" byte which
 * stands in no bracket of the hole ends the code too: the rest is text. */
static size_t
scan_subexpression(const struct language *lang, const struct lang_quote *quote,
                   struct lang_state *state, const char *text, size_t length,
                   size_t at, unsigned char *roles, unsigned char *marks)
{
    char open = quote->subexpression[strlen(quote->subexpression) - 1];
    char close = open == '(' ? ')' : '}';
    size_t base = hole_depth(quote);
    size_t nested = 0;
    size_t start = at;

    while (at < length) {
        size_t end = inner_string_end(lang, text, length, at);

        if (end != 0) {
            at = end;

            continue;
        }
        if (quote->format != 0 && state->sub == base && nested == 0 &&
            conv_uchar(text[at]) == quote->format) {
            if (byte_run(text, length, at, quote->format) == 1) {
                state->sub = 0;

                break;
            }
            at += byte_run(text, length, at, quote->format);

            continue;
        }
        if (text[at] == open) {
            state->sub++;
        } else if (text[at] == close) {
            state->sub--;
            if (state->sub == 0) {
                at++;

                break;
            }
        } else if (text[at] == '(' || text[at] == '[' || text[at] == '{') {
            nested++;
        } else if ((text[at] == ')' || text[at] == ']' || text[at] == '}') &&
                   nested > 0) {
            nested--;
        }
        at++;
    }
    paint_code(lang, text, start, at, roles, marks);

    return at;
}


static size_t
scan_string(const struct language *lang, struct lang_state *state,
            const char *text, size_t length, size_t at,
            unsigned char *roles, unsigned char *marks)
{
    const struct lang_quote *quote = &lang->strings[state->index];
    size_t extra = quote->repeat != 0 || quote->dashes != 0 ?
        state->depth : 0;
    size_t start = at;

    if (state->sub != 0) {
        at = scan_subexpression(lang, quote, state, text, length, at, roles,
                                marks);
        start = at;
    }
    while (at < length) {
        size_t end;

        /* Before the escape: the mark of a hole may start with it. */
        if (quote->subexpression[0] != '\0' &&
            starts_with(text, length, at, quote->subexpression) != 0) {
            end = hole_literal(quote, text, length, at);
            if (end != 0) {
                at += end;

                continue;
            }
            paint(roles, start, at, LANG_STRING);
            end = at + strlen(quote->subexpression);
            paint(roles, at, end, LANG_NORMAL);
            mark_bytes(marks, at, end, LANG_MARK_CODE);
            state->sub = hole_depth(quote);
            at = scan_subexpression(lang, quote, state, text, length, end,
                                    roles, marks);
            start = at;

            continue;
        }
        if (quote->escape != 0 && quote->raw == 0 &&
            conv_uchar(text[at]) == quote->escape) {
            if (at + 1 >= length) {
                /* An escape at the end of a line: the string goes on. */
                paint(roles, start, length, LANG_STRING);
                state->mode = LANG_MODE_STRING;

                return length;
            }
            at += 2;

            continue;
        }
        end = quote->interpolate == 0 ? 0 :
            variable_end(lang, quote->interpolate, text, length, at);
        if (end != 0) {
            paint(roles, start, at, LANG_STRING);
            paint_code(lang, text, at, end, roles, marks);
            at = end;
            start = at;

            continue;
        }
        if (doubled_at(quote, text, length, at) != 0) {
            at += 2 * strlen(quote->close);

            continue;
        }
        if (quote->nested != 0 && state->depth > 0 &&
            conv_uchar(text[at]) == conv_uchar(quote->close[0])) {
            state->depth--;
            at++;

            continue;
        }
        end = close_at(quote, text, length, at, extra);
        if (end != 0 &&
            (quote->verbatim == 0 || all_blank(text, 0, at) != 0)) {
            at += end;
            state->mode = LANG_MODE_NORMAL;
            if (extra != 0 || quote->nested != 0) {
                state->depth = 0;
            }
            paint(roles, start, at, LANG_STRING);

            return at;
        }
        if (quote->nested != 0 &&
            conv_uchar(text[at]) ==
            conv_uchar(quote->open[strlen(quote->open) - 1])) {
            state->depth++;
        }
        at++;
    }
    paint(roles, start, length, LANG_STRING);
    /* A hole of a string of one line does not go on. */
    if (quote->multiline == 0 && state->cut == 0) {
        state->sub = 0;
    }
    state->mode = quote->multiline != 0 || state->cut != 0 ?
        LANG_MODE_STRING : LANG_MODE_NORMAL;

    return length;
}


/* The end of a character code of Prolog (0'a, 0'\n, 0''') that opens at
 * "at", or zero: the mark does not stand after a letter, a digit or an
 * underscore, and it is followed by one character, by the closing byte twice,
 * or by an escape and the letters and digits which belong to it (up to "max"
 * bytes), which a second escape may end (0'\x41\). */
static size_t
character_code_form(const struct lang_quote *quote, const char *text,
                    size_t length, size_t at)
{
    size_t k = at + strlen(quote->open);
    size_t first = k;
    size_t close_length = strlen(quote->close);

    if ((at > 0 && (is_alpha(conv_uchar(text[at - 1])) != 0 ||
                    is_digit(conv_uchar(text[at - 1])) != 0 ||
                    text[at - 1] == '_')) || k >= length) {
        return 0;
    }
    if (quote->escape != 0 && conv_uchar(text[k]) == quote->escape) {
        k += k + 1 < length ? 2 : 1;
        while (k < length &&
               (is_alpha(conv_uchar(text[k])) != 0 ||
                is_digit(conv_uchar(text[k])) != 0) &&
               (quote->max == 0 || k - first < quote->max)) {
            k++;
        }
        if (k < length && conv_uchar(text[k]) == quote->escape) {
            k++;
        }

        return k;
    }
    if (starts_with(text, length, k, quote->close) != 0 &&
        starts_with(text, length, k + close_length, quote->close) != 0) {
        return k + 2 * close_length;
    }

    return k + buffer_char_length(text, length, k);
}


/* The end of a character literal that opens at "at", or zero if there is
 * none: the content is one character, or an escape of at most "max" bytes. */
static size_t
character_end(const struct lang_quote *quote, const char *text, size_t length,
              size_t at)
{
    size_t open_length = strlen(quote->open);
    size_t close_length = strlen(quote->close);
    size_t k = at + open_length;
    size_t first = k;

    if (quote->code != 0) {
        return character_code_form(quote, text, length, at);
    }
    if (k >= length) {
        return 0;
    }
    if (quote->escape != 0 && conv_uchar(text[k]) == quote->escape) {
        while (k < length) {
            if (conv_uchar(text[k]) == quote->escape) {
                k += 2;

                continue;
            }
            if (starts_with(text, length, k, quote->close) != 0) {
                return k + close_length;
            }
            if (quote->max != 0 && k - first >= quote->max) {
                return 0;
            }
            k++;
        }

        return 0;
    }
    k += buffer_char_length(text, length, k);
    if (starts_with(text, length, k, quote->close) != 0) {
        return k + close_length;
    }

    return 0;
}


/* Whether "/" at the place starts a pattern: no value stands before it,
 * no blank follows it, and a "/" with no blank before it closes it. */
static int
regex_at(const struct language *lang, const char *text, size_t length,
         size_t at)
{
    size_t before = at;
    size_t first;
    size_t k;

    if (at + 1 >= length || text[at + 1] == ' ' || text[at + 1] == '\t' ||
        text[at + 1] == '/' || text[at + 1] == '*') {
        return 0;
    }
    while (before > 0 &&
           (text[before - 1] == ' ' || text[before - 1] == '\t')) {
        before--;
    }
    first = before;
    while (first > 0 && is_word_byte(lang, conv_uchar(text[first - 1])) != 0) {
        first--;
    }
    if (first < before) {
        if (!(before - first == 6 &&
              memcmp(text + first, "return", 6) == 0) &&
            !(before - first == 2 && memcmp(text + first, "in", 2) == 0)) {
            return 0;
        }
    } else if (before > 0 && (text[before - 1] == '\0' ||
               strchr("=(,:[{;!&|?+-*<>~^%", text[before - 1]) == NULL)) {
        return 0;
    }
    for (k = at + 1; k < length; k++) {
        if (text[k] == '\\') {
            k++;
        } else if (text[k] == '/') {
            return text[k - 1] != ' ' && text[k - 1] != '\t';
        }
    }

    return 0;
}


/* Whether the quote form opens at the place; "opening" gets its size. */
static int
opens_at(const struct language *lang, const struct lang_quote *quote,
         const char *text, size_t length, size_t at, struct opening *opening)
{
    size_t size = strlen(quote->open);
    int last = conv_uchar(quote->open[size - 1]);

    opening->extra = 0;
    if (quote->dashes != 0) {
        char head[LANG_MARK];

        memcpy(head, quote->open, size - 1);
        head[size - 1] = '\0';
        if (mark_at(lang, text, length, at, head) == 0) {
            return 0;
        }
        opening->extra = byte_run(text, length, at + size - 1, '-');
        opening->size = size + opening->extra;

        return at + opening->size <= length &&
            conv_uchar(text[at + opening->size - 1]) == last;
    }
    if (mark_at(lang, text, length, at, quote->open) == 0 ||
        (quote->regex != 0 && regex_at(lang, text, length, at) == 0)) {
        return 0;
    }
    if (quote->repeat != 0) {
        opening->extra = byte_run(text, length, at + size, last);
    }
    opening->size = size + opening->extra;

    return quote->verbatim == 0 ||
        all_blank(text, at + opening->size, length) != 0;
}


/* The longest quote form whose opening mark stands at the place, or NULL. */
static const struct lang_quote *
quote_at(const struct language *lang, const struct lang_quote *quotes,
         size_t count, const char *text, size_t length, size_t at,
         struct opening *opening)
{
    const struct lang_quote *best = NULL;
    size_t i;

    for (i = 0; i < count; i++) {
        struct opening here;

        if (opens_at(lang, &quotes[i], text, length, at, &here) != 0 &&
            (best == NULL ||
             strlen(quotes[i].open) > strlen(best->open))) {
            best = &quotes[i];
            *opening = here;
            opening->index = i;
        }
    }

    return best;
}


/* The region whose opening mark stands at the place (the longest one), or
 * the count of the regions if none does. */
static size_t
region_at(const struct language *lang, const char *text, size_t length,
          size_t at)
{
    size_t best = lang->region_count;
    size_t i;

    for (i = 0; i < lang->region_count; i++) {
        if (mark_at_case(lang, text, length, at, lang->regions[i].open,
                         lang->case_sensitive == 0) != 0 &&
            (best == lang->region_count ||
             strlen(lang->regions[i].open) >
             strlen(lang->regions[best].open))) {
            best = i;
        }
    }

    return best;
}


/* Whether an attribute starts at the place: a name follows the mark, it
 * stands at the start of the line, after another one, "(" or ",", and when
 * it ends in the line a declaration or nothing follows it. */
static int
attribute_at(const struct lang_region *region, const char *text,
             size_t length, size_t at)
{
    size_t first = 0;
    size_t before = at;
    size_t k = at + strlen(region->open);
    size_t depth = 1;
    int line_start;

    if (k >= length || is_name_start(conv_uchar(text[k])) == 0) {
        return 0;
    }
    while (first < at && (text[first] == ' ' || text[first] == '\t')) {
        first++;
    }
    while (before > 0 &&
           (text[before - 1] == ' ' || text[before - 1] == '\t')) {
        before--;
    }
    line_start = first == at ||
        (before > 0 && text[before - 1] == region->close[0] &&
         starts_with(text, length, first, region->open) != 0);
    if (line_start == 0 &&
        (before == 0 || (text[before - 1] != '(' &&
                         text[before - 1] != ','))) {
        return 0;
    }
    while (k < length && depth > 0) {
        if (text[k] == '"') {
            k++;
            while (k < length && text[k] != '"') {
                k += text[k] == '\\' ? 2 : 1;
            }
        } else if (text[k] == region->open[0]) {
            depth++;
        } else if (text[k] == region->close[0]) {
            depth--;
        }
        k++;
    }
    if (depth > 0 || k > length) {
        return line_start;
    }
    while (k < length && (text[k] == ' ' || text[k] == '\t')) {
        k++;
    }
    if (k >= length || (line_start != 0 &&
        (text[k] == '/' || text[k] == region->open[0]))) {
        return line_start;
    }

    return is_name_start(conv_uchar(text[k])) != 0;
}


/* The line comment mark which stands at the place, or the count of the
 * marks if none does.  A region with a longer opening mark wins ("#[" of
 * PHP over "#"). */
static size_t
line_comment_at(const struct language *lang, const char *text, size_t length,
                size_t at, int separator)
{
    size_t i;

    for (i = 0; i < lang->line_comments.count; i++) {
        const char *mark = lang->line_comments.items[i];
        size_t region;
        int ignore = lang->case_sensitive == 0;

        if (mark_at_case(lang, text, length, at, mark, ignore) == 0 ||
            (lang->comment_start != 0 &&
             lang_forms_starts_command(lang, text, at, separator) == 0) ||
            (lang->comment_not_in_word != 0 && at > 0 &&
             is_word_byte(lang, conv_uchar(text[at - 1])) != 0) ||
            (lang->comment_not_in_word != 0 && at > 1 &&
             text[at - 1] == '{' && text[at - 2] == '$')) {
            continue;
        }
        region = region_at(lang, text, length, at);
        if (region == lang->region_count ||
            strlen(lang->regions[region].open) <= strlen(mark)) {
            return i;
        }
    }

    return lang->line_comments.count;
}


/* The byte after the hole of a string whose code starts at "at", or the
 * end of the line. */
static size_t
hole_end(const struct language *lang, const struct lang_quote *quote,
         const char *text, size_t length, size_t at, size_t nesting)
{
    char open = quote->subexpression[strlen(quote->subexpression) - 1];
    char close = open == '(' ? ')' : '}';
    size_t depth = hole_depth(quote);

    while (at < length) {
        struct opening opening;
        const struct lang_quote *inner =
            quote_at(lang, lang->strings, lang->string_count, text, length,
                     at, &opening);

        if (inner == NULL) {
            inner = quote_at(lang, lang->characters, lang->character_count,
                             text, length, at, &opening);
        }
        if (inner != NULL) {
            at = string_end(lang, inner, text, length, at + opening.size,
                            opening.extra, nesting + 1);

            continue;
        }
        if (text[at] == open) {
            depth++;
        } else if (text[at] == close) {
            depth--;
            if (depth == 0) {
                return at + 1;
            }
        }
        at++;
    }

    return length;
}


/* The end of a string whose content starts at "at" and which is closed in
 * the line, or the end of the line; used inside a region and a hole, where
 * a string hides the marks that it holds. */
static size_t
string_end(const struct language *lang, const struct lang_quote *quote,
           const char *text, size_t length, size_t at, size_t extra,
           size_t nesting)
{
    size_t depth = 0;

    while (at < length) {
        size_t size;

        if (quote->subexpression[0] != '\0' && nesting < HOLE_NESTING &&
            starts_with(text, length, at, quote->subexpression) != 0) {
            size = hole_literal(quote, text, length, at);
            at = size != 0 ? at + size :
                hole_end(lang, quote, text, length,
                         at + strlen(quote->subexpression), nesting);

            continue;
        }
        if (quote->escape != 0 && quote->raw == 0 &&
            conv_uchar(text[at]) == quote->escape) {
            at += 2;

            continue;
        }
        if (doubled_at(quote, text, length, at) != 0) {
            at += 2 * strlen(quote->close);

            continue;
        }
        if (quote->nested != 0 && depth > 0 &&
            conv_uchar(text[at]) == conv_uchar(quote->close[0])) {
            depth--;
            at++;

            continue;
        }
        size = close_at(quote, text, length, at, extra);
        if (size != 0) {
            return at + size;
        }
        if (quote->nested != 0 &&
            conv_uchar(text[at]) ==
            conv_uchar(quote->open[strlen(quote->open) - 1])) {
            depth++;
        }
        at++;
    }

    return length;
}


/* A region of the role directive (the attribute of Rust, the pragma of Ada)
 * from "at", which is after its opening mark or at the start of a line, to
 * the closing mark that brings the depth to zero. */
static size_t
scan_region(const struct language *lang, struct lang_state *state,
            const char *text, size_t length, size_t at, unsigned char *roles)
{
    const struct lang_region *region = &lang->regions[state->index];
    size_t close_length = strlen(region->close);
    size_t start = at;

    while (at < length) {
        const struct lang_quote *quote;
        struct opening opening;

        if (starts_with(text, length, at, region->close) != 0) {
            at += close_length;
            if (state->depth > 1) {
                state->depth--;

                continue;
            }
            state->depth = 0;
            state->mode = LANG_MODE_NORMAL;
            paint(roles, start, at, LANG_PREPROCESSOR);

            return at;
        }
        if (region->nest != 0 && conv_uchar(text[at]) == region->nest) {
            state->depth++;
            at++;

            continue;
        }
        quote = quote_at(lang, lang->strings, lang->string_count, text,
                         length, at, &opening);
        if (quote != NULL) {
            at = string_end(lang, quote, text, length, at + opening.size,
                            opening.extra, 0);

            continue;
        }
        at++;
    }
    paint(roles, start, length, LANG_PREPROCESSOR);

    return length;
}


/* Whether a byte is a letter which may stand before the sign of an exponent:
 * e and p unless the data name others (Oberon says eEdD). */
static int
exponent_letter(const struct language *lang, int c)
{
    if (lang->exponent_letters[0] != '\0') {
        return c != 0 && strchr(lang->exponent_letters, c) != NULL;
    }

    return fold(c) == 'e' || fold(c) == 'p';
}


/* The end of a number which starts at the place.  A byte of number-chars
 * (the # of Ada) goes on the number and opens or closes a based part, in
 * which a point may be followed by any digit of the base.  The sign of an
 * exponent follows e, or p in a hex number (0x1e+1 is a sum). */
static size_t
number_end(const struct language *lang, const char *text, size_t length,
           size_t at)
{
    size_t j = at + 1;
    int hex = j < length && text[at] == '0' &&
        (text[j] == 'x' || text[j] == 'X');
    int based = 0;

    while (j < length) {
        int d = conv_uchar(text[j]);
        int next = j + 1 < length ? conv_uchar(text[j + 1]) : 0;

        if (d != 0 && strchr(lang->number_chars, d) != NULL) {
            based = based == 0;
            j++;
        } else if (is_word_byte(lang, d) != 0 && d != '$' &&
                   (d == 0 || strchr(lang->number_break, d) == NULL)) {
            j++;
        } else if (d == '.' && next != 0 &&
                   (is_digit(next) != 0 ||
                    (based != 0 && is_hex_digit(next) != 0))) {
            j++;
        } else if ((d == '+' || d == '-') && is_digit(next) != 0 &&
                   (hex != 0 ? fold(conv_uchar(text[j - 1])) == 'p' :
                    exponent_letter(lang, conv_uchar(text[j - 1])) != 0)) {
            j++;
        } else {
            break;
        }
    }

    return j;
}


/* Whether an unsized based number starts at the prefix byte: a sign letter
 * if one stands, a base letter and a digit ('hFF, 'sb1), or a digit which
 * stands alone ('x). */
static int
based_number_at(const struct language *lang, const char *text, size_t length,
                size_t at)
{
    size_t j = at + 1;
    int c;

    if (j >= length) {
        return 0;
    }
    c = conv_uchar(text[j]);
    if (c != 0 && strchr(lang->based_fill, c) != NULL &&
        (j + 1 >= length ||
         is_word_byte(lang, conv_uchar(text[j + 1])) == 0)) {
        return 1;
    }
    if (c != 0 && strchr(lang->based_signs, c) != NULL && j + 1 < length) {
        j++;
        c = conv_uchar(text[j]);
    }
    if (c == 0 || strchr(lang->based_letters, c) == NULL || j + 1 >= length) {
        return 0;
    }
    c = conv_uchar(text[j + 1]);

    return is_hex_digit(c) != 0 || c == '?' || c == '_' || fold(c) == 'x' ||
        fold(c) == 'z';
}


/* Whether the line starts with one of the words of "directive-line". */
static int
directive_at(const struct language *lang, const char *text, size_t limit,
             size_t at)
{
    size_t end;

    while (at < limit && (text[at] == ' ' || text[at] == '\t')) {
        at++;
    }
    end = at;
    while (end < limit && is_word_byte(lang, conv_uchar(text[end])) != 0) {
        end++;
    }

    return end > at && lang_words_has(&lang->directive_lines, text + at,
                                      end - at, lang->case_sensitive) != 0;
}


/* Whether a number starts at the place with one of the prefix bytes ($FF,
 * %101, &17): $ is followed by a hex digit and the others by a decimal
 * digit, and the prefix does not stand in a word. */
static int
number_prefix_at(const struct language *lang, const char *text, size_t length,
                 size_t at)
{
    int c = conv_uchar(text[at]);
    int next;

    if (c != 0 && c == conv_uchar(lang->based_prefix[0]) &&
        based_number_at(lang, text, length, at) != 0) {
        return 1;
    }
    if (c == 0 || strchr(lang->number_prefix, c) == NULL ||
        at + 1 >= length) {
        return 0;
    }
    if (at > 0 && is_word_byte(lang, conv_uchar(text[at - 1])) != 0) {
        return 0;
    }
    next = conv_uchar(text[at + 1]);

    return c == '$' ? is_hex_digit(next) : is_digit(next);
}


/* The end of a character code of Pascal that starts at the place, or zero:
 * # and decimal digits or $ and hex digits.  The mark ^ and a letter is a
 * control character, but only when "joined": it follows a string or another
 * code with no blank, as a pointer sign never does. */
static size_t
character_code_end(const char *text, size_t length, size_t at, int joined)
{
    size_t k = at + 1;

    if (text[at] == '^') {
        return joined != 0 && k < length &&
            is_alpha(conv_uchar(text[k])) != 0 ? k + 1 : 0;
    }
    if (k < length && text[k] == '$') {
        k++;
        while (k < length && is_hex_digit(conv_uchar(text[k])) != 0) {
            k++;
        }

        return k > at + 2 ? k : 0;
    }
    while (k < length && is_digit(conv_uchar(text[k])) != 0) {
        k++;
    }

    return k > at + 1 ? k : 0;
}


/* The end of a character of Lisp (#\a, #\Space, #\() which starts at the
 * place with the mark of the language, or zero.  After the mark stands one
 * character (a UTF-8 sequence), and when that is a byte of a word the
 * bytes of a word which follow belong to the name of the character. */
static size_t
character_name_end(const struct language *lang, const char *text,
                   size_t length, size_t at)
{
    size_t mark = strlen(lang->character_name);
    size_t k;

    if (mark == 0 ||
        starts_with(text, length, at, lang->character_name) == 0 ||
        at + mark >= length) {
        return 0;
    }
    k = at + mark;
    k += buffer_char_length(text, length, k);
    if (is_word_byte(lang, conv_uchar(text[at + mark])) != 0) {
        while (k < length && is_word_byte(lang, conv_uchar(text[k])) != 0) {
            k++;
        }
    }

    return k;
}


/* The end of a symbol after a symbol mark (the byte at the place), or zero
 * when the byte follows a word byte or no byte of a word follows it. */
static size_t
symbol_end(const struct language *lang, const char *text, size_t length,
           size_t at)
{
    size_t k = at + 1;

    if ((at > 0 && is_word_byte(lang, conv_uchar(text[at - 1])) != 0) ||
        k >= length || is_word_byte(lang, conv_uchar(text[k])) == 0) {
        return 0;
    }
    while (k < length && is_word_byte(lang, conv_uchar(text[k])) != 0) {
        k++;
    }

    return k;
}


/* The bytes which a sigil at the place takes with it, so that they are no
 * comment and no quote ($# $" $' of Perl); zero if it takes none. */
static size_t
sigil_end(const struct language *lang, const char *text, size_t length,
          size_t at)
{
    size_t end = at + 2;
    int next;

    if (text[at] == '\0' || strchr(lang->sigils, text[at]) == NULL ||
        at + 1 >= length) {
        return 0;
    }
    next = conv_uchar(text[at + 1]);
    if (is_alpha(next) || is_digit(next) || next == '_' || next >= 0x80 ||
        next == '\0' || strchr(" \t{}()[]", next) != NULL) {
        return 0;
    }
    /* $#name is the last index of the array name. */
    while (next == '#' && end < length &&
           is_word_byte(lang, conv_uchar(text[end])) != 0) {
        end++;
    }

    return end;
}


/* ---- Here documents ---- */

/* A byte of the closing word of a here document. */
static int
is_tag_byte(int c)
{
    return is_alpha(c) || is_digit(c) || c == '_' || c >= 0x80;
}


/* The closing word of a here document is carried from line to line as a hash
 * in the depth of the state, so that the state stays small. */
static size_t
tag_hash(const char *text, size_t length)
{
    size_t hash = 2166136261u;
    size_t i;

    for (i = 0; i < length; i++) {
        hash = (hash ^ conv_uchar(text[i])) * 16777619u;
    }

    return hash;
}


/* The start of a here document at the place: the end of its mark and word,
 * or zero if there is none.  "next" gets the state of the lines of the
 * document. */
static size_t
heredoc_at(const struct language *lang, const char *text, size_t length,
           size_t at, struct lang_state *next)
{
    size_t k = at + strlen(lang->heredoc_open);
    size_t blank;
    size_t word;
    size_t end;
    int quote = 0;
    int escaped = 0;
    int indented = 0;
    size_t stop;

    if (lang->heredoc_open[0] == '\0' ||
        starts_with(text, length, at, lang->heredoc_open) == 0) {
        return 0;
    }
    if (lang->heredoc_close[0] != '\0' &&
        mark_at(lang, text, length, at, lang->heredoc_open) == 0) {
        return 0;
    }
    if (k < length && lang->heredoc_indent != 0 &&
        conv_uchar(text[k]) == lang->heredoc_indent) {
        indented = 1;
        k++;
    }
    blank = k;
    while (blank < length && (text[blank] == ' ' || text[blank] == '\t')) {
        blank++;
    }
    if (lang->heredoc_follow != 0 ||
        (blank < length && (text[blank] == '"' || text[blank] == '\''))) {
        k = blank;
    }
    if (k < length && text[k] == '\\' && lang->heredoc_follow == 0) {
        escaped = 1;
        k++;
    } else if (k < length &&
               (text[k] == '"' || text[k] == '\'' || text[k] == '`')) {
        quote = text[k];
        k++;
    }
    word = k;
    if (quote != 0 && lang->heredoc_quoted != 0) {
        while (k < length && text[k] != quote) {
            k++;
        }
        if (k == word) {
            return 0;
        }
    } else {
        if (word >= length || is_tag_byte(conv_uchar(text[word])) == 0 ||
            is_digit(conv_uchar(text[word])) != 0) {
            return 0;
        }
        while (k < length && is_tag_byte(conv_uchar(text[k])) != 0) {
            k++;
        }
    }
    stop = k;
    end = k;
    if (quote != 0) {
        if (k >= length || text[k] != quote) {
            return 0;
        }
        end = k + 1;
    }
    /* With a closing mark the word ends the line and nothing else stands
     * after it (q"EOS of D). */
    if (lang->heredoc_close[0] != '\0' &&
        (quote != 0 || escaped != 0 || all_blank(text, end, length) == 0)) {
        return 0;
    }
    /* A bare word after "<<" must not be a shift: x<<N. */
    if (lang->heredoc_follow == 0 && quote == 0 && escaped == 0 &&
        indented == 0 && at > 0 && lang->heredoc_close[0] == '\0' &&
        (text[at - 1] == '\0' || strchr(" \t(=,.", text[at - 1]) == NULL)) {
        return 0;
    }
    {
        unsigned flags = indented != 0 ? LANG_HEREDOC_INDENT : 0u;
        size_t hash = tag_hash(text + word, stop - word);

        if ((lang->heredoc_interpolate != 0 || lang->variables[0] != '\0') &&
            quote != '\'' && escaped == 0) {
            flags |= LANG_HEREDOC_INTERPOLATE;
        }
        if (next->mode == LANG_MODE_HEREDOC) {
            /* Without "queue" only the first of a line is followed. */
            if (lang->heredoc_queue != 0 && next->waiting < 3) {
                next->next_hash[next->waiting] = hash;
                next->next_flags[next->waiting] =
                    conv_uchar(conv_char(conv_int(flags)));
                next->waiting++;
            }
        } else {
            memset(next, 0, sizeof *next);
            next->mode = LANG_MODE_HEREDOC;
            next->flags = flags;
            next->depth = hash;
        }
    }

    return end;
}


/* A line of a text block (format of Perl, TEXT of 4NT). */
static size_t
scan_text_block(const struct language *lang, struct lang_state *state,
                const char *text, size_t length, unsigned char *roles,
                int structure)
{
    const struct lang_text_block *block = &lang->text_blocks[state->index];
    size_t end = lang_forms_block_closes(lang, state->index, text, length);
    size_t i;

    if (end != 0) {
        int role = lang_words_has(&lang->keywords, block->close,
                                  strlen(block->close),
                                  lang->case_sensitive) != 0 ?
            LANG_KEYWORD : LANG_STRING;

        paint(roles, 0, end, role);
        state->mode = LANG_MODE_NORMAL;
        state->index = 0;
        state->flags = 0;

        return end;
    }
    if ((state->flags & LANG_HEREDOC_ARGUMENTS) != 0) {
        state->flags &= ~LANG_HEREDOC_ARGUMENTS;
        paint(roles, 0, length, structure != 0 ? LANG_STRING : LANG_NORMAL);

        return length;
    }
    paint(roles, 0, length, LANG_STRING);
    if (block->fields[0] != '\0' && length > 0 && text[0] == '#') {
        paint(roles, 0, length, LANG_COMMENT);

        return length;
    }
    for (i = 0; i < length; i++) {
        if (text[i] != '\0' && strchr(block->fields, text[i]) != NULL) {
            state->flags |= LANG_HEREDOC_ARGUMENTS;
        }
    }

    return length;
}


/* A line of a here document, from "at": all of it is string, unless it is
 * the closing word. */
static size_t
scan_heredoc(const struct language *lang, struct lang_state *state,
             const char *text, size_t length, size_t at, unsigned char *roles,
             unsigned char *marks, int structure)
{
    size_t first = at;
    size_t end;

    if ((state->flags & LANG_HEREDOC_BLOCK) != 0) {
        return scan_text_block(lang, state, text, length, roles, structure);
    }
    if (lang->heredoc_follow != 0 ||
        (state->flags & LANG_HEREDOC_INDENT) != 0) {
        while (first < length &&
               (text[first] == ' ' || text[first] == '\t')) {
            first++;
        }
    }
    end = first;
    if (lang->heredoc_quoted != 0) {
        end = length;
        while (end > first &&
               (text[end - 1] == ' ' || text[end - 1] == '\t')) {
            end--;
        }
    } else {
        while (end < length && is_tag_byte(conv_uchar(text[end])) != 0) {
            end++;
        }
    }
    if (end > first && lang->heredoc_close[0] != '\0' &&
        tag_hash(text + first, end - first) == state->depth &&
        starts_with(text, length, end, lang->heredoc_close) != 0) {
        end += strlen(lang->heredoc_close);
        paint(roles, at, end, LANG_STRING);
        state->mode = LANG_MODE_NORMAL;
        state->flags = 0;
        state->depth = 0;

        return end;
    }
    if (end > first && lang->heredoc_close[0] == '\0' &&
        tag_hash(text + first, end - first) == state->depth &&
        (lang->heredoc_follow != 0 || all_blank(text, end, length) != 0)) {
        paint(roles, at, end, LANG_STRING);
        state->mode = LANG_MODE_NORMAL;
        state->flags = 0;
        state->depth = 0;

        return end;
    }
    paint(roles, at, length, LANG_STRING);
    if ((state->flags & LANG_HEREDOC_INTERPOLATE) == 0) {
        return length;
    }
    if (lang->heredoc_interpolate == 0) {
        if (structure == 0) {
            lang_forms_interpolate(lang, text, at, length, roles, 0);
        }

        return length;
    }
    while (at < length) {
        if (text[at] == '\\') {
            at += 2;

            continue;
        }
        end = variable_end(lang, '$', text, length, at);
        if (end != 0) {
            paint_code(lang, text, at, end, roles, marks);
            at = end;

            continue;
        }
        at++;
    }

    return length;
}


/* ---- Embedded code ---- */

/* The first opening tag of the embedded code at or after "at" (the longest
 * one at that place), without case; the length if there is none.  "size" gets
 * the bytes of the tag. */
static size_t
find_open_tag(const struct language *lang, const char *text, size_t length,
              size_t at, size_t *size)
{
    size_t k;
    size_t i;

    *size = 0;
    for (k = at; k < length; k++) {
        for (i = 0; i < lang->embed_not.count; i++) {
            if (mark_at_case(lang, text, length, k,
                             lang->embed_not.items[i], 1) != 0) {
                break;
            }
        }
        if (i < lang->embed_not.count) {
            continue;
        }
        for (i = 0; i < lang->embed_open.count; i++) {
            const char *tag = lang->embed_open.items[i];

            if (mark_at_case(lang, text, length, k, tag, 1) != 0 &&
                strlen(tag) > *size) {
                *size = strlen(tag);
            }
        }
        if (*size > 0) {
            return k;
        }
    }

    return length;
}


/* The first place of a mark at or after "at", or the length. */
static size_t
find_mark(const char *text, size_t length, size_t at, const char *mark)
{
    while (at < length && starts_with(text, length, at, mark) == 0) {
        at++;
    }

    return at;
}


int
lang_continuation(const struct language *lang)
{
    if (lang->jp4nt != 0 && lang->continuation == lang->jp4nt_separator) {
        return 0;
    }

    return lang->continuation;
}


static int
line_ends_with_continuation(const struct language *lang, const char *text,
                            size_t length)
{
    int byte = lang_continuation(lang);

    return byte != 0 && length > 0 &&
        conv_uchar(text[length - 1]) == conv_uchar(byte);
}


/* A language of fields: a line which starts with a line comment mark is a
 * comment, any other line has the role of the head for its first word and
 * the role of the tail for the rest.  No state goes to the next line. */
static void
scan_fields(const struct language *lang, struct lang_state *state,
            const char *text, size_t length, unsigned char *roles)
{
    size_t first = 0;
    size_t end;
    size_t i;

    state->mode = LANG_MODE_NORMAL;
    while (first < length && (text[first] == ' ' || text[first] == '\t')) {
        first++;
    }
    paint(roles, 0, first, LANG_NORMAL);
    for (i = 0; i < lang->line_comments.count; i++) {
        if (mark_at(lang, text, length, first,
                    lang->line_comments.items[i]) != 0) {
            paint(roles, first, length, LANG_COMMENT);

            return;
        }
    }
    end = first;
    while (end < length && text[end] != ' ' && text[end] != '\t') {
        end++;
    }
    paint(roles, first, end, lang->field_head);
    paint(roles, end, length, lang->field_tail);
}


/* The end of the cell which starts at "from": the first tab, or the first
 * blank which is followed by a blank or a tab, or the end of the text. */
static size_t
cell_end(const char *text, size_t length, size_t from)
{
    size_t end = from;

    while (end < length && text[end] != '\t' &&
           (text[end] != ' ' ||
            (end + 1 < length && text[end + 1] != ' ' &&
             text[end + 1] != '\t'))) {
        end++;
    }

    return end;
}


/* A language of cells (the list of key bindings in columns).  A line which
 * starts with a line comment mark is a comment.  Any other line is cut into
 * cells at the tabs and at the runs of two or more blanks.  A cell which
 * starts with "<" is a key: its first word has the role of the head and the
 * rest of it, if any, the role of the tail (the command).  The cell after a
 * key which has no rest is the command, with the role of the tail.  Any
 * other cell has the role of text when the line has a key, and the role of a
 * title when it has none. */
static void
scan_cells(const struct language *lang, struct lang_state *state,
           const char *text, size_t length, unsigned char *roles)
{
    size_t first = 0;
    size_t at;
    size_t i;
    int has_key = 0;
    int wait_command = 0;

    state->mode = LANG_MODE_NORMAL;
    paint(roles, 0, length, LANG_NORMAL);
    while (first < length && (text[first] == ' ' || text[first] == '\t')) {
        first++;
    }
    for (i = 0; i < lang->line_comments.count; i++) {
        if (mark_at(lang, text, length, first,
                    lang->line_comments.items[i]) != 0) {
            paint(roles, first, length, LANG_COMMENT);

            return;
        }
    }
    at = first;
    while (at < length) {
        size_t end = cell_end(text, length, at);

        if (text[at] == '<') {
            has_key = 1;
        }
        at = end;
        while (at < length && (text[at] == ' ' || text[at] == '\t')) {
            at++;
        }
    }
    at = first;
    while (at < length) {
        size_t end = cell_end(text, length, at);
        size_t word = at;

        if (text[at] == '<') {
            while (word < end && text[word] != ' ') {
                word++;
            }
            paint(roles, at, word, lang->field_head);
            paint(roles, word, end, lang->field_tail);
            wait_command = word == end;
        } else if (wait_command != 0) {
            paint(roles, at, end, lang->field_tail);
            wait_command = 0;
        } else {
            paint(roles, at, end,
                  has_key != 0 ? lang->cell_text : lang->cell_title);
        }
        at = end;
        while (at < length && (text[at] == ' ' || text[at] == '\t')) {
            at++;
        }
    }
}


/* The text from "from" to "to" which stands outside the tags: colored by
 * the outer language, whose state goes past the code between tags.  "cut" is
 * set when a tag and not the end of the line follows. */
static void
scan_host(const struct language *lang, struct lang_state *state,
          const char *text, size_t from, size_t to, int cut,
          unsigned char *roles)
{
    struct lang_state outer;

    if (lang->outer == NULL) {
        paint(roles, from, to, LANG_NORMAL);

        return;
    }
    memset(&outer, 0, sizeof outer);
    outer.mode = state->outer_mode;
    outer.index = state->outer_index;
    outer.depth = outer.mode == LANG_MODE_BLOCK_COMMENT ? 1 : 0;
    outer.cut = cut;
    lang_scan_line(lang->outer, &outer, text + from, to - from,
                   roles == NULL ? NULL : roles + from);
    state->outer_mode = outer.mode;
    state->outer_index = outer.mode == LANG_MODE_NORMAL ? 0 : outer.index;
}


/* Whether the text before "at", without blanks, ends with the mark. */
static int
ends_with_mark(const char *text, size_t at, const char *mark)
{
    size_t n = strlen(mark);

    return n <= at && memcmp(text + at - n, mark, n) == 0;
}


/* Whether the word from "at" to "end" is the name of something and no
 * keyword: after a member mark ($x->list), or after a word of "name-after"
 * (function list), if no other word follows it (const int N). */
static int
word_is_name(const struct language *lang, const char *text, size_t length,
             size_t at, size_t end)
{
    size_t before = at;
    size_t first;
    size_t i;

    while (before > 0 && (text[before - 1] == ' ' ||
                          text[before - 1] == '\t' ||
                          text[before - 1] == '&')) {
        before--;
    }
    for (i = 0; i < lang->member_marks.count; i++) {
        if (ends_with_mark(text, before, lang->member_marks.items[i]) != 0) {
            return 1;
        }
    }
    first = before;
    while (first > 0 && is_word_byte(lang, conv_uchar(text[first - 1])) != 0) {
        first--;
    }
    if (first == before ||
        lang_words_has(&lang->name_after, text + first, before - first,
                       lang->case_sensitive) == 0) {
        return 0;
    }
    while (end < length && (text[end] == ' ' || text[end] == '\t')) {
        end++;
    }

    return end >= length || is_word_byte(lang, conv_uchar(text[end])) == 0;
}


/* Whether the byte at the place is one of "number-break" which ends the
 * word from "first": a digit follows, and the word is empty, a number or
 * starts with "$". */
static int
breaks_number(const struct language *lang, const char *text, size_t length,
              size_t first, size_t at)
{
    return text[at] != '\0' && strchr(lang->number_break, text[at]) != NULL &&
        at + 1 < length && is_digit(conv_uchar(text[at + 1])) != 0 &&
        (first == at || is_digit(conv_uchar(text[first])) != 0 ||
         text[first] == '$');
}


/* The variables inside a string which starts at "from". */
static void
mark_variables(const struct language *lang, const struct lang_quote *quote,
               const char *text, size_t from, size_t to,
               unsigned char *roles, int structure, int parameter)
{
    if (structure != 0) {
        return;
    }
    lang_forms_variables_in(lang, text, from, to, roles, parameter);
    if (quote->variables != 0) {
        lang_forms_interpolate(lang, text, from, to, roles, 0);
    }
}


/* The byte which separates commands besides those of the data: the one the
 * file chose with SETDOS, or else the one of 4NT when its rules apply; zero
 * for none. */
static int
extra_separator(const struct language *lang, const struct lang_state *state)
{
    if (state->separator != 0) {
        return state->separator;
    }

    return lang->jp4nt != 0 ? lang->jp4nt_separator : 0;
}


/* The bytes of an escape at the place: a byte of the data or of the file, or
 * one of the marks of several bytes; zero if there is none. */
static size_t
escape_at(const struct language *lang, const struct lang_state *state,
          const char *text, size_t length, size_t at)
{
    int c = conv_uchar(text[at]);
    size_t i;

    if ((c != 0 && c == extra_separator(lang, state)) ||
        (state->off & LANG_OFF_ESCAPE) != 0) {
        return 0;
    }
    if (c != 0 && c != state->escape && lang->jp4nt != 0 &&
        c == lang->jp4nt_separator) {
        return 0;
    }
    if (c != 0 && (strchr(lang->escapes, c) != NULL || c == state->escape)) {
        return 1;
    }
    for (i = 0; i < lang->escape_marks.count; i++) {
        const char *mark = lang->escape_marks.items[i];

        if (starts_with(text, length, at, mark) != 0) {
            return strlen(mark);
        }
    }

    return 0;
}


/* The bytes of a separator of commands of the data ("%+") which starts at
 * the place, or zero. */
static size_t
mark_separator(const struct language *lang, const char *text, size_t length,
               size_t at)
{
    size_t i;

    for (i = 0; i < lang->separators.count; i++) {
        const char *mark = lang->separators.items[i];

        if (starts_with(text, length, at, mark) != 0) {
            return strlen(mark);
        }
    }

    return 0;
}


/* Whether the word at the place is the first argument of a text command:
 * the "off" of "echo off". */
static int
follows_text_command(const struct language *lang, const char *text,
                     size_t at)
{
    size_t end = at;
    size_t start;

    while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
        end--;
    }
    start = end;
    while (start > 0 &&
           is_word_byte(lang, conv_uchar(text[start - 1])) != 0) {
        start--;
    }

    return end < at && end > start &&
        lang_words_has(&lang->text_commands, text + start, end - start,
                       lang->case_sensitive) != 0;
}


/* The separator of commands which the file chose, or minus one when it
 * switched compound commands off. */
static int
chosen_separator(const struct language *lang, const struct lang_state *state)
{
    return (state->off & LANG_OFF_SEPARATOR) != 0 ? -1 :
        extra_separator(lang, state);
}


/* Whether the code from the start of the line up to "end" ends in a value,
 * so that a "/" which follows divides.  A line without code keeps what the
 * lines before said. */
static void
note_value(const struct language *lang, struct lang_state *state,
           const char *text, size_t end)
{
    size_t first = 0;
    size_t start;
    int c;
    int before;

    while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
        end--;
    }
    while (first < end && (text[first] == ' ' || text[first] == '\t')) {
        first++;
    }
    if (first >= end) {
        return;
    }
    c = conv_uchar(text[end - 1]);
    before = end > 1 ? conv_uchar(text[end - 2]) : 0;
    if (before == '$') {
        state->value = 1;
    } else if (is_word_byte(lang, c) != 0) {
        start = end;
        while (start > 0 &&
               is_word_byte(lang, conv_uchar(text[start - 1])) != 0) {
            start--;
        }
        state->value = lang_words_has(&lang->regex_words, text + start,
                                      end - start,
                                      lang->case_sensitive) == 0;
    } else if (c == '}') {
        /* A "}" alone closes a block; after text it closes a subscript. */
        state->value = first + 1 < end;
    } else if (c == '/') {
        state->value = before != ' ' && before != '\t';
    } else if (c == '>') {
        state->value = before != '=' && before != '-' && before != ' ';
    } else {
        state->value = (c != 0 && strchr(")]\"'`", c) != NULL) ||
            ((c == '+' || c == '-') && before == c);
    }
}


/* The digits of a Forth number from "at": the end of the run of digits of
 * the base (2, 10 or 16), which may be empty. */
static size_t
digits_end(const char *text, size_t limit, size_t at, int base)
{
    while (at < limit) {
        int c = conv_uchar(text[at]);

        if (base == 16 ? is_hex_digit(c) == 0 :
            (is_digit(c) == 0 || (base == 2 && c > '1'))) {
            break;
        }
        at++;
    }

    return at;
}


/* The end of a number of Forth which fills the word from "at" to "end", or
 * zero if the word is no number: a sign, a prefix (# or & for decimal, $ or
 * 0x for hexadecimal, % for binary), digits, and a point at the end (a
 * double number) or, in decimal, a point inside and an exponent (1.5e-3, 1e).
 * A word such as 2dup, 1+ or 0= is no number. */
static size_t
word_number(const char *text, size_t at, size_t end)
{
    size_t k = at;
    size_t from;
    int base = 10;
    int prefixed = 0;
    int signed_before = 0;

    if (k < end && (text[k] == '+' || text[k] == '-')) {
        signed_before = 1;
        k++;
    }
    if (k < end && strchr("#&$%", text[k]) != NULL) {
        base = text[k] == '$' ? 16 : (text[k] == '%' ? 2 : 10);
        prefixed = 1;
        k++;
    } else if (k + 1 < end && text[k] == '0' &&
               (text[k + 1] == 'x' || text[k + 1] == 'X')) {
        base = 16;
        prefixed = 1;
        k += 2;
    }
    if (prefixed != 0 && signed_before == 0 && k < end &&
        (text[k] == '+' || text[k] == '-')) {
        k++;
    }
    from = k;
    k = digits_end(text, end, k, base);
    if (prefixed != 0) {
        if (k > from && k < end && text[k] == '.') {
            k++;
        }

        return k > from && k == end ? end : 0;
    }
    if (k < end && text[k] == '.') {
        k++;
        k = digits_end(text, end, k, base);
        if (k == from + 1) {
            return 0;
        }
    }
    if (k == from) {
        return 0;
    }
    if (k < end && (text[k] == 'e' || text[k] == 'E')) {
        k++;
        if (k < end && (text[k] == '+' || text[k] == '-')) {
            k++;
        }
        k = digits_end(text, end, k, base);
    }

    return k == end ? end : 0;
}


/* The role of the word of Forth from "at" to "end" when it is a number or a
 * character literal ('a'), else zero. */
static int
word_literal(const char *text, size_t limit, size_t at, size_t end)
{
    if (end - at >= 3 && text[at] == '\'' && text[end - 1] == '\'' &&
        at + 1 + buffer_char_length(text, limit, at + 1) + 1 == end) {
        return LANG_CHARACTER;
    }
    if (word_number(text, at, end) != 0) {
        return LANG_NUMBER;
    }

    return 0;
}


/* The scanner.  With "structure" the variables inside strings are not marked
 * and those of DOS are one opaque piece, as the indent wants them. */
static void
scan_line(const struct language *lang, struct lang_state *state,
          const char *text, size_t length, unsigned char *roles,
          unsigned char *marks, int structure)
{
    int plain_text = 0;             /* In the arguments of echo. */
    int literal;                    /* The role of a number of Forth. */
    int paren = 0;                  /* Parentheses inside them. */
    size_t code_end = length;       /* Where a line comment starts. */
    struct lang_state entry = *state;
    size_t limit = length;
    size_t at = 0;
    size_t joined = length + 1;     /* Where a string or code just ended. */
    struct lang_state heredoc;      /* A here document which starts here. */
    int base = LANG_NORMAL;

    memset(&heredoc, 0, sizeof heredoc);
    if (marks != NULL) {
        memset(marks, 0, length);
    }

    state->preprocessor = 0;
    if (lang->cells != 0) {
        scan_cells(lang, state, text, length, roles);

        return;
    }
    if (lang->fields != 0) {
        scan_fields(lang, state, text, length, roles);

        return;
    }
    if (lang->sequence_end > 0) {
        at = offset_of_column(lang, text, length, lang->sequence_end);
        paint(roles, 0, at, LANG_NORMAL);
    }
    if (lang_column_comment(lang, text, length) != 0) {
        paint(roles, 0, length, LANG_COMMENT);
        state->mode = LANG_MODE_NORMAL;

        return;
    }
    if (lang->text_end > 0) {
        limit = offset_of_column(lang, text, length, lang->text_end);
        paint(roles, limit, length, LANG_COMMENT);
    }
    if (at > limit) {
        return;
    }

    if (entry.mode == LANG_MODE_LINE_COMMENT) {
        paint(roles, at, limit, LANG_COMMENT);
        state->mode = line_ends_with_continuation(lang, text, length) != 0 ?
            LANG_MODE_LINE_COMMENT : LANG_MODE_NORMAL;

        return;
    }
    if (entry.mode == LANG_MODE_BLOCK_COMMENT) {
        at = scan_block(lang, state, text, limit, at, roles);
    } else if (entry.mode == LANG_MODE_QUOTE) {
        at = lang_forms_quote_scan(lang, state, text, limit, at, roles,
                                   structure);
    } else if (entry.mode == LANG_MODE_STRING) {
        const struct lang_quote *open = &lang->strings[state->index];
        size_t from = at;

        if (open->wrapped != 0) {
            size_t mark = at;

            while (mark < limit && (text[mark] == ' ' || text[mark] == '\t')) {
                mark++;
            }
            if (mark < limit && conv_uchar(text[mark]) == open->escape) {
                paint(roles, at, mark + 1, LANG_STRING);
                at = mark + 1;
            }
        }
        at = scan_string(lang, state, text, limit, at, roles, marks);
        mark_variables(lang, open, text, from, at, roles, structure,
                       state->parameter);
        joined = at;
    } else if (entry.mode == LANG_MODE_REGION) {
        at = scan_region(lang, state, text, limit, at, roles);
    } else if (entry.mode == LANG_MODE_HEREDOC) {
        at = scan_heredoc(lang, state, text, limit, at, roles, marks,
                          structure);
        /* The next here document of the opening line starts after this
         * line, whose code after the closing word is scanned. */
        if (state->mode == LANG_MODE_NORMAL && entry.waiting > 0) {
            heredoc.mode = LANG_MODE_HEREDOC;
            heredoc.depth = entry.next_hash[0];
            heredoc.flags = entry.next_flags[0];
            heredoc.waiting = conv_uchar(conv_char(entry.waiting - 1));
            memcpy(heredoc.next_hash, entry.next_hash + 1,
                   2 * sizeof entry.next_hash[0]);
            memcpy(heredoc.next_flags, entry.next_flags + 1, 2);
            state->waiting = 0;
            memset(state->next_hash, 0, sizeof state->next_hash);
            memset(state->next_flags, 0, sizeof state->next_flags);
        }
    } else if (entry.preprocessor != 0) {
        base = LANG_PREPROCESSOR;
    } else if (lang->directive_lines.count != 0 &&
               directive_at(lang, text, limit, at) != 0) {
        base = LANG_PREPROCESSOR;
    } else if (lang->preprocessor != 0) {
        size_t first = at;

        while (first < limit && (text[first] == ' ' || text[first] == '\t')) {
            first++;
        }
        if (first < limit &&
            conv_uchar(text[first]) == conv_uchar(lang->preprocessor)) {
            base = LANG_PREPROCESSOR;
        }
    }

    while (at < limit) {
        int c = conv_uchar(text[at]);
        const struct lang_quote *quote;
        struct opening opening;
        size_t i;
        size_t end;

        if (lang->embed_close[0] != '\0' && state->inside == 0) {
            size_t size;

            end = find_open_tag(lang, text, limit, at, &size);
            scan_host(lang, state, text, at, end, size > 0, roles);
            mark_bytes(marks, at, end + size, LANG_MARK_HOST);
            if (size > 0) {
                paint(roles, end, end + size, LANG_PREPROCESSOR);
                state->inside = 1;
            }
            at = end + size;

            continue;
        }
        if (c == ' ' || c == '\t') {
            paint(roles, at, at + 1, base);
            at++;

            continue;
        }
        if (lang->embed_close[0] != '\0' &&
            starts_with(text, limit, at, lang->embed_close) != 0) {
            end = at + strlen(lang->embed_close);
            paint(roles, at, end, LANG_PREPROCESSOR);
            state->inside = 0;
            at = end;

            continue;
        }
        i = (state->off & LANG_OFF_SEPARATOR) != 0 ? 0 :
            mark_separator(lang, text, limit, at);
        if (i != 0) {
            paint(roles, at, at + i, base);
            at += i;
            plain_text = 0;

            continue;
        }
        if (lang->percent != 0 && base == LANG_NORMAL &&
            (state->off & LANG_OFF_VARIABLES) == 0) {
            if (c == lang->percent && at + 1 < limit &&
                conv_uchar(text[at + 1]) == lang->percent) {
                end = lang_forms_variable(lang, text, limit, at,
                                          state->parameter);
                if (end == 0) {
                    paint(roles, at, at + 2, base);
                    at += 2;

                    continue;
                }
            }
            end = lang_forms_variable(lang, text, limit, at,
                                      state->parameter);
            if (end != 0) {
                paint(roles, at, end, structure != 0 ?
                      LANG_CHARACTER : lang->percent_role);
                at = end;

                continue;
            }
        }
        if ((state->off & LANG_OFF_SEPARATOR) == 0 &&
            c != 0 && c == extra_separator(lang, state)) {
            paint(roles, at, at + 1, base);
            at++;
            plain_text = 0;

            continue;
        }
        i = escape_at(lang, state, text, limit, at);
        if (i != 0 && at + i < limit) {
            end = at + i + buffer_char_length(text, limit, at + i);
            paint(roles, at, end, LANG_CHARACTER);
            at = end;

            continue;
        }
        if (plain_text != 0) {
            /* A parenthesis of the text opens no block for the indent. */
            if (c == '(' || (c == ')' && paren > 0)) {
                paren += c == '(' ? 1 : -1;
                paint(roles, at, at + 1, structure != 0 ?
                      LANG_CHARACTER : base);
                at++;

                continue;
            }
            if (c == '&' || c == '|' || c == ')') {
                plain_text = 0;
            }
        }
        if (lang->label_words.count > 0 && plain_text == 0) {
            end = lang_forms_label(lang, text, limit, at,
                                   chosen_separator(lang, state));
            if (end != 0) {
                paint(roles, at, end, structure != 0 ?
                      LANG_NORMAL : LANG_PREPROCESSOR);
                at = end;

                continue;
            }
        }
        end = character_name_end(lang, text, limit, at);
        if (end != 0) {
            paint(roles, at, end, base == LANG_NORMAL ? LANG_CHARACTER : base);
            at = end;
            joined = at;

            continue;
        }
        end = sigil_end(lang, text, limit, at);
        if (end != 0) {
            paint(roles, at, end, base);
            at = end;

            continue;
        }
        if (lang->quote_words.count > 0 || lang->regex_words.count > 0) {
            struct lang_state quoted;

            end = lang_forms_quote_start(lang, text, limit, at,
                                         state->value, &quoted);
            if (end != 0) {
                paint(roles, at, end, LANG_STRING);
                state->mode = quoted.mode;
                state->depth = quoted.depth;
                state->flags = quoted.flags;
                state->open = quoted.open;
                state->close = quoted.close;
                at = lang_forms_quote_scan(lang, state, text, limit, end,
                                           roles, structure);

                continue;
            }
        }
        i = plain_text != 0 ? lang->line_comments.count :
            line_comment_at(lang, text, limit, at,
                            chosen_separator(lang, state));
        if (i < lang->line_comments.count) {
            /* A closing tag of embedded code ends a line comment. */
            end = lang->embed_close[0] == '\0' ? limit :
                find_mark(text, limit, at, lang->embed_close);
            paint(roles, at, end, LANG_COMMENT);
            if (end < limit) {
                at = end;

                continue;
            }
            code_end = at;
            /* With an escape byte a comment never goes on (cmd and
             * PowerShell). */
            if (lang->escapes[0] != '\0') {
                base = LANG_NORMAL;
            } else if (lang->directive_lines.count == 0 &&
                       line_ends_with_continuation(lang, text, length) != 0) {
                state->mode = LANG_MODE_LINE_COMMENT;
            }

            break;
        }
        end = heredoc_at(lang, text, limit, at, &heredoc);
        if (end != 0) {
            paint(roles, at, end, LANG_STRING);
            at = end;

            continue;
        }
        i = block_comment_at(lang, text, limit, at);
        if (i < lang->block_comment_count) {
            size_t open_length = strlen(lang->block_comments[i].open);

            paint(roles, at, at + open_length,
                  lang->block_comments[i].directive != 0 ?
                  LANG_PREPROCESSOR : LANG_COMMENT);
            state->mode = LANG_MODE_BLOCK_COMMENT;
            state->index = i;
            state->depth = 1;
            at = scan_block(lang, state, text, limit, at + open_length,
                            roles);

            continue;
        }
        i = region_at(lang, text, limit, at);
        if (i < lang->region_count &&
            (lang->regions[i].attribute == 0 ||
             (structure == 0 &&
              attribute_at(&lang->regions[i], text, limit, at) != 0))) {
            size_t open_length = strlen(lang->regions[i].open);

            paint(roles, at, at + open_length, LANG_PREPROCESSOR);
            state->mode = LANG_MODE_REGION;
            state->index = i;
            state->depth = 1;
            at = scan_region(lang, state, text, limit, at + open_length,
                             roles);

            continue;
        }
        quote = quote_at(lang, lang->strings, lang->string_count, text, limit,
                         at, &opening);
        if (quote != NULL && (state->off & LANG_OFF_QUOTES) == 0) {
            paint(roles, at, at + opening.size, LANG_STRING);
            state->mode = LANG_MODE_STRING;
            state->index = opening.index;
            if (quote->repeat != 0 || quote->dashes != 0) {
                state->depth = opening.extra;
            } else if (quote->nested != 0) {
                state->depth = 0;
            }
            end = at + opening.size;
            at = scan_string(lang, state, text, limit, end, roles, marks);
            mark_variables(lang, quote, text, end, at, roles, structure,
                           state->parameter);
            joined = at;

            continue;
        }
        quote = quote_at(lang, lang->characters, lang->character_count, text,
                         limit, at, &opening);
        if (quote != NULL && quote->tick != 0 && at > 0 &&
            (is_word_byte(lang, conv_uchar(text[at - 1])) != 0 ||
             text[at - 1] == ')')) {
            quote = NULL;
        }
        if (quote != NULL) {
            end = character_end(quote, text, limit, at);
            if (end != 0) {
                paint(roles, at, end, LANG_CHARACTER);
                at = end;
                joined = at;

                continue;
            }
        }
        if (c != 0 && strchr(lang->character_codes, c) != NULL) {
            end = character_code_end(text, limit, at, joined == at);
            if (end != 0) {
                paint(roles, at, end, LANG_CHARACTER);
                at = end;
                joined = at;

                continue;
            }
        }
        if (lang->word_numbers == 0 &&
            breaks_number(lang, text, limit, at, at) != 0 &&
            (at == 0 || is_word_byte(lang, conv_uchar(text[at - 1])) == 0 ||
             is_digit(conv_uchar(text[at - 1])) != 0)) {
            paint(roles, at, at + 1, base);
            at++;

            continue;
        }
        if (lang->word_numbers == 0 &&
            number_prefix_at(lang, text, limit, at) != 0) {
            end = number_end(lang, text, limit, at);
            paint(roles, at, end, base == LANG_NORMAL && plain_text == 0 ?
                  LANG_NUMBER : base);
            at = end;

            continue;
        }
        if (lang->word_numbers == 0 &&
            (is_digit(c) != 0 ||
            (c == '.' && at + 1 < limit &&
             is_digit(conv_uchar(text[at + 1])) != 0 &&
             (at == 0 || (is_word_byte(lang, conv_uchar(text[at - 1])) ==
                          0 && text[at - 1] != '.'))))) {
            end = number_end(lang, text, limit, at);
            paint(roles, at, end, base == LANG_NORMAL && plain_text == 0 ?
                  LANG_NUMBER : base);
            at = end;

            continue;
        }
        if (c != 0 && structure == 0 && plain_text == 0 &&
            base == LANG_NORMAL &&
            strchr(lang->attribute_marks, c) != NULL && at + 1 < limit &&
            is_name_start(conv_uchar(text[at + 1])) != 0) {
            end = name_run(text, limit, at + 1);
            paint(roles, at, end, LANG_PREPROCESSOR);
            at = end;

            continue;
        }
        if (c != 0 && lang->symbol_mark_count > 0 && base == LANG_NORMAL &&
            plain_text == 0) {
            const char *found = memchr(lang->symbol_marks, c,
                                       lang->symbol_mark_count);

            end = found != NULL ? symbol_end(lang, text, limit, at) : 0;
            if (end != 0) {
                paint(roles, at, end,
                      lang->symbol_roles[found - lang->symbol_marks]);
                at = end;

                continue;
            }
        }
        if (is_word_byte(lang, c) != 0) {
            end = at + 1;
            while (end < limit &&
                   (is_word_byte(lang, conv_uchar(text[end])) != 0 ||
                    (lang->comment_not_in_word != 0 && text[end] == '#')) &&
                   breaks_number(lang, text, limit, at, end) == 0) {
                end++;
            }
            literal = lang->word_numbers != 0 && base == LANG_NORMAL &&
                plain_text == 0 ? word_literal(text, limit, at, end) : 0;
            if (literal != 0) {
                paint(roles, at, end, literal);
            } else if (base == LANG_NORMAL &&
                lang_words_has(&lang->directive_lines, text + at, end - at,
                               lang->case_sensitive) != 0) {
                paint(roles, at, end, LANG_PREPROCESSOR);
            } else if (base == LANG_NORMAL &&
                lang_words_has(&lang->keywords, text + at, end - at,
                               lang->case_sensitive) != 0 &&
                word_is_name(lang, text, limit, at, end) == 0 &&
                lang_forms_is_key(lang, text, limit, at, end) == 0 &&
                (plain_text == 0 ||
                 (follows_text_command(lang, text, at) != 0 &&
                  lang_words_has(&lang->text_command_words, text + at,
                                 end - at, lang->case_sensitive) != 0))) {
                paint(roles, at, end, LANG_KEYWORD);
            } else {
                paint(roles, at, end, base);
            }
            if (plain_text == 0 &&
                lang_words_has(&lang->text_commands, text + at, end - at,
                               lang->case_sensitive) != 0 &&
                lang_forms_starts_command(lang, text, at,
                                          chosen_separator(lang, state)) != 0) {
                plain_text = 1;
                paren = 0;
            }
            if (plain_text == 0 &&
                lang_words_has(&lang->setting_commands, text + at, end - at,
                               lang->case_sensitive) != 0) {
                lang_forms_settings(lang, state, text, limit, end);
            }
            at = end;

            continue;
        }
        paint(roles, at, at + 1, base);
        at++;
    }
    if (base == LANG_PREPROCESSOR && state->mode == LANG_MODE_NORMAL &&
        line_ends_with_continuation(lang, text, length) != 0) {
        state->preprocessor = 1;
    }
    if (lang->regex_words.count > 0) {
        if (state->mode == LANG_MODE_NORMAL) {
            note_value(lang, state, text, code_end);
        } else if (state->mode != LANG_MODE_BLOCK_COMMENT) {
            state->value = 1;
        }
    }
    /* The here document starts with the next line. */
    if (heredoc.mode == LANG_MODE_HEREDOC &&
        state->mode == LANG_MODE_NORMAL) {
        state->mode = heredoc.mode;
        state->index = heredoc.index;
        state->depth = heredoc.depth;
        state->flags = heredoc.flags;
        state->waiting = heredoc.waiting;
        memcpy(state->next_hash, heredoc.next_hash, sizeof state->next_hash);
        memcpy(state->next_flags, heredoc.next_flags,
               sizeof state->next_flags);
    } else if (lang->block_count > 0 && entry.mode == LANG_MODE_NORMAL &&
               state->mode == LANG_MODE_NORMAL) {
        size_t block = lang_forms_block_opens(lang, text, length);

        if (block != 0) {
            state->mode = LANG_MODE_HEREDOC;
            state->index = block - 1;
            state->flags = LANG_HEREDOC_BLOCK;
        }
    }
}


void
lang_scan_line(const struct language *lang, struct lang_state *state,
               const char *text, size_t length, unsigned char *roles)
{
    scan_line(lang, state, text, length, roles, NULL, 0);
}


void
lang_scan_marks(const struct language *lang, struct lang_state *state,
                const char *text, size_t length, unsigned char *roles,
                unsigned char *marks)
{
    scan_line(lang, state, text, length, roles, marks, 0);
}


void
lang_scan_structure(const struct language *lang, struct lang_state *state,
                    const char *text, size_t length, unsigned char *roles,
                    unsigned char *marks)
{
    scan_line(lang, state, text, length, roles, marks, 1);
}


/* ---- Sets of languages ---- */

void
lang_set_init(struct lang_set *set)
{
    memset(set, 0, sizeof *set);
}


void
lang_set_free(struct lang_set *set)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        lang_free(set->items[i]);
    }
    free(set->items);
    memset(set, 0, sizeof *set);
}


const struct language *
lang_set_find(const struct lang_set *set, const char *name)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        if (strcmp(set->items[i]->name, name) == 0) {
            return set->items[i];
        }
    }

    return NULL;
}


/* Give every language which names an outer language of markup the pointer
 * to it and a pair of tags, so that the indent counts the elements. */
static void
link_outer(struct lang_set *set)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        struct language *lang = set->items[i];
        const struct language *outer;
        struct lang_pair *pair;

        if (lang->outer != NULL || lang->outer_name[0] == '\0') {
            continue;
        }
        outer = lang_set_find(set, lang->outer_name);
        if (outer == NULL || outer == lang || outer->outer_name[0] != '\0') {
            continue;
        }
        lang->outer = outer;
        if (outer->markup == 0 || lang->pair_count == LANG_MAX_PAIRS) {
            continue;
        }
        pair = &lang->pairs[lang->pair_count];
        memset(pair, 0, sizeof *pair);
        strcpy(pair->open, "<");
        strcpy(pair->close, ">");
        pair->block = 1;
        pair->markup = 1;
        lang->pair_count++;
    }
}


int
lang_set_add(struct lang_set *set, struct language *lang)
{
    if (lang_set_find(set, lang->name) != NULL) {
        lang_free(lang);

        return 1;
    }
    if (set->count == set->capacity) {
        size_t capacity = set->capacity == 0 ? 16 : set->capacity * 2;
        struct language **items = realloc(set->items,
                                          capacity * sizeof *items);

        if (items == NULL) {
            lang_free(lang);

            return 1;
        }
        set->items = items;
        set->capacity = capacity;
    }
    set->items[set->count] = lang;
    set->count++;
    link_outer(set);

    return 0;
}


const struct language *
lang_set_for_file(const struct lang_set *set, const char *name)
{
    const char *slash = strrchr(name, '/');
    const char *base = slash != NULL ? slash + 1 : name;
    const char *dot = strrchr(base, '.');
    size_t i;

    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];

        if (lang_words_has(&lang->filenames, base, strlen(base), 0) != 0) {
            return lang;
        }
    }
    if (dot == NULL || dot[1] == '\0') {
        return NULL;
    }
    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];

        if (lang_words_has(&lang->extensions, dot + 1, strlen(dot + 1), 0) !=
            0) {
            return lang;
        }
    }

    return NULL;
}


static int
compare_names(const void *a, const void *b)
{
    const char *const *first = a;
    const char *const *second = b;

    return strcmp(*first, *second);
}


/* Read a whole file; a block from malloc, or NULL. */
static char *
read_data(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *text;

    if (stream == NULL) {
        return NULL;
    }
    text = malloc(MAX_DATA_FILE + 1);
    if (text == NULL) {
        fclose(stream);

        return NULL;
    }
    *length = fread(text, 1, MAX_DATA_FILE, stream);
    fclose(stream);

    return text;
}


static void
note_error(struct lang_set *set, const char *file, const char *message)
{
    size_t used = strlen(set->errors);

    if (used < sizeof set->errors) {
        snprintf(set->errors + used, sizeof set->errors - used, "%s: %s\n",
                 file, message);
    }
}


void
lang_set_scan(struct lang_set *set, const char *dir)
{
    DIR *stream = opendir(dir);
    char **names = NULL;
    size_t count = 0;
    size_t capacity = 0;
    struct dirent *entry;
    size_t i;

    if (stream == NULL) {
        return;
    }
    while ((entry = readdir(stream)) != NULL) {
        size_t n = strlen(entry->d_name);

        if (n > 5 && strcmp(entry->d_name + n - 5, ".lang") == 0) {
            if (count == capacity) {
                size_t more = capacity == 0 ? 16 : capacity * 2;
                char **grown = realloc(names, more * sizeof *names);

                if (grown == NULL) {
                    break;
                }
                names = grown;
                capacity = more;
            }
            names[count] = copy_text(entry->d_name);
            if (names[count] != NULL) {
                count++;
            }
        }
    }
    closedir(stream);
    if (count > 1) {
        qsort(names, count, sizeof *names, compare_names);
    }
    for (i = 0; i < count; i++) {
        char path[4096];
        char error[160];
        size_t length = 0;
        char *text;
        struct language *lang;
        size_t n = strlen(names[i]);

        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        text = read_data(path, &length);
        if (text != NULL) {
            lang = lang_parse(text, length, error, sizeof error);
            free(text);
            if (lang == NULL) {
                note_error(set, names[i], error);
            } else if (strlen(lang->name) != n - 5 ||
                       strncmp(lang->name, names[i], n - 5) != 0) {
                note_error(set, names[i],
                           "the language name is not the file name");
                lang_free(lang);
            } else {
                lang_set_add(set, lang);
            }
        } else {
            note_error(set, names[i], "the file cannot be read");
        }
        free(names[i]);
    }
    free(names);
}
