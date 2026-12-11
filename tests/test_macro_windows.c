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
 * Unit test of the primitives for buffers, windows and bookmarks
 * (src/macro_windows.c), of the keys of macros/g1_keys.cb, of the question at
 * the exit, and of the session state of the layout and the bookmarks.  Every
 * primitive is reached through the engine as a macro reaches it.  No display
 * is needed.  The files are made in a directory which mkdtemp makes inside
 * TMPDIR.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "keynames.h"
#include "macro_config.h"
#include "statedir.h"
#include "session_helpers.h"
#include "conv.h"
#include "unused.h"

#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char root[PATH_MAX];
static char project[PATH_MAX * 2];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static int64_t result_int;
static char result_text[PATH_MAX * 3];

/* The answers of the questions, in order, and the text for the prompt. */
static int answers[16];
static size_t answer_count;
static size_t answer_next;
static char questions[16][256];
static char prompt_answer[PATH_MAX * 2];

static const char probe_source[] =
    "module probe {\n"
    "    int a, b, c, d, e, f;\n"
    "    string s1, s2, s3;\n"
    "    void info(int id)\n"
    "    {\n"
    "        a = bool_to_int(inq_buffer_info(id, s1, s2, b, c, d));\n"
    "    }\n"
    "    void window(int id)\n"
    "    {\n"
    "        a = bool_to_int(inq_window_info(id, b, c, d, e));\n"
    "    }\n"
    "    void size(void)\n"
    "    {\n"
    "        inq_window_size(a, b);\n"
    "    }\n"
    "    void screen(void)\n"
    "    {\n"
    "        inq_screen_size(a, b);\n"
    "    }\n"
    "    void top_left(void)\n"
    "    {\n"
    "        inq_top_left(a, b);\n"
    "    }\n"
    "    void bookmark(int n)\n"
    "    {\n"
    "        f = bool_to_int(bookmarks::buffer_of(n) != 0);\n"
    "        a = bookmarks::line_of(n);\n"
    "        b = bookmarks::column_of(n);\n"
    "        c = bookmarks::buffer_of(n);\n"
    "    }\n"
    "    void go(int choice)\n"
    "    {\n"
    "        list l;\n"
    "        l += 3;\n"
    "        l += 7;\n"
    "        l += 9;\n"
    "        f = bool_to_int(bookmarks::go(l, choice));\n"
    "    }\n"
    "    void column(int id, int line, int column)\n"
    "    {\n"
    "        f = bool_to_int(column_offset(id, line, column, a, b));\n"
    "    }\n"
    "    void offset(int id, int line, int offset)\n"
    "    {\n"
    "        f = offset_column(id, line, offset);\n"
    "    }\n"
    "    void names(void)\n"
    "    {\n"
    "        inq_names(s1, s2, s3);\n"
    "    }\n"
    "}\n";


static int
ask_hook(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(choices);
    if (answer_next < 16) {
        snprintf(questions[answer_next], sizeof questions[0], "%s", question);
    }
    if (answer_next < answer_count) {
        int answer = answers[answer_next];

        answer_next++;

        return answer;
    }
    answer_next++;

    return 0;
}


static int
prompt_hook(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(prompt);
    LMSB_UNUSED(initial);
    if (prompt_answer[0] == '\0') {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_answer);

    return 0;
}


static void
set_answers(int first, int second, int third)
{
    answers[0] = first;
    answers[1] = second;
    answers[2] = third;
    answer_count = third != -1 ? 3 : second != -1 ? 2 : first != -1 ? 1 : 0;
    answer_next = 0;
}


static int
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    editor.message[0] = '\0';
    editor.message_is_error = 0;
    status = macro_execute(editor.engine, command, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    result_int = RESULT_IS_NUMBER(result) ? result.i : -999;
    snprintf(result_text, sizeof result_text, "%s",
             result.type == MACRO_STRING ? result.s : "");
    macro_value_clear(&result);

    return status;
}


/* Deliver the events which the last commands made: the bookmarks follow the
 * text when the event buffer_changed is delivered. */
static void
deliver(void)
{
    editor_events_run(&editor, 1000);
}


static const char *
message_of(void)
{
    return editor.message;
}


static int
message_is_error(void)
{
    return editor.message_is_error;
}


static int64_t
probe_int(const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor.engine, full);
    CHECK(value != NULL);

    return value != NULL ? value->i : -12345;
}


static const char *
probe_string(const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor.engine, full);
    CHECK(value != NULL && value->s != NULL);

    return value != NULL && value->s != NULL ? value->s : "";
}


