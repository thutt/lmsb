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
 * Test of the session package in the real editor with the real start-up
 * file, scripted keys and no display: the ring of the scrap (the keys, the
 * limits, the state across two runs), the list of the recent files, the
 * symbol list (the list, the next and the previous routine), the questions of
 * the exit with several modified buffers (save all, discard all, review,
 * Esc), the write to a file which is read only on the disk, the lock note of
 * another lmsb, the settings of the session (the directory, the scheme, the
 * language), the prompt histories across two runs, and a state directory which
 * holds corrupt files.  Nothing here reads the clock or waits.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "layer.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "session_helpers.h"
#include "session_lock.h"
#include "session_prims.h"
#include "statedir.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char top[PATH_MAX];          /* The directory of the whole test. */
static char project[PATH_MAX];      /* The project, inside it. */
static char state_dir[PATH_MAX];    /* The state directory, inside it. */

static struct editor editor;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static struct session_env *env;
static char dirs[1][PATH_MAX];
static char message_text[EDITOR_MESSAGE];

static const char probe_source[] =
    "module probe {\n"
    "    string s1;\n"
    "    int n1;\n"
    "    int scrap(string text, int kind)\n"
    "    {\n"
    "        return set_scrap_info(text, kind);\n"
    "    }\n"
    "    int scrap_kind(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        inq_scrap_text(s1, n1);\n"
    "        return n1;\n"
    "    }\n"
    "    string scrap_text(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        inq_scrap_text(s1, n1);\n"
    "        return s1;\n"
    "    }\n"
    "    string ring(void)\n"
    "    {\n"
    "        list labels;\n"
    "        labels = scrapper::labels();\n"
    "        return list_join(labels, \"|\");\n"
    "    }\n"
    "    string text(void)\n"
    "    {\n"
    "        string all;\n"
    "        int i;\n"
    "        int l;\n"
    "        int c;\n"
    "        all = \"\";\n"
    "        i = 1;\n"
    "        loop {\n"
    "            move_abs(i, 1);\n"
    "            inq_position(l, c);\n"
    "            if (l != i) {\n"
    "                break;\n"
    "            }\n"
    "            all = all + read(100000);\n"
    "            i = i + 1;\n"
    "        }\n"
    "        return all;\n"
    "    }\n"
    "    int line(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "        inq_position(l, c);\n"
    "        return l;\n"
    "    }\n"
    "    string cwd(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        inq_cwd(s1);\n"
    "        return s1;\n"
    "    }\n"
    "    int cd(string path)\n"
    "    {\n"
    "        return set_cwd(path);\n"
    "    }\n"
    "    string language(void)\n"
    "    {\n"
    "        return inq_language();\n"
    "    }\n"
    "    int read_only(void)\n"
    "    {\n"
    "        return inq_buffer_read_only(inq_buffer());\n"
    "    }\n"
    "    string bname(void)\n"
    "    {\n"
    "        string name;\n"
    "        string file;\n"
    "        int modified;\n"
    "        int scratch;\n"
    "        int views;\n"
    "        inq_buffer_info(inq_buffer(), name, file, modified, scratch,\n"
    "                        views);\n"
    "        return name;\n"
    "    }\n"
    "    string scheme(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        color_scheme_name(s1);\n"
    "        return s1;\n"
    "    }\n"
    "    int hist_add(string kind, string text)\n"
    "    {\n"
    "        return history_add(kind, text);\n"
    "    }\n"
    "    int hist_count(string kind)\n"
    "    {\n"
    "        return history_count(kind);\n"
    "    }\n"
    "    string recent(void)\n"
    "    {\n"
    "        list found;\n"
    "        found = history::recent();\n"
    "        return list_join(found, \"|\");\n"
    "    }\n"
    "}\n";


/* ---- Starting and stopping ---- */

