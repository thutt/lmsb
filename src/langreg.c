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
 * The registry of languages.  See langreg.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "langreg.h"
#include "colors.h"
#include "conv.h"

#include <fnmatch.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MODE_LINES 5
#define MODE_WIDTH 256
#define KEY_WIDTH 512


const char *
lang_source_name(enum lang_source source)
{
    switch (source) {
    case LANG_SOURCE_NONE:
        return "none";
    case LANG_SOURCE_MODELINE:
        return "modeline";
    case LANG_SOURCE_CONFIG_NAME:
        return "config-name";
    case LANG_SOURCE_CONFIG_EXTENSION:
        return "config-extension";
    case LANG_SOURCE_FILENAME:
        return "filename";
    case LANG_SOURCE_PATTERN:
        return "pattern";
    case LANG_SOURCE_EXTENSION:
        return "extension";
    case LANG_SOURCE_INTERPRETER:
        return "interpreter";
    case LANG_SOURCE_DEFAULT:
        return "default";
    case LANG_SOURCE_CHOSEN:
        return "chosen";
    default:
        break;
    }

    return "none";
}


/* ---- Globs ---- */

int
lang_glob_match(const char *pattern, const char *text)
{
    return fnmatch(pattern, text, 0) == 0;
}


size_t
lang_glob_weight(const char *pattern)
{
    size_t weight = 0;
    size_t i;

    for (i = 0; pattern[i] != '\0'; i++) {
        if (strchr("*?[]", pattern[i]) == NULL) {
            weight++;
        }
    }

    return weight;
}


/* ---- Modelines ---- */

static int
is_blank(char c)
{
    return c == ' ' || c == '\t';
}


/* Whether the byte may be in the name of a language. */
static int
is_name_byte(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '+' || c == '#' ||
        c == '.' || c == '-';
}


/* Copy the name which starts at "text" into "name"; returns the length. */
static size_t
copy_name(const char *text, char *name, size_t size)
{
    size_t length = 0;

    while (is_name_byte(text[length]) != 0 && length + 1 < size) {
        name[length] = text[length];
        length++;
    }
    name[length] = '\0';

    return length;
}


/* The text after the tag, if the tag stands at the start of the line or
 * after a blank; NULL otherwise. */
static const char *
find_tag(const char *line, const char *tag)
{
    size_t length = strlen(tag);
    const char *at = line;

    for (;;) {
        at = strstr(at, tag);
        if (at == NULL) {
            return NULL;
        }
        if (at == line || is_blank(at[-1]) != 0) {
            return at + length;
        }
        at++;
    }
}


/* The value of the first of the keys in a list of "key=value" options
 * which are separated by blanks, colons, semicolons or commas. */
static int
option_value(const char *text, const char *const *keys, char *name,
             size_t size)
{
    size_t at = 0;

    while (text[at] != '\0') {
        size_t start;
        size_t length;
        size_t k;

        while (text[at] != '\0' && (is_blank(text[at]) != 0 ||
                                    strchr(":;,", text[at]) != NULL)) {
            at++;
        }
        start = at;
        while (text[at] != '\0' && text[at] != '=' &&
               is_blank(text[at]) == 0 && strchr(":;,", text[at]) == NULL) {
            at++;
        }
        length = at - start;
        if (text[at] != '=') {
            continue;
        }
        at++;
        for (k = 0; keys[k] != NULL; k++) {
            if (strlen(keys[k]) == length &&
                strncmp(text + start, keys[k], length) == 0) {
                return copy_name(text + at, name, size) != 0;
            }
        }
    }

    return 0;
}


/* The emacs form: the text between two "-*-". */
static int
emacs_modeline(const char *line, char *name, size_t size)
{
    const char *open = strstr(line, "-*-");
    const char *close;
    char inner[MODE_WIDTH];
    size_t length;
    size_t start = 0;
    size_t i;

    if (open == NULL) {
        return 0;
    }
    close = strstr(open + 3, "-*-");
    if (close == NULL) {
        return 0;
    }
    length = conv_size(close - (open + 3));
    memcpy(inner, open + 3, length);
    inner[length] = '\0';
    while (inner[start] != '\0' && is_blank(inner[start]) != 0) {
        start++;
    }
    if (strchr(inner, ':') == NULL) {
        return copy_name(inner + start, name, size) != 0;
    }
    for (i = 0; inner[i] != '\0'; i++) {
        if (strncmp(inner + i, "mode:", 5) == 0 &&
            (i == 0 || is_blank(inner[i - 1]) != 0 || inner[i - 1] == ';')) {
            size_t at = i + 5;

            while (is_blank(inner[at]) != 0) {
                at++;
            }

            return copy_name(inner + at, name, size) != 0;
        }
    }

    return 0;
}


