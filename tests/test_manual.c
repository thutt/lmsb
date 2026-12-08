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
 * Test of the reference manual of the program (docs/PROGRAM-REFERENCE.txt)
 * against the program.  It checks that:
 *
 * 1. The file has the copyright line first, lines of at most 80 columns,
 *    ASCII only, no tab, and the ten parts in order.
 * 2. Every key of the default key table, as the engine holds it after the
 *    start-up macros ran, has an entry in part 4 with a description and with
 *    its command in square brackets; every key of the style file common.keys
 *    too; and every entry of part 4 names a key of one of the two tables with
 *    the command of that table.
 * 3. Every option which the usage text of src/args.c shows is in part 2.
 * 4. Every key of the configuration file which src/config.c knows is in
 *    part 6, and every key which part 6 lists is known to the program.
 * 5. Every environment variable which a source file reads with getenv is in
 *    part 2.
 * 6. Every color role, color scheme, language file and macro module is
 *    named, and the number of languages is right.
 * 7. Part 10, the list of what is not there yet, is the list of the items
 *    of the core editor and the modules which worklist.txt says are open or
 *    active, and the other parts do not claim a feature which an open item
 *    says is missing.
 * 8. Every file of docs/ which the manual points to exists.
 *
 * With no arguments the files of the source tree are used.  For the check of
 * the test itself the arguments name other files: the manual, the worklist
 * and the directory of the macros (the sources are in ../src of it).
 * Nothing here depends on the clock.  Files are made in a directory which
 * mkdtemp makes inside TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "args.h"
#include "check.h"
#include "colors.h"
#include "config.h"
#include "editor.h"
#include "test_tmp.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define NAMES_MAX 128
#define NAME_SIZE 96
#define PARTS 10
#define ENTRY_INDENT 20
#define ENTRY_SIZE 4096

struct document {
    char *data;
    char **line;
    size_t count;
};

struct names {
    char name[NAMES_MAX][NAME_SIZE];
    size_t count;
};

static struct editor editor;
static char macros_dir[PATH_MAX];
static char source_dir[PATH_MAX * 2];
static char docs_dir[PATH_MAX * 2];
static struct document manual;
static struct document worklist;
static size_t part_first[PARTS + 2];
static size_t part_end[PARTS + 2];


static int
is_digit(char c)
{
    return c >= '0' && c <= '9';
}


static int
is_upper(char c)
{
    return c >= 'A' && c <= 'Z';
}


static int
is_name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        is_digit(c) || c == '_' || c == '.' || c == '-';
}


/* Copy length bytes of a text into a buffer and end them with a NUL. */
static void
copy_part(char *to, size_t size, const char *from, size_t length)
{
    if (size == 0) {
        return;
    }
    if (length > size - 1) {
        length = size - 1;
    }
    memcpy(to, from, length);
    to[length] = '\0';
}


/* The letter in the small form, as an int, so that no cast is needed. */
static int
fold(char c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}


/* Whether the text has the phrase, with the case of letters ignored. */
static int
contains_ignoring_case(const char *text, const char *phrase)
{
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        size_t k = 0;

        while (phrase[k] != '\0' && text[i + k] != '\0' &&
               fold(text[i + k]) == fold(phrase[k])) {
            k++;
        }
        if (phrase[k] == '\0') {
            return 1;
        }
    }

    return 0;
}


static int
starts_with(const char *text, const char *prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}


static size_t
count_spaces(const char *text)
{
    size_t n = 0;

    while (text[n] == ' ') {
        n++;
    }

    return n;
}