static void
start(void)
{
    struct macro_error error;
    struct session_places places;
    static char config_path[PATH_MAX * 2];

    CHECK(editor_init(&editor, 80, 24) == 0);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    snprintf(config_path, sizeof config_path, "%s/config", top);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = top;
    places.state_override = state_dir;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    helper_path(top, "recovery", env->autosave.directory,
                sizeof env->autosave.directory);
    macro_config_attach(env);
    CHECK(editor_startup(&editor, message_text, sizeof message_text) == 0);
    CHECK(macro_load_string(editor.engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);

    /* The first command of a run brings the state back, as the start of the
     * program does with the command which restores the session. */
    editor_command(&editor, "nothing");
}


static void
stop(void)
{
    macro_config_attach(NULL);
    macro_dialog_free(&dialogs);
    editor_free(&editor);
    session_env_free(env);
    free(env);
    env = NULL;
}


/* Run a command; returns its int result or -999, and keeps a string result. */
static char result_text[8192];

static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999;

    memset(&result, 0, sizeof result);
    result_text[0] = '\0';
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    } else if (result.type == MACRO_INT) {
        value = result.i;
    } else if (result.type == MACRO_STRING) {
        snprintf(result_text, sizeof result_text, "%s", result.s);
    }
    macro_value_clear(&result);
    editor_command(&editor, "nothing");

    return value;
}


/* Run the slices of the idle tasks until none is left. */
static void
pump(void)
{
    int ran = 0;

    while (editor.idle.count != 0 && ran < 100000) {
        editor_idle_run(&editor, IDLE_BUDGET_MS);
        ran++;
    }
    CHECK(editor.idle.count == 0);
}


static void
type_keys(const char *text)
{
    script_type(&script, text);
}


static void
press(const char *name, const char *text, int mods)
{
    CHECK(editor_key(&editor, name, text, mods) == 0);
}


static void
enter(void)
{
    script_key(&script, "Enter", "\r", 0);
}


static void
make_file(const char *name, const char *text)
{
    char path[PATH_MAX * 2];

    helper_path(project, name, path, sizeof path);
    CHECK(helper_put(path, text, strlen(text)) == 0);
}


static void
open_in_project(const char *name)
{
    char command[PATH_MAX * 2];

    snprintf(command, sizeof command, "open_buffer \"%s/%s\"", project, name);
    CHECK(run(command) == 1);
}


/* ---- The ring ---- */

static void
test_ring_keys(void)
{
    start();

    /* A scrap noted at the next command, newest first. */
    CHECK(run("probe::scrap \"alpha one\" 1") == 1);
    CHECK(run("scrap_ring_count") == 1);
    CHECK(run("probe::scrap \"beta\\ntwo\\n\" 3") == 1);
    CHECK(run("probe::scrap \"gamma\" 1") == 1);
    CHECK(run("scrap_ring_count") == 3);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "gamma  [chars, 5 bytes]|beta  [lines, 9 bytes]|"
               "alpha one  [chars, 9 bytes]");

    /* The same scrap again moves nothing and adds nothing. */
    CHECK(run("probe::scrap \"gamma\" 1") == 1);
    CHECK(run("scrap_ring_count") == 3);

    /* Shift-Ins: filter the list by typing, pick one, paste it. */
    script_reset(&script);
    type_keys("beta");
    enter();
    press("Shift-Ins", "", MOD_SHIFT);
    CHECK(run("probe::text") == -999);
    CHECK_TEXT(result_text, "beta\ntwo\n");
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "beta\ntwo\n");
    CHECK(run("probe::ring") == -999);
    CHECK(strncmp(result_text, "beta  [lines, 9 bytes]|gamma", 28) == 0);

    /* Esc pastes nothing and leaves the ring as it is. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("Shift-Ins", "", MOD_SHIFT);
    CHECK(run("probe::text") == -999);
    CHECK_TEXT(result_text, "beta\ntwo\n");

    /* Ctrl-Ins: the second of the list becomes the scrap without a paste. */
    script_reset(&script);
    script_key(&script, "Down", "", 0);
    enter();
    press("Ctrl-Ins", "", MOD_CTRL);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "gamma");
    CHECK(run("probe::text") == -999);
    CHECK_TEXT(result_text, "beta\ntwo\n");

    /* paste_older pastes the scrap before the current one. */
    CHECK(run("scrapper::paste_older") == 1);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "beta\ntwo\n");

    /* A column block keeps its kind through the ring. */
    CHECK(run("probe::scrap \"ab\\ncd\\n\" 2") == 1);
    CHECK(run("probe::scrap_kind") == 2);
    CHECK(run("probe::scrap \"plain\" 1") == 1);
    CHECK(run("probe::scrap_kind") == 1);
    script_reset(&script);
    type_keys("ab");
    enter();
    press("Ctrl-Ins", "", MOD_CTRL);
    CHECK(run("probe::scrap_kind") == 2);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "ab\ncd\n");

    /* The limit: scrap::ring is read at every command. */
    CHECK(run("config_set \"scrap::ring\" \"2\"") == 1);
    CHECK(run("scrap_ring_count") == 2);
    CHECK(run("probe::scrap \"delta\" 1") == 1);
    CHECK(run("scrap_ring_count") == 2);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "delta  [chars, 5 bytes]|ab  [column, 6 bytes]");
    CHECK(run("config_set \"scrap::ring\" \"0\"") == 1);
    CHECK(run("scrap_ring_count") == 0);
    CHECK(run("probe::scrap \"epsilon\" 1") == 1);
    CHECK(run("scrap_ring_count") == 0);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "epsilon");
    CHECK(run("config_set \"scrap::ring\" \"10\"") == 1);
    CHECK(run("scrapper::clear") == 1);
    CHECK(strstr(editor.message, "(1 scrap removed)") != NULL);
    CHECK(run("scrap_ring_count") == 0);

    /* The size limit: a longer scrap is the scrap but not in the ring. */
    CHECK(run("config_set \"scrap::ring_bytes\" \"6\"") == 1);
    CHECK(run("probe::scrap \"0123456\" 1") == 1);
    CHECK(run("scrap_ring_count") == 0);
    CHECK(run("probe::scrap \"012345\" 1") == 1);
    CHECK(run("scrap_ring_count") == 1);
    CHECK(run("config_set \"scrap::ring_bytes\" \"65536\"") == 1);

    /* Shift-Del asks; n keeps the ring, y empties it and the scrap. */
    script_reset(&script);
    type_keys("n");
    press("Shift-Del", "", MOD_SHIFT);
    CHECK(run("scrap_ring_count") == 1);
    script_reset(&script);
    type_keys("y");
    press("Shift-Del", "", MOD_SHIFT);
    CHECK(run("scrap_ring_count") == 0);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "");

    /* An empty ring says so and pastes nothing. */
    script_reset(&script);
    press("Shift-Ins", "", MOD_SHIFT);
    CHECK(strstr(editor.message, "scrap ring is empty") != NULL);
    stop();
}


