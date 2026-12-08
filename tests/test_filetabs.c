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
 * Unit test of the tab stops of a file, by every way in which a file reaches
 * a buffer: editor_open (the file on the command line), the primitives
 * edit_file, open_buffer and create_buffer, and the restore of the session.
 * Each must give the buffer the tab stops of the language of the file
 * (macros/lang) and then those of the key tabs::EXTENSION of the
 * configuration, which wins.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "cursor.h"
#include "editor.h"
#include "macro_config.h"
#include "session_helpers.h"

static char root[PATH_MAX];
static char config_path[PATH_MAX];
static char project[PATH_MAX];
static char recovery[PATH_MAX];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct session_places places;


static void
make_files(void)
{
    const char *names[] = {
        "a.c", "b.c", "a.py", "n.txt", "a.h", "plain", NULL
    };
    size_t i;

    for (i = 0; names[i] != NULL; i++) {
        char path[PATH_MAX * 2];

        helper_path(project, names[i], path, sizeof path);
        CHECK(helper_put(path, "x\n", 2) == 0);
    }
}


static void
path_of(const char *name, char *path, size_t size)
{
    helper_path(project, name, path, size);
}


static void
setup(const char *config_text)
{
    CHECK(config_make_path(root) == 0);
    CHECK(helper_put(config_path, config_text, strlen(config_text)) == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.xdg_state = NULL;
    places.home = root;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    snprintf(env->autosave.directory, sizeof env->autosave.directory, "%s",
             recovery);
    macro_config_attach(env);
}


static void
teardown(void)
{
    macro_config_attach(NULL);
    session_env_free(env);
    free(env);
    env = NULL;
    editor_free(&editor);
}


/* Run a command with a path argument. */
static int
run_path(const char *command, const char *name)
{
    char path[PATH_MAX * 2];
    char text[PATH_MAX * 2 + 64];
    struct macro_value result;
    struct macro_error error;
    int status;

    path_of(name, path, sizeof path);
    snprintf(text, sizeof text, "%s \"%s\"", command, path);
    memset(&result, 0, sizeof result);
    status = macro_execute(editor.engine, text, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s\n", text, error.message);
        failures++;
    }
    macro_value_clear(&result);

    return status;
}


static int
run_plain(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status = macro_execute(editor.engine, command, &result, &error);

    if (status != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    }
    macro_value_clear(&result);

    return status;
}


/* The first tab stop after column zero of the buffer which the view shows. */
static size_t
first_stop(void)
{
    return buffer_next_tab_stop(editor.view.buffer, 0);
}


static void
test_command_line(void)
{
    char path[PATH_MAX * 2];
    char note[512];

    setup("tabs::h = 5\n");
    path_of("a.c", path, sizeof path);
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_OK);
    CHECK(first_stop() == 3);
    path_of("a.py", path, sizeof path);
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_OK);
    CHECK(first_stop() == 4);
    path_of("n.txt", path, sizeof path);
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_OK);
    CHECK(first_stop() == 8);

    /* The key tabs::h of the configuration wins over the language. */
    path_of("a.h", path, sizeof path);
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_OK);
    CHECK(first_stop() == 5);

    /* A file which does not exist yet has the tabs of its name. */
    path_of("new.c", path, sizeof path);
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_NEW);
    CHECK(first_stop() == 3);
    teardown();
}


static void
test_edit_file(void)
{
    setup("tabs::h = 5\n");
    CHECK(first_stop() == 8);
    CHECK(run_path("edit_file", "a.c") == 0);
    CHECK(first_stop() == 3);
    CHECK(run_path("edit_file", "a.py") == 0);
    CHECK(first_stop() == 4);
    CHECK(run_path("edit_file", "n.txt") == 0);
    CHECK(first_stop() == 8);
    CHECK(run_path("edit_file", "a.h") == 0);
    CHECK(first_stop() == 5);

    /* From a file with a configuration setting to one with none of its
     * own: the setting does not stay. */
    CHECK(run_path("edit_file", "b.c") == 0);
    CHECK(first_stop() == 3);

    /* A file with no extension is plain text. */
    CHECK(run_path("edit_file", "plain") == 0);
    CHECK(first_stop() == 8);

    /* A language which was chosen stays for the next file, as it does for
     * editor_open; the configuration still sets the tabs of its extension. */
    CHECK(run_plain("set_language python") == 0);
    CHECK(first_stop() == 4);
    CHECK(run_path("edit_file", "a.c") == 0);
    CHECK(first_stop() == 4);
    CHECK(run_path("edit_file", "a.h") == 0);
    CHECK(first_stop() == 5);
    CHECK(run_plain("set_language \"\"") == 0);
    CHECK(run_path("edit_file", "a.c") == 0);
    CHECK(first_stop() == 3);

    /* A file which does not exist yet. */
    CHECK(run_path("edit_file", "later.py") == 0);
    CHECK(first_stop() == 4);
    teardown();
}