/* Read a file and cut it into lines; returns nonzero if it cannot be read. */
static int
document_read(const char *path, struct document *document)
{
    FILE *stream = fopen(path, "rb");
    size_t size = 0;
    size_t capacity = 65536;
    size_t at;
    size_t lines;

    document->data = NULL;
    document->line = NULL;
    document->count = 0;
    if (stream == NULL) {
        printf("FAILED: cannot read %s\n", path);
        failures++;

        return 1;
    }
    document->data = malloc(capacity + 1);
    while (document->data != NULL) {
        size_t got = fread(document->data + size, 1, capacity - size, stream);

        size += got;
        if (got == 0) {
            break;
        }
        if (size == capacity) {
            char *bigger;

            capacity *= 2;
            bigger = realloc(document->data, capacity + 1);
            if (bigger == NULL) {
                free(document->data);
                document->data = NULL;
            } else {
                document->data = bigger;
            }
        }
    }
    fclose(stream);
    if (document->data == NULL) {
        return 1;
    }
    document->data[size] = '\0';
    lines = 1;
    for (at = 0; at < size; at++) {
        if (document->data[at] == '\n') {
            lines++;
        }
    }
    document->line = malloc(lines * sizeof *document->line);
    if (document->line == NULL) {
        return 1;
    }
    document->line[0] = document->data;
    document->count = 1;
    for (at = 0; at < size; at++) {
        if (document->data[at] == '\n') {
            document->data[at] = '\0';
            document->line[document->count] = document->data + at + 1;
            document->count++;
        }
    }

    return 0;
}


static void
document_free(struct document *document)
{
    free(document->data);
    free(document->line);
    document->data = NULL;
    document->line = NULL;
    document->count = 0;
}


static int
names_add(struct names *names, const char *name)
{
    size_t i;

    for (i = 0; i < names->count; i++) {
        if (strcmp(names->name[i], name) == 0) {
            return 0;
        }
    }
    if (names->count == NAMES_MAX) {
        return 0;
    }
    snprintf(names->name[names->count], NAME_SIZE, "%s", name);
    names->count++;

    return 1;
}


static int
names_has(const struct names *names, const char *name)
{
    size_t i;

    for (i = 0; i < names->count; i++) {
        if (strcmp(names->name[i], name) == 0) {
            return 1;
        }
    }

    return 0;
}


/* The heading of a part: "N  Title" with a row of dashes under it. */
static int
heading_number(const struct document *document, size_t index)
{
    const char *text = document->line[index];
    int number = 0;
    size_t i = 0;

    if (index + 1 >= document->count ||
        starts_with(document->line[index + 1], "---") == 0) {
        return 0;
    }
    while (is_digit(text[i])) {
        number = number * 10 + (text[i] - '0');
        i++;
    }
    if (i == 0 || text[i] != ' ') {
        return 0;
    }
    i += count_spaces(text + i);

    return is_upper(text[i]) ? number : 0;
}


static void
find_parts(void)
{
    size_t i;
    int expected = 1;

    for (i = 0; i < manual.count; i++) {
        int number = heading_number(&manual, i);

        if (number != 0) {
            CHECK(number == expected);
            if (number == expected && number <= PARTS) {
                part_first[number] = i + 2;
                if (number > 1) {
                    part_end[number - 1] = i;
                }
                expected++;
            }
        }
    }
    CHECK(expected == PARTS + 1);
    part_end[PARTS] = manual.count;
}


/* Whether a line of a part starts with the prefix. */
static int
part_has_line(int part, const char *prefix)
{
    size_t i;

    for (i = part_first[part]; i < part_end[part]; i++) {
        if (starts_with(manual.line[i], prefix) != 0) {
            return 1;
        }
    }

    return 0;
}


static void
test_form(void)
{
    size_t i;

    CHECK(manual.count > 100);
    CHECK(starts_with(manual.line[0],
                      "Copyright (c) 2026 Logic Magicians Software") != 0);
    CHECK(strlen(manual.line[0]) == 43);
    for (i = 0; i < manual.count; i++) {
        const char *text = manual.line[i];
        size_t n;

        if (strlen(text) > 80) {
            printf("  line %zu is longer than 80 columns\n", i + 1);
        }
        CHECK(strlen(text) <= 80);
        for (n = 0; text[n] != '\0'; n++) {
            if (text[n] < ' ' || text[n] > '~') {
                printf("  line %zu has a character which is not ASCII text\n",
                       i + 1);
                CHECK(0);
                break;
            }
        }
        CHECK(strstr(text, "```") == NULL);
    }
    find_parts();
}