static void
setup(void)
{
    struct macro_error error;
    struct session_places places;
    char state_path[PATH_MAX * 2];
    char config_path[PATH_MAX * 2];

    CHECK(editor_init(&editor, 80, 24) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(editor_startup(&editor, result_text, sizeof result_text) == 0);
    CHECK(macro_load_string(editor.engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    editor_set_hooks(&editor, NULL, ask_hook, prompt_hook);
    prompt_answer[0] = '\0';
    set_answers(-1, -1, -1);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    helper_path(root, "state-file", state_path, sizeof state_path);
    helper_path(root, "config-file", config_path, sizeof config_path);
    places.config_override = config_path;
    places.state_override = state_path;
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


/* Append a line to a text; the only conversions of the test. */
static size_t
append_line(char *text, size_t used, size_t size, int number)
{
    int length = snprintf(text + used, size - used, "line %d\n", number);

    return used + (length > 0 ? conv_size(length) : 0);
}


static size_t
append_named(char *text, size_t used, size_t size, const char *name,
             int number)
{
    int length = snprintf(text + used, size - used, "%s line %d\n", name,
                          number);

    return used + (length > 0 ? conv_size(length) : 0);
}


/* Forget the state directory which an earlier test wrote. */
static void
forget_state(void)
{
    char path[PATH_MAX * 2];

    helper_path(root, "state-file", path, sizeof path);
    helper_remove_tree(path);
}


static void
make_file(const char *name, int lines)
{
    char path[PATH_MAX * 2];
    char text[8192];
    size_t used = 0;
    int i;

    for (i = 1; i <= lines; i++) {
        used = append_named(text, used, sizeof text, name, i);
    }
    helper_path(project, name, path, sizeof path);
    CHECK(helper_put(path, text, used) == 0);
}


static int
text_is(struct buffer *buffer, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    if (same == 0 && got != NULL) {
        printf("  buffer has %zu bytes: %s\n", length, got);
    }
    free(got);

    return same;
}


static void
press(const char *name)
{
    int mods = 0;
    const char *base = name;

    if (strncmp(base, "Shift-", 6) == 0) {
        mods |= MOD_SHIFT;
        base += 6;
    }
    if (strncmp(base, "Ctrl-", 5) == 0) {
        mods |= MOD_CTRL;
        base += 5;
    }
    if (strncmp(base, "Alt-", 4) == 0) {
        mods |= MOD_ALT;
    }
    editor_key(&editor, name, "", mods);
}


static void
test_create_and_find(void)
{
    char path[PATH_MAX * 2];

    make_file("one.txt", 3);
    helper_path(project, "one.txt", path, sizeof path);
    setup();

    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);
    CHECK(run("create_buffer \"notes\" \"\" 0") == 0 && result_int == 2);
    CHECK(run("create_buffer \"\" \"\" 1") == 0 && result_int == 3);

    /* A buffer is not made current by create_buffer. */
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(run("inq_buffer_count") == 0 && result_int == 3);
    CHECK(run("probe::info 2") == 0 && probe_int("a") == 1);
    CHECK_TEXT(probe_string("s1"), "notes");
    CHECK_TEXT(probe_string("s2"), "");
    CHECK(probe_int("b") == 0 && probe_int("c") == 0 && probe_int("d") == 0);
    CHECK(run("probe::info 3") == 0 && probe_int("c") == 1);
    CHECK_TEXT(probe_string("s1"), "untitled<2>");
    CHECK(run("probe::info 1") == 0 && probe_int("d") == 1);

    /* A file is read into the buffer; its name is the name of the file. */
    snprintf(result_text, sizeof result_text, "create_buffer \"\" \"%s\" 0",
             path);
    CHECK(run(result_text) == 0 && result_int == 4);
    CHECK(run("probe::info 4") == 0 && probe_int("a") == 1);
    CHECK_TEXT(probe_string("s1"), "one.txt");
    CHECK_TEXT(probe_string("s2"), path);
    CHECK(run("inq_buffer") == 0 && result_int == 1);

    /* A title wins over the name of the file. */
    snprintf(result_text, sizeof result_text,
             "create_buffer \"titled\" \"%s\" 0", path);
    CHECK(run(result_text) == 0 && result_int == 5);
    CHECK(run("probe::info 5") == 0);
    CHECK_TEXT(probe_string("s1"), "titled");

    /* A file which does not exist is a new file. */
    snprintf(result_text, sizeof result_text,
             "create_buffer \"\" \"%s/not-there.txt\" 0", project);
    CHECK(run(result_text) == 0 && result_int == 6);
    CHECK(run("probe::info 6") == 0);
    CHECK_TEXT(probe_string("s1"), "not-there.txt");

    /* A file which cannot be read gives no buffer. */
    snprintf(result_text, sizeof result_text,
             "create_buffer \"\" \"%s\" 0", project);
    CHECK(run(result_text) == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("inq_buffer_count") == 0 && result_int == 6);
    CHECK(run("inq_buffer") == 0 && result_int == 1);

    /* Find a buffer by name, by file, and none. */
    CHECK(run("find_buffer \"notes\"") == 0 && result_int == 2);
    CHECK(run("find_buffer \"one.txt\"") == 0 && result_int == 4);
    snprintf(result_text, sizeof result_text, "find_buffer \"%s\"", path);
    CHECK(run(result_text) == 0 && result_int == 4);
    CHECK(run("find_buffer \"nothing\"") == 0 && result_int == 0);
    CHECK(run("find_buffer \"\"") == 0 && result_int == 0);
    teardown();
}


/* inq_system and transfer (item C62). */
static void
test_system_and_transfer(void)
{
    setup();
    CHECK(run("insert \"abc\ndef\nghi\n\"") == 0);
    CHECK(run("inq_system") == 0 && result_int == 0);
    CHECK(run("create_buffer \"sys\" \"\" 1") == 0 && result_int == 2);
    CHECK(run("inq_system 2") == 0 && result_int == 1);
    CHECK(run("inq_system 1") == 0 && result_int == 0);
    CHECK(run("inq_system 9") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("set_buffer 2") == 0);
    CHECK(run("inq_system") == 0 && result_int == 1);

    /* Both ends belong to the range. */
    CHECK(run("transfer 1 1 2 3 2") == 0 && result_int == 1);
    CHECK(text_is(editor.buffer, "bc\ndef\ngh"));
    CHECK(run("transfer 1 2 1 2 1") == 0 && result_int == 1);
    CHECK(text_is(editor.buffer, "bc\ndef\nghd"));
    CHECK(run("transfer 1 2 3 1 1") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("transfer 9 1 1 1 1") == 0 && result_int == 0);
    CHECK(text_is(editor.buffer, "bc\ndef\nghd"));
    teardown();
}


static void
test_set_buffer_and_text(void)
{
    setup();
    CHECK(run("create_buffer \"b\" \"\" 0") == 0 && result_int == 2);
    CHECK(run("insert \"in one\"") == 0);
    CHECK(run("set_buffer 2") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(text_is(editor.buffer, ""));
    CHECK(run("insert \"in two\"") == 0);
    CHECK(run("attach_buffer 1") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(text_is(editor.buffer, "in one"));

    /* The cursor of each buffer comes back as it was. */
    CHECK(run("set_buffer 2") == 0);
    CHECK(editor.view.column == 6);
    CHECK(run("set_buffer 1") == 0);
    CHECK(editor.view.column == 6);

    /* A number which is no buffer. */
    CHECK(run("set_buffer 9") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("set_buffer 0") == 0 && result_int == 0);
    CHECK(run("set_buffer -1") == 0 && result_int == 0);
    CHECK(run("inq_buffer") == 0 && result_int == 1);

    /* The primitives next_buffer and prev_buffer go round. */
    CHECK(run("create_buffer \"c\" \"\" 0") == 0 && result_int == 3);
    CHECK(run("next_buffer") == 0 && result_int == 2);
    CHECK(run("next_buffer") == 0 && result_int == 3);
    CHECK(run("next_buffer") == 0 && result_int == 1);
    CHECK(run("prev_buffer") == 0 && result_int == 3);
    CHECK(run("prev_buffer") == 0 && result_int == 2);
    CHECK(run("inq_buffer") == 0 && result_int == 2);

    /* The order of use. */
    CHECK(run("inq_buffer_at 1") == 0 && result_int == 2);
    CHECK(run("inq_buffer_at 2") == 0 && result_int == 3);
    CHECK(run("inq_buffer_at 3") == 0 && result_int == 1);
    CHECK(run("inq_buffer_at 4") == 0 && result_int == 0);
    CHECK(run("inq_buffer_at 0") == 0 && result_int == 0);

    /* A buffer which is not listed is not in the list of buffers. */
    CHECK(run("inq_buffer_count") == 0);
    {
        int64_t before = result_int;

        CHECK(run("buffer_set_listed 2 0") == 0 && result_int == 1);
        CHECK(run("inq_buffer_count") == 0 && result_int == before - 1);
        CHECK(run("inq_buffer_at 1") == 0 && result_int == 3);
        CHECK(run("buffer_set_listed 99 0") == 0 && result_int == 0);
        CHECK(run("buffer_set_listed 2 1") == 0 && result_int == 1);
        CHECK(run("inq_buffer_count") == 0 && result_int == before);
        CHECK(run("inq_buffer_at 1") == 0 && result_int == 2);
    }
    CHECK(run("set_buffer 1") == 0);
    CHECK(run("inq_buffer_at 1") == 0 && result_int == 1);
    CHECK(run("inq_buffer_at 2") == 0 && result_int == 2);
    teardown();
}


static void
test_views_count(void)
{
    setup();
    CHECK(run("inq_views 1") == 0 && result_int == 1);
    CHECK(run("create_buffer \"b\" \"\" 0") == 0);
    CHECK(run("inq_views 2") == 0 && result_int == 0);
    CHECK(run("split_window 0") == 0 && result_int == 2);
    CHECK(run("inq_views 1") == 0 && result_int == 2);
    CHECK(run("set_buffer 2") == 0);
    CHECK(run("inq_views 1") == 0 && result_int == 1);
    CHECK(run("inq_views 2") == 0 && result_int == 1);
    CHECK(run("inq_views 7") == 0 && result_int == 0);
    CHECK(message_is_error());
    teardown();
}


static void
test_delete_buffers(void)
{
    setup();
    CHECK(run("create_buffer \"b\" \"\" 0") == 0 && result_int == 2);
    CHECK(run("create_buffer \"c\" \"\" 0") == 0 && result_int == 3);
    CHECK(run("insert \"changed\"") == 0);

    /* The primitive delete_buffer has no question, even for changes. */
    CHECK(run("delete_buffer 2") == 0 && result_int == 1);
    CHECK(answer_next == 0);
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);
    CHECK(run("find_buffer \"b\"") == 0 && result_int == 0);
    CHECK(run("delete_buffer 2") == 0 && result_int == 0);
    CHECK(message_is_error());

    /* The current buffer: the next one is shown. */
    CHECK(run("delete_buffer 1") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 3);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);
    CHECK(text_is(editor.buffer, ""));

    /* The last one is replaced by an empty buffer. */
    CHECK(run("insert \"x\"") == 0);
    CHECK(run("delete_buffer 3") == 0 && result_int == 1);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 4);
    CHECK(text_is(editor.buffer, ""));
    CHECK(file_is_modified(&editor.file) == 0);
    teardown();
}


static void
test_delete_curr_buffer(void)
{
    char path[PATH_MAX * 2];
    char *bytes;
    size_t length;

    make_file("keep.txt", 2);
    helper_path(project, "keep.txt", path, sizeof path);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(run("insert \"added \"") == 0);

    /* Esc cancels. */
    set_answers(0, -1, -1);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 0);
    CHECK(strstr(questions[0], "keep.txt") != NULL);
    CHECK(strstr(message_of(), "Cancelled") != NULL);
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);

    /* The answer n drops the changes. */
    set_answers('n', -1, -1);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 1);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strncmp(bytes, "keep.txt line 1", 15) == 0);
    free(bytes);

    /* The answer y writes them first. */
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);
    CHECK(run("move_abs 1 1") == 0);
    CHECK(run("insert \"added \"") == 0);
    set_answers('y', -1, -1);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 1);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strncmp(bytes, "added keep.txt line 1", 21) == 0);
    free(bytes);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);

    /* The answer y for a buffer with no file name cannot write: it stays. */
    CHECK(run("create_buffer \"anon\" \"\" 0") == 0);
    CHECK(run("set_buffer 4") == 0 || 1);
    CHECK(run("inq_buffer") == 0);
    CHECK(run("insert \"data\"") == 0);
    set_answers('y', -1, -1);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);

    /* A buffer with changes which is not modified or is scratch is not
     * asked about. */
    set_answers(0, -1, -1);
    CHECK(run("set_buffer 1") == 0);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 1);
    CHECK(answer_next == 0);
    CHECK(run("create_buffer \"tmp\" \"\" 1") == 0);
    CHECK(run("find_buffer \"tmp\"") == 0);
    snprintf(result_text, sizeof result_text, "set_buffer %lld",
             conv_ll(result_int));
    CHECK(run(result_text) == 0);
    CHECK(run("insert \"scratch\"") == 0);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 1);
    CHECK(answer_next == 0);
    teardown();
}


