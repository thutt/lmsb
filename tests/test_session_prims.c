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
#include "macro_core.h"
#include "session_helpers.h"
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
    "    int scrap_hex(string hex, int kind)\n"
    "    {\n"
    "        return set_scrap_info(hex_to_bytes(hex), kind);\n"
    "    }\n"
    "    string scrap_as_hex(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        inq_scrap_text(s1, n1);\n"
    "        return bytes_to_hex(s1);\n"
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
    "    bool cd(string path)\n"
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
    "    bool hist_add(string kind, string text)\n"
    "    {\n"
    "        return prompt::history_add(kind, text);\n"
    "    }\n"
    "    int hist_count(string kind)\n"
    "    {\n"
    "        return prompt::history_count(kind);\n"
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
    macro_config_attach(env);
    CHECK(editor_startup(&editor, message_text, sizeof message_text) == 0);
    CHECK(macro_load_string(editor.engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);

    /* The first command of a run brings the state back, as the start of the
     * program does with the command which restores the session. */
    editor_command(&editor, "nothing");
}


/* Deliver the events which wait: the handlers of the macros run one at a
 * time from the main loop of the program. */
static void
deliver(void)
{
    size_t i;

    for (i = 0; i < 10; i++) {
        editor_events_run(&editor, 50);
    }
}


static void
stop(void)
{
    /* The program fires the event shutdown before it ends. */
    macro_core_fire(&editor.core, EV_SHUTDOWN, "");
    deliver();
    macro_config_attach(NULL);
    macro_dialog_free(&dialogs);
    editor_free(&editor);
    session_env_free(env);
    free(env);
    env = NULL;
}


/* Run a command; returns its int result or -999, and keeps a string result.
 * The program fires the event key for every key it handles; so does this. */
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
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    } else if (result.type == MACRO_STRING) {
        snprintf(result_text, sizeof result_text, "%s", result.s);
    }
    macro_value_clear(&result);
    editor_command(&editor, "nothing");
    macro_core_fire(&editor.core, EV_KEY, "s", "Nul");
    deliver();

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
    CHECK(run("session_ring::count") == 1);
    CHECK(run("probe::scrap \"beta\\ntwo\\n\" 3") == 1);
    CHECK(run("probe::scrap \"gamma\" 1") == 1);
    CHECK(run("session_ring::count") == 3);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "gamma  [chars, 5 bytes]|beta  [lines, 9 bytes]|"
               "alpha one  [chars, 9 bytes]");

    /* The same scrap again moves nothing and adds nothing. */
    CHECK(run("probe::scrap \"gamma\" 1") == 1);
    CHECK(run("session_ring::count") == 3);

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
    CHECK(run("session_ring::count") == 2);
    CHECK(run("probe::scrap \"delta\" 1") == 1);
    CHECK(run("session_ring::count") == 2);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "delta  [chars, 5 bytes]|ab  [column, 6 bytes]");
    CHECK(run("config_set \"scrap::ring\" \"0\"") == 1);
    CHECK(run("session_ring::count") == 0);
    CHECK(run("probe::scrap \"epsilon\" 1") == 1);
    CHECK(run("session_ring::count") == 0);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "epsilon");
    CHECK(run("config_set \"scrap::ring\" \"10\"") == 1);
    CHECK(run("scrapper::clear") == 1);
    CHECK(strstr(editor.message, "(1 scrap removed)") != NULL);
    CHECK(run("session_ring::count") == 0);

    /* The size limit: a longer scrap is the scrap but not in the ring. */
    CHECK(run("config_set \"scrap::ring_bytes\" \"6\"") == 1);
    CHECK(run("probe::scrap \"0123456\" 1") == 1);
    CHECK(run("session_ring::count") == 0);
    CHECK(run("probe::scrap \"012345\" 1") == 1);
    CHECK(run("session_ring::count") == 1);
    CHECK(run("config_set \"scrap::ring_bytes\" \"65536\"") == 1);

    /* Shift-Del asks; n keeps the ring, y empties it and the scrap. */
    script_reset(&script);
    type_keys("n");
    press("Shift-Del", "", MOD_SHIFT);
    CHECK(run("session_ring::count") == 1);
    script_reset(&script);
    type_keys("y");
    press("Shift-Del", "", MOD_SHIFT);
    CHECK(run("session_ring::count") == 0);
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "");

    /* An empty ring says so and pastes nothing. */
    script_reset(&script);
    press("Shift-Ins", "", MOD_SHIFT);
    CHECK(strstr(editor.message, "scrap ring is empty") != NULL);
    stop();
}


