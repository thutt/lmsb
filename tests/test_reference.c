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
 * Test of the language reference (docs/MACRO-REFERENCE.txt).  Every example
 * of the reference is a pair of files in tests/reference: NAME.cb, a module,
 * and NAME.expect, what the test checks.  The test does four things.
 *
 * 1. It runs each example through the engine, and compares the result, the
 *    error message, the messages, the variables or the text of the buffer
 *    with the file NAME.expect (the format is described in the reference,
 *    part 11, and in the function run_example below).
 * 2. It checks that the reference quotes every file exactly, and that every
 *    quotation in the reference is a file, so that the text and the files
 *    cannot drift apart.
 * 3. It lists the primitives which the editor registers (macro_primitive_at)
 *    and fails when one has no entry in part 9 of the reference or no line in
 *    the index, when an entry has another number or kind of arguments than
 *    the engine, and when an entry names a primitive which does not exist.
 * 4. It checks that the files are as the owner requires: a copyright line
 *    first, lines of at most 80 columns, ASCII only.
 *
 * The files of an example start with a notice (lines of comments, up to the
 * first empty line), which the reference does not quote; the engine gets the
 * text after it, so the lines and columns of errors are those of the text
 * which the reference shows.
 *
 * A name written @TMP@ in a line of an .expect file is the directory which
 * this test made inside TMPDIR.  No example depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "editor.h"
#include "macro.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "test_tmp.h"
#include "unused.h"

#include <dirent.h>
#include <inttypes.h>
#include <stdint.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define MAX_NAMES 1024
#define MAX_TEXT 65536
#define NAME_SIZE 96
#define LINE_SIZE 4096
#define QUOTE_INDENT 6

static char config_file[PATH_MAX * 2];
static int failures = 0;
static int checks = 0;

#define CHECK(condition)                                                  \
    do {                                                                  \
        checks++;                                                         \
        if (!(condition)) {                                               \
            printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            failures++;                                                   \
        }                                                                 \
    } while (0)

/* Where the tree is: LMSB_MACROS_SOURCE without its last part, macros. */
static char tree[PATH_MAX * 2];
static char examples[PATH_MAX * 2];
static char reference[PATH_MAX * 2];
static char reference_text[MAX_TEXT * 8];
static size_t reference_length;

/* The names of the .cb and .expect files, sorted. */
static char cb_names[MAX_NAMES][NAME_SIZE];
static size_t cb_count;
static char expect_names[MAX_NAMES][NAME_SIZE];
static size_t expect_count;

/* The line "Copyright" which every file of an example starts with. */
static const char copyright_text[] =
    "Copyright (c) 2026 Logic Magicians Software";


/* Files. */

/* The length of the line which starts at "text": the bytes before the line
 * feed, or before the end of the text. */
static size_t
line_length(const char *text)
{
    return strcspn(text, "\n");
}


/* The start of the line after the one which starts at "text" and is "length"
 * bytes long; at the end of the text, the end of the text. */
static const char *
line_after(const char *text, size_t length)
{
    return text[length] == '\0' ? text + length : text + length + 1;
}


/* Copy at most "length" bytes of a text, and as many as fit in "size" with a
 * zero byte at the end. */
static void
copy_text(char *to, size_t size, const char *from, size_t length)
{
    if (length >= size) {
        length = size - 1;
    }
    memcpy(to, from, length);
    to[length] = '\0';
}


/* Append a text at the place "at" of a buffer; returns the new end. */
static size_t
append_text(char *out, size_t size, size_t at, const char *text)
{
    size_t length = strlen(text);

    if (at + length + 1 > size) {
        length = size - at - 1;
    }
    memcpy(out + at, text, length);
    out[at + length] = '\0';

    return at + length;
}


/* Make "directory/name" followed by an extension; empty if it does not fit.
 * The path of a file is short, so there is no other way out than to say so. */
static void
make_path(char *path, size_t size, const char *directory, const char *name,
          const char *extension)
{
    size_t a = strlen(directory);
    size_t b = strlen(name);
    size_t c = strlen(extension);

    path[0] = '\0';
    if (a + b + c + 2 > size) {
        return;
    }
    memcpy(path, directory, a);
    path[a] = '/';
    memcpy(path + a + 1, name, b);
    memcpy(path + a + 1 + b, extension, c + 1);
}



/* Read a whole file into a block from malloc; NULL if there is none. */
static char *
read_file(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    char *text;
    size_t size = 0;
    size_t capacity = 4096;

    if (file == NULL) {
        return NULL;
    }
    text = malloc(capacity);
    while (text != NULL) {
        size_t got;

        if (size + 1024 + 1 > capacity) {
            char *bigger;

            capacity *= 2;
            bigger = realloc(text, capacity);
            if (bigger == NULL) {
                free(text);
                text = NULL;
                break;
            }
            text = bigger;
        }
        got = fread(text + size, 1, 1024, file);
        size += got;
        if (got < 1024) {
            break;
        }
    }
    fclose(file);
    if (text != NULL) {
        text[size] = '\0';
        *length = size;
    }

    return text;
}


