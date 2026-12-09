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
 * The configuration file, and the helpers which the state file and the
 * recovery files share.  See config.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "config.h"

#include "buffer.h"
#include "colors.h"
#include "files.h"
#include "conv.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define KEY_LENGTH_MAX 80
#define WORDS_MAX 32

enum key_type {
    KEY_STRING,     /* Any text. */
    KEY_NAME,       /* Letters, digits, dash and underscore. */
    KEY_NUMBER,     /* A decimal number in a range. */
    KEY_INT,        /* A whole number in a range. */
    KEY_BOOL,       /* true or false. */
    KEY_WORDS,      /* A rising list of whole numbers (tab stops). */
    KEY_COLORS      /* Two colors, or none (colors::role::NAME). */
};

struct key_info {
    const char *name;
    enum key_type type;
    double minimum;
    double maximum;
};

/* The keys which lmsb knows; docs/CONFIG-FORMAT.txt describes each. */
static const struct key_info known_keys[] = {
    { "font::family", KEY_STRING, 0, 0 },
    { "font::size", KEY_NUMBER, 6, 48 },
    { "window::columns", KEY_INT, 20, 1000 },
    { "window::rows", KEY_INT, 5, 1000 },
    { "window::scrollbar", KEY_BOOL, 0, 0 },
    { "mouse::wheel_lines", KEY_INT, 1, 20 },
    { "mouse::enable", KEY_BOOL, 0, 0 },
    { "mouse::double_click_ms", KEY_INT, 100, 2000 },
    { "backup", KEY_BOOL, 0, 0 },
    { "backup::dir", KEY_STRING, 0, 0 },
    { "backup::policy", KEY_NAME, 0, 0 },
    { "backup::keep", KEY_INT, 1, 1000 },
    { "scrap::ring", KEY_INT, 0, 100 },
    { "scrap::ring_bytes", KEY_INT, 1, 1048576 },
    { "files::recent", KEY_INT, 0, 1000 },
    { "macro::path", KEY_STRING, 0, 0 },
    { "claude::command", KEY_STRING, 0, 0 },
    { "colors::scheme", KEY_NAME, 0, 0 },
    { "autosave", KEY_BOOL, 0, 0 },
    { "autosave::idle", KEY_INT, 1, 86400 },
    { "autosave::interval", KEY_INT, 1, 86400 },
    { "autosave::dir", KEY_STRING, 0, 0 },
    { "state::prune_days", KEY_INT, 0, 36500 },
    { "state::history_lines", KEY_INT, 1, 10000 },
    { "margins::left", KEY_INT, 0, 1000 },
    { "margins::right", KEY_INT, 0, 1000 },
    { "editor::line_length", KEY_INT, 1, 100000 },
    { "highlight::limit", KEY_INT, 0, 1000000000 },
    { "terminal::min_contrast", KEY_INT, 0, 21 },
    { "prompt::ignore_case", KEY_BOOL, 0, 0 },
    { "window::show_dir", KEY_BOOL, 0, 0 },
    { "langcfg::reformat", KEY_BOOL, 0, 0 }
};

/* Every key "colors::role::NAME" is known. */
static const struct key_info role_info = { "colors::role::", KEY_COLORS, 0, 0 };

/* Every key "tabs::EXTENSION" is known. */
static const struct key_info tabs_info = { "tabs::", KEY_WORDS, 1, 1000 };

/* Every key "lang::NAME::PARAMETER", "lang::ext::EXTENSION" and
 * "lang::file::NAME" is known; the language registry (src/langreg.c) checks
 * the values. */
static const struct key_info lang_info = { "lang::", KEY_STRING, 0, 0 };


/* Whether the key (which starts with "lang::") has one of the three forms:
 * lang::ext::EXTENSION, lang::file::NAME or lang::LANGUAGE::PARAMETER, with a
 * parameter which the registry knows (the names of lang_parameter_names in
 * src/langreg.c). */
