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
 * Unit test of the startup sequence of a file (the language is found, its
 * parameters are applied, its hook runs, all before the file is shown), the
 * configuration of the languages, the trimming of blanks when a file is
 * written, and the commands of the module startup.  The files are opened
 * through the engine of an editor, as the command line and edit_file do.  No
 * display is needed, nothing waits and nothing depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "editor.h"
#include "events.h"
#include "langreg.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "session_helpers.h"

#include <dirent.h>
#include <stdint.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char root[PATH_MAX];
static char work[PATH_MAX];
static char config_path[PATH_MAX];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static struct session_env *env;
static struct session_places places;
static char text_result[2048];
static int64_t int_result;

static const char helper_module[] =
    "module t {\n"
    "    string lang(void)\n"
    "    {\n"
    "        return inq_language();\n"
    "    }\n"
    "    string source(void)\n"
    "    {\n"
    "        return language_setting(\"\", \"source\");\n"
    "    }\n"
    "    string setting(string key)\n"
    "    {\n"
    "        return language_setting(\"\", key);\n"
    "    }\n"
    "    string setting_of(string name, string key)\n"
    "    {\n"
    "        return language_setting(name, key);\n"
    "    }\n"
    "    string notes(void)\n"
    "    {\n"
    "        string text;\n"
    "        if (language_notes(text)) {\n"
    "            return text;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string detect(void)\n"
    "    {\n"
    "        string source;\n"
    "        string name;\n"
    "        name = detect_language(source);\n"
    "        return name + \"/\" + source;\n"
    "    }\n"
    "    bool param(string name, string key, string value)\n"
    "    {\n"
    "        return language_param(name, key, value);\n"
    "    }\n"
    "    int calc(int line)\n"
    "    {\n"
    "        return calc_indent(line);\n"
    "    }\n"
    "}\n";

static const char hook_module[] =
    "module hookmod {\n"
    "    int run(string event)\n"
    "    {\n"
    "        message(\"hook run %s tabs %s %s\", inq_language(),\n"
    "                language_setting(\"\", \"tabs\"), event);\n"
    "        return 1;\n"
    "    }\n"
    "    int broken(string event)\n"
    "    {\n"
    "        int zero;\n"
    "        zero = 0;\n"
    "        return 1 / zero;\n"
    "    }\n"
    "    int reopen(string event)\n"
    "    {\n"
    "        message(\"reopen %s\", event);\n"
    "        reapply_language();\n"
    "        return 1;\n"
    "    }\n"
    "    int other(string event)\n"
    "    {\n"
    "        message(\"hook other %s %s\", inq_language(), event);\n"
    "        return 1;\n"
    "    }\n"
    "}\n";

static const char zed_language[] =
    "language zed\n"
    "title \"Zed\"\n"
    "extensions zed\n"
    "patterns \"*.zedx\"\n"
    "tabs 6\n"
    "indent-mode smart\n"
    "trim-on-save true\n"
    "hook hookmod::run\n"
    "line-comment \"#\"\n";

static const char rec_language[] =
    "language rec\n"
    "extensions rec\n"
    "hook hookmod::reopen\n";

static const char bad_language[] =
    "language bad\n"
    "extensions bad\n"
    "hook nomodule::nothing\n";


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


/* Run a command which gives a string, and compare it. */
static void
says(const char *command, const char *expected)
{
    if (run(command) == 0 && strcmp(text_result, expected) != 0) {
        printf("FAILED: %s: got \"%s\", wanted \"%s\"\n", command,
               text_result, expected);
        failures++;
    }
}


/* Whether some message since the last run has this text inside. */
static int
message_has(const char *part)
{
    size_t i;

    for (i = 0; i < macro_message_count(editor.engine); i++) {
        int is_error = 0;

        if (strstr(macro_message_text(editor.engine, i, &is_error), part) !=
            NULL) {
            return 1;
        }
    }

    return 0;
}


/* The screen of the box which the script of the test shows: the layers
 * composed over a blank screen before the first event is given. */
static struct screen *shot;