static void
test_open_buffer(void)
{
    struct bufent *entry;
    char path[PATH_MAX * 2];

    setup("tabs::h = 5\n");
    CHECK(run_path("open_buffer", "a.c") == 0);
    CHECK(first_stop() == 3);
    CHECK(run_path("open_buffer", "a.py") == 0);
    CHECK(first_stop() == 4);
    CHECK(run_path("open_buffer", "a.h") == 0);
    CHECK(first_stop() == 5);

    /* Each buffer keeps its own: go back to the first by opening it again. */
    CHECK(run_path("open_buffer", "a.c") == 0);
    CHECK(first_stop() == 3);
    CHECK(run_path("open_buffer", "a.py") == 0);
    CHECK(first_stop() == 4);
    path_of("a.h", path, sizeof path);
    entry = bufferlist_find_path(&editor.buffers, path);
    CHECK(entry != NULL);
    CHECK(entry != NULL && buffer_next_tab_stop(entry->buffer, 0) == 5);
    teardown();
}


static void
test_create_buffer(void)
{
    struct bufent *entry;
    char path[PATH_MAX * 2];
    char text[PATH_MAX * 2 + 64];
    struct macro_value result;
    struct macro_error error;

    setup("tabs::h = 5\n");
    path_of("a.py", path, sizeof path);
    snprintf(text, sizeof text, "create_buffer \"t\" \"%s\" 0", path);
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(editor.engine, text, &result, &error) == 0);
    macro_value_clear(&result);
    entry = bufferlist_find_path(&editor.buffers, path);
    CHECK(entry != NULL);
    CHECK(entry != NULL && buffer_next_tab_stop(entry->buffer, 0) == 4);

    /* The buffer which was current is as it was. */
    CHECK(first_stop() == 8);
    path_of("a.h", path, sizeof path);
    snprintf(text, sizeof text, "create_buffer \"u\" \"%s\" 0", path);
    CHECK(macro_execute(editor.engine, text, &result, &error) == 0);
    macro_value_clear(&result);
    entry = bufferlist_find_path(&editor.buffers, path);
    CHECK(entry != NULL && buffer_next_tab_stop(entry->buffer, 0) == 5);
    CHECK(first_stop() == 8);
    teardown();
}


static void
test_restore(void)
{
    char path[PATH_MAX * 2];
    char note[512];

    CHECK(config_make_path(project) == 0);
    path_of("a.py", path, sizeof path);

    setup("");
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_OK);
    CHECK(run_plain("state_save") == 0);
    teardown();

    /* The restored file has the tabs of its language. */
    setup("");
    CHECK(first_stop() == 8);
    CHECK(run_plain("state_restore") == 0);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, path) == 0);
    CHECK(first_stop() == 4);
    teardown();

    /* And those of the configuration for its extension. */
    setup("tabs::py = 6\n");
    CHECK(run_plain("state_restore") == 0);
    CHECK(first_stop() == 6);
    teardown();
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bftb") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "config", config_path, sizeof config_path);
    helper_path(root, "proj", project, sizeof project);
    helper_path(root, "rec", recovery, sizeof recovery);
    {
        char marker[PATH_MAX * 2];

        helper_path(project, ".git", marker, sizeof marker);
        CHECK(config_make_path(marker) == 0);
    }
    make_files();
    test_command_line();
    test_edit_file();
    test_open_buffer();
    test_create_buffer();
    test_restore();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_filetabs: %d checks failed\n", failures);

        return 1;
    }
    printf("test_filetabs: all checks passed\n");

    return 0;
}