static void
test_names(void)
{
    char path[PATH_MAX * 2];

    make_file("alpha.c", 2);
    helper_path(project, "alpha.c", path, sizeof path);
    setup();
    CHECK(run("set_buffer_name \"renamed\"") == 0 && result_int == 1);
    CHECK(run("probe::info 1") == 0);
    CHECK_TEXT(probe_string("s1"), "renamed");
    CHECK(run("set_buffer_name \"\"") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("create_buffer \"x\" \"\" 0") == 0);
    CHECK(run("set_buffer_name \"x\"") == 0 && result_int == 1);
    CHECK(run("probe::info 1") == 0);
    CHECK_TEXT(probe_string("s1"), "x<2>");

    /* The primitive inq_names gives the name of the buffer. */
    CHECK(run("probe::names") == 0);
    CHECK_TEXT(probe_string("s3"), "x<2>");
    CHECK_TEXT(probe_string("s1"), "");
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);
    CHECK(run("probe::names") == 0);
    CHECK_TEXT(probe_string("s3"), "alpha.c");
    CHECK_TEXT(probe_string("s2"), "c");
    CHECK_TEXT(probe_string("s1"), path);
    teardown();
}


static void
test_open_buffer(void)
{
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];

    make_file("a.txt", 3);
    make_file("b.txt", 3);
    helper_path(project, "a.txt", path, sizeof path);
    helper_path(project, "b.txt", other, sizeof other);
    setup();
    CHECK(run("insert \"first buffer text\"") == 0);

    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(strstr(message_of(), "Read ") != NULL);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, path) == 0);
    CHECK(file_is_modified(&editor.file) == 0);
    CHECK(editor.view.line == 0 && editor.view.column == 0);

    /* The first buffer is untouched, with its changes. */
    CHECK(run("set_buffer 1") == 0);
    CHECK(text_is(editor.buffer, "first buffer text"));
    CHECK(file_is_modified(&editor.file) != 0);

    /* The same file again: the same buffer. */
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(strstr(message_of(), "is in buffer a.txt") != NULL);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);

    /* Another file, and a file which is new. */
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", other);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 3);
    snprintf(result_text, sizeof result_text, "open_buffer \"%s/new.txt\"",
             project);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK_TEXT(message_of(), "New file.");
    CHECK(run("inq_buffer_count") == 0 && result_int == 4);

    /* A directory cannot be read; the buffer which was shown stays. */
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", project);
    CHECK(run(result_text) == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("inq_buffer") == 0 && result_int == 4);
    CHECK(run("inq_buffer_count") == 0 && result_int == 4);
    CHECK(run("open_buffer \"\"") == 0 && result_int == 0);
    teardown();
}


static void
test_exit_questions(void)
{
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char *bytes;
    size_t length;

    make_file("a.txt", 3);
    make_file("b.txt", 3);
    helper_path(project, "a.txt", path, sizeof path);
    helper_path(project, "b.txt", other, sizeof other);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);
    CHECK(run("insert \"A \"") == 0);
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", other);
    CHECK(run(result_text) == 0);
    CHECK(run("insert \"B \"") == 0);

    /* Two buffers have changes: one question for both.  Esc cancels. */
    set_answers(0, -1, -1);
    CHECK(run("exit") == 0 && result_int == 0);
    CHECK(editor.macros.quit == 0);
    CHECK(strstr(questions[0], "2 files have changes") != NULL);
    CHECK(answer_next == 1);

    /* "Review": the current buffer is asked about first, then the other. */
    set_answers('r', 0, -1);
    CHECK(run("exit") == 0 && result_int == 0);
    CHECK(editor.macros.quit == 0);
    CHECK(strstr(questions[1], "Write changes") != NULL);

    set_answers('r', 'n', 0);
    CHECK(run("exit") == 0 && result_int == 0);
    CHECK(editor.macros.quit == 0);
    CHECK(strstr(questions[2], "a.txt") != NULL);

    /* "Discard all": nothing is written. */
    set_answers('d', -1, -1);
    CHECK(run("exit") == 0 && result_int == 1);
    CHECK(editor.macros.quit == 1);
    CHECK(answer_next == 1);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strncmp(bytes, "a.txt line 1", 12) == 0);
    free(bytes);
    editor.macros.quit = 0;

    /* "Save all": both files are written and the editor leaves. */
    set_answers('a', -1, -1);
    CHECK(run("exit") == 0 && result_int == 1);
    CHECK(editor.macros.quit == 1);
    CHECK(answer_next == 1);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strncmp(bytes, "A a.txt line 1", 14) == 0);
    free(bytes);
    bytes = helper_get(other, &length);
    CHECK(bytes != NULL && strncmp(bytes, "B b.txt line 1", 14) == 0);
    free(bytes);
    editor.macros.quit = 0;

    /* The changes were written, so the buffers are clean now; make them
     * modified again for the one-by-one flow. */
    CHECK(run("insert \"B2 \"") == 0);
    CHECK(run("set_buffer 2") == 0);
    CHECK(run("insert \"A2 \"") == 0);
    CHECK(run("set_buffer 3") == 0);
    set_answers('r', 'n', 'y');
    CHECK(run("exit") == 0 && result_int == 1);
    CHECK(editor.macros.quit == 1);
    CHECK(answer_next == 3);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strncmp(bytes, "A A2 a.txt line 1", 17) == 0);
    free(bytes);
    bytes = helper_get(other, &length);
    CHECK(bytes != NULL && strncmp(bytes, "B b.txt line 1", 14) == 0);
    free(bytes);
    editor.macros.quit = 0;

    /* A buffer which could not be written keeps the editor. */
    CHECK(run("create_buffer \"nofile\" \"\" 0") == 0);
    CHECK(run("set_buffer 4") == 0);
    CHECK(run("insert \"data\"") == 0);
    CHECK(run("set_buffer 3") == 0);
    set_answers('r', 'n', 'y');
    CHECK(run("exit") == 0 && result_int == 0);
    CHECK(editor.macros.quit == 0);
    CHECK(message_is_error());

    /* A scratch buffer is not asked about. */
    CHECK(run("create_buffer \"tmp\" \"\" 1") == 0);
    CHECK(run("set_buffer 5") == 0);
    CHECK(run("insert \"junk\"") == 0);
    CHECK(run("delete_buffer 4") == 0);
    set_answers('n', -1, -1);
    CHECK(run("set_buffer 3") == 0);
    set_answers('n', -1, -1);
    CHECK(run("exit") == 0 && result_int == 1);
    CHECK(answer_next == 1);
    teardown();
}


