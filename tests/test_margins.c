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
 * Unit test of the margins of the configuration: margins::right is the right
 * margin of a buffer for word processing (module wp, src/macro_wrap.c) and
 * margins::left the columns which wrap_center_line leaves empty.  A missing
 * or bad value leaves the default.  The key backup::dir is checked here
 * too.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "cursor.h"
#include "editor.h"
#include "files.h"
#include "macro_config.h"
#include "session_helpers.h"

static char root[PATH_MAX];
static char config_path[PATH_MAX];
static char project[PATH_MAX];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct session_places places;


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


/* Run a command and give back its int result. */
static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value;

    memset(&result, 0, sizeof result);
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    }
    value = result.type == MACRO_INT ? result.i : -1;
    macro_value_clear(&result);

    return value;
}


/* The text of the line of the buffer, without its end. */
static void
line_of(size_t line, char *out, size_t size)
{
    size_t length = 0;
    const char *text = buffer_line_text(editor.view.buffer, line, &length);

    if (text == NULL || length + 1 > size) {
        snprintf(out, size, "?");

        return;
    }
    memcpy(out, text, length);
    out[length] = '\0';
    while (length > 0 && (out[length - 1] == '\n' || out[length - 1] == '\r')) {
        length--;
        out[length] = '\0';
    }
}


/* Put text into the buffer, center the first line and count the blanks in
 * front of its text. */
static size_t
indent_after_center(const char *text)
{
    char line[256];
    size_t n = 0;

    CHECK(buffer_load_bytes(editor.view.buffer, text, strlen(text)) == 0);
    view_goto(&editor.view, 0, 0);
    CHECK(run("wrap_center_line") == 1);
    line_of(0, line, sizeof line);
    while (line[n] == ' ') {
        n++;
    }

    return n;
}


static void
test_default(void)
{
    setup("");
    CHECK(run("wrap_inq_margin") == 70);
    CHECK(indent_after_center("abc\n") == (70 - 3) / 2);
    teardown();
}


static void
test_right(void)
{
    setup("margins::right = 40\n");
    CHECK(run("wrap_inq_margin") == 40);
    CHECK(indent_after_center("abc\n") == (40 - 3) / 2);

    /* The margin of the buffer is its own after it was set; a buffer which
     * is made later has the configured one. */
    CHECK(run("wrap_set_margin 50") == 40);
    CHECK(run("wrap_inq_margin") == 50);
    CHECK(run("create_buffer \"other\" \"\" 1") > 1);
    CHECK(run("set_buffer 2") == 1);
    CHECK(run("wrap_inq_margin") == 40);
    teardown();

    /* The margin is used by the reformatting. */
    setup("margins::right = 12\n");
    CHECK(buffer_load_bytes(editor.view.buffer, "aaa bbb ccc ddd\n", 16) ==
          0);
    view_goto(&editor.view, 0, 0);
    CHECK(run("wrap_paragraph") == 1);
    {
        char line[64];

        line_of(0, line, sizeof line);
        CHECK_TEXT(line, "aaa bbb ccc");
        line_of(1, line, sizeof line);
        CHECK_TEXT(line, "ddd");
    }
    teardown();
}


static void
test_bad_right(void)
{
    setup("margins::right = 1\n");
    CHECK(run("wrap_inq_margin") == 70);
    teardown();
    setup("margins::right = 1001\n");
    CHECK(run("wrap_inq_margin") == 70);
    teardown();
    setup("margins::right = wide\n");
    CHECK(run("wrap_inq_margin") == 70);
    teardown();
    setup("margins::right = 2\n");
    CHECK(run("wrap_inq_margin") == 2);
    teardown();
    setup("margins::right = 1000\n");
    CHECK(run("wrap_inq_margin") == 1000);
    teardown();
}


static void
test_left(void)
{
    setup("margins::right = 40\nmargins::left = 10\n");
    CHECK(indent_after_center("abc\n") == 10 + (30 - 3) / 2);

    /* A line which fills the space has no indent. */
    CHECK(indent_after_center("abcdefghijklmnopqrstuvwxyzabcd\n") == 0);
    teardown();

    /* Left zero, absent, and not before the right margin: no left margin. */
    setup("margins::right = 40\nmargins::left = 0\n");
    CHECK(indent_after_center("abc\n") == (40 - 3) / 2);
    teardown();
    setup("margins::right = 40\nmargins::left = 39\n");
    CHECK(indent_after_center("abc\n") == (40 - 3) / 2);
    teardown();
    setup("margins::right = 40\nmargins::left = 38\n");
    CHECK(indent_after_center("a\n") == 38);
    teardown();
    setup("margins::left = 20\n");
    CHECK(indent_after_center("abc\n") == 20 + (50 - 3) / 2);
    teardown();
    setup("margins::left = 1001\n");
    CHECK(indent_after_center("abc\n") == (70 - 3) / 2);
    teardown();
}


static void
test_runtime(void)
{
    /* A key set by a macro counts for a buffer which is not yet used by word
     * processing. */
    setup("");
    CHECK(run("config_set margins::right \"30\"") == 1);
    CHECK(run("wrap_inq_margin") == 30);
    teardown();
}


/* The key backup::dir reaches the file layer when a macro sets it. */
static void
test_backup_dir_key(void)
{
    setup("");
    CHECK(file_backup_dir()[0] == '\0');
    CHECK(run("config_set backup::dir \"/some/where\"") == 1);
    CHECK(strcmp(file_backup_dir(), "/some/where") == 0);
    CHECK(run("config_set backup::dir \"\"") == 1);
    CHECK(file_backup_dir()[0] == '\0');
    CHECK(run("config_set autosave::idle \"9\"") == 1);
    CHECK(file_backup_dir()[0] == '\0');
    teardown();
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bmar") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "config", config_path, sizeof config_path);
    helper_path(root, "proj", project, sizeof project);
    {
        char marker[PATH_MAX * 2];

        helper_path(project, ".git", marker, sizeof marker);
        CHECK(config_make_path(marker) == 0);
    }
    test_default();
    test_right();
    test_bad_right();
    test_left();
    test_runtime();
    test_backup_dir_key();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_margins: %d checks failed\n", failures);

        return 1;
    }
    printf("test_margins: all checks passed\n");

    return 0;
}