/* A ring which cannot give the scrap which was chosen (a stand-in module
 * for the ring which lists one scrap and refuses to use it): Shift-Ins and
 * Ctrl-Ins do nothing (item C212). */
static const char stub_ring[] =
    "module session_ring {\n"
    "    int count(void)\n"
    "    {\n"
    "        return 1;\n"
    "    }\n"
    "    string label(int n)\n"
    "    {\n"
    "        return \"stub\";\n"
    "    }\n"
    "    int use(int n)\n"
    "    {\n"
    "        return 0;\n"
    "    }\n"
    "}\n";


static void
test_ring_changes(void)
{
    struct macro_error error;

    start();
    CHECK(macro_load_string(editor.engine, "session_ring.cb", stub_ring,
                            strlen(stub_ring), &error) == 0);
    script_reset(&script);
    enter();
    CHECK(run("scrapper::paste_key") == 0);
    CHECK(run("probe::text") == -999);
    CHECK_TEXT(result_text, "");
    script_reset(&script);
    enter();
    CHECK(run("scrapper::pick_key") == 0);
    CHECK(strstr(editor.message, "The scrap is now the one chosen.") == NULL);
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
    CHECK(run("session_ring::count") == 2);
    CHECK(run("probe::hist_add \"edit\" \"one.txt\"") == 1);
    CHECK(run("probe::hist_add \"edit\" \"two.txt\"") == 1);
    CHECK(run("probe::hist_add \"find\" \"needle\"") == 1);
    /* A kind which holds secrets is refused when the line is added. */
    CHECK(run("probe::hist_add \"password\" \"hunter2\"") == 0);
    CHECK(run("session_ring::save") == -999);
    CHECK(run("state_save") == 1);
    helper_path(state_dir, "ring.txt", path, sizeof path);
    CHECK(helper_exists(path) != 0);
    stop();

    start();
    CHECK(run("probe::scrap_text") == -999);
    CHECK_TEXT(result_text, "second\nline\n");
    CHECK(run("session_ring::count") == 2);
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
    CHECK(run("session_ring::save") == -999);
    CHECK(run("state_save") == 1);
    CHECK(helper_exists(path) == 0);
    stop();

    start();
    CHECK(run("session_ring::count") == 0);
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
    CHECK(run("session_ring::count") == 0);
    CHECK(strstr(env->notes, "history.txt") != NULL);
    CHECK(helper_exists(path) == 0);
    snprintf(path + strlen(path), sizeof path - strlen(path), ".bad");
    CHECK(helper_exists(path) != 0);
    CHECK(run("probe::hist_count \"edit\"") == 0);
    CHECK(run("session_ring::save") == -999);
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
    CHECK(run("session_ring::save") == -999);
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
    CHECK(run("session_ring::save") == -999);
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
        int64_t before = run("routine_scan::started");

        CHECK(run("routines::entries") == -999);
        CHECK(run("routine_scan::started") == before);
        run("goto_line 1");
        run("insert \"def added(): pass\\n\"");
        press("Ctrl-PgDn", "", MOD_CTRL);
        CHECK(run("probe::line") == 4);
        CHECK(run("routine_scan::started") == before + 1);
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


/* The path of the lock note of a whole file name in the state directory. */
static void
note_path(const char *name, char *note, size_t size)
{
    snprintf(note, size, "%s/locks/%016llx", env->dir.root,
             statedir_hash(name));
}


/* Write the lock note of a process, as an editor does which holds a file. */
static void
hold_note(const char *name, long pid)
{
    char note[PATH_MAX + 80];
    char directory[PATH_MAX + 80];
    char text[PATH_MAX + 80];

    snprintf(directory, sizeof directory, "%s/locks", env->dir.root);
    mkdir(directory, 0700);
    note_path(name, note, sizeof note);
    snprintf(text, sizeof text, "%ld\n%s\n", pid, name);
    CHECK(helper_put(note, text, strlen(text)) == 0);
}


static void
test_lock_note(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX];

    make_file("shared.txt", "s\n");
    helper_path(project, "shared.txt", path, sizeof path);
    start();

    /* Another live process (our parent) holds the file. */
    statedir_canonical(path, name, sizeof name);
    hold_note(name, conv_long(getppid()));
    open_in_project("shared.txt");
    deliver();
    CHECK(strstr(editor.message, "also open in another lmsb") != NULL);
    CHECK(run("inq_buffer_count") >= 2);

    /* A file nobody holds says nothing; leaving gives the note up. */
    make_file("alone.txt", "x\n");
    open_in_project("alone.txt");
    deliver();
    CHECK(strstr(editor.message, "another lmsb") == NULL);
    {
        char note[PATH_MAX + 80];
        char alone[PATH_MAX * 2];
        char alone_name[PATH_MAX];

        helper_path(project, "alone.txt", alone, sizeof alone);
        statedir_canonical(alone, alone_name, sizeof alone_name);
        note_path(alone_name, note, sizeof note);
        CHECK(helper_exists(note) != 0);
        CHECK(run("delete_curr_buffer") != -999);
        deliver();
        CHECK(helper_exists(note) == 0);
    }

    /* A note of a process which is gone is replaced without a word. */
    make_file("stale.txt", "x\n");
    helper_path(project, "stale.txt", path, sizeof path);
    statedir_canonical(path, name, sizeof name);
    hold_note(name, 2147483646L);
    open_in_project("stale.txt");
    deliver();
    CHECK(strstr(editor.message, "another lmsb") == NULL);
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
    deliver();
    statedir_canonical(path, name, sizeof name);
    note_path(name, note, sizeof note);
    CHECK(helper_exists(note) != 0);
    CHECK(stat(note, &info) == 0 && (info.st_mode & 0777) == 0600);
    snprintf(directory, sizeof directory, "%s/locks", env->dir.root);
    CHECK(stat(directory, &info) == 0 && (info.st_mode & 0777) == 0700);

    /* The end of the program fires the event shutdown, as stop does. */
    stop();
    CHECK(helper_exists(note) == 0);
    umask(old);
}