static int
line_modeline(const char *line, char *name, size_t size)
{
    static const char *const vim_keys[] = { "ft", "filetype", "syntax", NULL };
    static const char *const own_keys[] = { "language", "lang", NULL };
    static const char *const vim_tags[] = { "vim:", "vi:", "ex:" };
    const char *rest;
    size_t i;

    if (emacs_modeline(line, name, size) != 0) {
        return 1;
    }
    rest = find_tag(line, "lmsb:");
    if (rest != NULL && option_value(rest, own_keys, name, size) != 0) {
        return 1;
    }
    for (i = 0; i < sizeof vim_tags / sizeof vim_tags[0]; i++) {
        rest = find_tag(line, vim_tags[i]);
        if (rest != NULL && option_value(rest, vim_keys, name, size) != 0) {
            return 1;
        }
    }

    return 0;
}


int
lang_modeline(const struct buffer *buffer, char *name, size_t size)
{
    size_t count = buffer_line_count(buffer);
    size_t tail = count > MODE_LINES ? count - MODE_LINES : 0;
    size_t i;

    for (i = 0; i < count; i++) {
        size_t length;
        const char *text;
        char line[MODE_WIDTH];

        if (i >= MODE_LINES && i < tail) {
            i = tail - 1;

            continue;
        }
        text = buffer_line_text(buffer, i, &length);
        if (length >= sizeof line) {
            length = sizeof line - 1;
        }
        memcpy(line, text, length);
        line[length] = '\0';
        if (line_modeline(line, name, size) != 0) {
            return 1;
        }
    }

    return 0;
}


/* ---- Interpreters ---- */

int
lang_interpreter(const struct buffer *buffer, char *name, size_t size)
{
    size_t length;
    const char *text;
    char line[MODE_WIDTH];
    char *word;
    char *save = NULL;
    char *base;
    size_t n;

    if (buffer_line_count(buffer) == 0) {
        return 0;
    }
    text = buffer_line_text(buffer, 0, &length);
    if (length < 3 || text[0] != '#' || text[1] != '!') {
        return 0;
    }
    if (length >= sizeof line) {
        length = sizeof line - 1;
    }
    memcpy(line, text + 2, length - 2);
    line[length - 2] = '\0';
    word = strtok_r(line, " \t", &save);
    if (word == NULL) {
        return 0;
    }
    base = strrchr(word, '/');
    base = base != NULL ? base + 1 : word;
    if (strcmp(base, "env") == 0) {
        base = NULL;
        while ((word = strtok_r(NULL, " \t", &save)) != NULL) {
            if (word[0] != '-' && strchr(word, '=') == NULL) {
                base = word;

                break;
            }
        }
        if (base == NULL) {
            return 0;
        }
    }
    n = strlen(base);
    while (n > 1 && ((base[n - 1] >= '0' && base[n - 1] <= '9') ||
                     base[n - 1] == '.')) {
        n--;
    }
    base[n] = '\0';
    if (base[0] == '\0' || strlen(base) >= size) {
        return 0;
    }
    strcpy(name, base);

    return 1;
}


/* ---- The first line which is a rule of make ---- */

/* Whether the text starts with one of the words of the list. */
static int
starts_listed(const struct lang_words *words, const char *text, size_t length)
{
    size_t i;

    for (i = 0; i < words->count; i++) {
        size_t size = strlen(words->items[i]);

        if (length >= size && memcmp(text, words->items[i], size) == 0) {
            return 1;
        }
    }

    return 0;
}


/* Whether the byte is one of the words of the list, which are one byte each.
 */
static int
byte_listed(const struct lang_words *words, char c)
{
    size_t i;

    for (i = 0; i < words->count; i++) {
        if (strlen(words->items[i]) == 1 && words->items[i][0] == c) {
            return 1;
        }
    }

    return 0;
}


int
lang_is_make_rule(const struct language *lang, const char *text,
                  size_t length)
{
    size_t words = 0;
    size_t word = 0;
    int path = 0;
    size_t i;

    while (length > 0 && text[length - 1] == '\r') {
        length--;
    }
    if (length == 0 || is_blank(text[0]) != 0 ||
        starts_listed(&lang->first_line[FIRST_MAKE_COMMENT], text,
                      length) != 0) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        char c = text[i];

        if (c == '\0' ||
            byte_listed(&lang->first_line[FIRST_MAKE_STOP], c) != 0) {
            return 0;
        }
        if (c == ':' && (i + 1 == length || is_blank(text[i + 1]) != 0)) {
            size_t k;

            if (word != 0) {
                words++;
            }
            if ((word != 0 && path == 0) || words == 0) {
                return 0;
            }
            for (k = i + 1; k < length; k++) {
                if (text[k] == ';') {
                    return 0;
                }
            }

            return 1;
        }
        if (is_blank(c) != 0) {
            if (word != 0) {
                if (path == 0) {
                    return 0;
                }
                words++;
            }
            word = 0;
            path = 0;

            continue;
        }
        word++;
        if (c == '.' || c == '/') {
            path = 1;
        }
    }

    return 0;
}