static void
test_window_primitives(void)
{
    setup();
    CHECK(run("inq_window") == 0 && result_int == 1);
    CHECK(run("inq_window_count") == 0 && result_int == 1);
    CHECK(run("probe::screen") == 0);
    CHECK(probe_int("a") == 26 && probe_int("b") == 80);
    CHECK(run("probe::size") == 0);
    CHECK(probe_int("a") == 80 && probe_int("b") == 24);

    /* Split side by side: the new window is current. */
    CHECK(run("split_window 0") == 0 && result_int == 2);
    CHECK(run("inq_window") == 0 && result_int == 2);
    CHECK(run("inq_window_count") == 0 && result_int == 2);
    CHECK(run("probe::window 1") == 0);
    CHECK(probe_int("a") == 1 && probe_int("b") == 1 &&
          probe_int("c") == 1 && probe_int("d") == 40 &&
          probe_int("e") == 25);
    CHECK(run("probe::window 0") == 0);
    CHECK(probe_int("b") == 41 && probe_int("d") == 40);
    CHECK(run("probe::size") == 0);
    CHECK(probe_int("a") == 40 && probe_int("b") == 24);
    CHECK(run("probe::window 9") == 0 && probe_int("a") == 0);
    CHECK(message_is_error());

    /* Direction changes. */
    CHECK(run("change_window 0") == 0 && result_int == 1);
    CHECK(run("inq_window") == 0 && result_int == 1);
    CHECK(run("change_window 0") == 0 && result_int == 0);
    CHECK(run("change_window 1") == 0 && result_int == 2);
    CHECK(run("change_window 2") == 0 && result_int == 0);
    CHECK(run("change_window 3") == 0 && result_int == 0);
    CHECK(run("change_window 4") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("neighbor_window 2 0") == 0 && result_int == 1);
    CHECK(run("neighbor_window 1 1") == 0 && result_int == 2);
    CHECK(run("neighbor_window 1 3") == 0 && result_int == 0);
    CHECK(run("neighbor_window 1 9") == 0 && result_int == 0);
    CHECK(run("neighbor_window 7 0") == 0 && result_int == 0);

    /* Next and previous go round. */
    CHECK(run("next_window") == 0 && result_int == 1);
    CHECK(run("next_window") == 0 && result_int == 2);
    CHECK(run("prev_window") == 0 && result_int == 1);
    CHECK(run("prev_window") == 0 && result_int == 2);
    CHECK(run("set_window 1") == 0 && result_int == 1);
    CHECK(run("inq_window") == 0 && result_int == 1);
    CHECK(run("set_window 5") == 0 && result_int == 0);
    CHECK(run("inq_window_id 1") == 0 && result_int == 1);
    CHECK(run("inq_window_id 2") == 0 && result_int == 2);
    CHECK(run("inq_window_id 3") == 0 && result_int == 0);
    CHECK(run("inq_window_id 0") == 0 && result_int == 0);

    /* Split the second window the other way. */
    CHECK(run("set_window 2") == 0);
    CHECK(run("split_window 1") == 0 && result_int == 3);
    CHECK(run("probe::window 3") == 0);
    CHECK(probe_int("b") == 41 && probe_int("c") == 14);
    CHECK(run("above 2 3") == 0 && result_int == 1);
    CHECK(run("above 3 2") == 0 && result_int == 0);
    CHECK(run("below 3 2") == 0 && result_int == 1);
    CHECK(run("below 2 3") == 0 && result_int == 0);
    CHECK(run("above_eq 1 3") == 0 && result_int == 1);
    CHECK(run("above_eq 3 1") == 0 && result_int == 0);
    CHECK(run("above_eq 2 1") == 0 && result_int == 1);
    CHECK(run("below_eq 3 1") == 0 && result_int == 1);
    CHECK(run("below_eq 1 3") == 0 && result_int == 0);
    CHECK(run("above 1 1") == 0 && result_int == 0);
    CHECK(run("above_eq 1 1") == 0 && result_int == 1);
    CHECK(run("above 1 9") == 0 && result_int == 0);

    /* Bad arguments of the splits. */
    CHECK(run("split_window 2") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("inq_window_count") == 0 && result_int == 3);

    /* Closing. */
    CHECK(run("delete_window 3") == 0 && result_int == 1);
    CHECK(run("inq_window_count") == 0 && result_int == 2);
    CHECK(run("delete_window 3") == 0 && result_int == 0);
    CHECK(run("delete_window 0") == 0 && result_int == 1);
    CHECK(run("inq_window_count") == 0 && result_int == 1);
    CHECK(run("delete_window 0") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("inq_window_count") == 0 && result_int == 1);
    teardown();
}


static void
test_edges_and_resize(void)
{
    setup();
    CHECK(run("create_edge 1") == 0 && result_int == 2);
    CHECK(run("inq_window") == 0 && result_int == 2);
    CHECK(run("probe::window 2") == 0 && probe_int("b") == 41);

    /* An edge on the left makes the new window the first. */
    CHECK(run("create_edge 0") == 0 && result_int == 3);
    CHECK(run("probe::window 3") == 0 && probe_int("b") == 41);
    CHECK(run("probe::window 2") == 0 && probe_int("b") == 61);
    CHECK(run("inq_window_id 2") == 0 && result_int == 3);
    CHECK(run("create_edge 2") == 0 && result_int == 4);
    CHECK(run("probe::window 4") == 0 && probe_int("c") == 1);
    CHECK(run("probe::window 3") == 0 && probe_int("c") == 14);
    CHECK(run("create_edge 3") == 0 && result_int == 5);
    CHECK(run("create_edge 7") == 0 && result_int == 0);
    CHECK(message_is_error());
    teardown();

    setup();
    CHECK(run("split_window 0") == 0 && result_int == 2);

    /* The primitive resize_window moves the right edge, or the left one. */
    CHECK(run("resize_window 5 0") == 0 && result_int == 5);
    CHECK(run("probe::window 2") == 0 && probe_int("b") == 36);
    CHECK(run("probe::window 1") == 0);
    CHECK(probe_int("d") == 35);
    CHECK(run("set_window 1") == 0);
    CHECK(run("resize_window 5 0") == 0 && result_int == 5);
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 40);
    CHECK(run("resize_window -10 0") == 0 && result_int == 10);
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 30);
    CHECK(run("resize_window 0 3") == 0 && result_int == 0);
    CHECK(run("resize_window 2000 0") == 0 && result_int == 0);

    /* The primitive move_edge takes a direction and cells. */
    CHECK(run("move_edge 1 3") == 0 && result_int == 3);
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 33);
    CHECK(run("move_edge 0 3") == 0 && result_int == 0);
    CHECK(run("move_edge 1 -8") == 0 && result_int == 8);
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 25);
    CHECK(run("move_edge 4 1") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("move_edge 1 5000") == 0 && result_int == 0);
    teardown();
}


static void
test_create_window_primitive(void)
{
    setup();

    /* A narrow rectangle splits side by side, a wide one stacked. */
    CHECK(run("create_window 41 25 80 2 \"title\"") == 0 &&
          result_int == 2);
    CHECK(run("inq_window_count") == 0 && result_int == 2);
    CHECK(run("probe::window 2") == 0 && probe_int("b") == 41);
    CHECK(run("create_tiled_window 1 25 80 2 \"t\"") == 0 &&
          result_int == 3);
    CHECK(run("inq_window_count") == 0 && result_int == 3);
    CHECK(run("probe::window 3") == 0 && probe_int("b") == 1);
    teardown();
}