static int
by_name(const void *a, const void *b)
{
    return strcmp(a, b);
}


/* List the files of the example directory which end with a suffix. */
static size_t
list_files(const char *suffix, char names[][NAME_SIZE])
{
    DIR *dir = opendir(examples);
    struct dirent *entry;
    size_t count = 0;
    size_t suffix_length = strlen(suffix);

    CHECK(dir != NULL);
    if (dir == NULL) {
        return 0;
    }
    while ((entry = readdir(dir)) != NULL) {
        size_t length = strlen(entry->d_name);

        if (length > suffix_length && length < NAME_SIZE &&
            strcmp(entry->d_name + length - suffix_length, suffix) == 0 &&
            count < MAX_NAMES) {
            memcpy(names[count], entry->d_name, length + 1);
            count++;
        }
    }
    closedir(dir);
    qsort(names, count, NAME_SIZE, by_name);

    return count;
}


/* The text of a file of an example after its notice: the notice is the lines
 * up to the first empty line, and its first line has the copyright.  Returns
 * a pointer into "text", or NULL. */
static const char *
after_notice(const char *text)
{
    const char *line = text;
    size_t first = line_length(text);
    const char *found = strstr(text, copyright_text);

    if (text[first] == '\0' || found == NULL || found >= text + first) {
        return NULL;
    }
    while (*line != '\0' && *line != '\n') {
        size_t length = line_length(line);

        if (line[length] == '\0') {
            return NULL;
        }
        line += length + 1;
    }
    if (*line == '\n') {
        line++;
    }

    return line;
}


/* The loader of the engine: a name which is a file of the examples (the
 * .cb is added when the name has no period), then the macro files of lmsb. */
static int
example_loader(void *context, const char *name, int system, char **text,
               size_t *length)
{
    char path[PATH_MAX * 2];
    char *whole;
    const char *body;
    size_t size;
    int pass;

    LMSB_UNUSED(context);
    LMSB_UNUSED(system);
    for (pass = 0; pass < 2; pass++) {
        const char *directory = pass == 0 ? examples : LMSB_MACROS_SOURCE;
        const char *extension = strchr(name, '.') == NULL ? ".cb" : "";

        make_path(path, sizeof path, directory, name, extension);
        whole = read_file(path, &size);
        if (whole == NULL) {
            continue;
        }
        body = pass == 0 ? after_notice(whole) : whole;
        if (body == NULL) {
            free(whole);

            return 1;
        }
        *length = strlen(body);
        *text = malloc(*length + 1);
        if (*text == NULL) {
            free(whole);

            return 1;
        }
        memcpy(*text, body, *length + 1);
        free(whole);

        return 0;
    }

    return 1;
}


/* The rules for every file of an example, and of the reference. */
static void
check_file_rules(const char *name, const char *text)
{
    const char *line = text;
    int number = 1;

    while (*line != '\0') {
        size_t length = line_length(line);
        size_t i;

        if (length > 80) {
            printf("  %s:%d: line longer than 80 columns\n", name, number);
            CHECK(length <= 80);
        }
        for (i = 0; i < length; i++) {
            char c = line[i];

            if (c > 126 || (c < 32 && c != '\t')) {
                printf("  %s:%d: not ASCII or a control character\n",
                       name, number);
                CHECK(c <= 126 && c >= 32);
                break;
            }
        }
        if (length > 0 && line[length - 1] == ' ') {
            printf("  %s:%d: blank at the end of a line\n", name, number);
            CHECK(line[length - 1] != ' ');
        }
        line = line_after(line, length);
        number++;
    }
}


/* Values and text of the .expect files. */

/* Replace the escapes \n, \t, \s (a blank, for one at the end of a line), \\
 * and \" in "in", and the name @TMP@ by the directory of the test. */
static void
decode(const char *in, char *out, size_t size)
{
    size_t to = 0;

    while (*in != '\0' && to + 2 < size) {
        if (in[0] == '\\' && in[1] == 'n') {
            out[to++] = '\n';
            in += 2;
        } else if (in[0] == '\\' && in[1] == 't') {
            out[to++] = '\t';
            in += 2;
        } else if (in[0] == '\\' && in[1] == 's') {
            out[to++] = ' ';
            in += 2;
        } else if (in[0] == '\\' && (in[1] == '\\' || in[1] == '"')) {
            out[to++] = in[1];
            in += 2;
        } else if (strncmp(in, "@TMP@", 5) == 0) {
            size_t root_length = strlen(root);

            if (to + root_length + 2 >= size) {
                break;
            }
            memcpy(out + to, root, root_length);
            to += root_length;
            in += 5;
        } else {
            out[to++] = *in;
            in++;
        }
    }
    out[to] = '\0';
}