static int
probing_next(void *context, struct layer_event *event)
{
    struct script *current = context;

    if (current->next == 0 && shot != NULL) {
        screen_fill(shot, 0, 0, SCREEN_COLUMNS, SCREEN_ROWS, ' ',
                    ROLE_TEXT);
        layer_stack_compose(&stack, shot);
    }

    return script_next(context, event);
}


/* Whether some row of the picture has this text inside. */
static int
shot_has(const char *part)
{
    int row;

    for (row = 0; row < SCREEN_ROWS; row++) {
        char text[SCREEN_COLUMNS + 1];

        screen_row_text(shot, row, 0, SCREEN_COLUMNS, text, sizeof text);
        if (strstr(text, part) != NULL) {
            return 1;
        }
    }

    return 0;
}


/* The length of the last message. */
static size_t
last_message_length(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    if (count == 0) {
        return 0;
    }

    return strlen(macro_message_text(editor.engine, count - 1, &is_error));
}


/* A file in the work directory, with the text. */
static void
make_file(const char *name, const char *text)
{
    char path[PATH_MAX];

    helper_path(work, name, path, sizeof path);
    CHECK(helper_put(path, text, strlen(text)) == 0);
}


/* Open a file as the command line does. */
static void
open_file(const char *name)
{
    char path[PATH_MAX];
    char message[PATH_MAX + 100];
    enum files_status status;

    macro_message_clear(editor.engine);
    helper_path(work, name, path, sizeof path);
    status = editor_open(&editor, path, message, sizeof message);
    CHECK(status == FILES_OK || status == FILES_NEW);
}


/* Open a file as the macro edit_file does. */
static void
edit_file(const char *name)
{
    char command[PATH_MAX + 32];

    snprintf(command, sizeof command, "edit_file %s/%s", work, name);
    CHECK(run(command) == 0);
}


static size_t
first_tab(void)
{
    return buffer_next_tab_stop(editor.buffer, 0);
}


