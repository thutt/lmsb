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
 * Unit test of the autosave module (macros/autosave.cb), run through the
 * engine of an editor with a clock which the test moves: the name of a
 * recovery file, the settings, the idle time and the forced interval, removal
 * after a save, failures (the old recovery file stays whole and the retry
 * waits), the recovery file which waits at the next start, recovering it, and
 * the removal of the recovery files at a normal exit.  The events of the editor
 * are delivered as the main loop does, the timer of the module is not waited
 * for: the test runs the command of the timer itself.  No display is needed,
 * nothing waits and the real clock is never read.
 */

#define _POSIX_C_SOURCE 200809L

#include "buffer.h"
#include "check.h"
#include "config.h"
#include "conv.h"
#include "cursor.h"
#include "editor.h"
#include "macro_config.h"
#include "macro_core.h"
#include "macro_keys.h"
#include "screen.h"
#include "session_helpers.h"

#include <fcntl.h>
#include <time.h>

static char root[PATH_MAX];
static char config_path[PATH_MAX];
static char project[PATH_MAX];
static char directory[PATH_MAX];
static char state_root[PATH_MAX];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct session_places places;
static char text_result[2048];
static int64_t int_result;

/* The time of the editor, in seconds: date, time and clock_ms of the macros
 * read it, and so does the clock of the keys (inq_idle_time). */
static time_t fixed_time;

static const char helper_module[] =
    "module t {\n"
    "    int unnamed(void)\n"
    "    {\n"
    "        int id;\n"
    "        id = create_buffer(\"scratch\", \"\", 0);\n"
    "        set_buffer(id);\n"
    "        insert(\"abc\");\n"
    "        return id;\n"
    "    }\n"
    "    int current(void)\n"
    "    {\n"
    "        return inq_buffer();\n"
    "    }\n"
    "}\n";


/* The answer of the person to a question of the editor: never save. */
static int
answer_no(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(question);
    LMSB_UNUSED(choices);

    return 'n';
}


/* The answer of the person to a question of the editor: Esc, which leaves the
 * question for later. */
static int
answer_esc(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(question);
    LMSB_UNUSED(choices);

    return 0;
}


static long
key_clock(void *context)
{
    LMSB_UNUSED(context);

    return fixed_time;
}


/* Run a command (a macro or a primitive with its arguments).  The result
 * goes to text_result and int_result. */
static int
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    macro_message_clear(editor.engine);
    status = macro_execute(editor.engine, command, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    int_result = RESULT_IS_NUMBER(result) ? result.i : 0;
    snprintf(text_result, sizeof text_result, "%s",
             result.type == MACRO_STRING ? result.s : "");
    macro_value_clear(&result);

    return status;
}


static const char *
message_of(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    return count > 0 ? macro_message_text(editor.engine, count - 1,
                                          &is_error) : "";
}


static int
message_is_error(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    if (count > 0) {
        macro_message_text(editor.engine, count - 1, &is_error);
    }

    return is_error;
}


/* Make an editor with the macros of the source tree, the configuration text
 * and the module started: the events are registered. */
