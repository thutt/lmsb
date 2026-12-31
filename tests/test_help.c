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
 * Driver of the test of the data of the help system.  The data is the macro
 * module macros/helpdata.cb; the checks are the macro module help_data of
 * tests/macros/help_data.cb (the reading of help files and the problems it
 * reports, the merge of topics, the lookup, the filter against a model, the
 * page, the links and the history), and this program makes the help files of
 * the program (scripts/mkhelp.py and scripts/docgen/mktext.py into a
 * directory which mkdtemp makes inside TMPDIR), loads them with the others
 * and runs the checks of the files: every link and every "see also" leads to
 * a topic, and every topic has a title.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "editor.h"
#include "test_tmp.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct editor editor;
static char tree[PATH_MAX];
static char user_path[PATH_MAX * 2];
static char help_dir[PATH_MAX * 2];


static void
make_generated(void)
{
    char command[PATH_MAX * 8];
    char path[PATH_MAX * 3];

    snprintf(help_dir, sizeof help_dir, "%s/gen", root);
    CHECK(mkdir(help_dir, 0700) == 0);
    snprintf(path, sizeof path, "%s/help", help_dir);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(command, sizeof command,
             "python3 -I -B '%s/scripts/mkhelp.py' '%s/docs/MACRO-REFERENCE"
             ".txt' '%s/docs/PROGRAM-REFERENCE.txt' '%s/macros/keytables/"
             "default.help' '%s/help/generated.hlp'", tree, tree, tree, tree,
             help_dir);
    CHECK(system(command) == 0);
    snprintf(command, sizeof command,
             "python3 -I -B %s/scripts/docgen/mktext.py %s/docs/manual "
             "%s/help", tree, tree, help_dir);
    CHECK(system(command) == 0);
}


/* Load a macro file of the tree, which is not in the macro path. */
static void
load_tree_file(const char *relative)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX];
    char *text;
    size_t size = 0;
    size_t got;
    FILE *stream;
    struct macro_error error;
    const char *slash;

    snprintf(path, sizeof path, "%s/%s", tree, relative);
    slash = strrchr(relative, '/');
    snprintf(name, sizeof name, "%s", slash == NULL ? relative : slash + 1);
    stream = fopen(path, "rb");
    CHECK(stream != NULL);
    if (stream == NULL) {
        return;
    }
    text = malloc(1 << 20);
    CHECK(text != NULL);
    if (text == NULL) {
        fclose(stream);

        return;
    }
    while ((got = fread(text + size, 1, (1 << 20) - size, stream)) > 0) {
        size += got;
    }
    fclose(stream);
    if (macro_load_string(editor.engine, name, text, size, &error) != 0) {
        char detail[300];

        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: %s: %s\n", name, detail);
        failures++;
    }
    free(text);
}


/* Make an editor with the real start-up file and the help files of the
 * source tree and of the directory of the test, which comes first. */
static void
start(const char *directory)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_limits limits;

    tmp_path(user_path, sizeof user_path, "", "keys.txt");
    CHECK(editor_init(&editor, 80, 24) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    snprintf(dirs[0], PATH_MAX, "%.*s", conv_uint_to_int(PATH_MAX - 1),
             directory);
    snprintf(dirs[1], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    load_tree_file("macros/helpdata.cb");
    load_tree_file("tests/macros/help_data.cb");

    /* The help files are read by macros, and a loaded host or a sanitizer
     * build runs them several times slower than the usual 10 seconds, which
     * the default limit allows.  The limit is raised, as test_macro_wp does,
     * so that a slow run is not taken for a runaway macro. */
    macro_limits_default(&limits);
    limits.max_run_ms = 60000;
    macro_set_limits(editor.engine, &limits);
}


/* Run a command which gives a string and check that it is empty. */
static int64_t
run_check(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t number = 0;

    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        char detail[300];

        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: %s: %s\n", command, detail);
        failures++;

        return -1;
    }
    if (result.type == MACRO_STRING) {
        if (result.s[0] != '\0') {
            printf("FAILED: %s: %s\n", command, result.s);
            failures++;
        }
    } else if (RESULT_IS_NUMBER(result)) {
        number = result.i;
    }
    macro_value_clear(&result);

    return number;
}


/* The text of the last message of the engine ("" if none). */
static const char *
last_message(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    return count > 0 ? macro_message_text(editor.engine, count - 1,
                                          &is_error) : "";
}


/* Make a file inside the directory of the fixture. */
static void
fixture_file(const char *name, const char *text)
{
    char path[PATH_MAX * 3];
    FILE *stream;

    snprintf(path, sizeof path, "%s/%s", help_dir, name);
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs(text, stream);
        fclose(stream);
    }
}


/*
 * Item C212: a list of help files with an ordinary lazy file and a lazy file
 * of manuals, where a name which is only in the second is found after the
 * first was read, and a macro path with no list of help files.
 */
static void
test_fixture_lists(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];

    CHECK(snprintf(help_dir, sizeof help_dir, "%s/fx", root) > 0);
    CHECK(mkdir(help_dir, 0700) == 0);
    CHECK(snprintf(user_path, sizeof user_path, "%s/fx/help", root) > 0);
    CHECK(mkdir(user_path, 0700) == 0);
    CHECK(snprintf(help_dir, sizeof help_dir, "%s/fx/help", root) > 0);
    fixture_file("files.txt", "plain.hlp\n~gen.hlp\n~manual-x.hlp\n");
    fixture_file("plain.hlp", "%topic Plain\n%title The plain one\nx\n");
    fixture_file("gen.hlp", "%topic Generated\n%command gen\nx\n");
    fixture_file("manual-x.hlp", "%topic Hidden Thing\nx\n");
    CHECK(snprintf(help_dir, sizeof help_dir, "%s/fx", root) > 0);
    start(help_dir);
    run_check("help_data::fixture_lazy");

    /* No list of the files in any directory of the macros. */
    CHECK(snprintf(dirs[0], PATH_MAX, "%s/fx/help", root) > 0);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(run_check("helpdata::load") == 0);
    CHECK(strstr(last_message(), "The help file list help/files.txt was not "
                 "found.") != NULL);
    editor_free(&editor);
}


int
main(void)
{
    char macros[PATH_MAX];
    size_t length;
    int64_t slices;
    int64_t slice;

    snprintf(macros, sizeof macros, "%s", LMSB_MACROS_SOURCE);
    length = strlen(macros);
    CHECK(length > 7 && strcmp(macros + length - 7, "/macros") == 0);
    snprintf(tree, sizeof tree, "%.*s", conv_uint_to_int(length - 7), macros);
    CHECK(tmp_make_root("help") == 0);
    make_generated();
    start(help_dir);
    run_check("help_data::run");
    run_check("help_data::shipped_slice 0");
    slices = run_check("help_data::shipped_slices");
    CHECK(slices > 2);
    for (slice = 1; slice <= slices; slice++) {
        char command[100];

        snprintf(command, sizeof command, "help_data::shipped_slice %d",
                 conv_int(slice));
        run_check(command);
    }
    editor_free(&editor);
    test_fixture_lists();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_help: %d checks failed\n", failures);

        return 1;
    }
    printf("test_help: all checks passed\n");

    return 0;
}