static void
setup(const char *config_text)
{
    char path[PATH_MAX];
    struct macro_error error;

    CHECK(helper_make_root(root, sizeof root, "startup") == 0);
    helper_path(root, "macros", path, sizeof path);
    CHECK(mkdir(path, 0700) == 0);
    helper_path(root, "macros/lang", path, sizeof path);
    CHECK(mkdir(path, 0700) == 0);
    helper_path(root, "macros/lang/zed.lang", path, sizeof path);
    CHECK(helper_put(path, zed_language, strlen(zed_language)) == 0);
    helper_path(root, "macros/lang/bad.lang", path, sizeof path);
    CHECK(helper_put(path, bad_language, strlen(bad_language)) == 0);
    helper_path(root, "macros/lang/rec.lang", path, sizeof path);
    CHECK(helper_put(path, rec_language, strlen(rec_language)) == 0);
    helper_path(root, "macros/hookmod.cb", path, sizeof path);
    CHECK(helper_put(path, hook_module, strlen(hook_module)) == 0);
    helper_path(root, "work", work, sizeof work);
    CHECK(mkdir(work, 0700) == 0);
    helper_path(root, "config", config_path, sizeof config_path);
    CHECK(helper_put(config_path, config_text, strlen(config_text)) == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    helper_path(root, "macros", dirs[1], sizeof dirs[1]);
    editor_set_dirs(&editor, dirs, 2);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.directory = work;
    session_env_load_config(env, &places);
    macro_config_attach(env);
    CHECK(macro_load_string(editor.engine, "t.cb", helper_module,
                            strlen(helper_module), &error) == 0);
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
    helper_remove_tree(root);
}


/* The startup is the same for the command line and for edit_file. */
static void
test_startup(int by_macro)
{
    void (*open_it)(const char *) = by_macro != 0 ? edit_file : open_file;

    setup("");
    make_file("a.c", "int main(void)\n{\n}\n");
    make_file("b.py", "def f():\n    pass\n");
    make_file("run", "#!/usr/bin/env python3\nprint(1)\n");
    make_file("note.txt", "-*- mode: python -*-\nhello\n");
    make_file("c.zed", "x\n");
    make_file("d.zedx", "x\n");
    make_file("e.unknown", "plain\n");
    make_file("f.bad", "x\n");
    open_it("a.c");
    says("t::lang", "c");
    says("t::source", "extension");
    CHECK(first_tab() == 3);
    open_it("b.py");
    says("t::lang", "python");
    CHECK(first_tab() == 4);
    open_it("run");
    says("t::lang", "python");
    says("t::source", "interpreter");
    open_it("note.txt");
    says("t::lang", "python");
    says("t::source", "modeline");
    open_it("e.unknown");
    says("t::lang", "text");
    says("t::source", "default");
    CHECK(first_tab() == 8);

    /* The parameters are applied before the hook runs. */
    open_it("c.zed");
    CHECK(message_has("hook run zed tabs 6 existing"));
    says("t::lang", "zed");
    CHECK(first_tab() == 6);
    open_it("d.zedx");
    CHECK(message_has("hook run zed tabs 6 existing"));
    says("t::lang", "zed");
    says("t::source", "pattern");
    open_it("a.c");
    CHECK(message_has("hook") == 0);
    CHECK(first_tab() == 3);

    /* A hook which fails is reported, and the file is there. */
    open_it("f.bad");
    says("t::lang", "bad");
    says("t::notes", "The hook nomodule::nothing of bad does not exist.\n");

    /* A hook which stops with an error is reported too.  edit_file shows
     * that error as its own, so only the command line is tried. */
    if (by_macro == 0) {
        CHECK(run("language_param bad hook hookmod::broken") == 0);
        open_it("f.bad");
        says("t::lang", "bad");
        CHECK(run("t::notes") == 0 &&
              strstr(text_result, "hookmod::broken of bad failed: ") !=
              NULL);
    }
    teardown();
}


/* The events of the hook: the first file, a new file, an existing file. */
static void
test_events(void)
{
    setup("");
    make_file("c.zed", "x\n");
    make_file("d.zed", "x\n");
    open_file("c.zed");
    CHECK(message_has("hook run zed tabs 6 first"));
    open_file("d.zed");
    CHECK(message_has("hook run zed tabs 6 existing"));
    open_file("missing.zed");
    CHECK(message_has("hook run zed tabs 6 new"));
    CHECK(run("reapply_language") == 0 && int_result == 1);
    CHECK(message_has("hook run zed tabs 6 reapply"));

    /* A hook runs once at a time: one which applies the parameters again
     * does not start itself. */
    make_file("e.rec", "x\n");
    open_file("e.rec");
    CHECK(message_has("reopen existing"));
    CHECK(message_has("reopen reapply") == 0);
    teardown();
}


static void
test_hook_chosen(void)
{
    setup("");
    make_file("c.zed", "x\n");
    make_file("a.c", "x\n");

    /* A language which was chosen stays when the next file is read, and no
     * hook runs for it. */
    open_file("a.c");
    CHECK(run("set_language zed") == 0);
    says("t::lang", "zed");
    says("t::source", "chosen");
    open_file("c.zed");
    CHECK(message_has("hook") == 0);
    open_file("a.c");
    says("t::lang", "zed");
    CHECK(run("set_language \"\"") == 0);
    says("t::lang", "c");
    says("t::source", "extension");
    teardown();
}


static void
test_config(void)
{
    setup("lang::python::tabs = 2\n"
          "lang::python::indent-width = 3\n"
          "lang::python::trim-on-save = false\n"
          "lang::c::use-tabs = true\n"
          "lang::zed::tabs = 3\n"
          "lang::zed::hook = hookmod::other\n"
          "lang::ext::zq = python\n"
          "lang::file::Jamfile = shell\n"
          "lang::go::tabs = 99\n"
          "lang::go::indent-open-brace = true\n"
          "lang::pascal::indent-begin-end = maybe\n"
          "lang::c::indent-close-brace = false\n"
          "lang::c::brace-style = own-line\n"
          "lang::text::word-chars = \"'\"\n"
          "lang::c::colour = red\n"
          "lang::klingon::tabs = 4\n"
          "lang::fortran::tabs = 5 9 13\n"
          "lang::cobol::tabs = 7 x\n");
    make_file("a.py", "if x:\n");
    make_file("b.c", "int main(void)\n{\n}\n");
    make_file("c.zed", "x\n");
    make_file("d.zq", "x\n");
    make_file("Jamfile", "x\n");
    make_file("e.f", "      X = 1\n");
    open_file("a.py");
    says("t::lang", "python");
    CHECK(first_tab() == 2);
    says("t::setting indent-width", "3");
    says("t::setting trim-on-save", "false");
    CHECK(run("t::calc 2") == 0 && int_result == 3);
    open_file("b.c");
    says("t::setting use-tabs", "true");
    CHECK(run("set_indent 2 6") == 0 && int_result == 1);
    open_file("c.zed");
    CHECK(message_has("hook other zed existing"));
    CHECK(message_has("hook run") == 0);
    says("t::setting tabs", "3");
    CHECK(first_tab() == 3);
    open_file("d.zq");
    says("t::lang", "python");
    says("t::source", "config-extension");
    open_file("Jamfile");
    says("t::lang", "shell");
    says("t::source", "config-name");

    /* A value which is wrong is reported and the language keeps its own. */
    says("t::setting_of go tabs", "4");
    says("t::setting_of go indent-open-brace", "true");
    says("t::setting_of c indent-close-brace", "false");
    says("t::setting_of c indent-open-brace", "true");

    /* A list in lang::NAME::tabs is taken (C138). */
    says("t::setting_of fortran tabs", "5 9 13");
    says("t::setting_of fortran indent-width", "4");
    says("t::setting_of cobol tabs", "8 12 16 20 24 28 32 36 40 44 48 52 56 "
         "60 64 68 72");
    open_file("e.f");
    CHECK(first_tab() == 4);
    says("t::setting_of pascal indent-begin-end", "true");
    says("t::setting_of text word-chars", "'");
    says("t::notes", "lang::c::brace-style: unknown brace style "
         "\"own-line\" (default, knr, allman or whitesmiths)\n"
         "lang::cobol::tabs: tabs must be from 1 to 32 or rising "
         "columns from 1 to 1000, not \"7 x\"\n"
         "lang::go::tabs: tabs must be from 1 to 32, "
         "not \"99\"\n"
         "lang::pascal::indent-begin-end: expected true or false, not "
         "\"maybe\"\n");
    teardown();
}


static void
test_keys_of_config(void)
{
    struct config config;

    config_init(&config);
    CHECK(config_key_known("lang::python::tabs") != 0);
    CHECK(config_key_known("lang::c::hook") != 0);
    CHECK(config_key_known("lang::ext::c++") != 0);
    CHECK(config_key_known("lang::file::x.y") != 0);
    CHECK(config_key_known("lang::c::colour") == 0);
    CHECK(config_key_known("lang.c.") == 0);
    CHECK(config_key_known("lang::::tabs") == 0);
    CHECK(config_key_known("lang.tabs") == 0);
    CHECK(config_key_known("lang::ext::") == 0);
    CHECK(config_key_known("lang.") == 0);
    CHECK(config_key_known("lang") == 0);
    config_free(&config);
}


/* The file on disk after a write. */
static void
file_is(const char *name, const char *expected, const char *where)
{
    char path[PATH_MAX];
    size_t length = 0;
    char *bytes;

    helper_path(work, name, path, sizeof path);
    bytes = helper_get(path, &length);
    if (bytes == NULL || strcmp(bytes, expected) != 0) {
        printf("FAILED %s\n  got:      \"%s\"\n  expected: \"%s\"\n", where,
               bytes != NULL ? bytes : "(null)", expected);
        failures++;
    }
    free(bytes);
}


/* The message of Shift-F7 is short enough for a window of 80 columns for
 * every language of macros/lang, with the longest rule word (C164): the
 * language is chosen by "lang::ext::zq", whose rule is config-extension. */
static void
test_message_fits(void)
{
    char path[PATH_MAX];
    DIR *directory;
    struct dirent *entry;

    snprintf(path, sizeof path, "%s/lang", LMSB_MACROS_SOURCE);
    directory = opendir(path);
    CHECK(directory != NULL);
    while (directory != NULL && (entry = readdir(directory)) != NULL) {
        char name[64];
        char config[128];
        size_t length = strlen(entry->d_name);

        if (length < 6 || length > 40 ||
            strcmp(entry->d_name + length - 5, ".lang") != 0) {
            continue;
        }
        memcpy(name, entry->d_name, length - 5);
        name[length - 5] = '\0';
        snprintf(config, sizeof config, "lang::ext::zq = %s\n", name);
        setup(config);
        make_file("m.zq", "x\n");
        open_file("m.zq");
        script_reset(&script);
        script_key(&script, "Enter", "", 0);
        host.next_event = script_next;
        CHECK(run("startup::show") == 0 && int_result == 1);
        if (last_message_length() > 50 ||
            message_has("config-extension") == 0) {
            printf("FAILED: %s: message is %zu characters long\n", name,
                   last_message_length());
            failures++;
        }
        teardown();
    }
    if (directory != NULL) {
        closedir(directory);
    }
}


static void
test_save(void)
{
    setup("lang::python::trim-on-save = false\n");
    make_file("a.c", "int x;  \n");
    make_file("b.py", "x = 1  \n");
    make_file("c.zed", "y  \n");
    make_file("d.txt", "t  \n");
    open_file("a.c");
    CHECK(run("write_buffer") == 0 && int_result == 1);
    file_is("a.c", "int x;\n", "C file is trimmed");
    CHECK(buffer_modified(editor.buffer) == 0);
    open_file("b.py");
    CHECK(run("write_buffer") == 0 && int_result == 1);
    file_is("b.py", "x = 1  \n", "Python file is not trimmed by config");
    open_file("c.zed");
    CHECK(run("write_buffer") == 0 && int_result == 1);
    file_is("c.zed", "y\n", "language zed is trimmed");
    open_file("d.txt");
    CHECK(run("write_buffer") == 0 && int_result == 1);
    file_is("d.txt", "t  \n", "plain text is not trimmed");

    /* The language chosen by the person decides, and a parameter changed
     * by a command is used at once. */
    open_file("d.txt");
    CHECK(run("set_language c") == 0);
    CHECK(run("write_buffer") == 0 && int_result == 1);
    file_is("d.txt", "t\n", "text chosen as C is trimmed");
    CHECK(run("t::param c trim-on-save false") == 0 && int_result == 1);
    CHECK(buffer_insert(editor.buffer, 0, 1, "  ", 2) == 0);
    CHECK(run("write_buffer") == 0 && int_result == 1);
    file_is("d.txt", "t  \n", "trim switched off by language_param");
    teardown();
}


static void
test_commands(void)
{
    setup("");
    make_file("a.c", "int x;\n");
    make_file("b.py", "x = 1\n");
    open_file("a.c");

    /* Shift-F7: the message is short enough for the status row of a window
     * of 80 columns, and the indent numbers are in a box (C121). */
    script_reset(&script);
    script_key(&script, "Enter", "", 0);
    host.next_event = probing_next;
    shot = screen_new(SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(shot != NULL);
    CHECK(run("startup::show") == 0 && int_result == 1);
    host.next_event = script_next;
    CHECK(script.next == 1);
    CHECK(message_has("c (extension), tabs 3, indent 3, smart, trim true"));
    CHECK(message_has("numbers") == 0);
    CHECK(last_message_length() <= 50);
    CHECK(shot_has("Indent numbers that are true"));
    CHECK(shot_has("open-brace"));
    CHECK(shot_has("close-brace"));
    CHECK(shot_has("function-braces") == 0);
    screen_free(shot);
    shot = NULL;

    /* A language with no indent number true has no box. */
    open_file("b.py");
    script_reset(&script);
    CHECK(run("startup::show") == 0 && int_result == 1);
    CHECK(script.next == 0);
    CHECK(message_has("python (extension), tabs 4, indent 4, "));

    /* The tab columns of FORTRAN are shown, cut short, and its step (C138). */
    make_file("c.f", "      X = 1\n");
    open_file("c.f");
    script_reset(&script);
    CHECK(run("startup::show") == 0 && int_result == 1);
    CHECK(message_has("fortran (extension), tabs 7 10 13 16 ..., indent 3"));
    CHECK(last_message_length() <= 50);
    open_file("a.c");
    says("t::detect", "c/extension");
    CHECK(run("startup::choose_language python") == 0 && int_result == 1);
    CHECK(message_has("The language is python."));
    says("t::lang", "python");
    says("t::source", "chosen");
    says("t::detect", "c/extension");
    CHECK(first_tab() == 4);

    /* Shift-F7 after a choice says the choice, not the rule of the name of
     * the file (C128). */
    script_reset(&script);
    CHECK(run("startup::show") == 0 && int_result == 1);
    CHECK(message_has("python (chosen), tabs 4"));
    CHECK(message_has("(extension)") == 0);

    /* Ctrl-F3 asks with an empty line, so that the name typed is the whole
     * answer, although the prompt has the word "file" in it (C120). */
    script_reset(&script);
    script_type(&script, "text");
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("startup::choose") == 0 && int_result == 1);
    says("t::lang", "text");
    CHECK(run("startup::choose_language python") == 0 && int_result == 1);

    CHECK(run("startup::choose_language klingon") == 0 && int_result == 0);
    CHECK(message_has("There is no language klingon."));
    says("t::lang", "python");

    CHECK(run("startup::choose_language \"\"") == 0 && int_result == 1);
    says("t::lang", "c");
    says("t::source", "extension");
    CHECK(first_tab() == 3);

    CHECK(run("startup::change tabs \"5\"") == 0 && int_result == 1);
    CHECK(message_has("tabs is 5."));
    CHECK(first_tab() == 5);
    CHECK(run("startup::change tabs \"50\"") == 0 && int_result == 0);
    CHECK(message_has("tabs must be from 1 to 32, not \"50\"."));
    CHECK(first_tab() == 5);
    CHECK(run("startup::change colour red") == 0 && int_result == 0);
    CHECK(message_has("unknown parameter \"colour\"."));
    CHECK(run("t::param klingon tabs \"4\"") == 0 && int_result == 0);
    CHECK(message_has("There is no such language."));

    /* The other languages are not touched by a change of C. */
    open_file("b.py");
    CHECK(first_tab() == 4);
    says("t::setting tabs", "4");

    /* Apply the parameters again after the tab stops were changed. */
    buffer_set_tab_interval(editor.buffer, 2);
    CHECK(first_tab() == 2);
    CHECK(run("startup::reapply") == 0 && int_result == 1);
    CHECK(first_tab() == 4);
    CHECK(message_has("The parameters of python are applied."));
    CHECK(run("startup::problems") == 0 && int_result == 0);
    CHECK(message_has("without problems"));

    /* The new keys of language_setting. */
    says("t::setting_of c patterns", "*.h.in *.c.in *.inl *.tcc *.ipp");
    says("t::setting_of python interpreters",
         "python python2 python3 pypy pypy3");
    says("t::setting_of c aliases", "c++ cpp cplusplus objc");
    says("t::setting_of c block-comment", "/* */");
    says("t::setting_of go filenames", "go.mod go.sum");
    says("t::setting_of go use-tabs", "true");
    says("t::setting_of nothing tabs", "");
    teardown();
}


/* A .lang file with an error and a .routines file with a bad rule are
 * reported by language_notes, with the name of the file and the line (C148),
 * and the other files are read all the same. */
static void
test_file_errors(void)
{
    static const char broken_language[] =
        "language broken\n"
        "extensions brk\n"
        "nonsense here\n";
    static const char broken_rules[] =
        "this is not a rule\n";
    static const char scan_module[] =
        "module u {\n"
        "    int scan(void)\n"
        "    {\n"
        "        return routine_scan::scan(\"zed\");\n"
        "    }\n"
        "}\n";
    struct macro_error error;
    char path[PATH_MAX];

    setup("");
    helper_path(root, "macros/lang/broken.lang", path, sizeof path);
    CHECK(helper_put(path, broken_language, strlen(broken_language)) == 0);
    helper_path(root, "macros/lang/zed.routines", path, sizeof path);
    CHECK(helper_put(path, broken_rules, strlen(broken_rules)) == 0);
    CHECK(macro_load_string(editor.engine, "u.cb", scan_module,
                            strlen(scan_module), &error) == 0);
    make_file("c.zed", "x\n");
    open_file("c.zed");
    says("t::lang", "zed");
    CHECK(run("t::notes") == 0 &&
          strstr(text_result, "broken.lang: line 3") != NULL);
    CHECK(run("u::scan") == 0);
    CHECK(run("t::notes") == 0 &&
          strstr(text_result, "zed.routines: line 1") != NULL);
    CHECK(strstr(text_result, "broken.lang: line 3") != NULL);
    teardown();
}


/* A module of the test: read_only_of gives 1 when the buffer of a path is
 * read only, and the probe gives nothing else. */
static const char open_probe[] =
    "module open_probe {\n"
    "    int read_only_of(string path)\n"
    "    {\n"
    "        int id = 0;\n"
    "        int existing = 0;\n"
    "        int status = 0;\n"
    "        string text = \"\";\n"
    "\n"
    "        status = buffer_open(path, 0, id, text, existing);\n"
    "        set_buffer(id);\n"
    "        return bool_to_int(inq_read_only());\n"
    "    }\n"
    "}\n";


/* Run startup::open_names on the names, and give its result. */
static int64_t
call_open(const char *const *names, size_t count, int read_only)
{
    struct macro_value args[2];
    struct macro_value item;
    struct macro_value result;
    struct macro_error error;
    size_t i;
    int64_t code = -1;

    memset(args, 0, sizeof args);
    memset(&item, 0, sizeof item);
    memset(&result, 0, sizeof result);
    memset(&error, 0, sizeof error);
    CHECK(macro_value_set_list(&args[0]) == 0);
    for (i = 0; i < count; i++) {
        CHECK(macro_value_set_string(&item, names[i]) == 0);
        CHECK(macro_value_list_append(&args[0], &item) == 0);
        macro_value_clear(&item);
    }
    macro_value_set_bool(&args[1], read_only != 0);
    CHECK(macro_execute_args(editor.engine, NULL, "startup::open_names",
                             args, 2, &result, &error) == 0);
    CHECK(result.type == MACRO_INT);
    code = result.i;
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&result);

    return code;
}