static void
setup(const char *config_text)
{
    struct macro_error error;

    fixed_time = 1000000;
    CHECK(config_make_path(root) == 0);
    CHECK(helper_put(config_path, config_text, strlen(config_text)) == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    editor.macros.clock = &fixed_time;
    editor.macros.ask = answer_no;
    macro_keys_set_clock(&editor.keys, key_clock, NULL);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.state_override = state_root;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    macro_config_attach(env);
    CHECK(macro_load_string(editor.engine, "t.cb", helper_module,
                            strlen(helper_module), &error) == 0);
    CHECK(run("autosave::start") == 0);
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


/* The configuration text which names the recovery directory. */
static void
config_with(char *text, size_t size, const char *more)
{
    snprintf(text, size, "autosave::dir = %s\n%s", directory, more);
}


/* Deliver the events which wait, as the main loop does. */
static void
deliver(void)
{
    editor_events_run(&editor, 1000);
}


/* The time passes by this many seconds. */
static void
advance(time_t seconds)
{
    fixed_time += seconds;
}


/* The person pressed a key now. */
static void
touch(void)
{
    macro_keys_note(&editor.keys, "a", "a", 0);
}


/* Type something at the end of the current buffer, then deliver the events. */
static void
type(const char *text)
{
    size_t line = 0;
    size_t offset = 0;

    buffer_end_position(editor.buffer, &line, &offset);
    CHECK(buffer_insert(editor.buffer, line, offset, text,
                        strlen(text)) == 0);
    touch();
    deliver();
}


/* Open the file in the project directory (made with the text if the text is
 * not NULL), and give its path. */
static void
open_file(const char *name, const char *text, char *path)
{
    char note[300];

    helper_path(project, name, path, PATH_MAX);
    if (text != NULL) {
        CHECK(helper_put(path, text, strlen(text)) == 0);
    }
    CHECK(editor_open(&editor, path, note, sizeof note) != FILES_ERROR);
    deliver();
}


/* The path of the recovery file of a path, by the module. */
static void
recovery_of(const char *path, char *out)
{
    char command[PATH_MAX * 2];

    snprintf(command, sizeof command, "autosave::recovery_path \"%s\"", path);
    CHECK(run(command) == 0);
    snprintf(out, PATH_MAX * 2, "%s", text_result);
}


/* Run the command of the timer, as the main loop does after a second. */
static void
tick(void)
{
    CHECK(run("autosave::tick 1") == 0);
}


/* Run autosave::pending for the current buffer; the path or "" is in
 * text_result. */
static void
pending(void)
{
    char command[64];

    CHECK(run("t::current") == 0);
    snprintf(command, sizeof command, "autosave::pending %d",
             conv_int(int_result));
    CHECK(run(command) == 0);
}


/* Give the answer of the person (a key) to the question about the recovery
 * file of the current buffer. */
static void
answer(int key)
{
    char command[64];

    CHECK(run("t::current") == 0);
    snprintf(command, sizeof command, "autosave::answer %d %d",
             conv_int(int_result), key);
    CHECK(run(command) == 0);
}


static void
test_names(void)
{
    char text[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char want[PATH_MAX * 2];
    char long_a[600];
    char long_b[600];
    char cwd[PATH_MAX];
    const char *base;

    snprintf(text, sizeof text, "autosave::dir = /rec\n");
    setup(text);
    CHECK(run("autosave::recovery_path \"/home/u/a-b_c.d\"") == 0);
    CHECK_TEXT(text_result, "/rec/%2Fhome%2Fu%2Fa-b_c.d.asv");
    CHECK(run("autosave::recovery_path \"/x y/\xc3\xa9%\"") == 0);
    CHECK_TEXT(text_result, "/rec/%2Fx%20y%2F%C3%A9%25.asv");
    CHECK(run("autosave::recovery_path \"\"") == 0);
    CHECK_TEXT(text_result, "");

    /* A relative path gets the working directory. */
    CHECK(getcwd(cwd, sizeof cwd) != NULL);
    CHECK(run("autosave::recovery_path \"rel.c\"") == 0);
    snprintf(path, sizeof path, "%s", text_result);
    snprintf(want, sizeof want, "autosave::recovery_path \"%s/rel.c\"", cwd);
    CHECK(run(want) == 0);
    snprintf(other, sizeof other, "%s", text_result);
    CHECK_TEXT(path, other);

    /* Different paths have different names. */
    CHECK(run("autosave::recovery_path \"/a/b\"") == 0);
    snprintf(path, sizeof path, "%s", text_result);
    CHECK(run("autosave::recovery_path \"/a%2Fb\"") == 0);
    CHECK(strcmp(path, text_result) != 0);

    /* A name which would be too long keeps its end and a hash of the whole;
     * two paths with the same end still differ. */
    memset(long_a, 'x', sizeof long_a);
    memcpy(long_b, long_a, sizeof long_b);
    long_a[0] = '/';
    long_b[0] = '/';
    long_a[1] = 'a';
    long_b[1] = 'b';
    long_a[599] = '\0';
    long_b[599] = '\0';
    snprintf(want, sizeof want, "autosave::recovery_path \"%s\"", long_a);
    CHECK(run(want) == 0);
    snprintf(path, sizeof path, "%s", text_result);
    snprintf(want, sizeof want, "autosave::recovery_path \"%s\"", long_b);
    CHECK(run(want) == 0);
    CHECK(strcmp(path, text_result) != 0);
    base = strrchr(path, '/');
    CHECK(base != NULL && strlen(base + 1) < 255);
    CHECK(base != NULL && strlen(base + 1) > 100);
    CHECK(strlen(path) > 4 && strcmp(path + strlen(path) - 4, ".asv") == 0);
    teardown();
}


static void
test_settings(void)
{
    char text[PATH_MAX * 2];

    setup("# Nothing is set.\n");
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "1 30 300");
    teardown();

    config_with(text, sizeof text,
                "autosave = false\nautosave::idle = 7\n"
                "autosave::interval = 99\n");
    setup(text);
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "0 7 99");
    CHECK(run("autosave::on 3 20") == 0);
    CHECK_TEXT(message_of(), "Autosave is on.");
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "1 3 20");
    CHECK(run("autosave::off") == 0);
    CHECK_TEXT(message_of(), "Autosave is off.");
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "0 3 20");
    CHECK(run("autosave::on 0 5") == 0);
    CHECK(message_is_error() != 0);
    CHECK(run("autosave::on 5 0") == 0);
    CHECK(message_is_error() != 0);
    CHECK(run("autosave::on 86401 5") == 0);
    CHECK(message_is_error() != 0);
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "0 3 20");
    CHECK(run("autosave::on 86400 86400") == 0);
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "1 86400 86400");
    teardown();

    /* A bad value gives the default. */
    config_with(text, sizeof text, "autosave::idle = 0\nautosave = x\n");
    setup(text);
    CHECK(run("autosave::status") == 0);
    CHECK_TEXT(text_result, "1 30 300");
    teardown();
}