/* The ring, the scrap and the prompt histories come back in the next run. */
static void
test_state_round_trip(void)
{
    char path[PATH_MAX * 2];

    start();
    CHECK(run("probe::scrap \"first\" 1") == 1);
    CHECK(run("probe::scrap \"second\\nline\\n\" 3") == 1);
    CHECK(run("scrap_ring_count") == 2);
    CHECK(run("probe::hist_add \"edit\" \"one.txt\"") == 1);
    CHECK(run("probe::hist_add \"edit\" \"two.txt\"") == 1);
    CHECK(run("probe::hist_add \"find\" \"needle\"") == 1);
    CHECK(run("probe::hist_add \"password\" \"hunter2\"") == 1);
    CHECK(run("state_save") == 1);
    helper_path(state_dir, "ring.txt", path, sizeof path);
    CHECK(helper_exists(path) != 0);
    stop();

    start();
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "second\nline\n");
    CHECK(run("scrap_ring_count") == 2);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "second  [lines, 12 bytes]|first  [chars, 5 "
               "bytes]");
    CHECK(run("probe::hist_count \"edit\"") == 2);
    CHECK(run("probe::hist_count \"find\"") == 1);
    CHECK(run("probe::hist_count \"password\"") == 0);
    CHECK(run("probe::hist_count \"recent\"") == 0);

    /* Clearing the ring removes its file at the next save; the scrap in
     * scrap.txt then stays empty too. */
    CHECK(run("scrapper::clear") == 2);
    CHECK(strstr(editor.message, "(2 scraps removed)") != NULL);
    CHECK(run("state_save") == 1);
    CHECK(helper_exists(path) == 0);
    stop();

    start();
    CHECK(run("scrap_ring_count") == 0);
    stop();

    /* Corrupt files in the state directory are moved aside; the start
     * works. */
    helper_path(state_dir, "ring.txt", path, sizeof path);
    CHECK(helper_put(path, "this is not a ring\n", 19) == 0);
    {
        char other[PATH_MAX * 2];
        const char *garbage = "[session]\nversion=77\n[history]\nedit=\"x\"\n";

        helper_path(state_dir, "history.txt", other, sizeof other);
        CHECK(helper_put(other, garbage, strlen(garbage)) == 0);
        helper_path(state_dir, "scrap.txt", other, sizeof other);
        CHECK(helper_put(other, "\0\1\2binary", 9) == 0);
    }
    start();
    CHECK(run("scrap_ring_count") == 0);
    CHECK(strstr(env->notes, "history.txt") != NULL);
    CHECK(helper_exists(path) == 0);
    snprintf(path + strlen(path), sizeof path - strlen(path), ".bad");
    CHECK(helper_exists(path) != 0);
    CHECK(run("probe::hist_count \"edit\"") == 0);
    CHECK(run("state_save") == 1);
    stop();
}