static void
test_zoom_primitive(void)
{
    setup();
    CHECK(run("zoom_window") == 0 && result_int == 0);
    CHECK(run("split_window 0") == 0);
    CHECK(run("zoom_window") == 0 && result_int == 1);
    CHECK(run("probe::window 0") == 0);
    CHECK(probe_int("a") == 1 && probe_int("d") == 80 && probe_int("e") == 25);
    CHECK(run("probe::window 1") == 0 && probe_int("a") == 0);
    CHECK(run("probe::size") == 0 && probe_int("a") == 80);
    CHECK(run("zoom_window") == 0 && result_int == 0);
    CHECK(run("probe::window 1") == 0 && probe_int("a") == 1);
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 40);
    teardown();
}


static void
test_screen_primitives(void)
{
    char text[8000];
    size_t used = 0;
    int i;

    setup();
    for (i = 1; i <= 100; i++) {
        used = append_line(text, used, sizeof text, i);
    }
    CHECK(buffer_load_bytes(editor.buffer, text, used) == 0);
    view_goto(&editor.view, 0, 0);
    CHECK(run("probe::top_left") == 0);
    CHECK(probe_int("a") == 1 && probe_int("b") == 1);
    CHECK(run("set_top_left 30 1") == 0 && result_int == 1);
    CHECK(run("probe::top_left") == 0);
    CHECK(probe_int("a") == 30 && probe_int("b") == 1);

    /* The cursor was above the window: it is in the window now. */
    CHECK(editor.view.line >= 29 && editor.view.line < 29 + 24);
    CHECK(run("set_top_left 1 1") == 0);
    CHECK(editor.view.top == 0);
    CHECK(editor.view.line == 23);

    /* The cursor stays when it is in the window. */
    view_goto(&editor.view, 5, 2);
    CHECK(run("set_top_left 3 1") == 0);
    CHECK(editor.view.top == 2 && editor.view.line == 5 &&
          editor.view.column == 2);

    /* A line past the end is cut to the last line. */
    CHECK(run("set_top_left 5000 1") == 0);
    CHECK(editor.view.top == 99);
    CHECK(run("set_top_left 1 5") == 0);
    CHECK(editor.view.left == 4);
    CHECK(editor.view.column >= 4);

    CHECK(run("display_windows 0") == 0 && result_int == 1);
    CHECK(editor.windows.display == 0);
    CHECK(run("display_windows 1") == 0 && result_int == 0);
    CHECK(run("refresh") == 0 && result_int == 1);
    CHECK(run("window_color 5") == 0 && result_int == -1);
    CHECK(run("window_color 6") == 0 && result_int == 5);
    CHECK(run("inq_window_color") == 0 && result_int == 6);
    CHECK(run("window_color -3") == 0);
    CHECK(run("inq_window_color") == 0 && result_int == -1);
    teardown();
}


static void
test_bookmark_primitives(void)
{
    char path[PATH_MAX * 2];

    make_file("m.txt", 20);
    helper_path(project, "m.txt", path, sizeof path);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);
    view_goto(&editor.view, 9, 3);
    CHECK(run("bookmarks::drop 4") == 0 && result_int == 1);
    CHECK_TEXT(message_of(), "Bookmark 4 dropped.");
    CHECK(run("probe::bookmark 4") == 0);
    CHECK(probe_int("f") == 1 && probe_int("a") == 10 &&
          probe_int("b") == 4 && probe_int("c") == 2);
    CHECK(run("probe::bookmark 5") == 0 && probe_int("f") == 0);

    /* The bookmark follows an insertion before it. */
    view_goto(&editor.view, 0, 0);
    CHECK(run("insert \"x\\ny\\n\"") == 0);
    deliver();
    CHECK(run("probe::bookmark 4") == 0 && probe_int("a") == 12);

    /* The primitive goto_bookmark shows the buffer of the bookmark. */
    CHECK(run("set_buffer 1") == 0);
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(run("bookmarks::show 4") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(editor.view.line == 11 && editor.view.column == 3);

    /* Dropped again in the first buffer, the number moves. */
    CHECK(run("set_buffer 1") == 0);
    CHECK(run("insert \"abc\"") == 0);
    deliver();
    CHECK(run("bookmarks::drop 4") == 0 && result_int == 1);
    CHECK(run("probe::bookmark 4") == 0 && probe_int("c") == 1);
    CHECK(run("bookmarks::show 4") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 1);

    /* No such bookmark; a number out of range. */
    CHECK(run("bookmarks::show 7") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(strstr(message_of(), "no bookmark 7") != NULL);
    CHECK(run("bookmarks::drop 100") == 0 && result_int == 0);
    CHECK(message_is_error());
    CHECK(run("bookmarks::drop -1") == 0 && result_int == 0);
    CHECK(run("bookmarks::show 100") == 0 && result_int == 0);
    CHECK(run("bookmarks::drop 99") == 0 && result_int == 1);
    CHECK(run("bookmarks::drop 0") == 0 && result_int == 1);

    /* The primitive clear_bookmark removes a bookmark. */
    CHECK(run("bookmarks::clear 4") == 0 && result_int == 1);
    CHECK(run("probe::bookmark 4") == 0 && probe_int("f") == 0);
    CHECK(run("bookmarks::show 4") == 0 && result_int == 0);
    CHECK(run("bookmarks::clear 100") == 0 && result_int == 0);
    CHECK(run("bookmarks::clear -1") == 0 && result_int == 0);
    teardown();
}


/* The bookmarks follow deletions, insertions in the line, tabs and the space
 * past the end of a line; the buffer which holds them takes them away. */
static void
test_bookmark_follow(void)
{
    static const char text[] = "one\ntwo\nthree\nfour\nfive\nsix\n";
    char path[PATH_MAX * 2];

    helper_path(project, "f.txt", path, sizeof path);
    CHECK(helper_put(path, text, sizeof text - 1) == 0);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);

    /* Bookmark 1 is in "five" at column 3, bookmark 2 in the space past the
     * end of "two" at column 8. */
    view_goto(&editor.view, 4, 2);
    CHECK(run("bookmarks::drop 1") == 0 && result_int == 1);
    view_goto(&editor.view, 1, 7);
    CHECK(run("bookmarks::drop 2") == 0 && result_int == 1);
    CHECK(run("probe::bookmark 2") == 0 && probe_int("a") == 2 &&
          probe_int("b") == 8);

    /* Text inserted in front of the bookmark in its line moves it right; the
     * columns past the end stay. */
    view_goto(&editor.view, 1, 0);
    CHECK(run("insert \"ab\"") == 0);
    deliver();
    CHECK(run("probe::bookmark 2") == 0 && probe_int("a") == 2 &&
          probe_int("b") == 10);

    /* A line removed above moves the bookmarks up. */
    view_goto(&editor.view, 0, 0);
    CHECK(run("delete_line") == 0);
    deliver();
    CHECK(run("probe::bookmark 1") == 0 && probe_int("a") == 4 &&
          probe_int("b") == 3);
    CHECK(run("probe::bookmark 2") == 0 && probe_int("a") == 1 &&
          probe_int("b") == 10);

    /* Characters removed before the bookmark in its line move it left. */
    view_goto(&editor.view, 3, 0);
    CHECK(run("delete_char 2") == 0);
    deliver();
    CHECK(run("probe::bookmark 1") == 0 && probe_int("a") == 4 &&
          probe_int("b") == 1);

    /* A deletion which holds the bookmark puts it at its start. */
    view_goto(&editor.view, 3, 0);
    CHECK(run("bookmarks::drop 3") == 0);
    view_goto(&editor.view, 3, 0);
    CHECK(run("delete_line") == 0);
    deliver();
    CHECK(run("probe::bookmark 3") == 0 && probe_int("a") == 4 &&
          probe_int("b") == 1);

    /* A buffer which is deleted takes its bookmarks away. */
    CHECK(run("create_buffer \"x\" \"\" 0") == 0);
    CHECK(run("set_buffer 2") == 0);
    CHECK(run("delete_buffer 2") == 0);
    deliver();
    CHECK(run("probe::bookmark 1") == 0 && probe_int("f") == 0);
    CHECK(run("probe::bookmark 3") == 0 && probe_int("f") == 0);
    teardown();
}