/* The rules of the ring: what is put in, what is left out, the limits and the
 * text of a label. */
static void
test_ring_rules(void)
{
    char wide[128];
    char label[256];

    start();
    CHECK(run("config_set \"scrap::ring\" \"3\"") == 1);
    CHECK(run("config_set \"scrap::ring_bytes\" \"100\"") == 1);
    CHECK(run("session_ring::count") == 0);

    /* An empty scrap is not put in. */
    CHECK(run("probe::scrap \"\" 1") == 1);
    CHECK(run("session_ring::count") == 0);
    CHECK(run("probe::scrap \"one\" 1") == 1);
    CHECK(run("probe::scrap \"two\" 1") == 1);
    CHECK(run("probe::scrap \"three\\n\" 3") == 1);
    CHECK(run("session_ring::count") == 3);
    CHECK(run("session_ring::label 4") == -999);
    CHECK_TEXT(result_text, "");

    /* The fourth entry pushes out the oldest. */
    CHECK(run("probe::scrap \"four\" 1") == 1);
    CHECK(run("session_ring::count") == 3);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "four  [chars, 4 bytes]|three  [lines, 6 bytes]|"
               "two  [chars, 3 bytes]");

    /* An equal entry moves to the front. */
    CHECK(run("probe::scrap \"two\" 1") == 1);
    CHECK(run("session_ring::count") == 3);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "two  [chars, 3 bytes]|four  [chars, 4 bytes]|"
               "three  [lines, 6 bytes]");

    /* The same bytes of another kind are another entry. */
    CHECK(run("probe::scrap \"two\" 3") == 1);
    CHECK(run("session_ring::count") == 3);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "two  [lines, 3 bytes]|two  [chars, 3 bytes]|"
               "four  [chars, 4 bytes]");

    /* A scrap which is too long is the scrap but not in the ring. */
    CHECK(run("session_ring::clear") == 3);
    memset(wide, 'x', 101);
    wide[101] = '\0';
    snprintf(label, sizeof label, "probe::scrap \"%s\" 1", wide);
    CHECK(run(label) == 1);
    CHECK(run("session_ring::count") == 0);
    wide[100] = '\0';
    snprintf(label, sizeof label, "probe::scrap \"%s\" 1", wide);
    CHECK(run(label) == 1);
    CHECK(run("session_ring::count") == 1);

    /* Lowering the limit drops the oldest; zero turns the ring off; a limit
     * above the largest one is cut to it. */
    CHECK(run("config_set \"scrap::ring\" \"10\"") == 1);
    CHECK(run("session_ring::clear") == 1);
    CHECK(run("probe::scrap \"a\" 1") == 1);
    CHECK(run("probe::scrap \"b\" 1") == 1);
    CHECK(run("probe::scrap \"c\" 1") == 1);
    CHECK(run("config_set \"scrap::ring\" \"2\"") == 1);
    CHECK(run("session_ring::count") == 2);
    CHECK(run("probe::ring") == -999);
    CHECK_TEXT(result_text, "c  [chars, 1 bytes]|b  [chars, 1 bytes]");
    CHECK(run("config_set \"scrap::ring\" \"0\"") == 1);
    CHECK(run("session_ring::count") == 0);

    /* The label has the first line, the size and the kind; control bytes
     * are shown as blanks and a long line is cut. */
    CHECK(run("config_set \"scrap::ring\" \"10\"") == 1);
    CHECK(run("probe::scrap \"first line\\nsecond\\n\" 3") == 1);
    CHECK(run("session_ring::label 1") == -999);
    CHECK_TEXT(result_text, "first line  [lines, 18 bytes]");
    CHECK(run("probe::scrap \"a\\tb\" 1") == 1);
    CHECK(run("session_ring::label 1") == -999);
    CHECK_TEXT(result_text, "a b  [chars, 3 bytes]");
    memset(wide, 'w', 80);
    wide[80] = '\0';
    snprintf(label, sizeof label, "probe::scrap \"%s\" 1", wide);
    CHECK(run(label) == 1);
    CHECK(run("session_ring::label 1") == -999);
    CHECK(strstr(result_text, "wwww...  [chars, 80 bytes]") != NULL);
    CHECK(strlen(result_text) == 48 + strlen("...  [chars, 80 bytes]"));
    CHECK(run("probe::scrap \"x\\ny\\n\" 2") == 1);
    CHECK(run("session_ring::label 1") == -999);
    CHECK_TEXT(result_text, "x  [column, 4 bytes]");
    CHECK(run("session_ring::use 99") == 0);
    stop();
}