/* ---- The recent files ---- */

static void
test_recent_files(void)
{
    char path[PATH_MAX * 2];

    make_file("one.txt", "one\n");
    make_file("two.txt", "two\n");
    make_file("three.txt", "three\n");
    start();
    open_in_project("one.txt");
    open_in_project("two.txt");
    open_in_project("three.txt");
    CHECK(run("probe::recent") == -999);
    {
        char want[PATH_MAX * 4];

        snprintf(want, sizeof want, "%s/three.txt|%s/two.txt|%s/one.txt",
                 project, project, project);
        CHECK_TEXT(result_text, want);
    }

    /* A file which was written counts as used, and goes first. */
    open_in_project("one.txt");
    CHECK(run("set_buffer 2") == 1);
    run("insert \"x\"");
    CHECK(run("write_buffer") == 1);
    CHECK(run("probe::recent") == -999);
    {
        char want[PATH_MAX * 4];

        snprintf(want, sizeof want, "%s/one.txt|%s/three.txt|%s/two.txt",
                 project, project, project);
        CHECK_TEXT(result_text, want);
    }

    /* A file which does not exist any more is not listed. */
    helper_path(project, "three.txt", path, sizeof path);
    CHECK(unlink(path) == 0);
    CHECK(run("probe::recent") == -999);
    CHECK(strstr(result_text, "three.txt") == NULL);

    /* The limit and the switch. */
    CHECK(run("config_set \"files::recent\" \"1\"") == 1);
    CHECK(run("probe::recent") == -999);
    CHECK(strchr(result_text, '|') == NULL);
    CHECK(result_text[0] == '/');

    /* Ctrl-E lists them; the filter narrows; Enter opens the file. */
    CHECK(run("config_set \"files::recent\" \"50\"") == 1);
    script_reset(&script);
    type_keys("one");
    enter();
    press("Ctrl-e", "\005", MOD_CTRL);
    CHECK(run("inq_buffer_count") >= 1);
    CHECK(strstr(editor.message, "one.txt") != NULL);

    /* Esc opens nothing. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("Ctrl-e", "\005", MOD_CTRL);
    CHECK(strstr(editor.message, "Cancelled") != NULL);

    /* With the list off nothing is recorded. */
    CHECK(run("config_set \"files::recent\" \"0\"") == 1);
    make_file("four.txt", "four\n");
    open_in_project("four.txt");
    CHECK(run("config_set \"files::recent\" \"50\"") == 1);
    CHECK(run("probe::recent") == -999);
    CHECK(strstr(result_text, "four.txt") == NULL);
    CHECK(run("state_save") == 1);
    stop();

    /* The list comes back in the next run. */
    start();
    CHECK(run("probe::recent") == -999);
    CHECK(strstr(result_text, "one.txt") != NULL);
    CHECK(strstr(result_text, "two.txt") != NULL);
    stop();
}


/* After a restore of the session the recent files are in the order in which
 * they were opened, not in the order of the restore (C134). */
static int
opened_in_order(const char *list)
{
    const char *gamma = strstr(list, "gamma.txt");
    const char *beta = strstr(list, "beta.txt");
    const char *alpha = strstr(list, "alpha.txt");

    return gamma != NULL && beta != NULL && alpha != NULL && gamma < beta &&
        beta < alpha;
}


static void
test_recent_after_restore(void)
{
    make_file("alpha.txt", "alpha\n");
    make_file("beta.txt", "beta\n");
    make_file("gamma.txt", "gamma\n");
    start();
    open_in_project("alpha.txt");
    open_in_project("beta.txt");
    open_in_project("gamma.txt");
    CHECK(run("probe::recent") == -999);
    CHECK(opened_in_order(result_text));
    run("session::save_quiet");
    CHECK(run("state_save") == 1);
    stop();

    start();
    run("session::restore");
    CHECK(run("inq_buffer_count") >= 3);
    CHECK(run("probe::recent") == -999);
    CHECK(opened_in_order(result_text));
    if (opened_in_order(result_text) == 0) {
        printf("  recent: %s\n", result_text);
    }
    stop();
}