static void
test_idle_and_interval(void)
{
    char text[PATH_MAX * 2];
    char original[PATH_MAX];
    char recovery[PATH_MAX * 2];

    config_with(text, sizeof text, "");
    setup(text);
    open_file("doc.txt", "hello\n", original);
    recovery_of(original, recovery);

    /* Nothing modified: nothing to do. */
    touch();
    tick();
    CHECK(helper_exists(recovery) == 0);

    /* A change: written when the person has been idle for the idle time. */
    advance(1);
    type("more\n");
    advance(29);
    tick();
    CHECK(helper_exists(recovery) == 0);
    advance(1);
    tick();
    CHECK(helper_file_is(recovery, "hello\nmore\n", 11));
    CHECK_TEXT(message_of(), "Autosave complete.");
    /* The file itself is not touched. */
    CHECK(helper_file_is(original, "hello\n", 6));
    CHECK(buffer_modified(editor.buffer) != 0);

    /* No new change: no new write, even much later. */
    CHECK(unlink(recovery) == 0);
    advance(1000000);
    tick();
    CHECK(helper_exists(recovery) == 0);

    /* A new change is written again after the idle time. */
    type("third\n");
    advance(30);
    tick();
    CHECK(helper_file_is(recovery, "hello\nmore\nthird\n", 17));

    /* Typing without a pause: the forced interval writes it, counted from
     * the first change which was seen. */
    CHECK(run("autosave::on 1000 50") == 0);
    CHECK(unlink(recovery) == 0);
    type("x");
    advance(49);
    type("y");
    tick();
    CHECK(helper_exists(recovery) == 0);
    advance(1);
    type("z");
    tick();
    CHECK(helper_file_is(recovery, "hello\nmore\nthird\nxyz", 20));

    /* The forced interval counts from the change which came after. */
    advance(30);
    type("c");
    advance(49);
    touch();
    tick();
    CHECK(helper_file_is(recovery, "hello\nmore\nthird\nxyz", 20));
    advance(1);
    touch();
    tick();
    CHECK(helper_file_is(recovery, "hello\nmore\nthird\nxyzc", 21));

    /* A save removes the recovery file at once. */
    CHECK(run("write_buffer") == 0);
    deliver();
    CHECK(helper_exists(recovery) == 0);
    teardown();
}


static void
test_disabled_and_now(void)
{
    char text[PATH_MAX * 2];
    char original[PATH_MAX];
    char recovery[PATH_MAX * 2];

    config_with(text, sizeof text, "autosave = false\n");
    setup(text);
    open_file("off.txt", "q\n", original);
    recovery_of(original, recovery);
    type("w");
    advance(10000000);
    tick();
    CHECK(helper_exists(recovery) == 0);

    /* Writing at once works whatever the setting and the time. */
    CHECK(run("autosave::now") == 0);
    CHECK_TEXT(message_of(), "Autosave complete.");
    CHECK(message_is_error() == 0);
    CHECK(helper_file_is(recovery, "q\nw", 3));

    /* A buffer which is not modified has no recovery file. */
    CHECK(run("write_buffer") == 0);
    deliver();
    CHECK(helper_exists(recovery) == 0);
    CHECK(helper_file_is(original, "q\nw", 3));
    CHECK(run("autosave::now") == 0);
    CHECK_TEXT(message_of(), "Nothing to autosave.");
    CHECK(helper_exists(recovery) == 0);
    teardown();
}