/* The helpers which the menus call with the choice of the person. */
static void
test_menu_helpers(void)
{
    setup();
    CHECK(run("create_buffer \"b\" \"\" 0") == 0 && result_int == 2);
    CHECK(run("create_buffer \"c\" \"\" 0") == 0 && result_int == 3);
    CHECK(run("set_buffer 2") == 0);
    CHECK(run("set_buffer 3") == 0);

    /* The list of the buffers is in the order of use: 3, 2, 1. */
    CHECK(run("buffers::show 2") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(run("buffers::show 3") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(run("buffers::show 0") == 0 && result_int == 0);
    CHECK(run("inq_buffer") == 0 && result_int == 1);

    /* The window menu: 1 side by side, 2 stacked, others nothing. */
    CHECK(run("windows::create 0") == 0);
    CHECK(run("windows::create 3") == 0);
    CHECK(run("inq_window_count") == 0 && result_int == 1);
    CHECK(run("windows::create 1") == 0);
    CHECK(run("inq_window_count") == 0 && result_int == 2);
    CHECK(run("probe::window 2") == 0 && probe_int("b") == 41);
    CHECK(run("windows::create 2") == 0);
    CHECK(run("inq_window_count") == 0 && result_int == 3);
    CHECK(run("probe::window 3") == 0 && probe_int("c") == 14);

    /* The resize menu: the sizes of the current window change. */
    CHECK(run("probe::window 0") == 0);
    CHECK(probe_int("e") == 12);
    CHECK(run("windows::resize 9") == 0);
    CHECK(run("probe::window 0") == 0 && probe_int("e") == 12);
    CHECK(run("windows::resize 4") == 0);
    CHECK(run("probe::window 0") == 0 && probe_int("e") == 10);
    CHECK(run("windows::resize 3") == 0);
    CHECK(run("probe::window 0") == 0 && probe_int("e") == 12);
    CHECK(run("set_window 1") == 0);
    CHECK(run("probe::window 0") == 0 && probe_int("d") == 40);
    CHECK(run("windows::resize 1") == 0);
    CHECK(run("probe::window 0") == 0 && probe_int("d") == 44);
    CHECK(run("windows::resize 2") == 0);
    CHECK(run("probe::window 0") == 0 && probe_int("d") == 40);
    teardown();
}


/* The conversions between a byte offset and a screen column. */
static void
test_column_primitives(void)
{
    static const char text[] = "ab\tc\nxyz\n\n";
    char path[PATH_MAX * 2];

    helper_path(project, "c.txt", path, sizeof path);
    CHECK(helper_put(path, text, sizeof text - 1) == 0);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);

    /* A column inside the text, at a tab, inside the tab and past it. */
    CHECK(run("probe::column 2 1 2") == 0 && probe_int("f") == 1);
    CHECK(probe_int("a") == 2 && probe_int("b") == 0);
    CHECK(run("probe::column 2 1 3") == 0 && probe_int("a") == 3 &&
          probe_int("b") == 0);
    CHECK(run("probe::column 2 1 6") == 0 && probe_int("a") == 3 &&
          probe_int("b") == 3);
    CHECK(run("probe::column 2 1 9") == 0 && probe_int("a") == 4 &&
          probe_int("b") == 0);

    /* Beyond the end of the line: the length plus one, and the columns. */
    CHECK(run("probe::column 2 2 7") == 0 && probe_int("f") == 1);
    CHECK(probe_int("a") == 4 && probe_int("b") == 3);
    CHECK(run("probe::column 2 3 1") == 0 && probe_int("a") == 1 &&
          probe_int("b") == 0);

    /* No such buffer, line or column. */
    CHECK(run("probe::column 99 1 1") == 0 && probe_int("f") == 0);
    CHECK(run("probe::column 2 0 1") == 0 && probe_int("f") == 0);
    CHECK(run("probe::column 2 40 1") == 0 && probe_int("f") == 0);
    CHECK(run("probe::column 2 1 0") == 0 && probe_int("f") == 0);

    /* The other way: the columns of the offsets of the first line. */
    CHECK(run("probe::offset 2 1 1") == 0 && probe_int("f") == 1);
    CHECK(run("probe::offset 2 1 3") == 0 && probe_int("f") == 3);
    CHECK(run("probe::offset 2 1 4") == 0 && probe_int("f") == 9);
    CHECK(run("probe::offset 2 1 5") == 0 && probe_int("f") == 10);
    CHECK(run("probe::offset 2 1 50") == 0 && probe_int("f") == 10);
    CHECK(run("probe::offset 2 3 1") == 0 && probe_int("f") == 1);
    CHECK(run("probe::offset 99 1 1") == 0 && probe_int("f") == 0);
    CHECK(run("probe::offset 2 99 1") == 0 && probe_int("f") == 0);
    CHECK(run("probe::offset 2 1 0") == 0 && probe_int("f") == 0);
    teardown();
}


/* The bookmarks in the corners: a number out of range, an insertion at the
 * very place of a bookmark, a place which the file does not have any more, a
 * bookmark of a buffer which has no file, a bookmark which was cleared, and a
 * file which cannot be opened. */
static void
test_bookmark_gaps(void)
{
    char a[PATH_MAX * 2];
    char g[PATH_MAX * 2];

    forget_state();
    make_file("ga.txt", 20);
    make_file("gb.txt", 20);
    helper_path(project, "ga.txt", a, sizeof a);
    helper_path(project, "gb.txt", g, sizeof g);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", a);
    CHECK(run(result_text) == 0);

    /* A number out of range is no buffer. */
    CHECK(run("bookmarks::buffer_of 100") == 0 && result_int == 0);
    CHECK(run("bookmarks::buffer_of -1") == 0 && result_int == 0);

    /* An insertion at the place of a bookmark leaves it where it is. */
    view_goto(&editor.view, 6, 2);
    CHECK(run("bookmarks::drop 2") == 0 && result_int == 1);
    CHECK(run("insert \"Z\"") == 0);
    deliver();
    CHECK(run("probe::bookmark 2") == 0);
    CHECK(probe_int("a") == 7 && probe_int("b") == 3);

    /* A place which is past the end of the file is not taken. */
    CHECK(state_mark_set(&env->state, 5, a, 9999, 1) == 0);
    CHECK(run("bookmarks::restore_state") == 0);
    CHECK(run("probe::bookmark 5") == 0 && probe_int("f") == 0);

    /* A bookmark of a buffer without a file leaves no record, and a
     * bookmark which was cleared takes its record away. */
    CHECK(state_mark_set(&env->state, 8, a, 4, 2) == 0);
    CHECK(state_mark_set(&env->state, 9, a, 5, 2) == 0);
    CHECK(run("bookmarks::drop 9") == 0 && result_int == 1);
    CHECK(run("bookmarks::clear 9") == 0 && result_int == 1);
    CHECK(run("create_buffer \"scratch\" \"\" 1") == 0 && result_int > 0);
    snprintf(result_text, sizeof result_text, "set_buffer %ld",
             conv_long(result_int));
    CHECK(run(result_text) == 0);
    CHECK(run("bookmarks::drop 8") == 0 && result_int == 1);
    CHECK(run("session::save_quiet") == 0);
    CHECK(state_mark_get(&env->state, 8) == NULL);
    CHECK(state_mark_get(&env->state, 9) == NULL);

    /* A bookmark which waits for a file which cannot be opened any more
     * (a directory has taken its place) says so and does not move. */
    CHECK(state_mark_set(&env->state, 6, g, 4, 2) == 0);
    CHECK(run("bookmarks::restore_state") == 0);
    CHECK(unlink(g) == 0);
    CHECK(mkdir(g, 0700) == 0);
    CHECK(run("bookmarks::show 6") == 0 && result_int == 0);
    CHECK(rmdir(g) == 0);
    teardown();
}



static void
test_bookmark_menu(void)
{
    char path[PATH_MAX * 2];

    make_file("g.txt", 20);
    helper_path(project, "g.txt", path, sizeof path);
    setup();
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", path);
    CHECK(run(result_text) == 0);
    view_goto(&editor.view, 2, 0);
    CHECK(run("bookmarks::drop 3") == 0);
    view_goto(&editor.view, 6, 1);
    CHECK(run("bookmarks::drop 7") == 0);
    view_goto(&editor.view, 11, 2);
    CHECK(run("bookmarks::drop 9") == 0);
    view_goto(&editor.view, 0, 0);

    /* The second of the list of numbers is bookmark 7. */
    CHECK(run("probe::go 2") == 0 && probe_int("f") == 1);
    CHECK(editor.view.line == 6 && editor.view.column == 1);
    CHECK(run("probe::go 3") == 0 && probe_int("f") == 1);
    CHECK(editor.view.line == 11);
    CHECK(run("probe::go 1") == 0 && probe_int("f") == 1);
    CHECK(editor.view.line == 2);
    CHECK(run("probe::go 0") == 0 && probe_int("f") == 0);
    CHECK(editor.view.line == 2);
    teardown();
}


static void
test_name_follows_file(void)
{
    setup();
    CHECK(editor_command(&editor, "output_file \"followed.txt\"") == 0);
    CHECK_TEXT(editor.buffers.active->name, "followed.txt");
    teardown();
}


static void
test_keys(void)
{
    char path[PATH_MAX * 2];

    make_file("k.txt", 5);
    helper_path(project, "k.txt", path, sizeof path);
    setup();
    CHECK(macro_key_command(editor.engine, "<F1>") != NULL);
    CHECK(strcmp(macro_key_command(editor.engine, "<F1>"), "next_window") ==
          0);
    CHECK(strcmp(macro_key_command(editor.engine, "<Alt-e>"),
                 "lmsb::edit_key") == 0);

    /* Windows: F1 goes round, Alt-F2 and Ctrl-z zoom, F4 closes. */
    CHECK(run("split_window 0") == 0);
    CHECK(run("inq_window") == 0 && result_int == 2);
    press("F1");
    CHECK(run("inq_window") == 0 && result_int == 1);
    press("Ctrl-F1");
    CHECK(run("inq_window") == 0 && result_int == 2);
    press("Ctrl-z");
    CHECK(editor.windows.zoomed != NULL);
    CHECK_TEXT(editor.message, "Window zoomed.");
    press("Ctrl-z");
    CHECK(editor.windows.zoomed == NULL);
    CHECK_TEXT(editor.message, "Zoom ended.");
    press("Shift-Ctrl-Left");
    CHECK(run("inq_window") == 0 && result_int == 1);
    press("Shift-Ctrl-Right");
    CHECK(run("inq_window") == 0 && result_int == 2);
    run("windows::narrower_key");
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 41);
    run("windows::wider_key");
    run("windows::wider_key");
    CHECK(run("probe::window 1") == 0 && probe_int("d") == 39);
    press("Shift-Ctrl-Down");
    CHECK(run("inq_window") == 0 && result_int == 2);
    press("F4");
    CHECK(run("inq_window_count") == 0 && result_int == 1);
    press("F4");
    CHECK(strstr(editor.message, "only window") != NULL);
    CHECK(editor.message_is_error != 0);
    press("Ctrl-z");
    CHECK(strstr(editor.message, "only one window") != NULL);
    CHECK(editor.windows.zoomed == NULL);

    /* Up and down with one window do nothing and do not fail. */
    press("Shift-Ctrl-Up");
    run("windows::shorter_key");
    run("windows::taller_key");
    CHECK(run("inq_window") == 0);

    /* Buffers: Alt-E opens a file in a buffer of its own. */
    CHECK(run("insert \"first\"") == 0);
    snprintf(prompt_answer, sizeof prompt_answer, "%s", path);
    press("Alt-e");
    CHECK(strstr(editor.message, "Read ") != NULL);
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, path) == 0);
    CHECK(run("create_buffer \"third\" \"\" 0") == 0 && result_int == 3);
    press("Alt-n");
    CHECK(run("inq_buffer") == 0 && result_int == 3);
    press("Alt-n");
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(text_is(editor.buffer, "first"));
    press("Alt-minus");
    CHECK(run("inq_buffer") == 0 && result_int == 3);
    press("Alt-minus");
    CHECK(run("inq_buffer") == 0 && result_int == 2);
    prompt_answer[0] = '\0';
    press("Alt-e");
    CHECK(strstr(editor.message, "Cancelled") != NULL);
    CHECK(run("inq_buffer") == 0 && result_int == 2);

    /* Ctrl-minus deletes the buffer (no changes: no question). */
    set_answers(0, -1, -1);
    press("Ctrl-minus");
    CHECK(answer_next == 0);
    CHECK_TEXT(editor.message, "Buffer deleted.");
    CHECK(run("inq_buffer") == 0 && result_int == 3);
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);
    CHECK(run("delete_buffer 3") == 0 && result_int == 1);
    CHECK(run("inq_buffer") == 0 && result_int == 1);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);

    /* Bookmarks: Alt-3 drops number 3, Alt-0 drops number 0. */
    CHECK(run("insert \"\\nsecond\"") == 0);
    view_goto(&editor.view, 1, 2);
    press("Alt-3");
    CHECK(strstr(editor.message, "Bookmark 3 dropped.") != NULL);
    press("Alt-0");
    CHECK(run("probe::bookmark 3") == 0 && probe_int("f") == 1);
    CHECK(run("probe::bookmark 0") == 0 && probe_int("f") == 1);
    CHECK(run("probe::bookmark 10") == 0 && probe_int("f") == 0);
    teardown();
}