/* ---- The symbol list ---- */

static void
test_routines(void)
{
    start();
    make_file("code.py",
              "import os\n"
              "\n"
              "def first():\n"
              "    pass\n"
              "\n"
              "class Thing:\n"
              "    def method(self):\n"
              "        pass\n"
              "\n"
              "def last():\n"
              "    pass\n");
    open_in_project("code.py");
    CHECK(run("probe::language") == -999);
    CHECK_TEXT(result_text, "python");

    /* Ctrl-PgDn and Ctrl-PgUp. */
    run("goto_line 1");
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(run("probe::line") == 3);
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(run("probe::line") == 6);
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(run("probe::line") == 7);
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(run("probe::line") == 10);
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(run("probe::line") == 10);
    CHECK(strstr(editor.message, "no next routine") != NULL);
    press("Ctrl-PgUp", "", MOD_CTRL);
    CHECK(run("probe::line") == 7);
    run("goto_line 3");
    press("Ctrl-PgUp", "", MOD_CTRL);
    CHECK(run("probe::line") == 3);
    CHECK(strstr(editor.message, "no previous routine") != NULL);

    /* Ctrl-G: the routines are lines of the read only buffer "Routines",
     * which fills in the idle time; Enter goes to the routine. */
    run("goto_line 1");
    press("Ctrl-g", "\007", MOD_CTRL);
    CHECK(run("probe::bname") == -999);
    CHECK_TEXT(result_text, "Routines");
    CHECK(run("probe::read_only") == 1);
    pump();
    CHECK(run("probe::text") == -999);
    CHECK(strstr(result_text, "first  (line 3)") != NULL);
    CHECK(strstr(result_text, "Thing  (line 6)") != NULL);
    CHECK(strstr(result_text, "method  (line 7)") != NULL);
    CHECK(strstr(result_text, "last  (line 10)") != NULL);
    CHECK(strstr(editor.message, "Routines: 4.") != NULL);
    run("goto_line 3");
    press("Enter", "\r", 0);
    CHECK(run("probe::bname") == -999);
    CHECK_TEXT(result_text, "code.py");
    CHECK(run("probe::line") == 7);

    /* A second Ctrl-G makes the list again, and Esc says it is complete. */
    press("Ctrl-g", "\007", MOD_CTRL);
    pump();
    press("Esc", "\033", 0);
    CHECK(strstr(editor.message, "list is complete") != NULL);
    run("goto_line 1");
    press("Enter", "\r", 0);
    CHECK(run("probe::line") == 3);

    /* The scan is cached until the buffer changes. */
    {
        int64_t before = run("routine_scans");

        CHECK(run("routines::entries") == -999);
        CHECK(run("routine_scans") == before);
        run("goto_line 1");
        run("insert \"def added(): pass\\n\"");
        press("Ctrl-PgDn", "", MOD_CTRL);
        CHECK(run("probe::line") == 4);
        CHECK(run("routine_scans") == before + 1);
    }

    /* A definition in a string over several lines is no routine: the rules
     * read the line without its strings and comments. */
    make_file("doc.py", "\"\"\"\ndef hidden():\n\"\"\"\ndef shown():\n    pass\n");
    open_in_project("doc.py");
    run("goto_line 1");
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(run("probe::line") == 4);

    /* A language with no rules file uses its routine words (the text
     * language has none: no routines). */
    make_file("plain.txt", "first\ndef not_a_routine\n");
    open_in_project("plain.txt");
    run("goto_line 1");
    press("Ctrl-PgDn", "", MOD_CTRL);
    CHECK(strstr(editor.message, "no next routine") != NULL);
    stop();
}


/* ---- Leaving, writing, locks ---- */