/* The ring file: every byte survives, the file is ASCII with short lines,
 * a smaller limit drops the oldest, and a bad file is skipped, or moved
 * aside, without a failure of the start. */
static void
test_ring_file(void)
{
    char path[PATH_MAX * 2];
    char moved[PATH_MAX * 2 + 16];
    char hex[2 * 255 + 1];
    char command[2 * 255 + 80];
    char *text;
    size_t length = 0;
    size_t i;

    helper_path(state_dir, "ring.txt", path, sizeof path);
    unlink(path);
    for (i = 0; i < 255; i++) {
        snprintf(hex + 2 * i, 3, "%02x", conv_uint(conv_i64(i + 1)));
    }
    start();
    snprintf(command, sizeof command, "probe::scrap_hex \"%s\" 1", hex);
    CHECK(run(command) == 1);
    CHECK(run("probe::scrap \"line one\\r\\nline two\\n\" 3") == 1);
    CHECK(run("probe::scrap \"ab\\ncd\\n\" 2") == 1);
    CHECK(run("session_ring::count") == 3);
    CHECK(run("session_ring::save") == -999);
    text = helper_get(path, &length);
    CHECK(text != NULL);
    if (text != NULL) {
        size_t line = 0;

        for (i = 0; i < length; i++) {
            CHECK(conv_uchar(text[i]) < 127);
            if (text[i] == '\n') {
                line = 0;
            } else {
                line++;
                CHECK(line < 4100);
            }
        }
        CHECK(strncmp(text, "[ring]\nversion=1\n", 17) == 0);
    }
    free(text);
    stop();

    /* The ring comes back whole, with the bytes of the oldest entry. */
    start();
    CHECK(run("session_ring::count") == 3);
    CHECK(run("session_ring::use 3") == 1);
    CHECK(run("probe::scrap_as_hex") == -999);
    CHECK_TEXT(result_text, hex);
    stop();

    /* A smaller limit at the next start drops the oldest. */
    start();
    CHECK(run("config_set \"scrap::ring\" \"2\"") == 1);
    CHECK(run("session_ring::count") == 2);
    stop();
    unlink(path);

    /* Bad lines are skipped; the good entries stay.  An entry with a good
     * line of text and then a bad one is dropped whole. */
    {
        const char *bad = "[ring]\nversion=1\n\n[entry]\nkind=1\nwidth=0\n"
            "text=\"good\"\n\n[entry]\nkind=9\nwidth=0\ntext=\"kind\"\n\n"
            "[entry]\nkind=3\nwidth=0\ntext=\"bad escape \\q\"\n"
            "nonsense line\n\n[entry]\nkind=3\nwidth=0\ntext=\"ok\\n\"\n\n"
            "[entry]\nkind=1\nwidth=0\ntext=\"part\"\ntext=\"bad \\q\"\n";

        CHECK(helper_put(path, bad, strlen(bad)) == 0);
        start();
        CHECK(run("session_ring::count") == 2);
        CHECK(run("probe::ring") == -999);
        CHECK_TEXT(result_text, "good  [chars, 4 bytes]|ok  [lines, 3 bytes]");
        stop();
        unlink(path);
    }

    /* Not a ring file (it has no header at its start): moved aside, never
     * fatal; the next one gets the next name. */
    snprintf(moved, sizeof moved, "%s.bad", path);
    unlink(moved);
    snprintf(moved, sizeof moved, "%s.bad.1", path);
    unlink(moved);
    CHECK(helper_put(path, "garbage\nmore garbage\n", 21) == 0);
    start();
    CHECK(run("session_ring::count") == 0);
    CHECK(strstr(editor.message, "not good") != NULL);
    CHECK(strstr(editor.message, ".bad") != NULL);
    CHECK(helper_exists(path) == 0);
    snprintf(moved, sizeof moved, "%s.bad", path);
    CHECK(helper_file_is(moved, "garbage\nmore garbage\n", 21) != 0);
    stop();
    CHECK(helper_put(path, "version=1\n[ring]\n", 16) == 0);
    start();
    CHECK(run("session_ring::count") == 0);
    snprintf(moved, sizeof moved, "%s.bad.1", path);
    CHECK(helper_exists(moved) != 0);
    stop();

    /* A newer version is moved aside and not read. */
    CHECK(helper_put(path, "[ring]\nversion=2\n\n[entry]\nkind=1\nwidth=0\n"
                     "text=\"x\"\n", 49) == 0);
    start();
    CHECK(run("session_ring::count") == 0);
    CHECK(strstr(editor.message, "newer version") != NULL);
    CHECK(helper_exists(path) == 0);
    stop();

    /* A directory in the place of the file is a message, not a crash. */
    CHECK(mkdir(path, 0700) == 0);
    start();
    CHECK(run("session_ring::count") == 0);
    stop();
    rmdir(path);
}


