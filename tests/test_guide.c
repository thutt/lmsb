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
 * Test of the Macro Language Guide (docs/MACRO-LANGUAGE-GUIDE.txt).  The
 * script scripts/guide_extract.py takes the examples out of the guide into a
 * directory made inside TMPDIR: modules (NAME.cb), what to do with them
 * (NAME.expect, the directives of the reference, part 11.2: editor, session,
 * buffer, run, key, result, error, load-error, message, error-message and
 * buffer-is), language files, color schemes and key tables.  This test loads
 * every module into an editor of its own (with the real start-up file), so
 * that a module which does not compile fails, and does what the expect file
 * says, so that an example which does not do what the guide says fails.  An
 * example with no expect file is compiled only.  The guide cannot go stale:
 * a change of the language which breaks an example breaks this test.  No
 * display is needed and nothing depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "editor.h"
#include "keynames.h"
#include "macro_config.h"
#include "test_tmp.h"
#include "conv.h"

#include <dirent.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define NAMES_MAX 256
#define NAME_SIZE 96
#define TEXT_SIZE 65536

static char tree[PATH_MAX];
static char examples[PATH_MAX * 2];
static struct editor editor;
static struct session_env *session;
static int modules_run = 0;
static int checks_run = 0;


static char *
read_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    char *data;
    size_t got;

    if (file == NULL) {
        return NULL;
    }
    data = malloc(TEXT_SIZE);
    if (data == NULL) {
        fclose(file);

        return NULL;
    }
    got = fread(data, 1, TEXT_SIZE - 1, file);
    fclose(file);
    data[got] = '\0';

    return data;
}


static int
by_name(const void *a, const void *b)
{
    return strcmp(a, b);
}


/* The names of the files which end in the suffix, sorted. */
static size_t
list_files(const char *suffix, char names[][NAME_SIZE])
{
    DIR *dir = opendir(examples);
    struct dirent *entry;
    size_t count = 0;
    size_t suffix_length = strlen(suffix);

    CHECK(dir != NULL);
    while (dir != NULL && (entry = readdir(dir)) != NULL) {
        size_t length = strlen(entry->d_name);

        if (length > suffix_length && length < NAME_SIZE &&
            strcmp(entry->d_name + length - suffix_length, suffix) == 0 &&
            count < NAMES_MAX) {
            snprintf(names[count], NAME_SIZE, "%.*s",
                     conv_uint_to_int(length - suffix_length), entry->d_name);
            count++;
        }
    }
    if (dir != NULL) {
        closedir(dir);
    }
    qsort(names, count, NAME_SIZE, by_name);

    return count;
}


/* The text of a directive: \n, \t, \s, \\ and \" and @TMP@ decoded. */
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
            size_t length = strlen(root);

            if (to + length + 2 >= size) {
                break;
            }
            memcpy(out + to, root, length);
            to += length;
            in += 5;
        } else {
            out[to++] = *in;
            in++;
        }
    }
    out[to] = '\0';
}


static size_t
append(char *out, size_t size, size_t at, const char *text)
{
    size_t length = strlen(text);
    size_t room;

    if (at + 1 >= size) {
        return at;
    }
    room = size - at - 1;
    if (length > room) {
        length = room;
    }
    memcpy(out + at, text, length);
    out[at + length] = '\0';

    return at + length;
}


static size_t
add_quoted(char *out, size_t size, size_t at, const char *text)
{
    at = append(out, size, at, "\"");
    for (; *text != '\0'; text++) {
        if (*text == '\n') {
            at = append(out, size, at, "\\n");
        } else if (*text == '\t') {
            at = append(out, size, at, "\\t");
        } else if (*text == '\\') {
            at = append(out, size, at, "\\\\");
        } else if (*text == '"') {
            at = append(out, size, at, "\\\"");
        } else {
            char one[2];

            one[0] = *text;
            one[1] = '\0';
            at = append(out, size, at, one);
        }
    }

    return append(out, size, at, "\"");
}


/* A value as the directive result writes it: 12, "text", [1, "a"], void. */
static void
show_value(const struct macro_value *value, char *out, size_t size)
{
    char number[32];
    size_t at = 0;
    size_t i;

    out[0] = '\0';
    if (value->type == MACRO_BOOL) {
        append(out, size, 0, value->i != 0 ? "true" : "false");
    } else if (value->type == MACRO_INT) {
        snprintf(number, sizeof number, "%" PRId64, value->i);
        append(out, size, 0, number);
    } else if (value->type == MACRO_STRING) {
        add_quoted(out, size, 0, value->s != NULL ? value->s : "");
    } else if (value->type == MACRO_LIST) {
        at = append(out, size, at, "[");
        for (i = 0; value->list != NULL && i < value->list->count; i++) {
            const struct macro_value *item = &value->list->items[i];

            if (i > 0) {
                at = append(out, size, at, ", ");
            }
            if (item->type == MACRO_BOOL) {
                at = append(out, size, at, item->i != 0 ? "true" : "false");
            } else if (item->type == MACRO_INT) {
                snprintf(number, sizeof number, "%" PRId64, item->i);
                at = append(out, size, at, number);
            } else {
                at = add_quoted(out, size, at,
                                item->s != NULL ? item->s : "");
            }
        }
        append(out, size, at, "]");
    } else {
        append(out, size, 0, "void");
    }
}