/* The opposite of decode, for what a failing check prints: a line end is
 * written \n, a tab \t, a backslash and a quote with a backslash. */
static void
encode(const char *in, char *out, size_t size)
{
    size_t to = 0;

    while (*in != '\0' && to + 3 < size) {
        if (*in == '\n') {
            out[to++] = '\\';
            out[to++] = 'n';
        } else if (*in == '\t') {
            out[to++] = '\\';
            out[to++] = 't';
        } else if (*in == '\\' || *in == '"') {
            out[to++] = '\\';
            out[to++] = *in;
        } else {
            out[to++] = *in;
        }
        in++;
    }
    out[to] = '\0';
}


/* Append a string to a text, quoted; with "escape" as the .expect files write
 * it (a line end is \n), without it as it is. */
static size_t
add_quoted(char *out, size_t size, size_t at, const char *text, int escape)
{
    char shown[LINE_SIZE];

    if (escape != 0) {
        encode(text, shown, sizeof shown);
    } else {
        copy_text(shown, sizeof shown, text, strlen(text));
    }
    at = append_text(out, size, at, "\"");
    at = append_text(out, size, at, shown);

    return append_text(out, size, at, "\"");
}


/* Show a value as the .expect files write it: 12, "text", [1, "a"] or void.
 * With "escape" the text in it is encoded, to be written in a file. */
static void
show_value(const struct macro_value *value, char *out, size_t size,
           int escape)
{
    size_t at = 0;
    size_t i;
    char number[32];

    out[0] = '\0';
    if (value->type == MACRO_BOOL) {
        append_text(out, size, 0, value->i != 0 ? "true" : "false");
    } else if (value->type == MACRO_INT) {
        snprintf(number, sizeof number, "%" PRId64, value->i);
        append_text(out, size, 0, number);
    } else if (value->type == MACRO_STRING) {
        add_quoted(out, size, 0, value->s != NULL ? value->s : "", escape);
    } else if (value->type == MACRO_LIST) {
        at = append_text(out, size, at, "[");
        for (i = 0; value->list != NULL && i < value->list->count; i++) {
            const struct macro_value *item = &value->list->items[i];

            if (i > 0) {
                at = append_text(out, size, at, ", ");
            }
            if (item->type == MACRO_BOOL) {
                at = append_text(out, size, at,
                                 item->i != 0 ? "true" : "false");
            } else if (item->type == MACRO_INT) {
                snprintf(number, sizeof number, "%" PRId64, item->i);
                at = append_text(out, size, at, number);
            } else {
                at = add_quoted(out, size, at,
                                item->s != NULL ? item->s : "", escape);
            }
        }
        append_text(out, size, at, "]");
    } else {
        append_text(out, size, 0, "void");
    }
}


/* What a running example holds. */
struct run {
    struct editor editor;
    struct macro_engine *engine;
    struct session_env *session;
    struct macro_dialog dialog;
    int with_editor;
    int loaded;
    int ran;
    int rc;
    struct macro_value result;
    struct macro_error error;
    char name[NAME_SIZE];
};


static void
forget_result(struct run *run)
{
    macro_value_clear(&run->result);
    memset(&run->result, 0, sizeof run->result);
    memset(&run->error, 0, sizeof run->error);
}


static void
start_run(struct run *run, int with_editor)
{
    run->with_editor = with_editor;
    if (with_editor != 0) {
        char dirs[EDITOR_DIRS][PATH_MAX];
        char message[EDITOR_MESSAGE];
        static char user_keys[PATH_MAX * 2];

        CHECK(editor_init(&run->editor, 80, 24) == 0);
        make_path(user_keys, sizeof user_keys, root, "keys.txt", "");
        macro_keys_set_user_path(&run->editor.keys, user_keys);
        snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
        editor_set_dirs(&run->editor, dirs, 1);
        CHECK(editor_startup(&run->editor, message, sizeof message) == 0);
        run->engine = run->editor.engine;
        macro_dialog_init(&run->dialog, NULL);
        macro_dialog_install(&run->editor.macros, &run->dialog);
    } else {
        run->engine = macro_engine_new();
        CHECK(run->engine != NULL);
        CHECK(macro_lib_register(run->engine) == 0);
    }
    macro_set_loader(run->engine, example_loader, NULL);
    macro_message_clear(run->engine);
    {
        /* The example err_runaway shows the error of the limit of steps; a
         * run of the examples must reach it in a short time in every build,
         * so the limit is the one million steps which was the default. */
        struct macro_limits limits;

        macro_limits_default(&limits);
        limits.max_steps = 1000000;
        macro_set_limits(run->engine, &limits);
    }
}