/* Lock notes which are not good, which belong to another file, or which a
 * process wrote that is gone; a state directory which cannot hold notes. */
static void
test_lock_cases(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX];
    char note[PATH_MAX + 80];
    char directory[PATH_MAX + 80];
    char *text;
    size_t length = 0;
    char own[32];

    make_file("cases.txt", "x\n");
    helper_path(project, "cases.txt", path, sizeof path);
    start();
    statedir_canonical(path, name, sizeof name);
    note_path(name, note, sizeof note);
    snprintf(directory, sizeof directory, "%s/locks", env->dir.root);
    mkdir(directory, 0700);
    snprintf(own, sizeof own, "%ld\n", conv_long(getpid()));

    /* A note for another path with the same hash is not ours; a bad note is
     * replaced; both without a word. */
    CHECK(helper_put(note, "1\n/other/path\n", 14) == 0);
    open_in_project("cases.txt");
    deliver();
    CHECK(strstr(editor.message, "another lmsb") == NULL);
    text = helper_get(note, &length);
    CHECK(text != NULL && strncmp(text, own, strlen(own)) == 0);
    free(text);
    CHECK(run("delete_curr_buffer") != -999);
    deliver();
    CHECK(helper_exists(note) == 0);
    CHECK(helper_put(note, "nonsense", 8) == 0);
    open_in_project("cases.txt");
    deliver();
    CHECK(strstr(editor.message, "another lmsb") == NULL);
    text = helper_get(note, &length);
    CHECK(text != NULL && strncmp(text, own, strlen(own)) == 0);
    free(text);

    /* The note of another process is not given up by this one. */
    CHECK(run("delete_curr_buffer") != -999);
    deliver();
    CHECK(helper_exists(note) == 0);
    hold_note(name, conv_long(getppid()));
    open_in_project("cases.txt");
    deliver();
    CHECK(run("delete_curr_buffer") != -999);
    deliver();
    CHECK(helper_exists(note) != 0);
    unlink(note);
    stop();

    /* A state directory which cannot hold the notes: no note, no message,
     * no failure. */
    start();
    helper_remove_tree(directory);
    CHECK(helper_put(directory, "x", 1) == 0);
    open_in_project("cases.txt");
    deliver();
    CHECK(strstr(editor.message, "another lmsb") == NULL);
    CHECK(run("inq_buffer_count") >= 1);
    stop();
    unlink(directory);
}