/* Whether the buffer of a path is read only; -1 if the probe fails. */
static int64_t
read_only_of(const char *path)
{
    struct macro_value arg;
    struct macro_value result;
    struct macro_error error;
    int64_t code = -1;

    memset(&arg, 0, sizeof arg);
    memset(&result, 0, sizeof result);
    memset(&error, 0, sizeof error);
    CHECK(macro_value_set_string(&arg, path) == 0);
    if (macro_execute_args(editor.engine, NULL, "open_probe::read_only_of",
                           &arg, 1, &result, &error) == 0 &&
        result.type == MACRO_INT) {
        code = result.i;
    }
    macro_value_clear(&arg);
    macro_value_clear(&result);

    return code;
}


/*
 * The names of the command line (startup::open_names): the first file which
 * opens is shown, the others get buffers of their own (read only when asked),
 * a directory is shown by dired when it comes first, a name which cannot be
 * opened is a failure and the others are still opened.  The result is the
 * kind of what is shown (0 nothing, 1 file, 2 new file, 3 dired) plus 4 for a
 * failure.
 */
static void
test_open_names(void)
{
    char a[PATH_MAX];
    char b[PATH_MAX];
    char c[PATH_MAX];
    char dir[PATH_MAX];
    char missing[PATH_MAX];
    char fresh[PATH_MAX];
    char notdir[PATH_MAX];
    const char *names[3];
    struct macro_error error;
    size_t before;

    setup("");
    make_file("a.txt", "one\n");
    make_file("b.txt", "two\n");
    make_file("c.txt", "three\n");
    helper_path(work, "a.txt", a, sizeof a);
    helper_path(work, "b.txt", b, sizeof b);
    helper_path(work, "c.txt", c, sizeof c);
    helper_path(work, "sub", dir, sizeof dir);
    CHECK(mkdir(dir, 0700) == 0);
    helper_path(work, "missing.txt", missing, sizeof missing);
    helper_path(work, "fresh.txt", fresh, sizeof fresh);
    helper_path(a, "x", notdir, sizeof notdir);
    CHECK(macro_load_string(editor.engine, "open_probe.cb", open_probe,
                            strlen(open_probe), &error) == 0);

    /* a is shown, b is hidden, and sub gets a dired buffer of its own. */
    before = bufferlist_count(&editor.buffers);
    names[0] = a;
    names[1] = b;
    names[2] = dir;
    CHECK(call_open(names, 3, 0) == 1);
    CHECK(bufferlist_count(&editor.buffers) == before + 2);
    CHECK(read_only_of(b) == 0);

    /* A name which does not exist is a new file, as on the command line. */
    names[0] = missing;
    names[1] = a;
    CHECK(call_open(names, 2, 0) == 2);

    /* A name which cannot be opened is a failure; the next name is shown. */
    names[0] = notdir;
    names[1] = a;
    CHECK(call_open(names, 2, 0) == 5);

    /* A directory which comes first is shown by dired. */
    names[0] = dir;
    names[1] = a;
    CHECK(call_open(names, 2, 0) == 3);

    /* Nothing opens. */
    names[0] = notdir;
    CHECK(call_open(names, 1, 0) == 4);

    /* A new file is shown as a new file. */
    names[0] = fresh;
    CHECK(call_open(names, 1, 0) == 2);

    /* With read only, a hidden file is read only. */
    names[0] = a;
    names[1] = c;
    CHECK(call_open(names, 2, 1) == 1);
    CHECK(read_only_of(c) == 1);
    teardown();
}