/* The entry of a key in part 4: its line and the lines which go on. */
static int
entry_find(const char *key, size_t start, char *entry, size_t size,
           size_t *next)
{
    size_t i;
    size_t length = strlen(key);

    for (i = start; i < part_end[4]; i++) {
        const char *text = manual.line[i];

        if (i >= part_first[4] && starts_with(text, "  ") != 0 &&
            strncmp(text + 2, key, length) == 0 && text[2 + length] == ' ') {
            size_t used;
            size_t j;

            snprintf(entry, size, "%s", text);
            used = strlen(entry);
            for (j = i + 1; j < part_end[4] &&
                     count_spaces(manual.line[j]) >= ENTRY_INDENT &&
                     manual.line[j][ENTRY_INDENT] != '\0'; j++) {
                snprintf(entry + used, size - used, "\n%s", manual.line[j]);
                used = strlen(entry);
            }
            *next = i + 1;

            return 1;
        }
    }

    return 0;
}


/* Whether the first line of an entry has a description: after the key and
 * the blanks at least two words. */
static int
entry_described(const char *entry, const char *key)
{
    const char *text = entry + 2 + strlen(key);
    size_t used;
    size_t words = 0;
    size_t i;
    size_t length;

    text += count_spaces(text);
    length = strcspn(text, "\n");
    used = 0;
    for (i = 0; i < length; i++) {
        if (text[i] == ' ') {
            used = 0;
        } else {
            if (used == 0) {
                words++;
            }
            used++;
        }
    }

    return words >= 2;
}


/* Whether some entry of the key has the command in square brackets. */
static int
key_documented(const char *key, const char *command)
{
    char entry[ENTRY_SIZE];
    char wanted[KT_COMMAND + 4];
    size_t next = part_first[4];
    int found = 0;

    snprintf(wanted, sizeof wanted, "[%s]", command);
    while (entry_find(key, next, entry, sizeof entry, &next) != 0) {
        if (strstr(entry, wanted) != NULL && entry_described(entry, key) != 0) {
            found = 1;
        }
    }

    return found;
}


struct pair {
    char key[KT_SEQ];
    char command[KT_COMMAND];
};

static struct pair common_keys[64];
static size_t common_count;


static void
read_common_keys(void)
{
    char path[PATH_MAX * 4];
    struct document common;
    size_t i;

    snprintf(path, sizeof path, "%s/keytables/common.keys", macros_dir);
    if (document_read(path, &common) != 0) {
        return;
    }
    for (i = 0; i < common.count && common_count < 64; i++) {
        const char *text = common.line[i];
        const char *blank;

        if (text[0] != '<') {
            continue;
        }
        blank = strchr(text, ' ');
        CHECK(blank != NULL);
        if (blank == NULL) {
            continue;
        }
        copy_part(common_keys[common_count].key, KT_SEQ, text,
                  strcspn(text, " "));
        blank += count_spaces(blank);
        snprintf(common_keys[common_count].command, KT_COMMAND, "%s", blank);
        common_count++;
    }
    document_free(&common);
}