static char *
buffer_text(void)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &length);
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


/* The line "session": the session environment of the editor (configuration,
 * state, colors and autosave) with its files inside the directory of the
 * test. */
static void
start_session(void)
{
    struct session_places places;
    static char config_path[PATH_MAX * 2];

    session = malloc(sizeof *session);
    CHECK(session != NULL);
    if (session == NULL) {
        return;
    }
    session_env_init(session);
    snprintf(config_path, sizeof config_path, "%.2000s/config", root);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.directory = root;
    session_env_load_config(session, &places);
    session_env_start(session, &places, editor.dirs, editor.dir_count);
    macro_config_attach(session);
}


static void
stop_session(void)
{
    if (session != NULL) {
        macro_config_attach(NULL);
        session_env_free(session);
        free(session);
        session = NULL;
    }
}


/* What the last run left. */
struct state {
    struct macro_value result;
    int failed;
    char error[400];
    int ran;
};


static void
check_text(const char *example, const char *what, const char *got,
           const char *wanted)
{
    checks_run++;
    if (strcmp(got, wanted) != 0) {
        printf("  %s: %s wanted \"%s\", got \"%s\"\n", example, what,
               wanted, got);
        CHECK(0);
    }
}


/* The last message of the engine, as text, and whether it was an error. */
static const char *
last_message(int *is_error)
{
    size_t count = macro_message_count(editor.engine);

    *is_error = 0;
    if (count == 0) {
        return "";
    }

    return macro_message_text(editor.engine, count - 1, is_error);
}


static void
do_directive(const char *example, struct state *state, const char *line)
{
    char text[TEXT_SIZE / 4];
    char shown[TEXT_SIZE / 4];
    const char *argument = strchr(line, ' ');
    size_t word = argument != NULL ? conv_size(argument - line) : strlen(line);
    int is_error;

    if (argument != NULL) {
        argument++;
    } else {
        argument = "";
    }
    if (word == 6 && strncmp(line, "editor", 6) == 0) {
        return;
    }
    if (word == 7 && strncmp(line, "session", 7) == 0) {
        start_session();
        return;
    }
    if (word == 6 && strncmp(line, "buffer", 6) == 0) {
        decode(argument, text, sizeof text);
        CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
        view_goto(&editor.view, 0, 0);
        return;
    }
    if (word == 3 && strncmp(line, "run", 3) == 0) {
        struct macro_error error;

        decode(argument, text, sizeof text);
        macro_value_clear(&state->result);
        memset(&state->result, 0, sizeof state->result);
        macro_message_clear(editor.engine);
        state->ran = 1;
        state->failed = macro_execute(editor.engine, text, &state->result,
                                      &error) != 0;
        state->error[0] = '\0';
        if (state->failed != 0) {
            macro_error_format(&error, state->error, sizeof state->error);
        }
        return;
    }
    if (word == 3 && strncmp(line, "key", 3) == 0) {
        struct ks_key key;

        CHECK(keystroke_key_from_name(argument, &key) == 0);
        macro_message_clear(editor.engine);
        editor_key(&editor, key.name, key.text, key.mods);
        return;
    }
    if (word == 6 && strncmp(line, "result", 6) == 0) {
        if (state->failed != 0) {
            printf("  %s: the run failed: %s\n", example, state->error);
        }
        CHECK(state->ran != 0 && state->failed == 0);
        show_value(&state->result, shown, sizeof shown);
        check_text(example, "result", shown, argument);
        return;
    }
    if (word == 5 && strncmp(line, "error", 5) == 0) {
        decode(argument, text, sizeof text);
        CHECK(state->failed != 0);
        check_text(example, "error", state->error, text);
        return;
    }
    if (word == 7 && strncmp(line, "message", 7) == 0) {
        decode(argument, text, sizeof text);
        check_text(example, "message", last_message(&is_error), text);
        return;
    }
    if (word == 13 && strncmp(line, "error-message", 13) == 0) {
        decode(argument, text, sizeof text);
        check_text(example, "error-message", last_message(&is_error), text);
        CHECK(is_error != 0);
        return;
    }
    if (word == 9 && strncmp(line, "buffer-is", 9) == 0) {
        char *got = buffer_text();

        decode(argument, text, sizeof text);
        CHECK(got != NULL);
        if (got != NULL) {
            check_text(example, "buffer", got, text);
        }
        free(got);
        return;
    }
    printf("  %s: the directive \"%s\" is not known\n", example, line);
    CHECK(0);
}