static void
test_discard(void)
{
    char text[PATH_MAX * 2];
    char first[PATH_MAX];
    char second[PATH_MAX];
    char path_first[PATH_MAX * 2];
    char path_second[PATH_MAX * 2];
    char third[PATH_MAX];
    char path_third[PATH_MAX * 2];

    config_with(text, sizeof text, "");
    setup(text);
    open_file("one.txt", "1\n", first);
    recovery_of(first, path_first);
    type("a");
    CHECK(run("autosave::now") == 0);
    open_file("two.txt", "2\n", second);
    recovery_of(second, path_second);
    type("b");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_exists(path_first) != 0 && helper_exists(path_second) != 0);

    /* Discard removes the recovery file of the current buffer only, and
     * doing it twice does no harm. */
    CHECK(run("autosave::discard") == 0);
    CHECK(helper_exists(path_second) == 0 && helper_exists(path_first) != 0);
    CHECK(run("autosave::discard") == 0);

    /* The discarded buffer is written again only after a new change. */
    advance(1000000);
    tick();
    CHECK(helper_exists(path_second) == 0);
    type("c");
    advance(30);
    tick();
    CHECK(helper_file_is(path_second, "2\nbc", 4));

    /* A deleted buffer takes its recovery file with it. */
    CHECK(run("delete_curr_buffer") == 0);
    deliver();
    CHECK(helper_exists(path_second) == 0);

    /* A recovery file which was offered at the start and not recovered has
     * no entry in the table of the written files; discard removes it too. */
    open_file("three.txt", "3\n", third);
    recovery_of(third, path_third);
    CHECK(helper_put(path_third, "x", 1) == 0);
    CHECK(helper_exists(path_third) != 0);
    CHECK(run("autosave::discard") == 0);
    CHECK(helper_exists(path_third) == 0);
    teardown();
}


static void
test_failures(void)
{
    char text[PATH_MAX * 2];
    char original[PATH_MAX];
    char recovery[PATH_MAX * 2];
    char blocked[PATH_MAX];

    config_with(text, sizeof text, "");
    setup(text);
    open_file("fail.txt", "z\n", original);
    recovery_of(original, recovery);
    type("1");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_file_is(recovery, "z\n1", 3));

    /* A recovery file which cannot be replaced: the old one stays whole, a
     * message says so, and the next try waits. */
    type("2");
    CHECK(unlink(recovery) == 0);
    CHECK(mkdir(recovery, 0700) == 0);
    advance(30);
    tick();
    CHECK(message_is_error() != 0);
    CHECK(strstr(message_of(), "Autosave failed") != NULL);
    CHECK(rmdir(recovery) == 0);
    CHECK(helper_put(recovery, "old", 3) == 0);
    advance(29);
    tick();
    CHECK(helper_file_is(recovery, "old", 3));
    advance(1);
    tick();
    CHECK(helper_file_is(recovery, "z\n12", 4));
    teardown();

    /* A directory which cannot be made: an error, never a crash. */
    helper_path(root, "blocked", blocked, sizeof blocked);
    CHECK(helper_put(blocked, "x", 1) == 0);
    snprintf(text, sizeof text, "autosave::dir = %s/sub\n", blocked);
    setup(text);
    open_file("fail2.txt", "z\n", original);
    type("1");
    CHECK(run("autosave::now") == 0);
    CHECK(message_is_error() != 0);
    CHECK(strstr(message_of(), "Autosave failed") != NULL);
    teardown();

    /* No directory at all. */
    helper_path(root, "nohome", blocked, sizeof blocked);
    CHECK(unsetenv("XDG_STATE_HOME") == 0);
    CHECK(setenv("HOME", "", 1) == 0);
    setup("# No directory.\n");
    open_file("fail3.txt", "z\n", original);
    type("1");
    CHECK(run("autosave::now") == 0);
    CHECK(strstr(message_of(), "no recovery directory") != NULL);
    advance(10000000);
    tick();
    CHECK(strstr(message_of(), "no recovery directory") == NULL ||
          message_is_error() != 0);
    teardown();
}