/* The line "session" of an .expect file: the session environment of the
 * editor (configuration, state, colors, autosave) with its files inside the
 * directory of the test. */
static void
start_session(struct run *run)
{
    struct session_places places;
    static char config_path[PATH_MAX * 2];

    run->session = malloc(sizeof *run->session);
    CHECK(run->session != NULL);
    if (run->session == NULL) {
        return;
    }
    session_env_init(run->session);
    make_path(config_path, sizeof config_path, root, "config", "");
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.directory = root;
    session_env_load_config(run->session, &places);
    session_env_start(run->session, &places, run->editor.dirs,
                      run->editor.dir_count);
    macro_config_attach(run->session);
}


static void
stop_run(struct run *run)
{
    forget_result(run);
    if (run->session != NULL) {
        macro_config_attach(NULL);
        session_env_free(run->session);
        free(run->session);
        run->session = NULL;
    }
    if (run->with_editor != 0) {
        macro_dialog_free(&run->dialog);
        editor_free(&run->editor);
    } else {
        macro_engine_free(run->engine);
    }
}


/* The text of the buffer, as a string. */
static char *
buffer_text(struct run *run)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(run->editor.buffer, &length);
    char *text;

    if (bytes == NULL) {
        return NULL;
    }
    text = malloc(length + 1);
    if (text != NULL) {
        memcpy(text, bytes, length);
        text[length] = '\0';
    }
    free(bytes);

    return text;
}


/* Check one line of the .expect file; "word" is the first word and "rest"
 * the text after it. */
static void
check_line(struct run *run, const char *example, const char *word,
           const char *rest)
{
    char want[LINE_SIZE];
    char got[LINE_SIZE];

    decode(rest, want, sizeof want);
    if (strcmp(word, "editor") == 0 || strcmp(word, "buffer") == 0) {
        if (run->engine == NULL) {
            start_run(run, 1);
        }
    }
    if (run->engine == NULL) {
        start_run(run, 0);
    }
    if (strcmp(word, "editor") == 0 || strcmp(word, "session") == 0) {
        return;
    }
    if (strcmp(word, "buffer") == 0) {
        CHECK(buffer_load_bytes(run->editor.buffer, want, strlen(want)) == 0);
        view_goto(&run->editor.view, 0, 0);
    } else if (strcmp(word, "run") == 0 || strcmp(word, "key") == 0 ||
               strcmp(word, "fire") == 0) {
        forget_result(run);
        if (strcmp(word, "run") == 0) {
            run->rc = macro_execute(run->engine, want, &run->result,
                                    &run->error);
        } else if (strcmp(word, "key") == 0) {
            run->rc = macro_key_execute(run->engine, want, &run->result,
                                        &run->error);
        } else {
            run->rc = macro_fire_event(run->engine, atoi(want), &run->error);
        }
        run->ran = 1;
    } else if (strcmp(word, "unload") == 0) {
        CHECK(macro_unload(run->engine, want) == 0);
    } else if (strcmp(word, "result") == 0) {
        show_value(&run->result, got, sizeof got, 0);
        if (run->rc != 0 || strcmp(got, want) != 0) {
            char shown[LINE_SIZE];
            char error[LINE_SIZE];

            show_value(&run->result, shown, sizeof shown, 1);
            macro_error_format(&run->error, error, sizeof error);
            printf("  %s: result wanted %s, got %s (rc %d) %s\n", example,
                   want, shown, run->rc, run->rc != 0 ? error : "");
        }
        CHECK(run->rc == 0);
        CHECK(strcmp(got, want) == 0);
    } else if (strcmp(word, "error") == 0 ||
               strcmp(word, "load-error") == 0) {
        macro_error_format(&run->error, got, sizeof got);
        if (run->rc == 0 || strcmp(got, want) != 0) {
            printf("  %s: error wanted \"%s\", got \"%s\" (rc %d)\n",
                   example, want, got, run->rc);
        }
        CHECK(run->rc != 0);
        CHECK(strcmp(got, want) == 0);
    } else if (strcmp(word, "message") == 0 ||
               strcmp(word, "error-message") == 0) {
        size_t count = macro_message_count(run->engine);
        int is_error = 0;
        const char *text = count > 0 ?
            macro_message_text(run->engine, count - 1, &is_error) : "";

        if (strcmp(text, want) != 0) {
            encode(text, got, sizeof got);
            printf("  %s: message wanted \"?\", got \"%s\"\n", example, got);
        }
        CHECK(strcmp(text, want) == 0);
        CHECK((is_error != 0) == (strcmp(word, "error-message") == 0));
    } else if (strcmp(word, "variable") == 0) {
        char *space = strchr(rest, ' ');
        char variable[NAME_SIZE];
        const struct macro_value *value;

        CHECK(space != NULL);
        if (space == NULL) {
            return;
        }
        copy_text(variable, sizeof variable, rest, strcspn(rest, " "));
        decode(space + 1, want, sizeof want);
        value = macro_variable(run->engine, variable);
        CHECK(value != NULL);
        if (value != NULL) {
            show_value(value, got, sizeof got, 0);
            if (strcmp(got, want) != 0) {
                char shown[LINE_SIZE];

                show_value(value, shown, sizeof shown, 1);
                printf("  %s: variable %s wanted ?, got %s\n", example,
                       variable, shown);
            }
            CHECK(strcmp(got, want) == 0);
        }
    } else if (strcmp(word, "buffer-is") == 0) {
        char *text = buffer_text(run);

        CHECK(text != NULL);
        if (text != NULL) {
            if (strcmp(text, want) != 0) {
                encode(text, got, sizeof got);
                printf("  %s: buffer wanted \"?\", got \"%s\"\n", example,
                       got);
            }
            CHECK(strcmp(text, want) == 0);
        }
        free(text);
    } else {
        printf("  %s: unknown directive %s\n", example, word);
        CHECK(0);
    }
}