static int
lang_key_good(const char *key)
{
    static const char *const parameters[] = {
        "tabs", "indent-width", "use-tabs", "indent-mode", "trim-on-save",
        "indent-open-brace", "indent-close-brace", "indent-function-braces",
        "indent-begin-end", "indent-block-contents", "indent-block-end",
        "indent-declarations", "word-chars", "hook", "jp4nt",
        "brace-style", "color-comment", "color-string", "color-character",
        "color-keyword", "color-number", "color-preprocessor"
    };
    const char *rest = key + 6;
    const char *scope = strstr(rest, "::");
    size_t i;

    if (scope == NULL || scope == rest || scope[2] == '\0') {
        return 0;
    }
    if (conv_size(scope - rest) == 3 && strncmp(rest, "ext", 3) == 0) {
        return 1;
    }
    if (conv_size(scope - rest) == 4 && strncmp(rest, "file", 4) == 0) {
        return 1;
    }
    for (i = 0; i < sizeof parameters / sizeof parameters[0]; i++) {
        if (strcmp(scope + 2, parameters[i]) == 0) {
            return 1;
        }
    }

    return 0;
}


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


static int
is_blank(char c)
{
    return c == ' ' || c == '\t';
}


static int
key_char_good(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' ||
        c == '+' || c == ':';
}


static int
key_good(const char *key)
{
    size_t length = strlen(key);
    size_t i;

    if (length == 0 || length > KEY_LENGTH_MAX) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        if (key_char_good(key[i]) == 0) {
            return 0;
        }
    }

    return 1;
}


static const struct key_info *
find_info(const char *key)
{
    size_t i;

    for (i = 0; i < sizeof known_keys / sizeof known_keys[0]; i++) {
        if (strcmp(known_keys[i].name, key) == 0) {
            return &known_keys[i];
        }
    }
    if (strncmp(key, "tabs::", 6) == 0 && key[6] != '\0') {
        return &tabs_info;
    }
    if (strncmp(key, "lang::", 6) == 0 && lang_key_good(key) != 0) {
        return &lang_info;
    }
    if (strncmp(key, "colors::role::", 14) == 0 && strlen(key) > 14) {
        return &role_info;
    }

    return NULL;
}


int
config_key_known(const char *key)
{
    return find_info(key) != NULL;
}


/* Read a whole number in the range; returns nonzero if the text is not one. */
static int
parse_long(const char *text, double minimum, double maximum, long *out)
{
    char *end = NULL;
    long number;

    if (text[0] == '\0') {
        return 1;
    }
    errno = 0;
    number = strtol(text, &end, 10);
    if (errno != 0 || *end != '\0') {
        return 1;
    }
    if (conv_double(number) < minimum || conv_double(number) > maximum) {
        return 1;
    }
    *out = number;

    return 0;
}


static int
parse_number(const char *text, double minimum, double maximum, double *out)
{
    char *end = NULL;
    double number;

    if (text[0] == '\0') {
        return 1;
    }
    errno = 0;
    number = strtod(text, &end);
    if (errno != 0 || *end != '\0' || isfinite(number) == 0) {
        return 1;
    }
    if (number < minimum || number > maximum) {
        return 1;
    }
    *out = number;

    return 0;
}


/* A boolean, which is written "true" or "false"; returns nonzero for any
 * other text. */
static int
parse_bool(const char *text, int *out)
{
    if (strcmp(text, "true") == 0) {
        *out = 1;

        return 0;
    }
    if (strcmp(text, "false") == 0) {
        *out = 0;

        return 0;
    }

    return 1;
}


/* Read a list of whole numbers separated by blanks, rising, at most WORDS_MAX
 * of them; returns how many, or zero if the text is not such a list. */