static void
test_exit_flows(void)
{
    char one[PATH_MAX * 2];
    char two[PATH_MAX * 2];
    size_t length;
    char *bytes;

    make_file("a.txt", "a\n");
    make_file("b.txt", "b\n");
    helper_path(project, "a.txt", one, sizeof one);
    helper_path(project, "b.txt", two, sizeof two);
    start();
    open_in_project("a.txt");
    run("insert \"A\"");
    open_in_project("b.txt");
    run("insert \"B\"");

    /* Esc cancels. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("Alt-x", "x", MOD_ALT);
    CHECK(editor.quit == 0);
    CHECK(strstr(editor.message, "Cancelled") != NULL);

    /* Discard all: the editor leaves and nothing is written. */
    script_reset(&script);
    type_keys("d");
    press("Alt-x", "x", MOD_ALT);
    CHECK(editor.quit != 0);
    bytes = helper_get(one, &length);
    CHECK(bytes != NULL && strcmp(bytes, "a\n") == 0);
    free(bytes);
    editor.quit = 0;
    editor.macros.quit = 0;

    /* Save all. */
    script_reset(&script);
    type_keys("a");
    press("Alt-x", "x", MOD_ALT);
    CHECK(editor.quit != 0);
    bytes = helper_get(one, &length);
    CHECK(bytes != NULL && strcmp(bytes, "Aa\n") == 0);
    free(bytes);
    bytes = helper_get(two, &length);
    CHECK(bytes != NULL && strcmp(bytes, "Bb\n") == 0);
    free(bytes);
    editor.quit = 0;
    editor.macros.quit = 0;

    /* Review: no for the current buffer, yes for the other one. */
    run("insert \"2\"");
    CHECK(run("set_buffer 2") == 1);
    run("insert \"1\"");
    CHECK(run("set_buffer 3") == 1);
    script_reset(&script);
    type_keys("rny");
    press("Alt-x", "x", MOD_ALT);
    CHECK(editor.quit != 0);
    bytes = helper_get(one, &length);
    CHECK(bytes != NULL && strcmp(bytes, "A1a\n") == 0);
    free(bytes);
    bytes = helper_get(two, &length);
    CHECK(bytes != NULL && strcmp(bytes, "Bb\n") == 0);
    free(bytes);
    editor.quit = 0;
    editor.macros.quit = 0;
    stop();
}


static void
test_write_block(void)
{
    char path[PATH_MAX * 2];
    size_t length;
    char *bytes;
    int both = MOD_SHIFT | MOD_ALT;

    make_file("source.txt", "one\ntwo\nthree\n");
    helper_path(project, "block.out", path, sizeof path);
    start();
    open_in_project("source.txt");
    run("goto_line 1");

    /* No block: nothing is asked. */
    press("Shift-Alt-w", "W", both);
    CHECK(strstr(editor.message, "No block is marked") != NULL);
    CHECK(helper_exists(path) == 0);

    /* Esc to the question writes nothing and keeps the mark. */
    run("drop_anchor 3");
    run("down");
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    press("Shift-Alt-w", "W", both);
    CHECK(strstr(editor.message, "Cancelled") != NULL);
    CHECK(helper_exists(path) == 0);

    /* A name: the lines of the block are written to that file. */
    script_reset(&script);
    type_keys("block.out");
    enter();
    press("Shift-Alt-w", "W", both);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strcmp(bytes, "one\ntwo\n") == 0);
    free(bytes);

    /* Alt-w is still the write of the buffer. */
    press("Alt-w", "w", MOD_ALT);
    CHECK(strstr(editor.message, "Wrote 14 bytes") != NULL);

    /* A file which exists is not overwritten. */
    run("goto_line 3");
    run("drop_anchor 3");
    script_reset(&script);
    type_keys("block.out");
    enter();
    press("Shift-Alt-w", "W", both);
    CHECK(strstr(editor.message, "exists") != NULL);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && strcmp(bytes, "one\ntwo\n") == 0);
    free(bytes);
    stop();
}