/* Whether the line starts with one of the words which the language says
 * ("unless-first-line starts WORD..."): the bytes must be the same. */
static int
starts_with_word(const struct language *lang, const char *text, size_t length)
{
    size_t i;

    for (i = 0; i < lang->unless_starts.count; i++) {
        const char *word = lang->unless_starts.items[i];
        size_t size = strlen(word);

        if (length >= size && memcmp(text, word, size) == 0) {
            return 1;
        }
    }

    return 0;
}


int
lang_registry_excluded(const struct language *lang,
                       const struct buffer *buffer)
{
    const char *text;
    size_t length;

    if ((lang->unless_make_rule == 0 && lang->unless_starts.count == 0) ||
        buffer == NULL || buffer_line_count(buffer) == 0) {
        return 0;
    }
    text = buffer_line_text(buffer, 0, &length);

    return (lang->unless_make_rule != 0 &&
            lang_is_make_rule(lang, text, length) != 0) ||
        starts_with_word(lang, text, length) != 0;
}


/* ---- The first line which is a clause ---- */

/* Whether the text holds a byte of the list. */
static int
holds_listed_byte(const char *text, size_t length,
                  const struct lang_words *words)
{
    size_t i;

    for (i = 0; i < length; i++) {
        if (text[i] != '\0' && byte_listed(words, text[i]) != 0) {
            return 1;
        }
    }

    return 0;
}


/* Whether the text holds one of the words of the list. */
static int
holds_listed_mark(const char *text, size_t length,
                  const struct lang_words *words)
{
    size_t i;
    size_t j;

    for (j = 0; j < words->count; j++) {
        size_t size = strlen(words->items[j]);

        for (i = 0; i + size <= length; i++) {
            if (memcmp(text + i, words->items[j], size) == 0) {
                return 1;
            }
        }
    }

    return 0;
}


/* Whether the name of a header is one which the language lists: a word
 * which ends with a slash is a directory, and any header in it (at least one
 * byte after the slash) is listed; any other word is the name of a header,
 * without the part before its last slash. */
static int
include_listed(const struct language *lang, const char *name, size_t length)
{
    const char *base = name;
    size_t base_length = length;
    size_t i;

    while (base_length > 0 && base[base_length - 1] != '/') {
        base_length--;
    }
    base = name + base_length;
    base_length = length - base_length;
    for (i = 0; i < lang->include_names.count; i++) {
        const char *word = lang->include_names.items[i];
        size_t size = strlen(word);

        if (word[size - 1] == '/') {
            if (length > size && memcmp(name, word, size) == 0) {
                return 1;
            }
        } else if (base_length == size && memcmp(base, word, size) == 0) {
            return 1;
        }
    }

    return 0;
}


/* The length of the longest word of the list which the text starts with, or
 * zero when none is. */
static size_t
listed_prefix(const struct lang_words *words, const char *text, size_t length)
{
    size_t best = 0;
    size_t i;

    for (i = 0; i < words->count; i++) {
        size_t size = strlen(words->items[i]);

        if (size > best && length >= size &&
            memcmp(text, words->items[i], size) == 0) {
            best = size;
        }
    }

    return best;
}


int
lang_is_listed_include(const struct language *lang, const char *text,
                       size_t length)
{
    size_t i = 0;
    size_t start;
    size_t size;
    char close;

    while (i < length && is_blank(text[i]) != 0) {
        i++;
    }
    size = listed_prefix(&lang->first_line[FIRST_INCLUDE_START], text + i,
                         length - i);
    if (size == 0) {
        return 0;
    }
    i += size;
    while (i < length && is_blank(text[i]) != 0) {
        i++;
    }
    size = listed_prefix(&lang->first_line[FIRST_INCLUDE_WORD], text + i,
                         length - i);
    if (size == 0) {
        return 0;
    }
    i += size;
    while (i < length && is_blank(text[i]) != 0) {
        i++;
    }
    if (i == length || (text[i] != '<' && text[i] != '"')) {
        return 0;
    }
    close = text[i] == '<' ? '>' : '"';
    i++;
    start = i;
    while (i < length && text[i] != close) {
        i++;
    }
    if (i == length) {
        return 0;
    }

    return include_listed(lang, text + start, i - start);
}


/* Whether the line is a line of the language, by its first line: a comment
 * word (a "%" followed by a blank, by another "%" or by nothing), a start
 * word (":-" and so on), a quote byte or a letter in front of a mark, or a
 * fact which ends in a clause end and holds no stop byte.  The words are
 * the first-line directives of the language (clause-start and so on). */