static size_t
parse_words(const char *text, double minimum, double maximum, size_t *values)
{
    size_t count = 0;
    const char *p = text;

    while (*p != '\0') {
        char *end = NULL;
        long number;

        while (is_blank(*p) != 0) {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (count == WORDS_MAX) {
            return 0;
        }
        errno = 0;
        number = strtol(p, &end, 10);
        if (errno != 0 || end == p || conv_double(number) < minimum ||
            conv_double(number) > maximum ||
            (*end != '\0' && is_blank(*end) == 0)) {
            return 0;
        }
        if (count > 0 && conv_size(number) <= values[count - 1]) {
            return 0;
        }
        values[count] = conv_size(number);
        count++;
        p = end;
    }

    return count;
}


static int
name_good(const char *text)
{
    size_t i;

    if (text[0] == '\0') {
        return 0;
    }
    for (i = 0; text[i] != '\0'; i++) {
        char c = text[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) {
            return 0;
        }
    }

    return 1;
}


static int
info_value_good(const struct key_info *info, const char *value)
{
    size_t words[WORDS_MAX];
    long whole;
    double number;
    int flag;
    struct rgb fg;
    struct rgb bg;

    switch (info->type) {
    case KEY_STRING:
        return 1;
    case KEY_NAME:
        return name_good(value);
    case KEY_NUMBER:
        return parse_number(value, info->minimum, info->maximum, &number) == 0;
    case KEY_INT:
        return parse_long(value, info->minimum, info->maximum, &whole) == 0;
    case KEY_BOOL:
        return parse_bool(value, &flag) == 0;
    case KEY_WORDS:
        return parse_words(value, info->minimum, info->maximum, words) != 0;
    case KEY_COLORS:
        return colors_parse_override(value, &fg, &bg) !=
            COLORS_OVERRIDE_BAD;
    default:
        break;
    }

    return 0;
}


int
config_value_good(const char *key, const char *value)
{
    const struct key_info *info = find_info(key);

    return info == NULL || info_value_good(info, value) != 0;
}


/* ---- Quoting ---- */

static const char hex_digits[] = "0123456789abcdef";


size_t
config_quote(const char *bytes, size_t length, int ascii, char *out,
             size_t size)
{
    size_t needed = 0;
    size_t i;

    /* Every output byte goes through put, which counts it and stores it while
     * there is room (one byte is kept for the NUL). */
#define PUT(ch)                                                           \
    do {                                                                  \
        if (needed + 1 < size) {                                          \
            out[needed] = (ch);                                           \
        }                                                                 \
        needed++;                                                         \
    } while (0)

    PUT('"');
    for (i = 0; i < length; i++) {
        unsigned char c = conv_byte(bytes[i]);

        if (c == '"' || c == '\\') {
            PUT('\\');
            PUT(bytes[i]);
        } else if (c == '\n') {
            PUT('\\');
            PUT('n');
        } else if (c == '\r') {
            PUT('\\');
            PUT('r');
        } else if (c == '\t') {
            PUT('\\');
            PUT('t');
        } else if (c < 0x20 || c == 0x7f || (c >= 0x80 && ascii != 0)) {
            PUT('\\');
            PUT('x');
            PUT(hex_digits[c >> 4]);
            PUT(hex_digits[c & 15]);
        } else {
            PUT(bytes[i]);
        }
    }
    PUT('"');
#undef PUT
    if (size > 0) {
        out[needed < size ? needed : size - 1] = '\0';
    }

    return needed;
}


static int
hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}


int
config_unquote(const char *text, char **value, size_t *value_length,
               const char **end)
{
    size_t capacity = strlen(text) + 1;
    char *out;
    size_t used = 0;
    const char *p;

    if (text[0] != '"') {
        return 1;
    }
    out = malloc(capacity);
    if (out == NULL) {
        return 2;
    }
    p = text + 1;
    while (*p != '"') {
        if (*p == '\0') {
            free(out);

            return 1;
        }
        if (*p != '\\') {
            out[used] = *p;
            used++;
            p++;
            continue;
        }
        p++;
        if (*p == 'n') {
            out[used] = '\n';
        } else if (*p == 'r') {
            out[used] = '\r';
        } else if (*p == 't') {
            out[used] = '\t';
        } else if (*p == '\\' || *p == '"') {
            out[used] = *p;
        } else if (*p == 'x' && hex_value(p[1]) >= 0 &&
                   hex_value(p[2]) >= 0) {
            out[used] = conv_char(hex_value(p[1]) * 16 + hex_value(p[2]));
            p += 2;
        } else {
            free(out);

            return 1;
        }
        used++;
        p++;
    }
    out[used] = '\0';
    *value = out;
    *value_length = used;
    *end = p + 1;

    return 0;
}


