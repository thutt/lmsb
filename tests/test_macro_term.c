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
 * Unit test of the terminal primitives and of the macros macros/term.cb and
 * macros/claude.cb, through the engine as a macro reaches them, with fake
 * programs (scripts which the test writes) in place of the shell and of
 * claude: where a terminal starts (the directory of the current file), the
 * arguments of the configuration key claude::command, a missing program,
 * what claude::send_location and claude::send_selection type (and that no
 * Enter is sent), the terminal which gets it, the keys, the scrollback
 * switch and the closing question.  No display is needed, nothing depends on
 * the clock: the test waits for the descriptors and counts rounds.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "macro_dialog.h"
#include "keynames.h"
#include "macro_config.h"
#include "session_helpers.h"
#include "statedir.h"
#include "unused.h"

#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define WATCHDOG_SECONDS 120
#define ROUNDS 400

static char root[PATH_MAX];
static char project[PATH_MAX * 2];
static char dirs[2][PATH_MAX];
static char result_text[512];
static struct editor editor;
static struct session_env *env;
static int ask_answer;
static char last_question[300];
static int ask_count;
static struct layer_stack stack;
static struct layer_host host;
static struct script events;
static struct macro_dialog dialogs;


static int
ask_hook(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(choices);
    snprintf(last_question, sizeof last_question, "%s", question);
    ask_count++;

    return ask_answer;
}


/* The answer of the next prompt (Esc for an empty text). */
static void
answer_prompt(const char *text)
{
    if (text[0] == '\0') {
        script_key(&events, "Esc", "", 0);

        return;
    }
    script_type(&events, text);
    script_key(&events, "Enter", "\n", 0);
}


static void
make_script(const char *name, const char *body, char *path, size_t size)
{
    char text[4096];

    snprintf(text, sizeof text, "#!/bin/sh\n%s", body);
    helper_path(root, name, path, size);
    helper_put(path, text, strlen(text));
    chmod(path, 0700);
}