/* Load the module of an example, then do what the .expect file says. */
static void
run_example(const char *name)
{
    char path[PATH_MAX * 2];
    char base[NAME_SIZE];
    char *module_text;
    char *expect_text;
    const char *body;
    const char *expect_body;
    size_t file_size;
    struct run *run = calloc(1, sizeof *run);
    const char *line;
    int load_expected = 0;

    CHECK(run != NULL);
    if (run == NULL) {
        return;
    }
    copy_text(base, sizeof base, name, strlen(name) - 3);
    make_path(path, sizeof path, examples, name, "");
    module_text = read_file(path, &file_size);
    make_path(path, sizeof path, examples, base, ".expect");
    expect_text = read_file(path, &file_size);
    CHECK(module_text != NULL && expect_text != NULL);
    body = module_text != NULL ? after_notice(module_text) : NULL;
    expect_body = expect_text != NULL ? after_notice(expect_text) : NULL;
    CHECK(body != NULL && expect_body != NULL);
    if (body == NULL || expect_body == NULL) {
        free(module_text);
        free(expect_text);
        free(run);

        return;
    }
    copy_text(run->name, sizeof run->name, name, strlen(name));

    /* The first line which says "editor" or "buffer" starts the editor, so
     * that the module is loaded into the engine of the editor. */
    for (line = expect_body; *line != '\0';) {
        size_t length = line_length(line);

        if (strncmp(line, "editor", 6) == 0 ||
            strncmp(line, "session", 7) == 0 ||
            strncmp(line, "buffer", 6) == 0) {
            start_run(run, 1);
            if (strncmp(line, "session", 7) == 0) {
                start_session(run);
            }
            break;
        }
        if (strncmp(line, "load-error ", 11) == 0) {
            load_expected = 1;
        }
        line = line_after(line, length);
    }
    if (run->engine == NULL) {
        start_run(run, 0);
    }
    run->rc = macro_load_string(run->engine, name, body, strlen(body),
                                &run->error);
    run->loaded = run->rc == 0;
    if (load_expected == 0) {
        char text[LINE_SIZE];

        macro_error_format(&run->error, text, sizeof text);
        if (run->rc != 0) {
            printf("  %s: load failed: %s\n", name, text);
        }
        CHECK(run->rc == 0);
    }
    for (line = expect_body; *line != '\0';) {
        size_t length = line_length(line);
        char copy[LINE_SIZE];
        char *space;

        copy_text(copy, sizeof copy, line, length);
        line = line_after(line, length);

        /* A line which starts with two blanks goes on with the line before:
         * the blanks are dropped and one blank joins the two. */
        while (line[0] == ' ' && line[1] == ' ') {
            const char *more = line + 2;
            size_t more_length = line_length(more);
            size_t used = strlen(copy);

            while (more_length > 0 && *more == ' ') {
                more++;
                more_length--;
            }
            if (used + more_length + 2 < sizeof copy) {
                copy[used] = ' ';
                memcpy(copy + used + 1, more, more_length);
                copy[used + 1 + more_length] = '\0';
            }
            line = line_after(more, more_length);
        }
        if (copy[0] == '\0' || copy[0] == '#') {
            continue;
        }
        space = strchr(copy, ' ');
        if (space != NULL) {
            *space = '\0';
            check_line(run, name, copy, space + 1);
        } else {
            check_line(run, name, copy, "");
        }
    }
    stop_run(run);
    free(module_text);
    free(expect_text);
    free(run);
}


/* The quotations of the reference. */

/* The marker line of a quotation: two blanks and the file name in brackets.
 * Returns the length of the name, or 0. */