/* ---- Files ---- */

int
config_make_path(const char *directory)
{
    char path[PATH_MAX];
    struct stat info;
    size_t length = strlen(directory);
    size_t i;

    if (length == 0 || length >= sizeof path) {
        return ENAMETOOLONG;
    }
    memcpy(path, directory, length + 1);
    for (i = 1; i <= length; i++) {
        if (path[i] == '/' || path[i] == '\0') {
            char saved = path[i];

            path[i] = '\0';
            if (mkdir(path, 0777) != 0 && errno != EEXIST) {
                return errno;
            }
            path[i] = saved;
        }
    }
    if (stat(path, &info) != 0) {
        return errno;
    }

    return S_ISDIR(info.st_mode) != 0 ? 0 : ENOTDIR;
}


int
config_read_file(const char *path, char **bytes, size_t *length)
{
    int fd = open(path, O_RDONLY);
    char *data = NULL;
    size_t used = 0;
    size_t capacity = 0;

    if (fd < 0) {
        return errno == ENOENT ? 1 : 2;
    }
    for (;;) {
        char *bigger;
        ssize_t got;

        if (capacity - used < 4096) {
            capacity = capacity * 2 + 8192;
            bigger = realloc(data, capacity);
            if (bigger == NULL) {
                free(data);
                close(fd);

                return 2;
            }
            data = bigger;
        }
        got = read(fd, data + used, capacity - used - 1);
        if (got < 0) {
            free(data);
            close(fd);

            return 2;
        }
        if (got == 0) {
            break;
        }
        used += conv_size(got);
    }
    close(fd);
    data[used] = '\0';
    *bytes = data;
    *length = used;

    return 0;
}


/* The directory part of a path, "." for none. */
static void
parent_of(const char *path, char *parent, size_t size)
{
    const char *slash = strrchr(path, '/');
    size_t length;

    if (slash == NULL) {
        snprintf(parent, size, ".");

        return;
    }
    length = conv_size(slash - path);
    if (length == 0) {
        snprintf(parent, size, "/");

        return;
    }
    if (length >= size) {
        length = size - 1;
    }
    memcpy(parent, path, length);
    parent[length] = '\0';
}


int
config_write_atomic(const char *path, const char *bytes, size_t length,
                    char *message, size_t size)
{
    char parent[PATH_MAX];
    struct buffer *buffer;
    struct file file;
    enum files_status status;
    int number;

    message[0] = '\0';
    parent_of(path, parent, sizeof parent);
    number = config_make_path(parent);
    if (number != 0) {
        snprintf(message, size, "%s: %s", parent, strerror(number));

        return 1;
    }
    buffer = buffer_new();
    if (buffer == NULL || buffer_load_bytes(buffer, bytes, length) != 0) {
        snprintf(message, size, "%s: out of memory", path);
        if (buffer != NULL) {
            buffer_free(buffer);
        }

        return 1;
    }
    file_init(&file, buffer);
    file_set_backup(&file, 0);
    status = file_set_path(&file, path, message, size);
    if (status == FILES_OK) {
        status = file_save(&file, 1, message, size);
    }
    file_release(&file);
    buffer_free(buffer);

    return status == FILES_OK ? 0 : 1;
}


/* ---- The configuration ---- */

void
config_init(struct config *config)
{
    memset(config, 0, sizeof *config);
}