static void
test_unnamed(void)
{
    char text[PATH_MAX * 2];
    char want[PATH_MAX * 2];
    char note[300];
    int id;

    config_with(text, sizeof text, "");
    setup(text);
    CHECK(run("t::unnamed") == 0);
    id = conv_int(int_result);
    CHECK(id > 0);
    deliver();
    advance(30);
    tick();
    snprintf(want, sizeof want, "%s/unnamed-%d.asv", directory, id);
    CHECK(helper_file_is(want, "abc", 3));
    LMSB_UNUSED(note);
    teardown();
}


static void
set_mtime(const char *path, long seconds)
{
    struct timespec times[2];

    times[0].tv_sec = seconds;
    times[0].tv_nsec = 0;
    times[1].tv_sec = seconds;
    times[1].tv_nsec = 0;
    CHECK(utimensat(AT_FDCWD, path, times, 0) == 0);
}


static void
test_recover(void)
{
    char text[PATH_MAX * 2];
    char original[PATH_MAX];
    char stale[PATH_MAX];
    char recovery[PATH_MAX * 2];
    char stale_recovery[PATH_MAX * 2];
    char *bytes;
    size_t length = 0;

    /* A first session which writes recovery files and ends in a crash:
     * nothing removes them. */
    config_with(text, sizeof text, "");
    setup(text);
    open_file("crash.txt", "saved\n", original);
    recovery_of(original, recovery);
    type("unsaved work\n");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_file_is(recovery, "saved\nunsaved work\n", 19));
    open_file("stale.txt", "old\n", stale);
    recovery_of(stale, stale_recovery);
    type("more");
    CHECK(run("autosave::now") == 0);
    teardown();
    CHECK(helper_exists(recovery) != 0);
    CHECK(helper_exists(stale_recovery) != 0);

    /* The next start: the recovery file waits, unless it is older than the
     * file, which a later save has replaced. */
    set_mtime(stale, 2000);
    set_mtime(stale_recovery, 1000);
    setup(text);
    open_file("stale.txt", NULL, stale);
    pending();
    CHECK_TEXT(text_result, "");
    set_mtime(stale_recovery, 2000);
    pending();
    CHECK_TEXT(text_result, stale_recovery);
    set_mtime(stale_recovery, 3000);
    pending();
    CHECK_TEXT(text_result, stale_recovery);
    open_file("crash.txt", NULL, original);
    pending();
    CHECK_TEXT(text_result, recovery);

    /* An Esc leaves it for later, the answer y recovers the text, which is
     * then modified and is not written again at once. */
    answer(0);
    CHECK(helper_exists(recovery) != 0);
    CHECK(buffer_modified(editor.buffer) == 0);
    answer(121);
    CHECK_TEXT(message_of(), "Recovered the autosaved text.");
    bytes = buffer_to_bytes(editor.buffer, &length);
    CHECK(bytes != NULL && length == 19);
    CHECK(bytes != NULL && memcmp(bytes, "saved\nunsaved work\n", 19) == 0);
    free(bytes);
    CHECK(buffer_modified(editor.buffer) != 0);
    CHECK(helper_exists(recovery) != 0);

    /* A save removes the recovery file. */
    CHECK(run("write_buffer") == 0);
    deliver();
    CHECK(helper_exists(recovery) == 0);
    CHECK(helper_file_is(original, "saved\nunsaved work\n", 19));
    teardown();

    /* The person says no: the recovery file is removed. */
    setup(text);
    open_file("crash2.txt", "a\n", original);
    recovery_of(original, recovery);
    type("b");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_exists(recovery) != 0);
    answer(110);
    CHECK(helper_exists(recovery) == 0);
    teardown();
}