int
lang_is_clause_line(const struct language *lang, const char *text,
                    size_t length)
{
    const struct lang_words *comments = &lang->first_line[FIRST_CLAUSE_COMMENT];
    const struct lang_words *marks = &lang->first_line[FIRST_CLAUSE_MARK];
    size_t i;

    while (length > 0 && (text[length - 1] == '\r' ||
                          is_blank(text[length - 1]) != 0)) {
        length--;
    }
    if (length == 0 ||
        holds_listed_byte(text, length,
                          &lang->first_line[FIRST_CLAUSE_EXCLUDE]) != 0) {
        return 0;
    }
    for (i = 0; i < comments->count; i++) {
        size_t size = strlen(comments->items[i]);

        if (length >= size && memcmp(text, comments->items[i], size) == 0 &&
            (length == size || text[size] == comments->items[i][0] ||
             is_blank(text[size]) != 0)) {
            return 1;
        }
    }
    if (starts_listed(&lang->first_line[FIRST_CLAUSE_START], text,
                      length) != 0) {
        return 1;
    }
    if (text[0] < 'a' || text[0] > 'z') {
        return byte_listed(&lang->first_line[FIRST_CLAUSE_QUOTE], text[0]) !=
            0 && holds_listed_mark(text, length, marks) != 0;
    }
    if (holds_listed_mark(text, length, marks) != 0) {
        return 1;
    }

    return byte_listed(&lang->first_line[FIRST_CLAUSE_END],
                       text[length - 1]) != 0 &&
        holds_listed_byte(text, length,
                          &lang->first_line[FIRST_CLAUSE_STOP]) == 0;
}


/* The extension of the name of the file, or NULL. */
static const char *
path_extension(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(base, '.');

    if (dot == NULL || dot[1] == '\0') {
        return NULL;
    }

    return dot + 1;
}


const struct language *
lang_registry_by_first_line(const struct lang_set *set, const char *path,
                            const struct buffer *buffer)
{
    const char *extension = path != NULL ? path_extension(path) : NULL;
    const char *text;
    size_t length;
    size_t i;

    if (extension == NULL || buffer == NULL ||
        buffer_line_count(buffer) == 0) {
        return NULL;
    }
    text = buffer_line_text(buffer, 0, &length);
    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];
        char name[64];

        if (lang_words_has(&lang->first_line_extensions, extension,
                           strlen(extension), 0) == 0) {
            continue;
        }
        if (lang_is_clause_line(lang, text, length) != 0) {
            return lang;
        }
        if (lang_interpreter(buffer, name, sizeof name) != 0 &&
            lang_words_has(&lang->interpreters, name, strlen(name), 1) !=
            0) {
            return lang;
        }
    }

    return NULL;
}


int
lang_registry_passed_over(const struct language *lang,
                          const struct buffer *buffer)
{
    size_t count;
    size_t i;

    if (buffer == NULL) {
        return 0;
    }
    if (lang->needs_include != 0) {
        count = buffer_line_count(buffer);
        if (count > LANG_FIRST_LINES) {
            count = LANG_FIRST_LINES;
        }
        for (i = 0; i < count; i++) {
            size_t length;
            const char *text = buffer_line_text(buffer, i, &length);

            if (lang_is_listed_include(lang, text, length) != 0) {
                return 0;
            }
        }

        return 1;
    }

    return lang_registry_excluded(lang, buffer);
}


/* ---- Detection ---- */

const struct language *
lang_set_find_name(const struct lang_set *set, const char *name)
{
    size_t length = strlen(name);
    size_t i;

    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];

        if (strcasecmp(lang->name, name) == 0 ||
            lang_words_has(&lang->aliases, name, length, 0) != 0) {
            return lang;
        }
    }

    return NULL;
}


/* The extension of a file name (after the last dot), or NULL. */
static const char *
extension_of(const char *base)
{
    const char *dot = strrchr(base, '.');

    if (dot == NULL || dot[1] == '\0') {
        return NULL;
    }

    return dot + 1;
}


/* The language which the configuration names with the key, if it is
 * known. */
static const struct language *
configured(const struct lang_set *set, lang_lookup lookup, void *context,
           const char *prefix, const char *name)
{
    char key[KEY_WIDTH];
    const char *value;
    int n;

    if (lookup == NULL || name[0] == '\0') {
        return NULL;
    }
    n = snprintf(key, sizeof key, "%s%s", prefix, name);
    if (n < 0 || conv_size(n) >= sizeof key) {
        return NULL;
    }
    value = lookup(context, key);

    return value != NULL ? lang_set_find_name(set, value) : NULL;
}


/* The language whose pattern is the most specific one which matches. */
static const struct language *
by_pattern(const struct lang_set *set, const char *path, const char *base)
{
    const struct language *best = NULL;
    size_t best_weight = 0;
    size_t i;

    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];
        size_t k;

        for (k = 0; k < lang->patterns.count; k++) {
            const char *pattern = lang->patterns.items[k];
            const char *subject = strchr(pattern, '/') != NULL ? path : base;
            size_t weight = lang_glob_weight(pattern);

            if (lang_glob_match(pattern, subject) != 0 &&
                (best == NULL || weight > best_weight)) {
                best = lang;
                best_weight = weight;
            }
        }
    }

    return best;
}