static void
free_entries(struct config *config)
{
    size_t i;

    for (i = 0; i < config->count; i++) {
        free(config->entries[i].text);
        free(config->entries[i].key);
        free(config->entries[i].value);
    }
    free(config->entries);
    config->entries = NULL;
    config->count = 0;
    config->capacity = 0;
}


void
config_free(struct config *config)
{
    free_entries(config);
    free(config->problems);
    config->problems = NULL;
    config->problem_count = 0;
    config->problem_capacity = 0;
}


int
config_default_path(const char *override, const char *home, char *path,
                    size_t size)
{
    int length;

    if (override != NULL && override[0] != '\0') {
        length = snprintf(path, size, "%s", override);
    } else if (home != NULL && home[0] != '\0') {
        length = snprintf(path, size, "%s/.lmsb/config", home);
    } else {
        return 1;
    }

    return length < 0 || conv_size(length) >= size;
}


/* Add an entry, which takes over the blocks (they are freed if memory is
 * short).  Returns nonzero if memory is short. */
static int
add_entry(struct config *config, enum config_entry_kind kind, char *text,
          char *key, char *value, int line)
{
    struct config_entry *entry;

    if (config->count == config->capacity) {
        size_t capacity = config->capacity * 2 + 16;
        struct config_entry *bigger =
            realloc(config->entries, capacity * sizeof *bigger);

        if (bigger == NULL) {
            free(text);
            free(key);
            free(value);

            return 1;
        }
        config->entries = bigger;
        config->capacity = capacity;
    }
    entry = &config->entries[config->count];
    entry->kind = kind;
    entry->text = text;
    entry->key = key;
    entry->value = value;
    entry->line = line;
    config->count++;

    return 0;
}


static void
add_problem(struct config *config, int line, const char *format, ...)
    __attribute__((format(printf, 3, 4)));


static void
add_problem(struct config *config, int line, const char *format, ...)
{
    struct config_problem *problem;
    va_list arguments;

    if (config->problem_count == config->problem_capacity) {
        size_t capacity = config->problem_capacity * 2 + 8;
        struct config_problem *bigger =
            realloc(config->problems, capacity * sizeof *bigger);

        if (bigger == NULL) {
            return;
        }
        config->problems = bigger;
        config->problem_capacity = capacity;
    }
    problem = &config->problems[config->problem_count];
    problem->line = line;
    va_start(arguments, format);
    vsnprintf(problem->text, sizeof problem->text, format, arguments);
    va_end(arguments);
    config->problem_count++;
}


size_t
config_problem_count(const struct config *config)
{
    return config->problem_count;
}


const struct config_problem *
config_problem(const struct config *config, size_t index)
{
    return index < config->problem_count ? &config->problems[index] : NULL;
}


/* The text of a value line for a key and a value. */
static char *
make_line(const char *key, const char *value)
{
    size_t length = strlen(value);
    int plain = 1;
    size_t i;
    char *line;
    size_t room;

    if (length > 0 && (is_blank(value[0]) != 0 ||
                       is_blank(value[length - 1]) != 0 ||
                       value[0] == '"')) {
        plain = 0;
    }
    for (i = 0; i < length; i++) {
        unsigned char c = conv_byte(value[i]);

        if (c < 0x20 || c == 0x7f) {
            plain = 0;
        }
    }
    room = strlen(key) + (plain != 0 ? length : length * 4 + 2) + 8;
    line = malloc(room);
    if (line == NULL) {
        return NULL;
    }
    if (plain != 0) {
        snprintf(line, room, "%s =%s%s", key, length > 0 ? " " : "", value);
    } else {
        size_t used = conv_size(snprintf(line, room, "%s = ", key));

        config_quote(value, length, 0, line + used, room - used);
    }

    return line;
}