/*
 * The commands on a buffer which has no language, a cancelled choice, the
 * report of a .lang file with an error through startup::problems, and the
 * indent numbers which are true only for some languages (item C212).
 */
static void
test_commands_edges(void)
{
    static const char numbers_language[] =
        "language numbers\n"
        "extensions num\n"
        "indent-function-braces true\n"
        "indent-block-end true\n";
    static const char broken_language[] =
        "language broken\n"
        "extensions brk\n"
        "nonsense here\n";
    char path[PATH_MAX];

    setup("");
    helper_path(root, "macros/lang/numbers.lang", path, sizeof path);
    CHECK(helper_put(path, numbers_language, strlen(numbers_language)) == 0);
    helper_path(root, "macros/lang/broken.lang", path, sizeof path);
    CHECK(helper_put(path, broken_language, strlen(broken_language)) == 0);
    make_file("a.num", "x\n");
    make_file("b.nolang", "x\n");

    /* The box of the indent numbers lists every number which is true. */
    open_file("a.num");
    script_reset(&script);
    script_key(&script, "Enter", "", 0);
    host.next_event = probing_next;
    shot = screen_new(SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(shot != NULL);
    CHECK(run("startup::show") == 0 && int_result == 1);
    host.next_event = script_next;
    CHECK(script.next == 1);
    CHECK(shot_has("function-braces"));
    CHECK(shot_has("block-end"));
    screen_free(shot);
    shot = NULL;

    /* A cancelled prompt chooses nothing. */
    open_file("a.num");
    script_reset(&script);
    script_key(&script, "Escape", "", 0);
    CHECK(run("startup::choose") == 0 && int_result == 0);
    says("t::lang", "numbers");

    /* A file with an error is reported by name by startup::problems. */
    CHECK(run("startup::problems") == 0 && int_result == 1);
    CHECK(message_has("broken.lang: line 3"));

    /* A buffer without a language (no data file knows one, not even plain
     * text): the commands say so and change nothing. */
    helper_path(root, "work", dirs[0], sizeof dirs[0]);
    editor_set_dirs(&editor, dirs, 1);
    open_file("b.nolang");
    says("t::lang", "");
    script_reset(&script);
    CHECK(run("startup::show") == 0 && int_result == 0);
    CHECK(message_has("The buffer has no language."));
    CHECK(script.next == 0);
    CHECK(run("startup::reapply") == 0 && int_result == 0);
    CHECK(message_has("The buffer has no language."));
    teardown();
}


int
main(void)
{
    test_startup(0);
    test_startup(1);
    test_events();
    test_hook_chosen();
    test_config();
    test_keys_of_config();
    test_message_fits();
    test_save();
    test_commands();
    test_file_errors();
    test_commands_edges();
    test_open_names();
    if (failures != 0) {
        printf("test_startup: %d failures\n", failures);

        return 1;
    }
    printf("test_startup: all checks passed\n");

    return 0;
}