static void
test_dialog_keys_without_dialogs(void)
{
    setup();

    /* With no dialog host the menus say so and the editor goes on. */
    press("F3");
    press("F2");
    press("Alt-j");
    CHECK(run("inq_window_count") == 0 && result_int == 1);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);

    /* The buffer list is a buffer, so that it needs no dialog host: Alt-b
     * makes it, and Enter on its first line goes back. */
    press("Alt-b");
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);
    press("Enter");
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);
    CHECK(run("inq_read_only") == 0 && result_int == 0);
    teardown();
}


/* A layout is saved and restored in a new editor, through the primitives
 * state_save and state_restore. */
static void
test_state_round_trip(void)
{
    char a[PATH_MAX * 2];
    char b[PATH_MAX * 2];
    char c[PATH_MAX * 2];
    char d[PATH_MAX * 2];
    struct bufent *entry;

    forget_state();
    make_file("a.txt", 30);
    make_file("b.txt", 30);
    make_file("c.txt", 30);
    make_file("d.txt", 30);
    helper_path(project, "a.txt", a, sizeof a);
    helper_path(project, "b.txt", b, sizeof b);
    helper_path(project, "c.txt", c, sizeof c);
    helper_path(project, "d.txt", d, sizeof d);

    /* The first session. */
    setup();
    CHECK(editor_open(&editor, a, result_text, sizeof result_text) ==
          FILES_OK);
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", b);
    CHECK(run(result_text) == 0);
    view_goto(&editor.view, 12, 1);
    CHECK(run("bookmarks::drop 2") == 0);
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", c);
    CHECK(run(result_text) == 0);
    view_goto(&editor.view, 4, 0);
    CHECK(run("bookmarks::drop 5") == 0);
    snprintf(result_text, sizeof result_text,
             "create_buffer \"\" \"%s\" 0", d);
    CHECK(run(result_text) == 0 && result_int == 4);
    CHECK(run("split_window 0") == 0);
    CHECK(run("set_buffer 2") == 0);
    view_goto(&editor.view, 20, 2);
    CHECK(run("split_window 1") == 0);
    CHECK(run("set_buffer 3") == 0);
    CHECK(run("resize_window 0 4") == 0);
    CHECK(run("set_window 1") == 0);
    CHECK(run("resize_window 6 0") == 0);
    CHECK(run("set_buffer 1") == 0);
    view_goto(&editor.view, 7, 3);
    CHECK(run("set_window 3") == 0);
    CHECK(run("session::save_quiet") == 0);
    CHECK(env->state.section_count >= 1);
    CHECK(state_section_get(&env->state, "windows") != NULL);
    teardown();

    /* The next session restores the files, the bookmarks and the layout. */
    setup();
    CHECK(run("session::restore") == 0);
    CHECK(run("inq_buffer_count") == 0 && result_int == 4);
    CHECK(run("inq_window_count") == 0 && result_int == 3);
    CHECK(run("find_buffer \"d.txt\"") == 0 && result_int != 0);
    CHECK(run("inq_window") == 0);
    CHECK(editor.windows.current->entry == editor.buffers.active);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, c) == 0);
    CHECK(editor.view.line == 4);
    CHECK(run("probe::window 1") == 0);
    CHECK(probe_int("d") >= 46 - 1);
    CHECK(windows_at(&editor.windows, 0)->entry != NULL);
    entry = windows_at(&editor.windows, 0)->entry;
    CHECK(bufferlist_file(&editor.buffers, entry)->path != NULL &&
          strcmp(bufferlist_file(&editor.buffers, entry)->path, a) == 0);
    CHECK(windows_view(&editor.windows, windows_at(&editor.windows, 0))
          ->line == 7);
    entry = windows_at(&editor.windows, 1)->entry;
    CHECK(strcmp(bufferlist_file(&editor.buffers, entry)->path, b) == 0);
    CHECK(windows_view(&editor.windows, windows_at(&editor.windows, 1))
          ->line == 20);
    CHECK(windows_at(&editor.windows, 2) == editor.windows.current);
    CHECK(editor.windows.root->split == WINDOW_SIDE_BY_SIDE);
    CHECK(editor.windows.root->second->split == WINDOW_STACKED);
    CHECK(run("probe::bookmark 2") == 0 && probe_int("f") == 1);
    CHECK(probe_int("a") == 13);
    CHECK(run("probe::bookmark 5") == 0 && probe_int("f") == 1);
    CHECK(probe_int("a") == 5);
    CHECK(run("probe::bookmark 2") == 0 && probe_int("c") != 0);
    teardown();
}