/* Read one line (without its end) into the configuration. */
static int
parse_line(struct config *config, const char *text, size_t length, int number)
{
    char *whole = dup_text(text, length);
    char *p;
    char *equal;
    char *key;
    char *value = NULL;
    size_t value_length = 0;
    size_t i;

    if (whole == NULL) {
        return 1;
    }
    for (i = 0; i < length; i++) {
        if (whole[i] == '\0') {
            whole[i] = '?';
            add_problem(config, number, "the line holds a NUL byte, shown "
                        "as a question mark");
        }
    }
    p = whole;
    while (is_blank(*p) != 0) {
        p++;
    }
    if (*p == '\0' || *p == '#') {
        return add_entry(config, CONFIG_ENTRY_TEXT, whole, NULL, NULL, number);
    }
    equal = strchr(p, '=');
    if (equal == NULL) {
        add_problem(config, number, "the line is not a comment and has no "
                    "'=' (kept)");

        return add_entry(config, CONFIG_ENTRY_TEXT, whole, NULL, NULL, number);
    }
    while (equal > p && is_blank(equal[-1]) != 0) {
        equal--;
    }
    key = dup_text(p, conv_size(equal - p));
    if (key == NULL) {
        free(whole);

        return 1;
    }
    p = strchr(p, '=') + 1;
    while (is_blank(*p) != 0) {
        p++;
    }
    if (key_good(key) == 0) {
        add_problem(config, number, "the key '%s' is not a good name (kept)",
                    key);
        free(key);

        return add_entry(config, CONFIG_ENTRY_TEXT, whole, NULL, NULL, number);
    }
    if (*p == '"') {
        const char *end = NULL;
        int result = config_unquote(p, &value, &value_length, &end);

        if (result == 2) {
            free(key);
            free(whole);

            return 1;
        }
        while (result == 0 && is_blank(*end) != 0) {
            end++;
        }
        if (result != 0 || *end != '\0') {
            add_problem(config, number, "the quoted value of '%s' is not "
                        "well formed (kept)", key);
            free(value);
            free(key);

            return add_entry(config, CONFIG_ENTRY_TEXT, whole, NULL, NULL,
                             number);
        }
    } else {
        size_t end = strlen(p);

        while (end > 0 && is_blank(p[end - 1]) != 0) {
            end--;
        }
        value = dup_text(p, end);
        if (value == NULL) {
            free(key);
            free(whole);

            return 1;
        }
    }
    if (find_info(key) == NULL) {
        add_problem(config, number, "the key '%s' is not known (kept)", key);
    } else if (config_value_good(key, value) == 0) {
        add_problem(config, number, "the value of '%s' is not good; the "
                    "default is used (kept)", key);
    }

    return add_entry(config, CONFIG_ENTRY_VALUE, whole, key, value, number);
}


int
config_parse(struct config *config, const char *text, size_t length)
{
    size_t start = 0;
    int number = 1;

    while (start < length) {
        size_t end = start;
        size_t next;
        size_t line_length;

        while (end < length && text[end] != '\n') {
            end++;
        }
        next = end < length ? end + 1 : end;
        line_length = end - start;
        if (line_length > 0 && text[end - 1] == '\r') {
            line_length--;
        }
        if (parse_line(config, text + start, line_length, number) != 0) {
            return 1;
        }
        number++;
        start = next;
    }
    /* A key which is given twice: the later one wins. */
    {
        size_t i;
        size_t j;

        for (i = 0; i < config->count; i++) {
            if (config->entries[i].kind != CONFIG_ENTRY_VALUE) {
                continue;
            }
            for (j = i + 1; j < config->count; j++) {
                if (config->entries[j].kind == CONFIG_ENTRY_VALUE &&
                    strcmp(config->entries[i].key,
                           config->entries[j].key) == 0) {
                    add_problem(config, config->entries[j].line,
                                "the key '%s' is repeated (line %d); the "
                                "later value is used",
                                config->entries[j].key,
                                config->entries[i].line);
                    break;
                }
            }
        }
    }

    return 0;
}