/* Run the expect file of an example, or only load the module. */
static void
run_example(const char *name)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    static char user_keys[PATH_MAX * 2];
    char path[PATH_MAX * 3];
    char file[NAME_SIZE + 8];
    char *expect;
    struct state state;
    struct macro_error error;
    int expect_load_error = 0;
    char *line;
    char *next;

    snprintf(path, sizeof path, "%.4000s/%.90s.expect", examples, name);
    expect = read_file(path);
    CHECK(editor_init(&editor, 80, 24) == 0);
    snprintf(user_keys, sizeof user_keys, "%s/keys.txt", root);
    macro_keys_set_user_path(&editor.keys, user_keys);
    snprintf(dirs[0], PATH_MAX, "%.4000s", examples);
    snprintf(dirs[1], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    modules_run++;
    memset(&state, 0, sizeof state);
    macro_message_clear(editor.engine);
    snprintf(file, sizeof file, "%.95s.cb", name);
    if (expect != NULL && strstr(expect, "\nload-error ") != NULL) {
        expect_load_error = 1;
    }
    if (macro_load_file(editor.engine, file, &error) != 0) {
        if (expect_load_error == 0) {
            printf("  %s: does not load: %s\n", file, error.message);
            CHECK(0);
        } else {
            char *at = strstr(expect, "load-error ");

            decode(at + 11, path, sizeof path);
            path[strcspn(path, "\n")] = '\0';
            check_text(name, "load-error", error.message, path);
        }
    } else {
        CHECK(expect_load_error == 0);
    }
    for (line = expect; line != NULL && *line != '\0'; line = next) {
        size_t length = strcspn(line, "\n");
        char joined[TEXT_SIZE / 4];

        next = line[length] == '\n' ? line + length + 1 : line + length;
        snprintf(joined, sizeof joined, "%.*s", conv_uint_to_int(length), line);
        while (next[0] == ' ' && next[1] == ' ') {
            size_t more = strcspn(next, "\n");
            size_t used = strlen(joined);

            snprintf(joined + used, sizeof joined - used, " %.*s",
                     conv_uint_to_int(more) - 2, next + 2);
            next += more;
            if (*next == '\n') {
                next++;
            }
        }
        if (joined[0] == '\0' || joined[0] == '#' ||
            strncmp(joined, "load-error ", 11) == 0) {
            continue;
        }
        do_directive(name, &state, joined);
    }
    macro_value_clear(&state.result);
    free(expect);
    stop_session();
    editor_free(&editor);
}


static void
check_guide_text(const char *guide_path)
{
    char *text = read_file(guide_path);
    const char *line;
    int number = 1;

    CHECK(text != NULL);
    if (text == NULL) {
        return;
    }
    CHECK(strncmp(text, "Copyright (c) 2026 Logic Magicians Software\n",
                  44) == 0);
    for (line = text; *line != '\0'; number++) {
        size_t length = strcspn(line, "\n");
        size_t i;

        if (length > 80) {
            printf("  the guide, line %d, has %zu columns\n", number,
                   length);
            CHECK(0);
        }
        for (i = 0; i < length; i++) {
            if (line[i] < ' ' || line[i] > '~') {
                printf("  the guide, line %d, has a bad character\n", number);
                CHECK(0);
                break;
            }
        }
        line += length;
        if (*line == '\n') {
            line++;
        }
    }
    free(text);
}


int
main(void)
{
    char macros[PATH_MAX];
    char command[PATH_MAX * 8];
    char guide[PATH_MAX * 2];
    static char names[NAMES_MAX][NAME_SIZE];
    size_t length;
    size_t count;
    size_t i;

    snprintf(macros, sizeof macros, "%s", LMSB_MACROS_SOURCE);
    length = strlen(macros);
    CHECK(length > 7 && strcmp(macros + length - 7, "/macros") == 0);
    snprintf(tree, sizeof tree, "%.*s", conv_uint_to_int(length - 7), macros);
    CHECK(tmp_make_root("guide") == 0);
    snprintf(examples, sizeof examples, "%s/ex", root);
    snprintf(guide, sizeof guide, "%s/docs/MACRO-LANGUAGE-GUIDE.txt", tree);
    check_guide_text(guide);
    snprintf(command, sizeof command,
             "python3 -I -B '%s/scripts/guide_extract.py' '%s' '%s' "
             "> /dev/null", tree, guide, examples);
    CHECK(system(command) == 0);
    count = list_files(".cb", names);
    CHECK(count >= 15);
    for (i = 0; i < count; i++) {
        run_example(names[i]);
    }
    printf("%d modules, %d checks of the examples\n", modules_run,
           checks_run);
    CHECK(checks_run >= 40);
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_guide: %d checks failed\n", failures);

        return 1;
    }
    printf("test_guide: all checks passed\n");

    return 0;
}