static void
setup(void)
{
    struct session_places places;
    char state_path[PATH_MAX * 2];
    char config_path[PATH_MAX * 2];

    CHECK(editor_init(&editor, 80, 24) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    CHECK(editor_startup(&editor, result_text, sizeof result_text) == 0);
    editor_set_hooks(&editor, NULL, ask_hook, NULL);
    layer_stack_init(&stack);
    script_host(&host, &stack, &events);
    script_reset(&events);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    ask_answer = 'y';
    ask_count = 0;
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
    macro_dialog_free(&dialogs);
    editor_free(&editor);
}


static void
run(const char *command)
{
    editor_command(&editor, command);
}


static int
wait_for_text(int id, const char *wanted)
{
    int round;

    for (round = 0; round < ROUNDS; round++) {
        size_t length;
        char *text;
        int found;
        int fds[TERMS_MAX];
        size_t count;
        struct pollfd wait_for[TERMS_MAX];
        size_t i;

        editor_poll(&editor);
        text = terms_text(&editor.terms, id, 1, &length);

        /* A long line wraps in the terminal: compare without the line
         * ends. */
        if (text != NULL) {
            size_t to = 0;
            size_t from;

            for (from = 0; from < length; from++) {
                if (text[from] != '\n') {
                    text[to] = text[from];
                    to++;
                }
            }
            text[to] = '\0';
        }
        found = text != NULL && strstr(text, wanted) != NULL;
        free(text);
        if (found != 0) {
            return 1;
        }
        count = terms_fds(&editor.terms, fds, TERMS_MAX);
        for (i = 0; i < count; i++) {
            wait_for[i].fd = fds[i];
            wait_for[i].events = POLLIN;
        }
        poll(wait_for, count, 100);
    }

    return 0;
}


/* Wait until a file has at least the wanted bytes; returns its content. */
static size_t
wait_for_file(const char *path, size_t wanted, char *out, size_t size)
{
    int round;
    size_t length = 0;

    for (round = 0; round < ROUNDS; round++) {
        FILE *stream = fopen(path, "rb");

        if (stream != NULL) {
            length = fread(out, 1, size - 1, stream);
            fclose(stream);
            if (length >= wanted) {
                break;
            }
        }
        poll(NULL, 0, 25);
    }
    out[length] = '\0';

    return length;
}


static int
only_terminal(void)
{
    int ids[TERMS_MAX];

    if (terms_list(&editor.terms, ids, TERMS_MAX) != 1) {
        return 0;
    }

    return ids[0];
}


/* ---- The tests ---- */

static void
open_file(const char *name, const char *text)
{
    char path[PATH_MAX * 2];
    char message[300];

    helper_path(project, name, path, sizeof path);
    helper_put(path, text, strlen(text));
    CHECK(editor_open(&editor, path, message, sizeof message) == FILES_OK);
}


static void
test_shell_directory(void)
{
    char script[PATH_MAX * 2];
    int id;

    make_script("shell.sh", "echo \"PWD:$(pwd)\"\necho \"TERM:$TERM\"\n"
                "read x\n", script, sizeof script);
    setenv("SHELL", script, 1);
    setup();

    /* With no file the terminal starts where the editor is. */
    run("term::shell");
    id = only_terminal();
    CHECK(id != 0);
    CHECK(wait_for_text(id, "TERM:xterm-256color") != 0);
    {
        char want[PATH_MAX * 4];
        char cwd[PATH_MAX];

        CHECK(getcwd(cwd, sizeof cwd) != NULL);
        snprintf(want, sizeof want, "PWD:%s", cwd);
        CHECK(wait_for_text(id, want) != 0);
    }
    CHECK(terms_close(&editor.terms, id) == 0);

    /* With a file it starts in the directory of the file. */
    open_file("notes.txt", "text\n");
    run("term::shell");
    id = only_terminal();
    CHECK(id != 0);
    {
        char want[PATH_MAX * 4];

        snprintf(want, sizeof want, "PWD:%s", project);
        CHECK(wait_for_text(id, want) != 0);
    }
    teardown();
}


/* The terminal of a file in the root directory starts in the root, and that
 * of a file renamed with output_file starts in the directory it names. */
static void
test_shell_directory_edges(void)
{
    char script[PATH_MAX * 2];
    char want[PATH_MAX * 4];
    char cwd[PATH_MAX];
    int id;

    make_script("edges.sh", "echo \"PWD:$(pwd)END\"\nread x\n", script,
                sizeof script);
    setenv("SHELL", script, 1);
    setup();
    CHECK(getcwd(cwd, sizeof cwd) != NULL);

    run("open_buffer \"/lmsb-gap-term.txt\"");
    run("term::shell");
    id = only_terminal();
    CHECK(id != 0);
    CHECK(wait_for_text(id, "PWD:/END") != 0);
    CHECK(terms_close(&editor.terms, id) == 0);

    run("output_file \"plain-name.txt\"");
    run("term::shell");
    id = only_terminal();
    CHECK(id != 0);
    snprintf(want, sizeof want, "PWD:%sEND", cwd);
    CHECK(wait_for_text(id, want) != 0);
    teardown();
}



static void
test_command_prompt(void)
{
    char script[PATH_MAX * 2];
    char line[PATH_MAX * 2 + 64];
    int id;

    make_script("cmd.sh", "echo \"ARGS:$# [$1] [$2]\"\nread x\n", script,
                sizeof script);
    setup();
    open_file("cmd.txt", "x\n");
    snprintf(line, sizeof line, "%s alpha beta", script);
    answer_prompt(line);
    run("term::command");
    id = only_terminal();
    CHECK(id != 0);
    CHECK(wait_for_text(id, "ARGS:2 [alpha] [beta]") != 0);
    terms_close(&editor.terms, id);

    /* Esc, an empty line, and a program which is not there. */
    answer_prompt("");
    run("term::command");
    CHECK(terms_count(&editor.terms) == 0);
    answer_prompt("lmsb-no-such-program x");
    run("term::command");
    CHECK(terms_count(&editor.terms) == 0);
    CHECK_TEXT(editor.message, "lmsb-no-such-program: command not found");
    CHECK(editor.message_is_error == 1);
    teardown();
}


static void
test_claude_run(void)
{
    char script[PATH_MAX * 2];
    char line[PATH_MAX * 2 + 64];
    char *old_path = getenv("PATH");
    char saved_path[PATH_MAX * 4];
    size_t buffers;
    int id;

    make_script("fake-claude.sh", "echo \"CLAUDE:$# [$1] [$2]\"\n"
                "echo \"PWD:$(pwd)\"\nread x\n", script, sizeof script);
    setup();
    open_file("claude.txt", "x\n");
    snprintf(line, sizeof line,
             "config_set claude::command \"%s --flag value\"", script);
    run(line);
    run("claude::run");
    id = only_terminal();
    CHECK(id != 0);
    CHECK(wait_for_text(id, "CLAUDE:2 [--flag] [value]") != 0);
    {
        char want[PATH_MAX * 4];

        snprintf(want, sizeof want, "PWD:%s", project);
        CHECK(wait_for_text(id, want) != 0);
    }
    terms_close(&editor.terms, id);

    /* The default is the program claude: with none on the path the message
     * is that and nothing else. */
    snprintf(saved_path, sizeof saved_path, "%s",
             old_path != NULL ? old_path : "");
    run("config_set claude::command \"claude\"");
    buffers = bufferlist_count(&editor.buffers);
    setenv("PATH", root, 1);
    run("claude::run");
    setenv("PATH", saved_path, 1);
    CHECK(terms_count(&editor.terms) == 0);
    CHECK(bufferlist_count(&editor.buffers) == buffers);
    CHECK_TEXT(editor.message, "claude: command not found");
    CHECK(editor.message_is_error == 1);
    teardown();
}


/* A fake claude which keeps what it is typed, byte by byte, in a file. */
static void
make_capture(const char *name, const char *capture, int bracketed,
             char *script, size_t size)
{
    char body[PATH_MAX * 2 + 200];

    snprintf(body, sizeof body, "%sstty raw -echo\necho armed\nexec cat > "
             "%s\n", bracketed != 0 ? "printf '\\033[?2004h'\n" : "",
             capture);
    make_script(name, body, script, size);
}


/* A terminal of a fake claude in a second window, and the window of the
 * file as the current one. */
static int
start_capture(const char *name, const char *capture, int bracketed)
{
    char script[PATH_MAX * 2];
    char line[PATH_MAX * 2 + 64];
    int id;

    make_capture(name, capture, bracketed, script, sizeof script);
    snprintf(line, sizeof line, "config_set claude::command \"%s\"", script);
    run(line);
    run("split_window 0");
    run("claude::run");
    id = terms_current(&editor.terms);
    CHECK(id != 0);
    CHECK(wait_for_text(id, "armed") != 0);
    windows_focus(&editor.windows, windows_at(&editor.windows, 0));
    CHECK(terms_current(&editor.terms) == 0);

    return id;
}


static void
test_send_location(void)
{
    char capture[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char got[PATH_MAX * 4 + 64];
    char want[PATH_MAX * 4 + 64];
    int id;
    size_t length;

    setup();

    /* Nothing to send to, and nothing to send. */
    run("claude::send_location");
    CHECK_TEXT(editor.message, "This buffer has no file.");
    open_file("loc.txt", "one\ntwo\nthree\nfour\n");
    run("claude::send_location");
    CHECK_TEXT(editor.message,
               "There is no terminal; start claude with Shift-F8.");
    CHECK(editor.message_is_error == 1);

    helper_path(root, "capture1.bin", capture, sizeof capture);
    id = start_capture("cap1.sh", capture, 0);
    run("goto_line 3");
    editor_message(&editor, 0, "");
    run("claude::send_location");
    CHECK(editor.message_is_error == 0);

    /* Marker after it: whatever was typed between is in the file. */
    terms_send(&editor.terms, id, "|END", 4);
    helper_path(project, "loc.txt", path, sizeof path);
    snprintf(want, sizeof want, "%s:3|END", path);
    length = wait_for_file(capture, strlen(want), got, sizeof got);
    CHECK(length == strlen(want));
    CHECK_TEXT(got, want);

    /* Another terminal made later does not take what is sent. */
    {
        char script[PATH_MAX * 2];
        int other;

        make_script("other.sh", "echo other\nread x\n", script,
                    sizeof script);
        setenv("SHELL", script, 1);
        windows_focus(&editor.windows, windows_at(&editor.windows, 1));
        run("term::shell");
        other = terms_current(&editor.terms);
        CHECK(other != 0 && other != id);
        windows_focus(&editor.windows, windows_at(&editor.windows, 0));
        run("goto_line 1");
        run("claude::send_location");
        terms_send(&editor.terms, id, "|2", 2);
        snprintf(want, sizeof want, "%s:3|END%s:1|2", path, path);
        length = wait_for_file(capture, strlen(want), got, sizeof got);
        CHECK(length == strlen(want));
        CHECK_TEXT(got, want);
    }
    teardown();
}


static void
test_send_selection(void)
{
    char capture[PATH_MAX * 2];
    char got[PATH_MAX * 4 + 64];
    int id;
    size_t length;

    setup();
    open_file("sel.txt", "line one\nline two\nline three\n");
    helper_path(root, "capture2.bin", capture, sizeof capture);
    id = start_capture("cap2.sh", capture, 1);

    /* Nothing is marked: nothing is sent. */
    run("claude::send_selection");
    CHECK_TEXT(editor.message, "Nothing is marked.");

    run("goto_line 2");
    run("beginning_of_line");
    run("mark 1");
    run("right");
    run("right");
    run("right");
    editor_message(&editor, 0, "");
    run("claude::send_selection");
    CHECK(editor.message_is_error == 0);
    terms_send(&editor.terms, id, "|END", 4);
    length = wait_for_file(capture, 20, got, sizeof got);
    CHECK(length >= 20);
    CHECK(strstr(got, "\033[200~line\033[201~|END") != NULL ||
          strstr(got, "\033[200~lin\033[201~|END") != NULL);

    /* The mark and the scrap are as they were. */
    {
        const char *bytes;
        size_t scrap_length;

        CHECK(scrap_get(&editor.marks.scrap, &bytes, &scrap_length) ==
              SCRAP_NONE);
    }
    teardown();
}


/* The selection goes to the last terminal there is when claude was never
 * started (or has ended); with no terminal at all nothing is sent and the
 * message says so. */
static void
test_send_selection_target(void)
{
    char capture[PATH_MAX * 2];
    char script[PATH_MAX * 2];
    char got[PATH_MAX * 4 + 64];
    int id;
    size_t length;

    setup();
    open_file("tgt.txt", "alpha beta\n");
    run("beginning_of_line");
    run("mark 1");
    run("right");
    run("right");
    editor_message(&editor, 0, "");
    run("claude::send_selection");
    CHECK_TEXT(editor.message,
               "There is no terminal; start claude with Shift-F8.");
    CHECK(editor.message_is_error == 1);

    helper_path(root, "capture3.bin", capture, sizeof capture);
    make_capture("cap3.sh", capture, 1, script, sizeof script);
    setenv("SHELL", script, 1);
    run("split_window 0");
    run("term::shell");
    id = terms_current(&editor.terms);
    CHECK(id != 0);
    CHECK(wait_for_text(id, "armed") != 0);
    windows_focus(&editor.windows, windows_at(&editor.windows, 0));
    CHECK(terms_current(&editor.terms) == 0);
    editor_message(&editor, 0, "");
    run("claude::send_selection");
    CHECK(editor.message_is_error == 0);
    terms_send(&editor.terms, id, "|END", 4);
    length = wait_for_file(capture, 18, got, sizeof got);
    CHECK(length >= 18);
    CHECK(strstr(got, "\033[200~alp\033[201~|END") != NULL);
    teardown();
}


static void
test_keys(void)
{
    char script[PATH_MAX * 2];
    int id;

    make_script("keys.sh", "echo keys\nread x\nread y\n", script,
                sizeof script);
    setenv("SHELL", script, 1);
    setup();
    open_file("keys.txt", "x\n");

    /* Alt-F9 opens the shell. */
    CHECK(editor_key(&editor, "Alt-F9", "", MOD_ALT) == 0);
    id = only_terminal();
    CHECK(id != 0);
    CHECK(wait_for_text(id, "keys") != 0);
    CHECK(terms_live(&editor.terms, id) != 0);

    /* In the terminal window a key of the editor follows the prefix key: the
     * scrollback as text, and back. */
    editor_key(&editor, "Ctrl-bracketright", "", MOD_CTRL);
    editor_key(&editor, "Ctrl-F8", "", MOD_CTRL);
    CHECK(terms_live(&editor.terms, id) == 0);
    CHECK(terms_current(&editor.terms) == id);
    editor_key(&editor, "Ctrl-F8", "", MOD_CTRL);
    CHECK(terms_live(&editor.terms, id) != 0);

    /* Ending it asks, because the program runs; n keeps it. */
    script_key(&events, "n", "n", 0);
    editor_key(&editor, "Ctrl-bracketright", "", MOD_CTRL);
    editor_key(&editor, "Shift-F11", "", MOD_SHIFT);
    CHECK(terms_count(&editor.terms) == 1);
    script_key(&events, "y", "y", 0);
    editor_key(&editor, "Ctrl-bracketright", "", MOD_CTRL);
    editor_key(&editor, "Shift-F11", "", MOD_SHIFT);
    CHECK(terms_count(&editor.terms) == 0);
    CHECK(terms_current(&editor.terms) == 0);

    /* A terminal which has ended is closed without a question. */
    run("term::shell");
    id = only_terminal();
    CHECK(wait_for_text(id, "keys") != 0);
    terms_send(&editor.terms, id, "\n\n", 2);
    CHECK(wait_for_text(id, "[Process exited with status 0]") != 0);
    CHECK(terms_running(&editor.terms, id) == 0);
    ask_count = 0;
    editor_key(&editor, "x", "x", 0);
    CHECK(terms_count(&editor.terms) == 0);
    CHECK(events.next == events.count);

    /* The commands tell when there is no terminal. */
    run("term::scrollback");
    CHECK_TEXT(editor.message, "There is no terminal here.");
    run("term::close");
    CHECK_TEXT(editor.message, "There is no terminal here.");
    run("term::copy_screen");
    CHECK_TEXT(editor.message, "Nothing to copy.");
    teardown();
}


static void
test_primitives(void)
{
    char script[PATH_MAX * 2];
    int id;

    make_script("prim.sh", "echo prim\nread x\nexit 4\n", script,
                sizeof script);
    setup();
    open_file("prim.txt", "x\n");
    {
        char line[PATH_MAX * 2 + 64];

        snprintf(line, sizeof line, "config_set claude::command \"%s\"",
                 script);
        run(line);
    }
    run("claude::run");
    id = only_terminal();
    CHECK(id != 0);
    CHECK(wait_for_text(id, "prim") != 0);
    CHECK(terms_running(&editor.terms, id) != 0);
    run("term::copy_screen");
    {
        const char *bytes;
        size_t length;

        CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
        CHECK(length >= 4);
        CHECK(strncmp(bytes, "prim", 4) == 0);
    }
    terms_send(&editor.terms, id, "\n", 1);
    CHECK(wait_for_text(id, "[Process exited with status 4]") != 0);
    teardown();
}


static void
on_alarm(int sig)
{
    static const char text[] = "FAILED: watchdog: a terminal hung\n";

    LMSB_UNUSED(sig);
    if (write(1, text, sizeof text - 1) < 0) {
        _exit(2);
    }
    _exit(2);
}


int
main(void)
{
    struct sigaction action;
    char cwd[PATH_MAX];

    memset(&action, 0, sizeof action);
    action.sa_handler = on_alarm;
    sigaction(SIGALRM, &action, NULL);
    alarm(WATCHDOG_SECONDS);
    if (helper_make_root(root, sizeof root, "lmsb-macro-term-") != 0) {
        return 1;
    }
    helper_path(root, "project", project, sizeof project);
    mkdir(project, 0700);
    if (getcwd(cwd, sizeof cwd) == NULL) {
        return 1;
    }
    test_shell_directory();
    test_shell_directory_edges();
    test_command_prompt();
    test_claude_run();
    test_send_location();
    test_send_selection();
    test_send_selection_target();
    test_keys();
    test_primitives();
    if (chdir(cwd) != 0) {
        return 1;
    }
    helper_remove_tree(root);
    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_term: all checks passed\n");

    return 0;
}