/* A ring file with CR LF line ends, a ring file which cannot be moved aside
 * (it is ignored with a message), and a ring without a state directory. */
static void
test_ring_gaps(void)
{
    char path[PATH_MAX * 2];
    char moved[PATH_MAX * 2 + 16];
    size_t i;

    helper_path(state_dir, "ring.txt", path, sizeof path);
    unlink(path);

    /* A ring file with CR LF line ends is read. */
    {
        const char *crlf = "[ring]\r\nversion=1\r\n\r\n[entry]\r\nkind=1\r\n"
            "width=0\r\ntext=\"crlf\"\r\n";

        CHECK(helper_put(path, crlf, strlen(crlf)) == 0);
        start();
        CHECK(run("session_ring::count") == 1);
        CHECK(run("probe::ring") == -999);
        CHECK_TEXT(result_text, "crlf  [chars, 4 bytes]");
        stop();
        unlink(path);
    }

    /* Every name for the file which is moved aside is taken: the file stays
     * and the message says so. */
    CHECK(helper_put(path, "garbage\n", 8) == 0);
    for (i = 0; i < 100; i++) {
        if (i == 0) {
            snprintf(moved, sizeof moved, "%s.bad", path);
        } else {
            snprintf(moved, sizeof moved, "%s.bad.%zu", path, i);
        }
        CHECK(helper_put(moved, "old\n", 4) == 0);
    }
    start();
    CHECK(run("session_ring::count") == 0);
    CHECK(strstr(editor.message, "cannot be moved aside") != NULL);
    CHECK(helper_exists(path) != 0);
    stop();
    for (i = 0; i < 100; i++) {
        if (i == 0) {
            snprintf(moved, sizeof moved, "%s.bad", path);
        } else {
            snprintf(moved, sizeof moved, "%s.bad.%zu", path, i);
        }
        unlink(moved);
    }

    /* A directory which cannot be written: the move fails the same way (the
     * super user is not stopped by the mode, so it does not run for it). */
    if (geteuid() != 0) {
        CHECK(helper_put(path, "garbage\n", 8) == 0);
        CHECK(chmod(state_dir, 0500) == 0);
        start();
        CHECK(run("session_ring::count") == 0);
        CHECK(strstr(editor.message, "cannot be moved aside") != NULL);
        CHECK(chmod(state_dir, 0700) == 0);
        stop();
        unlink(path);
    }

    /* Without a state directory the ring is not written. */
    start();
    env->dir.root[0] = '\0';
    CHECK(run("probe::scrap \"nowhere\" 1") == 1);
    CHECK(run("session_ring::count") == 1);
    CHECK(run("session_ring::save") == -999);
    CHECK(helper_exists(path) == 0);
    CHECK(run("state::where") == -999);
    CHECK_TEXT(result_text, "");
    CHECK_TEXT(editor.message, "There is no state directory.");
    stop();
    unlink(path);
}