/* The language of an extension: a language which needs lines of text first
 * (when the buffer has them), then the others, with those which are passed
 * over for the buffer skipped. */
static const struct language *
by_extension(const struct lang_set *set, const char *extension,
             const struct buffer *buffer)
{
    size_t length = strlen(extension);
    size_t i;

    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];

        if (buffer != NULL && lang->needs_include != 0 &&
            lang_words_has(&lang->extensions, extension, length, 0) != 0 &&
            lang_registry_passed_over(lang, buffer) == 0) {
            return lang;
        }
    }
    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];

        if (lang_words_has(&lang->extensions, extension, length, 0) != 0 &&
            lang->needs_include == 0 &&
            lang_words_has(&lang->first_line_extensions, extension, length,
                           0) == 0 &&
            lang_registry_passed_over(lang, buffer) == 0) {
            return lang;
        }
    }

    return NULL;
}


const struct language *
lang_registry_for_file(const struct lang_set *set, const char *path,
                       const struct buffer *buffer)
{
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    const char *extension = extension_of(base);
    size_t i;

    for (i = 0; i < set->count; i++) {
        const struct language *lang = set->items[i];

        if (lang_words_has(&lang->filenames, base, strlen(base), 0) != 0) {
            return lang_registry_passed_over(lang, buffer) == 0 ? lang :
                NULL;
        }
    }

    return extension != NULL ? by_extension(set, extension, buffer) : NULL;
}


static const struct language *
by_interpreter(const struct lang_set *set, const struct buffer *buffer)
{
    char name[64];
    size_t length;
    size_t i;

    if (lang_interpreter(buffer, name, sizeof name) == 0) {
        return NULL;
    }
    length = strlen(name);
    for (i = 0; i < set->count; i++) {
        if (lang_words_has(&set->items[i]->interpreters, name, length, 1) !=
            0) {
            return set->items[i];
        }
    }

    return NULL;
}


const struct language *
lang_registry_detect(const struct lang_set *set, const char *path,
                     const struct buffer *buffer, lang_lookup lookup,
                     void *context, enum lang_source *source)
{
    const char *slash;
    const char *base;
    const char *extension;
    const struct language *found = NULL;
    enum lang_source how = LANG_SOURCE_NONE;
    char name[64];
    size_t i;

    path = path != NULL ? path : "";
    slash = strrchr(path, '/');
    base = slash != NULL ? slash + 1 : path;
    extension = extension_of(base);
    if (buffer != NULL && lang_modeline(buffer, name, sizeof name) != 0) {
        found = lang_set_find_name(set, name);
        how = LANG_SOURCE_MODELINE;
    }
    if (found == NULL) {
        found = configured(set, lookup, context, "lang::file::", base);
        how = LANG_SOURCE_CONFIG_NAME;
    }
    if (found == NULL && extension != NULL && strlen(extension) < 32) {
        char lower[32];

        for (i = 0; extension[i] != '\0'; i++) {
            char c = extension[i];

            lower[i] = c >= 'A' && c <= 'Z' ? conv_char(c - 'A' + 'a') : c;
        }
        lower[i] = '\0';
        found = configured(set, lookup, context, "lang::ext::", lower);
        how = LANG_SOURCE_CONFIG_EXTENSION;
    }
    if (found == NULL && base[0] != '\0') {
        for (i = 0; i < set->count && found == NULL; i++) {
            if (lang_words_has(&set->items[i]->filenames, base, strlen(base),
                               0) != 0) {
                found = set->items[i];
            }
        }
        how = LANG_SOURCE_FILENAME;
    }
    if (found == NULL && base[0] != '\0') {
        found = by_pattern(set, path, base);
        how = LANG_SOURCE_PATTERN;
    }
    if (found == NULL && extension != NULL) {
        found = lang_registry_by_first_line(set, path, buffer);
        if (found == NULL) {
            found = by_extension(set, extension, buffer);
        }
        how = LANG_SOURCE_EXTENSION;
    }
    if (found == NULL && buffer != NULL) {
        found = by_interpreter(set, buffer);
        how = LANG_SOURCE_INTERPRETER;
    }
    if (source != NULL) {
        *source = found != NULL ? how : LANG_SOURCE_NONE;
    }

    return found;
}


/* ---- The parameters of a language ---- */

const char *const lang_parameter_names[] = {
    "tabs", "indent-width", "use-tabs", "indent-mode", "trim-on-save",
    "brace-style", "indent-open-brace", "indent-close-brace",
    "indent-function-braces", "indent-begin-end", "indent-block-contents",
    "indent-block-end", "indent-declarations", "word-chars", "hook", "jp4nt",
    "color-comment", "color-string", "color-character", "color-keyword",
    "color-number", "color-preprocessor"
};