enum config_status
config_load(struct config *config, const char *path, char *message,
            size_t size)
{
    char *bytes = NULL;
    size_t length = 0;
    int result;

    message[0] = '\0';
    snprintf(config->path, sizeof config->path, "%s", path);
    result = config_read_file(path, &bytes, &length);
    if (result == 1) {
        return CONFIG_MISSING;
    }
    if (result != 0) {
        snprintf(message, size, "%s: %s", path,
                 errno != 0 ? strerror(errno) : "cannot be read");

        return CONFIG_ERROR;
    }
    result = config_parse(config, bytes, length);
    free(bytes);
    if (result != 0) {
        snprintf(message, size, "%s: out of memory", path);

        return CONFIG_ERROR;
    }

    return CONFIG_OK;
}


char *
config_text(const struct config *config, size_t *length)
{
    size_t total = 0;
    size_t used = 0;
    size_t i;
    char *text;

    for (i = 0; i < config->count; i++) {
        total += strlen(config->entries[i].text) + 1;
    }
    text = malloc(total + 1);
    if (text == NULL) {
        return NULL;
    }
    for (i = 0; i < config->count; i++) {
        size_t line = strlen(config->entries[i].text);

        memcpy(text + used, config->entries[i].text, line);
        used += line;
        text[used] = '\n';
        used++;
    }
    text[used] = '\0';
    *length = used;

    return text;
}


enum config_status
config_save(struct config *config, char *message, size_t size)
{
    size_t length = 0;
    char *text;
    int result;

    message[0] = '\0';
    if (config->path[0] == '\0') {
        snprintf(message, size, "There is no configuration file name.");

        return CONFIG_ERROR;
    }
    text = config_text(config, &length);
    if (text == NULL) {
        snprintf(message, size, "%s: out of memory", config->path);

        return CONFIG_ERROR;
    }
    result = config_write_atomic(config->path, text, length, message, size);
    free(text);
    if (result == 0) {
        config->modified = 0;
    }

    return result == 0 ? CONFIG_OK : CONFIG_ERROR;
}


const char *
config_get(const struct config *config, const char *key)
{
    size_t i;

    for (i = config->count; i > 0; i--) {
        const struct config_entry *entry = &config->entries[i - 1];

        if (entry->kind == CONFIG_ENTRY_VALUE &&
            strcmp(entry->key, key) == 0) {
            return entry->value;
        }
    }

    return NULL;
}


enum config_set_result
config_set(struct config *config, const char *key, const char *value)
{
    size_t i;
    char *line;
    char *new_value;
    char *new_key;

    if (key_good(key) == 0) {
        return CONFIG_SET_BAD_KEY;
    }
    if (config_value_good(key, value) == 0) {
        return CONFIG_SET_BAD_VALUE;
    }
    line = make_line(key, value);
    new_value = dup_text(value, strlen(value));
    if (line == NULL || new_value == NULL) {
        free(line);
        free(new_value);

        return CONFIG_SET_MEMORY;
    }
    for (i = config->count; i > 0; i--) {
        struct config_entry *entry = &config->entries[i - 1];

        if (entry->kind == CONFIG_ENTRY_VALUE &&
            strcmp(entry->key, key) == 0) {
            if (strcmp(entry->value, value) != 0) {
                config->modified = 1;
            }
            free(entry->text);
            free(entry->value);
            entry->text = line;
            entry->value = new_value;

            return CONFIG_SET_OK;
        }
    }
    new_key = dup_text(key, strlen(key));
    if (new_key == NULL ||
        add_entry(config, CONFIG_ENTRY_VALUE, line, new_key, new_value, 0)
        != 0) {
        if (new_key == NULL) {
            free(line);
            free(new_value);
        }

        return CONFIG_SET_MEMORY;
    }
    config->modified = 1;

    return CONFIG_SET_OK;
}


const char *
config_string(const struct config *config, const char *key,
              const char *fallback)
{
    const char *value = config_get(config, key);

    if (value == NULL || config_value_good(key, value) == 0) {
        return fallback;
    }

    return value;
}