/* Notes of the files which are not good, a close without a note, and the
 * place of the state which a command tells. */
static void
test_lock_and_state_gaps(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX];
    char note[PATH_MAX + 80];
    char directory[PATH_MAX + 80];
    char expect[PATH_MAX + 80];
    char *text;
    size_t length = 0;
    char own[32];

    make_file("gaps.txt", "x\n");
    helper_path(project, "gaps.txt", path, sizeof path);
    start();

    /* The state is kept in a directory, and the command says which. */
    CHECK(run("state::where") == -999);
    CHECK_TEXT(result_text, env->dir.root);
    snprintf(expect, sizeof expect, "The state is kept in %s.",
             env->dir.root);
    CHECK_TEXT(editor.message, expect);

    /* A kind of prompt whose name has signs at its end is the same kind
     * without them, and a kind which is only signs has no history. */
    CHECK(run("probe::hist_add \"gap kind!!\" \"one\"") == 1);
    CHECK(run("probe::hist_count \"gap kind\"") == 1);
    CHECK(run("probe::hist_add \"!!!\" \"two\"") == 0);
    CHECK(run("probe::hist_count \"!!!\"") == 0);

    /* The close of a file when no note was taken, and of no file. */
    macro_core_fire(&editor.core, EV_FILE_CLOSED, "is", 1L, path);
    deliver();
    macro_core_fire(&editor.core, EV_FILE_CLOSED, "is", 1L, "");
    deliver();

    /* A note of two lines whose first line is not a process number is
     * replaced without a word. */
    statedir_canonical(path, name, sizeof name);
    note_path(name, note, sizeof note);
    snprintf(directory, sizeof directory, "%s/locks", env->dir.root);
    mkdir(directory, 0700);
    snprintf(own, sizeof own, "%ld\n", conv_long(getpid()));
    CHECK(helper_put(note, "12x\n/other\n", 11) == 0);
    open_in_project("gaps.txt");
    deliver();
    CHECK(strstr(editor.message, "another lmsb") == NULL);
    text = helper_get(note, &length);
    CHECK(text != NULL && strncmp(text, own, strlen(own)) == 0);
    free(text);

    /* The close of another file: the note of the first stays. */
    macro_core_fire(&editor.core, EV_FILE_CLOSED, "is", 1L, "/not/taken");
    deliver();
    macro_core_fire(&editor.core, EV_FILE_CLOSED, "is", 1L, "");
    deliver();
    CHECK(helper_exists(note) != 0);
    stop();
    CHECK(helper_exists(note) == 0);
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
    test_ring_changes();
    test_state_round_trip();
    test_recent_files();
    test_recent_after_restore();
    test_routines();
    test_exit_flows();
    test_write_block();
    test_read_only_write();
    test_lock_note();
    test_lock_modes();
    test_lock_cases();
    test_ring_rules();
    test_ring_file();
    test_ring_gaps();
    test_lock_and_state_gaps();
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