const size_t lang_parameter_count =
    sizeof lang_parameter_names / sizeof lang_parameter_names[0];


/* Which indent number the parameter is, or LANG_INDENT_FLAG_COUNT. */
static size_t
indent_flag_of(const char *key)
{
    size_t i;

    for (i = 0; i < LANG_INDENT_FLAG_COUNT; i++) {
        if (strcmp(key, lang_indent_flag_names[i]) == 0) {
            return i;
        }
    }

    return LANG_INDENT_FLAG_COUNT;
}


/* Write the sentence before + text + after as the error. */
static void
say(char *error, size_t size, const char *before, const char *text,
    const char *after)
{
    if (error != NULL && size > 0) {
        snprintf(error, size, "%s%s%s", before, text, after);
    }
}


/* A boolean, which is written "true" or "false"; returns nonzero for any
 * other text. */
static int
parse_flag(const char *text, int *flag)
{
    if (strcmp(text, "true") == 0) {
        *flag = 1;

        return 0;
    }
    if (strcmp(text, "false") == 0) {
        *flag = 0;

        return 0;
    }

    return 1;
}


/* A whole number from 1 to 32; returns nonzero for any other text. */
static int
parse_width(const char *text, size_t *width)
{
    char *end = NULL;
    unsigned long number;

    if (text[0] < '0' || text[0] > '9') {
        return 1;
    }
    number = strtoul(text, &end, 10);
    if (*end != '\0' || number < 1 || number > 32) {
        return 1;
    }
    *width = number;

    return 0;
}


/* The most tab columns which a setting of tabs takes. */
#define LANG_TAB_COLUMNS_MAX 32


/* The distance between the last two tab columns of the language when it has
 * a list of them, and the tab interval otherwise. */
static size_t
tab_step(const struct language *lang)
{
    size_t count = lang->tab_column_count;

    if (count >= 2) {
        return lang->tab_columns[count - 1] - lang->tab_columns[count - 2];
    }

    return lang->tabs;
}


/* Write the tab setting as the configuration gives it: the interval, or the
 * tab columns counted from one with a blank between them. */
static void
tabs_text(const struct language *lang, char *text, size_t size)
{
    size_t used = 0;
    size_t i;

    if (lang->tab_column_count == 0) {
        snprintf(text, size, "%lu", lang->tabs);

        return;
    }
    text[0] = '\0';
    for (i = 0; i < lang->tab_column_count && used < size; i++) {
        int n = snprintf(text + used, size - used, "%s%lu", i > 0 ? " " : "",
                         lang->tab_columns[i] + 1);

        if (n < 0) {
            break;
        }
        used += conv_size(n);
    }
}


/* Take a list of two or more tab columns, counted from one and rising, from
 * the text; returns nonzero when the text is not such a list.  The columns
 * are stored from zero in a new array. */
static int
parse_tab_list(const char *text, size_t **columns, size_t *count)
{
    size_t *list = malloc(LANG_TAB_COLUMNS_MAX * sizeof *list);
    size_t n = 0;

    if (list == NULL) {
        return 1;
    }
    for (;;) {
        char *end = NULL;
        unsigned long number;

        while (*text == ' ') {
            text++;
        }
        if (*text == '\0') {
            break;
        }
        if (*text < '0' || *text > '9') {
            free(list);

            return 1;
        }
        number = strtoul(text, &end, 10);
        if ((*end != '\0' && *end != ' ') || number < 1 || number > 1000 ||
            n == LANG_TAB_COLUMNS_MAX || (n > 0 && number <= list[n - 1] + 1)) {
            free(list);

            return 1;
        }
        list[n] = number - 1;
        n++;
        text = end;
    }
    if (n < 2) {
        free(list);

        return 1;
    }
    *columns = list;
    *count = n;

    return 0;
}


/* Which class the parameter color-CLASS is, or LANG_CLASS_COUNT. */
static size_t
class_of(const char *key)
{
    size_t i;

    if (strncmp(key, "color-", 6) != 0) {
        return LANG_CLASS_COUNT;
    }
    for (i = 0; i < LANG_CLASS_COUNT; i++) {
        if (strcmp(key + 6, lang_class_names[i]) == 0) {
            return i;
        }
    }

    return LANG_CLASS_COUNT;
}


/* The brace indent numbers of a style (open, close and function braces). */
static void
apply_brace_style(struct language *lang, int style)
{
    int open = 1;
    int close = 1;
    int function = 0;

    lang->brace_style = style;
    if (style == LANG_BRACE_DEFAULT) {
        return;
    }
    if (style == LANG_BRACE_KNR || style == LANG_BRACE_ALLMAN) {
        open = 0;
        close = 0;
    } else {
        function = 1;
    }
    lang->indent_flag[LANG_INDENT_OPEN_BRACE] = open;
    lang->indent_flag[LANG_INDENT_CLOSE_BRACE] = close;
    lang->indent_flag[LANG_INDENT_FUNCTION_BRACES] = function;
    lang->revision++;
}