static size_t
marker_name(const char *line, size_t length, char *name)
{
    size_t n;

    if (length < 6 || line[0] != ' ' || line[1] != ' ' || line[2] != '[' ||
        line[length - 1] != ']') {
        return 0;
    }
    n = length - 4;
    if (n >= NAME_SIZE) {
        return 0;
    }
    memcpy(name, line + 3, n);
    name[n] = '\0';
    if (strchr(name, ' ') != NULL || strchr(name, '.') == NULL) {
        return 0;
    }

    return n;
}


/* The quoted text of the file "name" in the reference, with the indent taken
 * away and one line end at the end.  Returns zero and the length of the text,
 * or nonzero if the file is not quoted or the text is too long. */
static int
quoted(const char *name, char *out, size_t size, size_t *got)
{
    const char *line = reference_text;

    while (*line != '\0') {
        size_t length = line_length(line);
        char found[NAME_SIZE];

        if (marker_name(line, length, found) != 0 &&
            strcmp(found, name) == 0) {
            size_t to = 0;
            size_t blanks = 0;

            line = line_after(line, length);
            while (*line != '\0') {
                length = line_length(line);
                if (length == 0) {
                    blanks++;
                } else if (length >= QUOTE_INDENT &&
                           strncmp(line, "      ", QUOTE_INDENT) == 0) {
                    while (blanks > 0 && to + 2 < size) {
                        out[to++] = '\n';
                        blanks--;
                    }
                    blanks = 0;
                    if (to + length + 2 >= size) {
                        return 1;
                    }
                    memcpy(out + to, line + QUOTE_INDENT,
                           length - QUOTE_INDENT);
                    to += length - QUOTE_INDENT;
                    out[to++] = '\n';
                } else {
                    break;
                }
                line = line_after(line, length);
            }
            out[to] = '\0';
            *got = to;

            return 0;
        }
        line = line_after(line, length);
    }

    return 1;
}


/* The text of a file without a final empty line. */
static void
trim_end(char *text)
{
    size_t length = strlen(text);

    while (length > 1 && text[length - 1] == '\n' &&
           text[length - 2] == '\n') {
        text[length - 1] = '\0';
        length--;
    }
}


static void
check_quotation(const char *name)
{
    char path[PATH_MAX * 2];
    char *text;
    const char *body;
    char *copy;
    char *shown = malloc(MAX_TEXT);
    size_t length;
    size_t got = 0;
    int missing;

    make_path(path, sizeof path, examples, name, "");
    text = read_file(path, &length);
    CHECK(text != NULL && shown != NULL);
    if (text == NULL || shown == NULL) {
        free(text);
        free(shown);

        return;
    }
    check_file_rules(name, text);
    body = after_notice(text);
    if (body == NULL) {
        printf("  %s: no notice with the copyright line first\n", name);
    }
    CHECK(body != NULL);
    if (body != NULL) {
        copy = malloc(strlen(body) + 2);
        CHECK(copy != NULL);
        if (copy != NULL) {
            strcpy(copy, body);
            trim_end(copy);
            missing = quoted(name, shown, MAX_TEXT, &got);
            if (missing != 0) {
                printf("  %s: not quoted in the reference\n", name);
            }
            CHECK(missing == 0);
            if (missing == 0) {
                trim_end(shown);
                if (strcmp(copy, shown) != 0) {
                    printf("  %s: the reference shows other text\n", name);
                }
                CHECK(strcmp(copy, shown) == 0);
            }
            free(copy);
        }
    }
    free(text);
    free(shown);
}


/* Every marker in the reference names a file. */
static void
check_markers(void)
{
    const char *line = reference_text;

    while (*line != '\0') {
        size_t length = line_length(line);
        char name[NAME_SIZE];

        if (marker_name(line, length, name) != 0) {
            char path[PATH_MAX * 2];
            FILE *file;

            make_path(path, sizeof path, examples, name, "");
            file = fopen(path, "rb");
            if (file == NULL) {
                printf("  the reference quotes %s, which is no file\n", name);
            } else {
                fclose(file);
            }
            CHECK(file != NULL);
        }
        line = line_after(line, length);
    }
}


/* The index and the entries for the primitives. */

/* The line of an entry in part 9: two blanks, the name, a blank and an
 * opening parenthesis.  Gives the text in the parentheses. */
static int
find_entry(const char *name, char *arguments, size_t size)
{
    char key[NAME_SIZE + 8];
    const char *part = strstr(reference_text, "\n9 ");
    const char *stop = strstr(reference_text, "\n10 ");
    const char *at;
    size_t length;

    snprintf(key, sizeof key, "\n  %s (", name);
    if (part == NULL || stop == NULL) {
        return 0;
    }
    at = strstr(part, key);
    if (at == NULL || at > stop) {
        return 0;
    }
    at += strlen(key);
    length = strcspn(at, ")");
    if (at[length] == '\0') {
        return 0;
    }
    copy_text(arguments, size, at, length);

    return 1;
}