static void
start_editor(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char user_path[PATH_MAX * 4];

    CHECK(tmp_make_root("manual") == 0);
    tmp_path(user_path, sizeof user_path, "", "keys.txt");
    CHECK(editor_init(&editor, 80, 10) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    snprintf(dirs[0], PATH_MAX, "%s", macros_dir);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
}


static void
test_keys(void)
{
    size_t count = keytable_count(&editor.keys.table, KT_GLOBAL);
    size_t i;
    size_t entries = 0;

    CHECK(count > 100);
    for (i = 0; i < count; i++) {
        const struct kt_binding *binding =
            keytable_at(&editor.keys.table, KT_GLOBAL, i);

        if (key_documented(binding->seq, binding->command) == 0) {
            printf("  the key %s [%s] has no entry with a description in "
                   "part 4\n", binding->seq, binding->command);
        }
        CHECK(key_documented(binding->seq, binding->command) != 0);
    }
    for (i = 0; i < common_count; i++) {
        if (key_documented(common_keys[i].key, common_keys[i].command) == 0) {
            printf("  the key %s [%s] of common.keys has no entry\n",
                   common_keys[i].key, common_keys[i].command);
        }
        CHECK(key_documented(common_keys[i].key,
                             common_keys[i].command) != 0);
    }
    CHECK(common_count >= 8);

    /* Every entry of part 4 is a key of one of the tables, with its command
     * written in brackets in the entry. */
    for (i = part_first[4]; i < part_end[4]; i++) {
        const char *text = manual.line[i];
        const char *blank;
        char key[KT_SEQ];
        char entry[ENTRY_SIZE];
        size_t next;
        const struct kt_binding *binding;
        char wanted[KT_COMMAND + 4];
        int good = 0;
        size_t k;

        if (starts_with(text, "  <") == 0) {
            continue;
        }
        entries++;
        blank = strchr(text + 2, ' ');
        CHECK(blank != NULL);
        if (blank == NULL) {
            continue;
        }
        copy_part(key, sizeof key, text + 2, strcspn(text + 2, " "));
        CHECK(entry_find(key, i, entry, sizeof entry, &next) != 0);
        binding = keytable_find(&editor.keys.table, KT_GLOBAL, key);
        if (binding != NULL) {
            snprintf(wanted, sizeof wanted, "[%s]", binding->command);
            if (strstr(entry, wanted) != NULL) {
                good = 1;
            }
        }
        for (k = 0; k < common_count; k++) {
            if (strcmp(common_keys[k].key, key) == 0) {
                snprintf(wanted, sizeof wanted, "[%s]",
                         common_keys[k].command);
                if (strstr(entry, wanted) != NULL) {
                    good = 1;
                }
            }
        }
        if (good == 0) {
            printf("  the entry %s of part 4 is not a key of a table with "
                   "that command\n", key);
        }
        CHECK(good != 0);
    }
    CHECK(entries >= count);
}


/* The words of an option line of the usage text which are options. */
static void
usage_options(struct names *options)
{
    const char *text = args_help_text();

    while (*text != '\0') {
        size_t length = strcspn(text, "\n");

        if (length > 3 && text[0] == ' ' && text[1] == ' ' && text[2] == '-') {
            char line[256];
            char *at;
            char *gap;

            copy_part(line, sizeof line, text + 2, length - 2);
            gap = strstr(line, "  ");
            if (gap != NULL) {
                *gap = '\0';
            }
            at = line;
            while (*at != '\0') {
                char option[NAME_SIZE];
                size_t n = strcspn(at, ", ");

                copy_part(option, sizeof option, at, n);
                option[strcspn(option, "[=")] = '\0';
                if (option[0] == '-') {
                    names_add(options, option);
                }
                at += n;
                while (*at == ',' || *at == ' ') {
                    at++;
                }
            }
        }
        text += length;
        if (*text == '\n') {
            text++;
        }
    }
}


/* Whether a line of part 2 which starts with two blanks and a dash has the
 * option between delimiters. */
static int
option_documented(const char *option)
{
    size_t i;
    size_t length = strlen(option);

    for (i = part_first[2]; i < part_end[2]; i++) {
        const char *text = manual.line[i];
        const char *at;

        if (starts_with(text, "  -") == 0) {
            continue;
        }
        at = text;
        while ((at = strstr(at, option)) != NULL) {
            char before = at == text ? ' ' : at[-1];
            char after = at[length];

            if ((before == ' ' || before == ',') &&
                (after == ' ' || after == ',' || after == '[' ||
                 after == '=' || after == '\0')) {
                return 1;
            }
            at++;
        }
    }

    return 0;
}


static void
test_options(void)
{
    struct names options;
    size_t i;

    options.count = 0;
    usage_options(&options);
    CHECK(options.count >= 5);
    CHECK(names_has(&options, "-h") != 0);
    CHECK(names_has(&options, "--help") != 0);
    CHECK(names_has(&options, "--default-size") != 0);
    CHECK(names_has(&options, "--ide") != 0);
    CHECK(names_has(&options, "--") != 0);
    for (i = 0; i < options.count; i++) {
        if (option_documented(options.name[i]) == 0) {
            printf("  the option %s is not described in part 2\n",
                   options.name[i]);
        }
        CHECK(option_documented(options.name[i]) != 0);
    }
}


/* The keys which src/config.c lists in its table of known keys. */
static void
config_table(struct names *keys)
{
    char path[PATH_MAX * 4];
    struct document source;
    size_t i;
    int inside = 0;

    snprintf(path, sizeof path, "%s/config.c", source_dir);
    if (document_read(path, &source) != 0) {
        return;
    }
    for (i = 0; i < source.count; i++) {
        const char *text = source.line[i];
        const char *quote;

        if (strstr(text, "known_keys[] = {") != NULL) {
            inside = 1;
        } else if (inside != 0 && starts_with(text, "};") != 0) {
            inside = 0;
        } else if (inside != 0 && (quote = strstr(text, "{ \"")) != NULL) {
            char key[NAME_SIZE];
            size_t n = strcspn(quote + 3, "\"");

            copy_part(key, sizeof key, quote + 3, n);
            names_add(keys, key);
        }
    }
    document_free(&source);
}


/* Whether part 6 has an entry line for the key. */
static int
config_documented(const char *key)
{
    size_t i;
    size_t length = strlen(key);

    for (i = part_first[6]; i < part_end[6]; i++) {
        const char *text = manual.line[i];

        if (starts_with(text, "  ") != 0 &&
            strncmp(text + 2, key, length) == 0 && text[2 + length] == ' ' &&
            count_spaces(text + 2 + length) >= 2) {
            return 1;
        }
    }

    return 0;
}


static int
is_type_word(const char *word, size_t length)
{
    static const char *const types[] = {
        "text", "number", "whole", "boolean", "name", "numbers"
    };
    size_t i;

    for (i = 0; i < sizeof types / sizeof types[0]; i++) {
        if (strlen(types[i]) == length &&
            strncmp(types[i], word, length) == 0) {
            return 1;
        }
    }

    return 0;
}


static void
test_config_keys(void)
{
    struct names keys;
    size_t i;
    size_t listed = 0;

    keys.count = 0;
    config_table(&keys);
    CHECK(keys.count >= 14);
    for (i = 0; i < keys.count; i++) {
        CHECK(config_key_known(keys.name[i]) != 0);
        if (config_documented(keys.name[i]) == 0) {
            printf("  the configuration key %s is not in part 6\n",
                   keys.name[i]);
        }
        CHECK(config_documented(keys.name[i]) != 0);
    }
    CHECK(config_key_known("tabs::c") != 0);
    CHECK(config_documented("tabs::EXTENSION") != 0);
    CHECK(config_key_known("no.such.key") == 0);

    /* Every entry of the table of part 6 (a key, then its type) is known. */
    for (i = part_first[6]; i < part_end[6]; i++) {
        const char *text = manual.line[i];
        size_t key_length;
        const char *word;
        char key[NAME_SIZE];

        if (starts_with(text, "  ") == 0 || text[2] == ' ' || text[2] == '\0') {
            continue;
        }
        key_length = strcspn(text + 2, " ");
        word = text + 2 + key_length;
        word += count_spaces(word);
        if (is_type_word(word, strcspn(word, " ")) == 0 ||
            count_spaces(text + 2 + key_length) < 2) {
            continue;
        }
        listed++;
        copy_part(key, sizeof key, text + 2, key_length);
        if (strcmp(key, "tabs::EXTENSION") == 0) {
            snprintf(key, sizeof key, "tabs::c");
        }
        if (config_key_known(key) == 0) {
            printf("  part 6 lists %s, which the program does not know\n",
                   key);
        }
        CHECK(config_key_known(key) != 0);
    }
    CHECK(listed == keys.count + 1);
}


/* The names which source files read with getenv. */
static void
environment_names(struct names *variables)
{
    DIR *dir = opendir(source_dir);
    struct dirent *entry;

    if (dir == NULL) {
        printf("FAILED: cannot open %s\n", source_dir);
        failures++;

        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        size_t length = strlen(entry->d_name);
        char path[PATH_MAX * 4];
        struct document source;
        size_t i;

        if (length < 3 || strcmp(entry->d_name + length - 2, ".c") != 0) {
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", source_dir, entry->d_name);
        if (document_read(path, &source) != 0) {
            continue;
        }
        for (i = 0; i < source.count; i++) {
            const char *at = source.line[i];

            while ((at = strstr(at, "getenv(\"")) != NULL) {
                char name[NAME_SIZE];
                size_t n = strcspn(at + 8, "\"");

                copy_part(name, sizeof name, at + 8, n);
                names_add(variables, name);
                at += 8;
            }
        }
        document_free(&source);
    }
    closedir(dir);
}


static void
test_environment(void)
{
    struct names variables;
    size_t i;

    variables.count = 0;
    environment_names(&variables);
    CHECK(variables.count >= 10);
    CHECK(names_has(&variables, "LMSB_CONFIG") != 0);
    CHECK(names_has(&variables, "LMSB_MACRO_PATH") != 0);
    for (i = 0; i < variables.count; i++) {
        char prefix[NAME_SIZE + 4];

        snprintf(prefix, sizeof prefix, "  %s ", variables.name[i]);
        if (part_has_line(2, prefix) == 0) {
            printf("  the variable %s is not described in part 2\n",
                   variables.name[i]);
        }
        CHECK(part_has_line(2, prefix) != 0);
    }
}


/* The base names of the files of a directory which end in the suffix. */
static void
directory_names(const char *directory, const char *suffix,
                struct names *names)
{
    DIR *dir = opendir(directory);
    struct dirent *entry;
    size_t suffix_length = strlen(suffix);

    CHECK(dir != NULL);
    if (dir == NULL) {
        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        size_t length = strlen(entry->d_name);

        if (length > suffix_length &&
            strcmp(entry->d_name + length - suffix_length, suffix) == 0) {
            char base[NAME_SIZE];

            copy_part(base, sizeof base, entry->d_name,
                      length - suffix_length);
            names_add(names, base);
        }
    }
    closedir(dir);
}


/* The text of a part as one string, lines joined by a blank. */
static char *
part_text(int part)
{
    size_t size = 1;
    size_t i;
    char *text;
    size_t used = 0;

    for (i = part_first[part]; i < part_end[part]; i++) {
        size += strlen(manual.line[i]) + 1;
    }
    text = malloc(size);
    if (text == NULL) {
        return NULL;
    }
    for (i = part_first[part]; i < part_end[part]; i++) {
        snprintf(text + used, size - used, "%s ", manual.line[i]);
        used = strlen(text);
    }

    return text;
}


/* Whether the text has the word, with no name character on either side. */
static int
has_word(const char *text, const char *word)
{
    size_t length = strlen(word);
    const char *at = text;

    while ((at = strstr(at, word)) != NULL) {
        char before = at == text ? ' ' : at[-1];
        char after = at[length];
        int ends = is_name_char(after) == 0 ||
            (after == '.' && is_name_char(at[length + 1]) == 0);

        if (is_name_char(before) == 0 && ends != 0) {
            return 1;
        }
        at++;
    }

    return 0;
}


static void
test_names(void)
{
    char path[PATH_MAX * 4];
    struct names roles;
    struct names schemes;
    struct names languages;
    struct names modules;
    struct names listed;
    char *colors_text = part_text(6);
    char *macro_text = part_text(7);
    const char *at;
    size_t i;
    enum color_role role;
    size_t counted = 0;

    CHECK(colors_text != NULL);
    CHECK(macro_text != NULL);
    if (colors_text == NULL || macro_text == NULL) {
        free(colors_text);
        free(macro_text);

        return;
    }
    roles.count = 0;
    for (role = 0; role < ROLE_COUNT; role++) {
        const char *name = colors_role_name(role);

        names_add(&roles, name);
        if (has_word(colors_text, name) == 0) {
            printf("  the color role %s is not in part 6\n", name);
        }
        CHECK(has_word(colors_text, name) != 0);
    }
    CHECK(roles.count == ROLE_COUNT);

    schemes.count = 0;
    snprintf(path, sizeof path, "%s/schemes", macros_dir);
    directory_names(path, ".scheme", &schemes);
    CHECK(schemes.count >= 2);
    for (i = 0; i < schemes.count; i++) {
        if (has_word(colors_text, schemes.name[i]) == 0) {
            printf("  the scheme %s is not in part 6\n", schemes.name[i]);
        }
        CHECK(has_word(colors_text, schemes.name[i]) != 0);
    }

    languages.count = 0;
    snprintf(path, sizeof path, "%s/lang", macros_dir);
    directory_names(path, ".lang", &languages);
    CHECK(languages.count >= 17);
    for (i = 0; i < languages.count; i++) {
        if (has_word(colors_text, languages.name[i]) == 0) {
            printf("  the language %s is not in part 6\n", languages.name[i]);
        }
        CHECK(has_word(colors_text, languages.name[i]) != 0);
    }
    for (i = part_first[1]; i < part_end[1]; i++) {
        const char *text = strstr(manual.line[i], " languages");
        const char *start = text;

        if (text == NULL) {
            continue;
        }
        while (start > manual.line[i] && is_digit(start[-1]) != 0) {
            start--;
        }
        if (start < text) {
            counted++;
            CHECK(strtoul(start, NULL, 10) == languages.count);
        }
    }
    CHECK(counted == 1);

    /* The modules which ship with lmsb: every macro file is listed, except the
     * start-up file and the files which only held keys, and every name
     * listed is a file. */
    modules.count = 0;
    directory_names(macros_dir, ".cb", &modules);
    CHECK(modules.count >= 25);
    listed.count = 0;
    at = strstr(macro_text, "ship with lmsb are:");
    CHECK(at != NULL);
    if (at != NULL) {
        char list[2048];
        char *word;

        copy_part(list, sizeof list, at + 19, strcspn(at + 19, "."));
        for (word = strtok(list, " ,\n"); word != NULL;
             word = strtok(NULL, " ,\n")) {
            if (strcmp(word, "and") != 0) {
                names_add(&listed, word);
            }
        }
    }
    for (i = 0; i < modules.count; i++) {
        const char *name = modules.name[i];
        size_t length = strlen(name);
        int keys_only = length > 5 &&
            strcmp(name + length - 5, "_keys") == 0;

        if (strcmp(name, "lmsb") == 0 || keys_only != 0) {
            continue;
        }
        if (names_has(&listed, name) == 0) {
            printf("  the module %s is not listed in part 7\n", name);
        }
        CHECK(names_has(&listed, name) != 0);
    }
    for (i = 0; i < listed.count; i++) {
        if (names_has(&modules, listed.name[i]) == 0) {
            printf("  part 7 lists the module %s which is not a file\n",
                   listed.name[i]);
        }
        CHECK(names_has(&modules, listed.name[i]) != 0);
    }
    free(colors_text);
    free(macro_text);
}


struct item {
    char id[8];
    char status[16];
};

static struct item items[256];
static size_t item_count;


/* The items C01 to C99 and M01 to M99 of the worklist with their states. */
static void
read_items(void)
{
    size_t i;

    for (i = 0; i < worklist.count && item_count < 256; i++) {
        const char *text = worklist.line[i];
        size_t n;

        if ((text[0] != 'C' && text[0] != 'M') || is_digit(text[1]) == 0 ||
            is_digit(text[2]) == 0 || text[3] != ' ') {
            continue;
        }
        copy_part(items[item_count].id, sizeof items[0].id, text, 3);
        text += 3;
        text += count_spaces(text);
        n = strcspn(text, " ");
        copy_part(items[item_count].status, sizeof items[0].status, text, n);
        item_count++;
    }
}


static const struct item *
item_find(const char *id)
{
    size_t i;

    for (i = 0; i < item_count; i++) {
        if (strcmp(items[i].id, id) == 0) {
            return &items[i];
        }
    }

    return NULL;
}


static int
item_is_open(const struct item *item)
{
    return strcmp(item->status, "open") == 0 ||
        strcmp(item->status, "active") == 0;
}


/* Phrases which the parts 1 to 9 must not use while the item is open: they
 * would describe as present what the worklist says is missing. */
static const struct {
    const char *id;
    const char *phrase;
} claims[] = {
    { "C16", "help system" },
    { "C21", "key bindings buffer" },
    { "C12", "double click" },
    { "C29", "interrupt a build" },
    { "M13", "text formatting" },
    { "M27", "routine list" }
};


static void
test_open_items(void)
{
    size_t i;
    struct names manual_ids;
    size_t listed_count = 0;

    read_items();
    CHECK(item_count >= 50);
    manual_ids.count = 0;
    for (i = part_first[10]; i < part_end[10]; i++) {
        const char *text = manual.line[i];
        char id[8];

        if (starts_with(text, "  ") == 0 ||
            (text[2] != 'C' && text[2] != 'M') || is_digit(text[3]) == 0 ||
            is_digit(text[4]) == 0 || text[5] != ' ') {
            continue;
        }
        listed_count++;
        copy_part(id, sizeof id, text + 2, 3);
        CHECK(names_add(&manual_ids, id) != 0);
        if (item_find(id) == NULL) {
            printf("  part 10 lists %s which is not in the worklist\n", id);
        }
        CHECK(item_find(id) != NULL);
        if (item_find(id) != NULL && item_is_open(item_find(id)) == 0) {
            printf("  part 10 lists %s but the worklist says it is %s\n", id,
                   item_find(id)->status);
        }
        CHECK(item_find(id) == NULL || item_is_open(item_find(id)) != 0);
    }
    CHECK(listed_count >= 5);
    for (i = 0; i < item_count; i++) {
        if (item_is_open(&items[i]) != 0 &&
            names_has(&manual_ids, items[i].id) == 0) {
            printf("  the item %s is %s in the worklist and not in part 10\n",
                   items[i].id, items[i].status);
        }
        CHECK(item_is_open(&items[i]) == 0 ||
              names_has(&manual_ids, items[i].id) != 0);
    }

    for (i = 0; i < sizeof claims / sizeof claims[0]; i++) {
        const struct item *item = item_find(claims[i].id);
        int part;

        CHECK(item != NULL);
        if (item == NULL || item_is_open(item) == 0) {
            continue;
        }
        for (part = 1; part < PARTS; part++) {
            size_t k;

            for (k = part_first[part]; k < part_end[part]; k++) {
                int said = contains_ignoring_case(manual.line[k],
                                                  claims[i].phrase);

                if (said != 0) {
                    printf("  part %d says \"%s\" but %s is %s\n", part,
                           claims[i].phrase, claims[i].id, item->status);
                }
                CHECK(said == 0);
            }
        }
    }
}


/* Every file of docs/ which the manual names exists. */
static void
test_pointers(void)
{
    size_t i;
    size_t found = 0;

    for (i = 0; i < manual.count; i++) {
        const char *at = manual.line[i];

        while ((at = strstr(at, "docs/")) != NULL) {
            char name[NAME_SIZE];
            size_t n = 0;
            char path[PATH_MAX * 4];

            at += 5;
            while (is_name_char(at[n]) != 0 && n < NAME_SIZE - 1) {
                n++;
            }
            copy_part(name, sizeof name, at, n);
            if (n > 0 && strchr(name, '.') != NULL) {
                size_t length = strlen(name);

                while (length > 0 && name[length - 1] == '.') {
                    name[length - 1] = '\0';
                    length--;
                }
                snprintf(path, sizeof path, "%s/%s", docs_dir, name);
                found++;
                if (access(path, R_OK) != 0) {
                    printf("  the manual names docs/%s which is not there\n",
                           name);
                }
                CHECK(access(path, R_OK) == 0);
            }
        }
    }
    CHECK(found >= 8);
}


int
main(int argc, char **argv)
{
    char manual_path[PATH_MAX * 4];
    char worklist_path[PATH_MAX * 4];

    snprintf(macros_dir, sizeof macros_dir, "%s",
             argc > 3 ? argv[3] : LMSB_MACROS_SOURCE);
    snprintf(source_dir, sizeof source_dir, "%s/../src", macros_dir);
    snprintf(docs_dir, sizeof docs_dir, "%s/../docs", macros_dir);
    snprintf(manual_path, sizeof manual_path, "%s/PROGRAM-REFERENCE.txt",
             docs_dir);
    snprintf(worklist_path, sizeof worklist_path, "%s/../worklist.txt",
             macros_dir);
    if (argc > 1) {
        snprintf(manual_path, sizeof manual_path, "%s", argv[1]);
    }
    if (argc > 2) {
        snprintf(worklist_path, sizeof worklist_path, "%s", argv[2]);
    }
    if (document_read(manual_path, &manual) != 0 ||
        document_read(worklist_path, &worklist) != 0) {
        return 1;
    }

    start_editor();
    read_common_keys();
    test_form();
    test_keys();
    test_options();
    test_config_keys();
    test_environment();
    test_names();
    test_open_items();
    test_pointers();
    editor_free(&editor);
    tmp_remove_tree(root);
    document_free(&manual);
    document_free(&worklist);
    if (failures != 0) {
        printf("test_manual: %d checks failed\n", failures);

        return 1;
    }
    printf("test_manual: all checks passed\n");

    return 0;
}