static void
test_read_only_write(void)
{
    char path[PATH_MAX * 2];
    size_t length;
    char *bytes;

    make_file("locked.txt", "locked\n");
    helper_path(project, "locked.txt", path, sizeof path);
    start();
    open_in_project("locked.txt");
    CHECK(chmod(path, 0444) == 0);
    run("insert \"x\"");
    if (access(path, W_OK) != 0) {
        /* The disk says read only: the question comes; n writes nothing. */
        script_reset(&script);
        type_keys("n");
        press("Alt-w", "w", MOD_ALT);
        CHECK(strstr(editor.message, "Not written") != NULL);
        bytes = helper_get(path, &length);
        CHECK(bytes != NULL && strcmp(bytes, "locked\n") == 0);
        free(bytes);

        /* Esc is the same as n. */
        script_reset(&script);
        script_key(&script, "Esc", "\033", 0);
        press("Alt-w", "w", MOD_ALT);
        CHECK(strstr(editor.message, "Not written") != NULL);

        /* y writes it and keeps the mode. */
        script_reset(&script);
        type_keys("y");
        press("Alt-w", "w", MOD_ALT);
        CHECK(strstr(editor.message, "Wrote") != NULL);
        bytes = helper_get(path, &length);
        CHECK(bytes != NULL && strcmp(bytes, "xlocked\n") == 0);
        free(bytes);
        {
            struct stat info;

            CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0444);
        }
    }
    stop();
}


static void
test_lock_note(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX];
    char message[PATH_MAX + 200];
    pid_t other = 0;

    make_file("shared.txt", "s\n");
    helper_path(project, "shared.txt", path, sizeof path);
    start();

    /* Another live process (our parent) holds the file. */
    statedir_canonical(path, name, sizeof name);
    CHECK(slock_take(env->dir.root, name, getppid(), &other, message,
                     sizeof message) == SLOCK_FREE);
    open_in_project("shared.txt");
    CHECK(strstr(editor.message, "also open in another lmsb") != NULL);
    CHECK(run("inq_buffer_count") >= 2);

    /* A file nobody holds says nothing; leaving gives the note up. */
    make_file("alone.txt", "x\n");
    open_in_project("alone.txt");
    CHECK(strstr(editor.message, "another lmsb") == NULL);
    {
        char note[PATH_MAX + 80];
        char alone[PATH_MAX * 2];
        char alone_name[PATH_MAX];

        helper_path(project, "alone.txt", alone, sizeof alone);
        statedir_canonical(alone, alone_name, sizeof alone_name);
        CHECK(slock_note_path(env->dir.root, alone_name, note,
                              sizeof note) == 0);
        CHECK(helper_exists(note) != 0);
        CHECK(run("delete_curr_buffer") != -999);
        CHECK(helper_exists(note) == 0);
    }
    stop();
}


/* The notes have the modes 0600 in a directory of mode 0700 even with a
 * wide umask, and the editor which ends gives them up (C149). */
static void
test_lock_modes(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX];
    char note[PATH_MAX + 80];
    char directory[PATH_MAX + 80];
    struct stat info;
    mode_t old = umask(022);

    make_file("modes.txt", "x\n");
    helper_path(project, "modes.txt", path, sizeof path);
    start();
    open_in_project("modes.txt");
    statedir_canonical(path, name, sizeof name);
    CHECK(slock_note_path(env->dir.root, name, note, sizeof note) == 0);
    CHECK(helper_exists(note) != 0);
    CHECK(stat(note, &info) == 0 && (info.st_mode & 0777) == 0600);
    snprintf(directory, sizeof directory, "%s/locks", env->dir.root);
    CHECK(stat(directory, &info) == 0 && (info.st_mode & 0777) == 0700);

    /* The end of the program detaches the configuration before the editor
     * is freed, as stop does. */
    stop();
    CHECK(helper_exists(note) == 0);
    umask(old);
}


/* ---- The settings of the session ---- */

static void
test_settings(void)
{
    char sub[PATH_MAX];
    char real[8192];
    char command[PATH_MAX * 3];

    helper_path(project, "sub", sub, sizeof sub);
    CHECK(mkdir(sub, 0700) == 0);
    make_file("tool", "def f(): pass\n");
    start();
    open_in_project("tool");
    CHECK(run("probe::language") == -999);
    CHECK_TEXT(result_text, "text");
    CHECK(run("set_language \"python\"") == 1);
    snprintf(command, sizeof command, "probe::cd \"%s\"", sub);
    CHECK(run(command) == 1);
    CHECK(run("probe::cwd") == -999);
    snprintf(real, sizeof real, "%s", result_text);
    CHECK(run("color_scheme \"light\"") == 1);
    run("session::save_quiet");
    stop();

    /* A new run in another directory and another scheme: restore. */
    CHECK(chdir(top) == 0);
    start();
    CHECK(run("color_scheme \"dark\"") == 1);
    CHECK(run("probe::cwd") == -999);
    CHECK(strcmp(result_text, real) != 0);
    run("session::restore");
    CHECK(run("probe::cwd") == -999);
    CHECK_TEXT(result_text, real);
    CHECK(run("probe::scheme") == -999);
    CHECK_TEXT(result_text, "light");
    CHECK(run("probe::language") == -999);
    CHECK_TEXT(result_text, "python");
    stop();
    CHECK(chdir(top) == 0);
}