long
config_int(const struct config *config, const char *key, long fallback)
{
    const char *value = config_get(config, key);
    const struct key_info *info = find_info(key);
    long number = 0;
    double minimum = -1e18;
    double maximum = 1e18;

    if (value == NULL) {
        return fallback;
    }
    if (info != NULL) {
        if (info->type != KEY_INT) {
            return fallback;
        }
        minimum = info->minimum;
        maximum = info->maximum;
    }

    return parse_long(value, minimum, maximum, &number) == 0 ? number :
        fallback;
}


double
config_number(const struct config *config, const char *key, double fallback)
{
    const char *value = config_get(config, key);
    const struct key_info *info = find_info(key);
    double number = 0;
    double minimum = -1e300;
    double maximum = 1e300;

    if (value == NULL) {
        return fallback;
    }
    if (info != NULL) {
        if (info->type != KEY_NUMBER && info->type != KEY_INT) {
            return fallback;
        }
        minimum = info->minimum;
        maximum = info->maximum;
    }

    return parse_number(value, minimum, maximum, &number) == 0 ? number :
        fallback;
}


int
config_bool(const struct config *config, const char *key, int fallback)
{
    const char *value = config_get(config, key);
    int flag = 0;

    if (value == NULL || parse_bool(value, &flag) != 0) {
        return fallback;
    }

    return flag;
}


size_t
config_tabs(const struct config *config, const char *extension,
            size_t *values, size_t max)
{
    char key[KEY_LENGTH_MAX + 8];
    const char *value;
    size_t words[WORDS_MAX];
    size_t count;
    size_t i;
    int length;

    if (extension[0] == '\0') {
        return 0;
    }
    length = snprintf(key, sizeof key, "tabs::%s", extension);
    if (length < 0 || conv_size(length) >= sizeof key) {
        return 0;
    }
    value = config_get(config, key);
    if (value == NULL) {
        return 0;
    }
    count = parse_words(value, tabs_info.minimum, tabs_info.maximum, words);
    for (i = 0; i < count && i < max; i++) {
        values[i] = words[i];
    }

    return count < max ? count : max;
}


size_t
config_unknown_count(const struct config *config)
{
    size_t index = 0;

    while (config_unknown_key(config, index) != NULL) {
        index++;
    }

    return index;
}


const char *
config_unknown_key(const struct config *config, size_t index)
{
    size_t seen = 0;
    size_t i;
    size_t j;

    for (i = 0; i < config->count; i++) {
        int repeat = 0;

        if (config->entries[i].kind != CONFIG_ENTRY_VALUE ||
            find_info(config->entries[i].key) != NULL) {
            continue;
        }
        for (j = 0; j < i; j++) {
            if (config->entries[j].kind == CONFIG_ENTRY_VALUE &&
                strcmp(config->entries[j].key, config->entries[i].key) == 0) {
                repeat = 1;
            }
        }
        if (repeat != 0) {
            continue;
        }
        if (seen == index) {
            return config->entries[i].key;
        }
        seen++;
    }

    return NULL;
}


int
config_window_size(const struct config *config, int default_columns,
                   int default_rows, int ignore_saved, int *columns,
                   int *rows)
{
    long saved_columns = config_int(config, "window::columns", -1);
    long saved_rows = config_int(config, "window::rows", -1);

    *columns = default_columns;
    *rows = default_rows;
    if (ignore_saved != 0 || saved_columns < 0 || saved_rows < 0) {
        return 0;
    }
    /* The configuration only gives numbers inside the range of a size. */
    *columns = conv_int(saved_columns);
    *rows = conv_int(saved_rows);

    return 1;
}


int
config_set_window_size(struct config *config, int columns, int rows)
{
    char text[32];

    snprintf(text, sizeof text, "%d", columns);
    if (config_set(config, "window::columns", text) != CONFIG_SET_OK) {
        return 1;
    }
    snprintf(text, sizeof text, "%d", rows);

    return config_set(config, "window::rows", text) != CONFIG_SET_OK;
}