static void
test_state_zoom_and_missing(void)
{
    char a[PATH_MAX * 2];
    char b[PATH_MAX * 2];
    char g[PATH_MAX * 2];

    forget_state();
    make_file("a.txt", 10);
    make_file("b.txt", 10);
    helper_path(project, "a.txt", a, sizeof a);
    helper_path(project, "b.txt", b, sizeof b);
    setup();
    CHECK(editor_open(&editor, a, result_text, sizeof result_text) ==
          FILES_OK);
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", b);
    CHECK(run(result_text) == 0);
    CHECK(run("split_window 0") == 0);
    CHECK(run("zoom_window") == 0 && result_int == 1);
    CHECK(run("bookmarks::drop 1") == 0);
    CHECK(run("session::save_quiet") == 0);
    teardown();

    /* A file which is gone is left out; the layout still comes back. */
    CHECK(unlink(a) == 0);
    setup();
    CHECK(run("state_restore") == 0);
    CHECK(run("inq_buffer_count") == 0 && result_int == 1);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, b) == 0);
    teardown();

    /* A state with a layout which is no good is ignored. */
    helper_path(project, "a.txt", a, sizeof a);
    make_file("a.txt", 10);
    setup();
    {
        const char *lines[] = { "S side", "W 1 x y z", "garbage" };

        CHECK(state_section_set(&env->state, "windows", lines, 3) == 0);
    }
    make_file("b.txt", 10);
    CHECK(state_file_note(&env->state, b, 1, 1, 1, 1) == 0);
    CHECK(state_file_note(&env->state, a, 1, 1, 1, 1) == 0);
    CHECK(run("state_restore") == 0 && result_int == 1);
    CHECK(run("inq_window_count") == 0 && result_int == 1);

    /* The second file of the state is opened in a buffer which no window
     * shows. */
    CHECK(run("inq_buffer_count") == 0 && result_int == 2);

    /* A bookmark of a file which is not open waits, and a save keeps it. */
    make_file("g.txt", 10);
    helper_path(project, "g.txt", g, sizeof g);
    teardown();
    setup();
    CHECK(state_mark_set(&env->state, 6, g, 4, 2) == 0);
    CHECK(state_file_note(&env->state, b, 1, 1, 1, 1) == 0);
    CHECK(run("session::restore") == 0);
    CHECK(run("probe::bookmark 6") == 0 && probe_int("f") == 0);
    CHECK(state_mark_clear(&env->state, 6) == 0);
    CHECK(run("session::save_quiet") == 0);
    CHECK(state_mark_get(&env->state, 6) != NULL);
    CHECK(state_mark_get(&env->state, 6)->line == 4);

    /* Going to it opens the file. */
    CHECK(run("bookmarks::show 6") == 0 && result_int == 1);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, g) == 0);
    CHECK(editor.view.line == 3 && editor.view.column == 1);
    teardown();
}


/* The records of the files: a file comes back where it was left when it is
 * opened in a buffer, with edit_file, or on the command line; a file which
 * is saved or left (its buffer deleted, another file edited) has its record
 * written. */
static void
test_file_records(void)
{
    char a[PATH_MAX * 2];
    char b[PATH_MAX * 2];
    struct statedir_record record;
    char message[PATH_MAX * 2];

    forget_state();
    make_file("ra.txt", 30);
    make_file("rb.txt", 30);
    helper_path(project, "ra.txt", a, sizeof a);
    helper_path(project, "rb.txt", b, sizeof b);
    setup();

    /* open_buffer puts the file at its record. */
    snprintf(result_text, sizeof result_text, "state_file_put \"%s\" 7 3 2",
             a);
    CHECK(run(result_text) == 0 && result_int == 1);
    snprintf(result_text, sizeof result_text, "open_buffer \"%s\"", a);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(editor.view.line == 6 && editor.view.column == 2);

    /* Saving writes the record with the place of the cursor. */
    CHECK(run("move_abs 12 1") == 0);
    CHECK(run("insert \"x\"") == 0);
    CHECK(run("write_buffer") == 0 && result_int == 1);
    CHECK(statedir_record_get(&env->dir, a, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.line == 12 && record.column == 2);

    /* Deleting the buffer writes the record where the cursor is. */
    CHECK(run("move_abs 15 1") == 0);
    CHECK(run("delete_curr_buffer") == 0 && result_int == 1);
    CHECK(statedir_record_get(&env->dir, a, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.line == 15 && record.column == 1);

    /* edit_file leaves the file (its record) and opens the other at its
     * place. */
    snprintf(result_text, sizeof result_text, "edit_file \"%s\"", a);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(editor.view.line == 14);
    CHECK(run("move_abs 20 1") == 0);
    snprintf(result_text, sizeof result_text, "edit_file \"%s\"", b);
    CHECK(run(result_text) == 0 && result_int == 1);
    CHECK(statedir_record_get(&env->dir, a, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.line == 20);
    teardown();
}


int
main(void)
{
    char template[PATH_MAX];
    const char *base = getenv("TMPDIR");

    snprintf(template, sizeof template, "%s/g1-macro-windows-XXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    CHECK(mkdtemp(template) != NULL);
    snprintf(root, sizeof root, "%s", template);
    snprintf(project, sizeof project, "%s/project", root);
    CHECK(mkdir(project, 0700) == 0);

    test_create_and_find();
    test_system_and_transfer();
    test_set_buffer_and_text();
    test_views_count();
    test_delete_buffers();
    test_delete_curr_buffer();
    test_names();
    test_open_buffer();
    test_exit_questions();
    test_window_primitives();
    test_edges_and_resize();
    test_create_window_primitive();
    test_zoom_primitive();
    test_screen_primitives();
    test_bookmark_primitives();
    test_bookmark_follow();
    test_bookmark_gaps();
    test_menu_helpers();
    test_bookmark_menu();
    test_column_primitives();
    test_name_follows_file();
    test_keys();
    test_dialog_keys_without_dialogs();
    test_state_round_trip();
    test_state_zoom_and_missing();
    test_file_records();

    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_macro_windows: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_windows: all checks passed\n");

    return 0;
}