static int
in_index(const char *name)
{
    char key[NAME_SIZE + 8];
    const char *index = strstr(reference_text, "\n12 ");
    const char *at;

    if (index == NULL) {
        return 0;
    }
    snprintf(key, sizeof key, "\n  %s", name);
    at = index;
    while ((at = strstr(at, key)) != NULL) {
        char next = at[strlen(key)];

        if (next == ' ' || next == '\n') {
            return 1;
        }
        at++;
    }

    return 0;
}


/* The types which an entry may write, for each letter of the description. */
static const char *
type_word(char letter)
{
    switch (letter) {
    case 'i':
    case 'I':
        return "int";
    case 's':
    case 'S':
        return "string";
    case 'l':
    case 'L':
        return "list";
    case 't':
    case 'T':
        return "bool";
    default:
        return "value";
    }
}


/* Compare the arguments in an entry with the description of the engine: one
 * item for each letter, the type first ("out" before it for a variable), and
 * "..." for the star. */
static int
arguments_agree(const char *name, const char *arguments, const char *spec)
{
    const char *at = arguments;
    size_t i;
    size_t count = strlen(spec);
    int star = count > 0 && spec[count - 1] == '*';

    if (star != 0) {
        count--;
    }
    for (i = 0; i < count; i++) {
        const char *word = type_word(spec[i]);
        int out = spec[i] >= 'A' && spec[i] <= 'Z';

        while (*at == ' ' || *at == '\n') {
            at++;
        }
        if (out != 0) {
            if (strncmp(at, "out ", 4) != 0) {
                printf("  %s: argument %zu should be out\n", name, i + 1);

                return 0;
            }
            at += 4;
        }
        if (strncmp(at, word, strlen(word)) != 0 ||
            at[strlen(word)] != ' ') {
            printf("  %s: argument %zu should be of type %s\n", name, i + 1,
                   word);

            return 0;
        }
        at = strchr(at, ',');
        if (at == NULL) {
            at = arguments + strlen(arguments);
        } else {
            at++;
        }
    }
    while (*at == ' ' || *at == '\n') {
        at++;
    }
    if (star != 0) {
        if (count > 0 && strncmp(at, "...", 3) != 0) {
            printf("  %s: the list should end with ...\n", name);

            return 0;
        }
        if (count == 0 && strcmp(at, "...") != 0) {
            printf("  %s: the list should be ...\n", name);

            return 0;
        }

        return 1;
    }
    if (*at != '\0') {
        printf("  %s: more arguments than the engine has\n", name);

        return 0;
    }

    return 1;
}


static void
check_primitives(void)
{
    struct editor *editor = calloc(1, sizeof *editor);
    char (*known)[NAME_SIZE] = calloc(MAX_NAMES, NAME_SIZE);
    size_t known_count = 0;
    size_t entries = 0;
    size_t i;
    const char *args;
    const char *name;
    const char *part = strstr(reference_text, "\n9 ");
    const char *stop = strstr(reference_text, "\n10 ");
    const char *line;
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];

    CHECK(editor != NULL && known != NULL);
    if (editor == NULL || known == NULL) {
        free(editor);
        free(known);

        return;
    }
    CHECK(editor_init(editor, 80, 24) == 0);

    /* The start-up file loads modules, whose macros are no primitives. */
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    for (i = 0; (name = macro_primitive_at(editor->engine, i, &args)) != NULL;
         i++) {
        char arguments[LINE_SIZE];

        if (known_count < MAX_NAMES && strlen(name) < NAME_SIZE) {
            memcpy(known[known_count], name, strlen(name) + 1);
            known_count++;
        }
        if (find_entry(name, arguments, sizeof arguments) == 0) {
            printf("  primitive %s has no entry in part 9\n", name);
            CHECK(0);
        } else {
            CHECK(arguments_agree(name, arguments, args));
        }
        if (in_index(name) == 0) {
            printf("  primitive %s is not in the index\n", name);
            CHECK(0);
        }
    }
    CHECK(i >= 170);
    printf("%zu primitives checked\n", i);

    /* The entries of part 9 which are no primitive. */
    CHECK(part != NULL && stop != NULL);
    for (line = part; part != NULL && stop != NULL && line < stop;) {
        size_t length = line_length(line);
        const char *paren = strstr(line, " (");

        if (length > 4 && line[0] == ' ' && line[1] == ' ' &&
            line[2] != ' ' && paren != NULL && paren < line + length &&
            memchr(line + 2, ':', length - 2) == NULL) {
            char entry[NAME_SIZE];
            size_t n = strcspn(line + 2, " ");
            int found = 0;
            size_t k;

            if (n < NAME_SIZE && line + 2 + n == paren) {
                copy_text(entry, sizeof entry, line + 2, n);
                for (k = 0; k < known_count; k++) {
                    if (strcmp(known[k], entry) == 0) {
                        found = 1;
                    }
                }
                if (found == 0) {
                    printf("  entry %s is no primitive\n", entry);
                }
                CHECK(found != 0);
                entries++;
            }
        }
        line = line_after(line, length);
    }
    CHECK(entries == known_count);
    editor_free(editor);
    free(editor);
    free(known);
}