int
lang_param_get(const struct language *lang, const char *key, char *value,
               size_t size)
{
    const char *text = NULL;
    char number[LANG_TAB_COLUMNS_MAX * 8];

    if (strcmp(key, "tabs") == 0) {
        tabs_text(lang, number, sizeof number);
        text = number;
    } else if (strcmp(key, "indent-width") == 0) {
        snprintf(number, sizeof number, "%lu",
                 lang->indent_width != 0 ? lang->indent_width :
                 tab_step(lang));
        text = number;
    } else if (strcmp(key, "use-tabs") == 0) {
        text = lang->use_tabs != 0 ? "true" : "false";
    } else if (strcmp(key, "indent-mode") == 0) {
        text = lang->indent_mode == LANG_INDENT_SMART ? "smart" :
            lang->indent_mode == LANG_INDENT_REGULAR ? "regular" : "none";
    } else if (strcmp(key, "trim-on-save") == 0) {
        text = lang->trim_on_save != 0 ? "true" : "false";
    } else if (strcmp(key, "jp4nt") == 0 && lang->jp4nt_separator != 0) {
        text = lang->jp4nt != 0 ? "true" : "false";
    } else if (indent_flag_of(key) != LANG_INDENT_FLAG_COUNT) {
        text = lang->indent_flag[indent_flag_of(key)] != 0 ? "true" : "false";
    } else if (strcmp(key, "brace-style") == 0) {
        text = lang_brace_style_names[lang->brace_style];
    } else if (strcmp(key, "brace-styles") == 0) {
        text = lang->brace_styles != 0 ? "true" : "false";
    } else if (class_of(key) != LANG_CLASS_COUNT) {
        text = lang->class_color[class_of(key)];
    } else if (strcmp(key, "word-chars") == 0) {
        text = lang->word_chars != NULL ? lang->word_chars : "";
    } else if (strcmp(key, "hook") == 0) {
        text = lang->hook != NULL ? lang->hook : "";
    }
    if (text == NULL) {
        return 0;
    }
    snprintf(value, size, "%s", text);

    return 1;
}


/* Replace a text which the language owns. */
static int
replace_text(char **target, const char *value, char *error, size_t size)
{
    char *copy = NULL;

    if (value[0] != '\0') {
        copy = malloc(strlen(value) + 1);
        if (copy == NULL) {
            say(error, size, "out of memory", "", "");

            return 1;
        }
        strcpy(copy, value);
    }
    free(*target);
    *target = copy;

    return 0;
}