static void
test_shutdown(void)
{
    char text[PATH_MAX * 2];
    char original[PATH_MAX];
    char recovery[PATH_MAX * 2];

    config_with(text, sizeof text, "");
    setup(text);
    open_file("exit.txt", "e\n", original);
    recovery_of(original, recovery);
    type("1");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_exists(recovery) != 0);
    macro_core_fire(&editor.core, EV_SHUTDOWN, "");
    macro_core_deliver(&editor.core, 1000);
    CHECK(helper_exists(recovery) == 0);
    teardown();

    /* A recovery file which was offered at the start and left by Esc, not
     * recovered, is removed by a normal exit too. */
    setup(text);
    macro_core_fire(&editor.core, EV_STARTUP, "");
    macro_core_deliver(&editor.core, 1000);
    helper_path(project, "offered.txt", original, sizeof original);
    CHECK(helper_put(original, "o\n", 2) == 0);
    recovery_of(original, recovery);
    CHECK(helper_put(recovery, "o\nmore\n", 8) == 0);
    set_mtime(original, 1000);
    set_mtime(recovery, 2000);
    editor.macros.ask = answer_esc;
    open_file("offered.txt", NULL, original);
    pending();
    CHECK_TEXT(text_result, recovery);
    CHECK(helper_exists(recovery) != 0);
    macro_core_fire(&editor.core, EV_SHUTDOWN, "");
    macro_core_deliver(&editor.core, 1000);
    CHECK(helper_exists(recovery) == 0);
    CHECK(helper_file_is(original, "o\n", 2));
    teardown();
}


/*
 * Item C212: the default directory when XDG_STATE_HOME is set, a buffer which
 * is not modified any more when the timer looks at it, an answer for a buffer
 * which has no recovery file, and a recovery file which cannot be read.
 */
static void
test_edges(void)
{
    char text[PATH_MAX * 2];
    char original[PATH_MAX];
    char recovery[PATH_MAX * 2];
    char xdg[PATH_MAX];
    char want[PATH_MAX * 2];

    /* No directory in the configuration: the state directory of XDG. */
    helper_path(root, "xdgstate", xdg, sizeof xdg);
    CHECK(setenv("XDG_STATE_HOME", xdg, 1) == 0);
    setup("# No directory.\n");
    open_file("xdg.txt", "z\n", original);
    recovery_of(original, recovery);
    snprintf(want, sizeof want, "%s/lmsb/recovery/", xdg);
    CHECK(strncmp(recovery, want, strlen(want)) == 0);
    type("1");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_file_is(recovery, "z\n1", 3));
    teardown();
    CHECK(unsetenv("XDG_STATE_HOME") == 0);

    config_with(text, sizeof text, "");
    setup(text);
    open_file("edge.txt", "e\n", original);
    recovery_of(original, recovery);

    /* An answer for a buffer which has no recovery file does nothing. */
    answer(121);
    CHECK(buffer_modified(editor.buffer) == 0);
    answer(110);

    /* A buffer which is not modified any more when the timer looks at it
     * loses its recovery file. */
    type("1");
    CHECK(run("autosave::now") == 0);
    CHECK(helper_file_is(recovery, "e\n1", 3));
    type("2");
    CHECK(run("set_modified 0") == 0);
    advance(60);
    tick();
    CHECK(helper_exists(recovery) == 0);
    teardown();

    /* A recovery file which cannot be read: an error, the buffer stays. */
    config_with(text, sizeof text, "");
    setup(text);
    open_file("edge2.txt", "e\n", original);
    recovery_of(original, recovery);
    CHECK(helper_put(recovery, "old", 3) == 0);
    set_mtime(recovery, 4000000000L);
    CHECK(chmod(recovery, 0) == 0);
    answer(121);
    CHECK(message_is_error() != 0);
    CHECK(buffer_modified(editor.buffer) == 0);
    CHECK(chmod(recovery, 0600) == 0);
    teardown();
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "basm") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "config", config_path, sizeof config_path);
    helper_path(root, "proj", project, sizeof project);
    helper_path(root, "recovery", directory, sizeof directory);
    helper_path(root, "state", state_root, sizeof state_root);
    {
        char marker[PATH_MAX * 2];

        helper_path(project, ".git", marker, sizeof marker);
        CHECK(config_make_path(marker) == 0);
    }
    test_names();
    test_settings();
    test_idle_and_interval();
    test_disabled_and_now();
    test_discard();
    test_failures();
    test_unnamed();
    test_recover();
    test_shutdown();
    test_edges();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_autosave_macro: %d checks failed\n", failures);

        return 1;
    }
    printf("test_autosave_macro: all checks passed\n");

    return 0;
}