/*
 * The messages of the structure of a macro file (4.1 and 10.2 of the
 * reference) are quoted in full: the engine gives each one for a text of its
 * own, and the reference, with the line breaks and the indentation taken
 * out, holds that message between quotation marks.
 */
static void
check_structure_message(const char *file, const char *text)
{
    static char flat[MAX_TEXT * 8];
    char quote[256];
    struct macro_engine *engine = macro_engine_new();
    struct macro_error error;
    size_t used = 0;
    size_t i;
    int space = 0;

    CHECK(engine != NULL);
    if (engine == NULL) {
        return;
    }
    memset(&error, 0, sizeof error);
    CHECK(macro_load_string(engine, file, text, strlen(text), &error) != 0);
    for (i = 0; i < reference_length && used + 2 < sizeof flat; i++) {
        char c = reference_text[i];

        if (c == ' ' || c == '\n') {
            space = 1;
            continue;
        }
        if (space != 0 && used > 0) {
            flat[used++] = ' ';
        }
        space = 0;
        flat[used++] = c;
    }
    flat[used] = '\0';
    snprintf(quote, sizeof quote, "\"%s\"", error.message);
    if (strstr(flat, quote) == NULL) {
        printf("  the reference does not quote: %s\n", quote);
    }
    CHECK(strstr(flat, quote) != NULL);
    macro_engine_free(engine);
}


static void
check_structure_messages(void)
{
    check_structure_message("one.cb", "");
    check_structure_message("two.cb", "module two { }\nmodule other { }\n");
    check_structure_message("three.cb", "X;\nmodule three { }\n");
    check_structure_message("four.cb", "module four { }\nX;\n");
}


int
main(void)
{
    const char *macros = LMSB_MACROS_SOURCE;
    size_t length = strlen(macros);
    char *text;
    size_t i;

    CHECK(length > 7 && strcmp(macros + length - 7, "/macros") == 0);
    copy_text(tree, sizeof tree, macros, length - 7);
    make_path(examples, sizeof examples, tree, "tests/reference", "");
    make_path(reference, sizeof reference, tree, "docs/MACRO-REFERENCE.txt",
              "");
    if (tmp_make_root("reference") != 0) {
        return 1;
    }

    /* The configuration file is in the directory of the test, so that the
     * examples read and write no file of the person. */
    make_path(config_file, sizeof config_file, root, "config", "");
    setenv("LMSB_CONFIG", config_file, 1);
    text = read_file(reference, &reference_length);
    CHECK(text != NULL);
    if (text == NULL || reference_length >= sizeof reference_text) {
        tmp_remove_tree(root);

        return 1;
    }
    memcpy(reference_text, text, reference_length + 1);
    free(text);
    check_file_rules("MACRO-REFERENCE.txt", reference_text);
    CHECK(strstr(reference_text, copyright_text) != NULL);

    cb_count = list_files(".cb", cb_names);
    expect_count = list_files(".expect", expect_names);
    CHECK(cb_count > 20);
    for (i = 0; i < expect_count; i++) {
        char cb[NAME_SIZE];

        snprintf(cb, sizeof cb, "%.*s", NAME_SIZE - 1, expect_names[i]);
        snprintf(cb + strlen(cb) - 7, 4, ".cb");
        {
            size_t k;
            int found = 0;

            for (k = 0; k < cb_count; k++) {
                if (strcmp(cb_names[k], cb) == 0) {
                    found = 1;
                }
            }
            if (found == 0) {
                printf("  %s has no module %s\n", expect_names[i], cb);
            }
            CHECK(found != 0);
        }
        check_quotation(expect_names[i]);
    }
    for (i = 0; i < cb_count; i++) {
        char expect[NAME_SIZE];
        char path[PATH_MAX * 2];
        FILE *file;

        check_quotation(cb_names[i]);
        snprintf(expect, sizeof expect, "%.*s", NAME_SIZE - 1,
                 cb_names[i]);
        snprintf(expect + strlen(expect) - 3, 8, ".expect");
        make_path(path, sizeof path, examples, expect, "");
        file = fopen(path, "rb");
        if (file != NULL) {
            fclose(file);
            run_example(cb_names[i]);
        }
    }
    check_markers();
    check_structure_messages();
    check_primitives();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_reference: %d of %d checks FAILED\n", failures, checks);

        return 1;
    }
    printf("test_reference: all checks passed (%d)\n", checks);

    return 0;
}