int
lang_param_set(struct language *lang, const char *key, const char *value,
               char *error, size_t size)
{
    int flag = 0;
    size_t width = 0;

    if (strcmp(key, "tabs") == 0) {
        size_t *columns = NULL;
        size_t count = 0;

        if (strchr(value, ' ') != NULL) {
            if (parse_tab_list(value, &columns, &count) != 0) {
                say(error, size, "tabs must be from 1 to 32 or rising "
                    "columns from 1 to 1000, not \"", value, "\"");

                return 1;
            }
            free(lang->tab_columns);
            lang->tab_columns = columns;
            lang->tab_column_count = count;

            return 0;
        }
        if (parse_width(value, &width) != 0) {
            say(error, size, "tabs must be from 1 to 32, not \"", value, "\"");

            return 1;
        }
        lang->tabs = width;
        free(lang->tab_columns);
        lang->tab_columns = NULL;
        lang->tab_column_count = 0;

        return 0;
    }
    if (strcmp(key, "indent-width") == 0) {
        if (strcmp(value, "tabs") == 0) {
            lang->indent_width = 0;

            return 0;
        }
        if (parse_width(value, &width) != 0) {
            say(error, size,
                "indent-width must be from 1 to 32 or tabs, not \"", value,
                "\"");

            return 1;
        }
        lang->indent_width = width;

        return 0;
    }
    if (strcmp(key, "use-tabs") == 0 || strcmp(key, "trim-on-save") == 0) {
        if (parse_flag(value, &flag) != 0) {
            say(error, size, "expected true or false, not \"", value, "\"");

            return 1;
        }
        if (key[0] == 'u') {
            lang->use_tabs = flag;
        } else {
            lang->trim_on_save = flag;
        }

        return 0;
    }
    if (strcmp(key, "jp4nt") == 0) {
        if (lang->jp4nt_separator == 0) {
            say(error, size, "the language \"", lang->name,
                "\" has no rules of 4NT");

            return 1;
        }
        if (parse_flag(value, &flag) != 0) {
            say(error, size, "expected true or false, not \"", value, "\"");

            return 1;
        }
        lang->jp4nt = flag;
        lang->revision++;

        return 0;
    }
    if (strcmp(key, "indent-mode") == 0) {
        if (strcmp(value, "none") == 0) {
            lang->indent_mode = LANG_INDENT_NONE;
        } else if (strcmp(value, "regular") == 0) {
            lang->indent_mode = LANG_INDENT_REGULAR;
        } else if (strcmp(value, "smart") == 0) {
            lang->indent_mode = LANG_INDENT_SMART;
        } else {
            say(error, size, "unknown indent mode \"", value, "\"");

            return 1;
        }

        return 0;
    }
    if (indent_flag_of(key) != LANG_INDENT_FLAG_COUNT) {
        if (parse_flag(value, &flag) != 0) {
            say(error, size, "expected true or false, not \"", value, "\"");

            return 1;
        }
        lang->indent_flag[indent_flag_of(key)] = flag;
        lang->revision++;

        return 0;
    }
    if (strcmp(key, "brace-style") == 0) {
        int style;

        for (style = 0; style < LANG_BRACE_STYLE_COUNT; style++) {
            if (strcmp(value, lang_brace_style_names[style]) == 0) {
                apply_brace_style(lang, style);

                return 0;
            }
        }
        say(error, size, "unknown brace style \"", value,
            "\" (default, knr, allman or whitesmiths)");

        return 1;
    }
    if (class_of(key) != LANG_CLASS_COUNT) {
        struct rgb color;

        if (value[0] == '\0' || strcmp(value, "none") == 0) {
            lang->class_color[class_of(key)][0] = '\0';
            lang->revision++;

            return 0;
        }
        if (colors_parse_color(value, &color) != 0) {
            say(error, size, "expected #rrggbb, X11::name or none, not \"",
                value, "\"");

            return 1;
        }
        colors_format_color(&color, lang->class_color[class_of(key)]);
        lang->revision++;

        return 0;
    }
    if (strcmp(key, "word-chars") == 0) {
        return replace_text(&lang->word_chars, value, error, size);
    }
    if (strcmp(key, "hook") == 0) {
        return replace_text(&lang->hook, value, error, size);
    }
    say(error, size, "unknown parameter \"", key, "\"");

    return 1;
}


size_t
lang_apply_config(struct lang_set *set, lang_lookup lookup, void *context,
                  char *notes, size_t size)
{
    size_t wrong = 0;
    size_t used = strlen(notes);
    size_t i;

    if (lookup == NULL) {
        return 0;
    }
    for (i = 0; i < set->count; i++) {
        struct language *lang = set->items[i];
        size_t k;

        for (k = 0; k < lang_parameter_count; k++) {
            char key[KEY_WIDTH];
            char error[128];
            const char *value;

            snprintf(key, sizeof key, "lang::%s::%s", lang->name,
                     lang_parameter_names[k]);
            value = lookup(context, key);
            if (value == NULL ||
                lang_param_set(lang, lang_parameter_names[k], value, error,
                               sizeof error) == 0) {
                continue;
            }
            wrong++;
            if (used < size) {
                int n = snprintf(notes + used, size - used, "%s: %s\n", key,
                                 error);

                if (n > 0) {
                    used += conv_size(n) < size - used ? conv_size(n) :
                        size - used;
                }
            }
        }
    }

    return wrong;
}


/* ---- Saving ---- */

size_t
lang_trim_trailing(const struct language *lang, struct buffer *buffer)
{
    struct lang_an an;
    size_t count = buffer_line_count(buffer);
    size_t *starts = malloc((count > 0 ? count : 1) * sizeof *starts);
    size_t changed = 0;
    size_t line;

    if (starts == NULL) {
        return 0;
    }
    lang_an_init(&an);
    lang_an_bind(&an, lang, buffer);
    for (line = 0; line < count; line++) {
        size_t length;
        const char *text = buffer_line_text(buffer, line, &length);
        size_t keep = length;
        struct lang_state state;

        starts[line] = SIZE_MAX;
        while (keep > 0 && is_blank(text[keep - 1]) != 0) {
            keep--;
        }
        if (keep == length) {
            continue;
        }
        state = lang_an_state(&an, line);
        lang_scan_line(lang, &state, text, length, NULL);
        if (state.mode != LANG_MODE_STRING &&
            state.mode != LANG_MODE_HEREDOC &&
            state.mode != LANG_MODE_QUOTE) {
            starts[line] = keep;
        }
    }
    lang_an_free(&an);
    for (line = count; line > 0; line--) {
        size_t length;

        if (starts[line - 1] == SIZE_MAX) {
            continue;
        }
        buffer_line_text(buffer, line - 1, &length);
        if (buffer_delete(buffer, line - 1, starts[line - 1], line - 1,
                          length) == 0) {
            changed++;
        }
    }
    free(starts);

    return changed;
}