/* Restoring the session reads the scheme which was saved.  When that is the
 * scheme in use, it must not be read again: reading a scheme forgets the colors
 * which the person chose with the command Color (configuration keys
 * colors::role::NAME), and every start would lose them. */
static void
test_restore_keeps_colors(void)
{
    start();
    CHECK(run("color_scheme \"dark\"") == 1);
    run("session::save_quiet");
    CHECK(run("color_set_role \"text\" 14 1") == 1);
    CHECK_TEXT(config_get(&env->config, "colors::role::text"),
               "#ffff55 #0000aa");
    run("session::restore");
    CHECK_TEXT(env->scheme.name, "dark");
    CHECK_TEXT(config_get(&env->config, "colors::role::text"),
               "#ffff55 #0000aa");
    stop();
    CHECK(chdir(top) == 0);
}


static void
test_backup_primitives(void)
{
    start();
    make_file("bk.txt", "v0\n");
    open_in_project("bk.txt");

    /* set_backup takes the policy and gives the old one. */
    CHECK(run("set_backup 3") == 1);
    CHECK(run("set_backup 2") == 3);
    CHECK(run("set_backup 0") == 2);
    CHECK(run("set_backup 9") == 0);
    CHECK(run("set_backup 1") == 1);

    /* The policy of the configuration. */
    CHECK(run("session::backup_policy") == 1);
    CHECK(run("config_set \"backup::policy\" \"every\"") == 1);
    CHECK(run("session::backup_policy") == 2);
    CHECK(run("config_set \"backup::policy\" \"numbered\"") == 1);
    CHECK(run("session::backup_policy") == 3);
    CHECK(run("config_set \"backup::policy\" \"nonsense\"") == 1);
    CHECK(run("session::backup_policy") == 1);
    CHECK(run("config_set \"backup::keep\" \"2\"") == 1);
    CHECK(file_backup_keep() == 2);
    CHECK(run("config_set \"backup::keep\" \"0\"") == 0);
    CHECK(run("config_set \"backup::keep\" \"5\"") == 1);
    CHECK(file_backup_keep() == 5);

    /* Ctrl-W toggles between none and the policy of the configuration. */
    CHECK(run("config_set \"backup::policy\" \"numbered\"") == 1);
    press("Ctrl-w", "\027", MOD_CTRL);
    CHECK(strstr(editor.message, "Backups off") != NULL);
    CHECK(run("set_backup 0") == 0);
    CHECK(run("set_backup 0") == 0);
    press("Ctrl-w", "\027", MOD_CTRL);
    CHECK(strstr(editor.message, "Backups on") != NULL);
    CHECK(run("set_backup 1") == 3);
    CHECK(session_backup_policy(1, "every") == FILE_BACKUP_EVERY);
    CHECK(session_backup_policy(0, "every") == FILE_BACKUP_NONE);
    CHECK(session_backup_policy(1, NULL) == FILE_BACKUP_ONCE);
    CHECK(session_backup_policy(1, "none") == FILE_BACKUP_NONE);
    stop();
}


int
main(void)
{
    char here[PATH_MAX];

    CHECK(getcwd(here, sizeof here) != NULL);
    CHECK(helper_make_root(top, sizeof top, "sessprims") == 0);
    helper_path(top, "project", project, sizeof project);
    helper_path(top, "state", state_dir, sizeof state_dir);
    CHECK(mkdir(project, 0700) == 0);
    CHECK(chdir(project) == 0);
    test_ring_keys();
    test_state_round_trip();
    test_recent_files();
    test_recent_after_restore();
    test_routines();
    test_exit_flows();
    test_write_block();
    test_read_only_write();
    test_lock_note();
    test_lock_modes();
    test_settings();
    test_restore_keeps_colors();
    test_backup_primitives();
    CHECK(chdir(here) == 0);
    helper_remove_tree(top);
    if (failures != 0) {
        printf("test_session_prims: %d checks FAILED\n", failures);

        return 1;
    }
    printf("test_session_prims: all checks passed\n");

    return 0;
}
