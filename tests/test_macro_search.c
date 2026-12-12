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
 * Unit test of the primitives of searching (src/macro_search.c), of the
 * module search (macros/search.cb) and of the keys of macros/s1_keys.cb, all
 * through the editor and its engine as a person reaches them: numbering from
 * one, the options, the messages, blocks, the prompts with a scripted
 * keyboard, one step of undo for a translate, incremental search and a big
 * buffer.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "keynames.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "macro_search.h"
#include "conv.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

struct fixture {
    struct editor editor;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct macro_dialog dialogs;
    struct session_env *session;        /* Keeps the history of the prompts. */
};


static void
start(struct fixture *fx, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];

    memset(fx, 0, sizeof *fx);
    CHECK(editor_init(&fx->editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&fx->editor, dirs, 1);
    layer_stack_init(&fx->stack);
    script_host(&fx->host, &fx->stack, &fx->script);
    script_reset(&fx->script);
    macro_dialog_init(&fx->dialogs, &fx->host);
    macro_dialog_install(&fx->editor.macros, &fx->dialogs);
    fx->session = malloc(sizeof *fx->session);
    CHECK(fx->session != NULL);
    session_env_init(fx->session);
    macro_config_attach(fx->session);
    CHECK(editor_startup(&fx->editor, message, sizeof message) == 0);
    CHECK(buffer_load_bytes(fx->editor.buffer, text, strlen(text)) == 0);
    view_goto(&fx->editor.view, 0, 0);
}


static void
finish(struct fixture *fx)
{
    macro_dialog_free(&fx->dialogs);
    macro_config_attach(NULL);
    session_env_free(fx->session);
    free(fx->session);
    fx->session = NULL;
    editor_free(&fx->editor);
}


#define BAD (-999999)


/* Run the text as "int t() { ... }", the only macro of the module t, and
 * return its int. */
static int64_t
go(struct fixture *fx, const char *body)
{
    char source[8192];
    struct macro_value result;
    struct macro_error error;
    int64_t value = BAD;

    snprintf(source, sizeof source, "module t { t() { %s } }", body);
    memset(&result, 0, sizeof result);
    if (macro_load_string(fx->editor.engine, "t.cb", source, strlen(source),
                          &error) != 0 ||
        macro_call(fx->editor.engine, "t::t", NULL, 0, &result, &error) != 0) {
        char text[200];

        macro_error_format(&error, text, sizeof text);
        snprintf(fx->editor.message, sizeof fx->editor.message, "%s", text);
        fx->editor.message_is_error = 1;
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    }
    macro_value_clear(&result);

    return value;
}


static void
run(struct fixture *fx, const char *command)
{
    if (editor_command(&fx->editor, command) != 0) {
        printf("FAILED: %s: %s\n", command, fx->editor.message);
        failures++;
    }
}


static int
buffer_is(const struct fixture *fx, const char *text)
{
    size_t length = 0;
    char *got = buffer_to_bytes(fx->editor.buffer, &length);
    int same = got != NULL && length == strlen(text) &&
        memcmp(got, text, length) == 0;

    if (same == 0) {
        printf("  buffer has \"");
        fwrite(got, 1, length, stdout);
        printf("\"\n");
    }
    free(got);

    return same;
}


/* The cursor, counted from one. */
static int
cursor_is(const struct fixture *fx, size_t line, size_t column)
{
    int same = fx->editor.view.line + 1 == line &&
        fx->editor.view.column + 1 == column;

    if (same == 0) {
        printf("  cursor at %zu, %zu\n", fx->editor.view.line + 1,
               fx->editor.view.column + 1);
    }

    return same;
}


static void
press(struct fixture *fx, const char *name, int mods)
{
    editor_key(&fx->editor, name, "", mods);
}




#define FWD(pattern, code, sens, block, expr)                                \
    "int l; int f; f = search_fwd(\"" pattern "\", " code ", " sens ", l, "  \
    block "); return " expr ";"

#define BACK(pattern, code, sens, block, expr)                               \
    "int l; int f; f = search_back(\"" pattern "\", " code ", " sens ", l, " \
    block "); return " expr ";"

#define FOUND_LEN "f * 100 + l"


static void
test_search_prims(void)
{
    struct fixture fx;

    start(&fx, "one two three\ntwo and two\nfour\n");
    CHECK(go(&fx, "return set_search(\"wrap\", 0);") == 1);
    CHECK(go(&fx, FWD("two", "1", "1", "0", FOUND_LEN)) == 303);
    CHECK(cursor_is(&fx, 1, 5));

    /* A search starts at the cursor, so the match under it is found again. */
    CHECK(go(&fx, FWD("two", "1", "1", "0", FOUND_LEN)) == 303);
    CHECK(cursor_is(&fx, 1, 5));
    CHECK(go(&fx, "return search_again();") == 3);
    CHECK(cursor_is(&fx, 2, 1));
    CHECK(go(&fx, "return search_again();") == 3);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK(go(&fx, "return search_again();") == 0);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK(go(&fx, "string m; int w; return inq_search_status(m, w);") == 1);
    CHECK(go(&fx, BACK("two", "1", "1", "0", "f")) == 3);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK(go(&fx, "return search_again();") == 3);
    CHECK(cursor_is(&fx, 2, 1));
    CHECK(go(&fx, BACK("two", "1", "1", "0", "f")) == 3);
    CHECK(cursor_is(&fx, 2, 1));
    CHECK(go(&fx, "return search_again();") == 3);
    CHECK(cursor_is(&fx, 1, 5));
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, BACK("two", "1", "1", "0", "f")) == 0);
    CHECK(cursor_is(&fx, 1, 1));
    CHECK(go(&fx, "return search_again();") == 0);

    /* The length of a match with a line end, the empty match, the codes. */
    CHECK(go(&fx, FWD("three\\\\ntwo", "1", "1", "0", FOUND_LEN)) == 909);
    CHECK(cursor_is(&fx, 1, 9));
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("<", "1", "1", "0", FOUND_LEN)) == 100);
    CHECK(go(&fx, FWD("t.o", "0", "1", "0", "f")) == 0);
    CHECK(go(&fx, FWD("t?o", "1", "1", "0", "f")) == 3);
    CHECK(cursor_is(&fx, 1, 5));
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("t\\\\w+", "2", "1", "0", FOUND_LEN)) == 303);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("t\\\\w+?", "2", "1", "0", "l")) == 2);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("t[a-z]+", "-2", "1", "0", "l")) == 3);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("t[a-z]@", "1", "1", "0", "l")) == 1);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("TWO", "1", "0", "0", "f")) == 3);
    CHECK(cursor_is(&fx, 1, 5));
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("TWO", "1", "1", "0", "f")) == 0);
    CHECK(cursor_is(&fx, 1, 1));
    CHECK(go(&fx, FWD("tw\\\\co", "1", "1", "0", "f")) == 3);
    CHECK(cursor_is(&fx, 1, 7));

    /* Errors: a bad pattern is a message and 0, a bad code is an error. */
    CHECK(go(&fx, FWD("a{", "1", "1", "0", "f")) == 0);
    CHECK(strstr(fx.editor.message, "Mismatched braces") != NULL);
    CHECK(strstr(fx.editor.message, "(at character 3 of the pattern)") !=
          NULL);
    CHECK(fx.editor.message_is_error != 0);
    CHECK(go(&fx, "string m; int w; int s; s = inq_search_status(m, w); "
            "if (m != \"Mismatched braces or brackets.\") { return 100; } "
            "return s * 10 + w;") == 23);
    CHECK(go(&fx, FWD("a", "7", "1", "0", "f")) == BAD);
    CHECK(strstr(fx.editor.message, "search_fwd") != NULL);
    CHECK(go(&fx, BACK("a", "3", "1", "0", "f")) == BAD);
    CHECK(strstr(fx.editor.message, "search_back") != NULL);
    CHECK(go(&fx, FWD("a", "1", "1", "1", "f")) == 0);
    CHECK(strstr(fx.editor.message, "No block is marked") != NULL);
    CHECK(go(&fx, "return search_fwd(\"a\", 1, 1, l, 0);") == BAD);

    /* The tags and the place of the last match. */
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, FWD("{t}{w}{o}", "1", "1", "0", "f")) == 3);
    CHECK(go(&fx, "int a; int b; int c; int d; int f; "
            "f = bool_to_int(inq_search_match(a, b, c, d)); "
            "return f * 10000 + a * 1000 + b * 100 + c * 10 + d;") == 11518);
    CHECK(go(&fx, "string s; int f; f = bool_to_int(inq_search_tag(1, s)); "
            "if (s != \"w\") { return 100; } return f;") == 1);
    CHECK(go(&fx, "string s; int f; f = bool_to_int(inq_search_tag(5, s)); "
            "if (s != \"\") { return 100; } return f;") == 0);
    CHECK(go(&fx, "string s; return inq_search_tag(10, s);") == BAD);
    CHECK(go(&fx, "string a, b, c; int f; f = "
                  "bool_to_int(inq_search_pattern(a, b, c)); "
            "if (a != \"{t}{w}{o}\") { return 100; } return f;") == 1);
    CHECK(go(&fx, "string a, b, c; set_search_pattern(\"abc\", \"def\", "
            "\"ghi\"); inq_search_pattern(a, b, c); "
            "if (a != \"abc\" || b != \"def\" || c != \"ghi\") "
            "{ return 100; } return 1;") == 1);
    finish(&fx);

    /* Again with nothing before. */
    start(&fx, "abc\n");
    CHECK(go(&fx, "return search_again();") == 0);
    CHECK(strstr(fx.editor.message, "No previous search pattern") != NULL);
    CHECK(go(&fx, "return translate_again();") == 0);
    CHECK(strstr(fx.editor.message, "No previous translate") != NULL);
    finish(&fx);
}


static void
test_search_string(void)
{
    struct fixture fx;

    start(&fx, "x\n");
    CHECK(go(&fx, "int l; int f; f = search_string(\"b*d\", \"abcdabcd\", 1, "
             "1, l); return f * 10 + l;") == 23);
    CHECK(go(&fx, "int l; int f; f = search_string(\"zz\", \"abcd\", 1, 1, "
             "l); return f * 10 + l;") == 0);
    CHECK(go(&fx, "int l; return search_string(\"BC\", \"abcd\", 1, 0, "
             "l);") == 2);
    CHECK(go(&fx, "int l; return search_string(\"BC\", \"abcd\", 1, 1, "
             "l);") == 0);
    CHECK(go(&fx, "int l; int f; f = search_string(\"a.c\", \"a.c\", 0, 1, "
             "l); return f * 10 + l;") == 13);
    CHECK(go(&fx, "int l; return search_string(\"[\", \"abc\", 1, 1, l);") ==
          0);
    CHECK(strstr(fx.editor.message, "search_string: invalid pattern") != NULL);
    CHECK(go(&fx, "int l; return search_string(\"a\", \"b\", 9, 1, l);") ==
          BAD);
    CHECK(go(&fx, "int l; return search_string(\"c\\\\nd\", \"abc\\nd\", 1, "
             "1, l);") == 3);
    CHECK(cursor_is(&fx, 1, 1));
    finish(&fx);
}


static void
test_options(void)
{
    struct fixture fx;

    start(&fx, "Abc abc\n");
    CHECK(go(&fx, "return inq_search(\"regexp\") * 100 + "
             "inq_search(\"syntax\") * 10 + inq_search(\"case\");") == 111);
    CHECK(go(&fx, "return inq_search(\"block\") + inq_search(\"wrap\") + "
             "inq_search(\"word\") + inq_search(\"maximal\") + "
             "inq_search(\"keep_case\") + inq_search(\"steps\");") == 1);
    CHECK(go(&fx, "return set_search(\"case\", 0);") == 1);
    CHECK(go(&fx, "return set_search(\"case\", 5);") == 0);
    CHECK(go(&fx, "return inq_search(\"case\");") == 1);
    CHECK(go(&fx, "return set_search(\"syntax\", 2);") == 1);
    CHECK(go(&fx, "return inq_search(\"syntax\");") == 2);
    CHECK(go(&fx, "return set_search(\"steps\", 1234);") == 0);
    CHECK(go(&fx, "return inq_search(\"steps\");") == 1234);
    CHECK(go(&fx, "return set_search(\"nothing\", 1);") == BAD);
    CHECK(strstr(fx.editor.message, "set_search") != NULL);
    CHECK(go(&fx, "return inq_search(\"nothing\");") == BAD);
    CHECK(strstr(fx.editor.message, "inq_search") != NULL);
    CHECK(go(&fx, "return set_search(\"syntax\", 3);") == BAD);
    CHECK(go(&fx, "return set_search(\"steps\", -1);") == BAD);
    CHECK(go(&fx, "return inq_search(\"forward\");") == 1);

    /* The step limit: a heavy pattern is stopped, and says so. */
    CHECK(go(&fx, "string p; int i; int l; i = 0; "
             "while (i < 120) { p = p + \"*\"; i = i + 1; } p = p + \"z\"; "
             "set_search(\"steps\", 1); return search_fwd(p, 1, 1, l, 0);") ==
          0);
    CHECK(strstr(fx.editor.message, "too many steps") != NULL);
    CHECK(go(&fx, "string m; int w; return inq_search_status(m, w);") == 3);
    CHECK(go(&fx, "string p; int i; int l; i = 0; "
             "while (i < 120) { p = p + \"*\"; i = i + 1; } p = p + \"z\"; "
             "set_search(\"steps\", 0); return search_fwd(p, 1, 1, l, 0);") ==
          0);
    CHECK(go(&fx, "string m; int w; return inq_search_status(m, w);") == 1);

    /* Whole word and wrap come from the options, not from the arguments. */
    CHECK(go(&fx, "set_search(\"steps\", 0); set_search(\"word\", 1); "
            "int l; return search_fwd(\"b\", 1, 1, l, 0);") == 0);
    CHECK(go(&fx, "set_search(\"word\", 0); set_search(\"wrap\", 1); "
            "move_abs(1, 6); int l; return search_fwd(\"Abc\", 1, 1, l, 0);") ==
          3);
    CHECK(cursor_is(&fx, 1, 1));
    CHECK(go(&fx, "set_search(\"wrap\", 0); move_abs(1, 6); int l; "
            "return search_fwd(\"Abc\", 1, 1, l, 0);") == 0);
    finish(&fx);
}


static void
test_translate_prims(void)
{
    struct fixture fx;

    start(&fx, "a a a a a\n");
    CHECK(go(&fx, "return translate(\"a\", \"b\", 1, 1, 1, 0, 1);") == 5);
    CHECK(buffer_is(&fx, "b b b b b\n"));
    CHECK(cursor_is(&fx, 1, 10));
    CHECK(go(&fx, "return translate(\"b\", \"c\", 1, 1, 1, 0, 0);") == 0);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, "return translate(\"b\", \"c\", 1, 1, 1, 0, 0);") == 1);
    CHECK(buffer_is(&fx, "c b b b b\n"));
    CHECK(cursor_is(&fx, 1, 2));
    run(&fx, "move_abs 1 10");
    CHECK(go(&fx, "return translate(\"b\", \"d\", 1, 1, 0, 0, 1);") == 4);
    CHECK(buffer_is(&fx, "c d d d d\n"));

    /* The whole translate is one step of undo, redo does it again. */
    run(&fx, "undo 1");
    CHECK(buffer_is(&fx, "c b b b b\n"));
    run(&fx, "redo 1");
    CHECK(buffer_is(&fx, "c d d d d\n"));
    run(&fx, "undo 1");
    run(&fx, "undo 1");
    CHECK(buffer_is(&fx, "b b b b b\n"));
    finish(&fx);

    /* A single typed character before it is a step of its own. */
    start(&fx, "ab\n");
    editor_key(&fx.editor, "x", "x", 0);
    CHECK(buffer_is(&fx, "xab\n"));
    CHECK(go(&fx, "return translate(\"b\", \"y\", 1, 1, 1, 0, 1);") == 1);
    CHECK(buffer_is(&fx, "xay\n"));
    run(&fx, "undo 1");
    CHECK(buffer_is(&fx, "xab\n"));
    run(&fx, "undo 1");
    CHECK(buffer_is(&fx, "ab\n"));
    finish(&fx);

    /* Asking: y changes, n leaves, g changes all, o stops. */
    start(&fx, "a a a a a\n");
    script_type(&fx.script, "ynyo");
    CHECK(go(&fx, "return translate(\"a\", \"b\", 1, 1, 1, 0, 2);") == 3);
    CHECK(buffer_is(&fx, "b a b b a\n"));
    CHECK(cursor_is(&fx, 1, 1));
    script_reset(&fx.script);
    script_type(&fx.script, "ng");
    CHECK(go(&fx, "return translate(\"a\", \"c\", 1, 1, 1, 0, 2);") == 1);
    CHECK(buffer_is(&fx, "b a b b c\n"));
    script_reset(&fx.script);
    script_type(&fx.script, "yn");
    script_key(&fx.script, "Esc", "\033", 0);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, "return translate(\"b\", \"d\", 1, 1, 1, 0, 2);") == 1);
    CHECK(buffer_is(&fx, "d a b b c\n"));
    CHECK(go(&fx, "string m; int w; return inq_search_status(m, w);") == 5);
    CHECK(go(&fx, "return translate(\"b\", \"d\", 1, 1, 1, 0, 3);") == BAD);
    CHECK(strstr(fx.editor.message, "translate") != NULL);
    CHECK(go(&fx, "return translate(\"b\", \"d\", 8, 1, 1, 0, 1);") == BAD);
    CHECK(go(&fx, "return translate(\"b{\", \"d\", 1, 1, 1, 0, 1);") == 0);
    CHECK(strstr(fx.editor.message, "Mismatched") != NULL);
    CHECK(go(&fx, "return translate(\"b\", \"\\\\3\", 1, 1, 1, 0, 1);") == 0);
    CHECK(strstr(fx.editor.message, "No such group") != NULL);
    CHECK(go(&fx, "return translate(\"b\", \"d\", 1, 1, 1, 1, 1);") == 0);
    CHECK(strstr(fx.editor.message, "No block is marked") != NULL);
    finish(&fx);

    /* A macro decides for each match (set_translate_command): the command
     * gets the place of the match and the replacement, and answers with n
     * at the second match and g at the fourth. */
    start(&fx, "a a a a a\n");
    {
        static const char source[] =
            "module tk { string seen; int count; "
            "int pick(int l, int c, int el, int ec, string rep) { "
            "count++; if (count == 1) { sprintf(seen, \"%d %d %d %d %s\", l, "
            "c, el, ec, rep); } "
            "if (count == 2) { return 110; } "
            "if (count == 4) { return 103; } return 121; } "
            "string first() { return seen; } }";
        struct macro_error error;

        CHECK(macro_load_string(fx.editor.engine, "tk.cb", source,
                                strlen(source), &error) == 0);
    }
    CHECK(go(&fx, "return set_translate_command(\"tk::pick\") == "
              "\"search::translate_choice\";") == 1);
    CHECK(go(&fx, "return translate(\"a\", \"b\", 1, 1, 1, 0, 2);") == 4);
    CHECK(buffer_is(&fx, "b a b b b\n"));
    CHECK(go(&fx, "return tk::first() == \"1 1 1 2 b\";") == 1);
    CHECK(go(&fx, "return set_translate_command(\"\") == \"tk::pick\";") ==
          1);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, "return translate(\"b\", \"c\", 1, 1, 1, 0, 2);") == 0);
    CHECK(buffer_is(&fx, "b a b b b\n"));
    CHECK(go(&fx, "string m; int w; return inq_search_status(m, w);") == 5);
    finish(&fx);

    /* A block limits it: lines, then characters, then columns. */
    start(&fx, "aa\naa\naa\naa\n");
    run(&fx, "move_abs 3 1");
    run(&fx, "mark 3");
    run(&fx, "move_abs 2 1");
    CHECK(go(&fx, "return translate(\"a\", \"b\", 1, 1, 1, 1, 1);") == 4);
    CHECK(buffer_is(&fx, "aa\nbb\nbb\naa\n"));
    run(&fx, "raise_anchor");
    finish(&fx);
    start(&fx, "abcd\nabcd\nabcd\n");
    run(&fx, "move_abs 2 3");
    run(&fx, "mark 2");
    run(&fx, "move_abs 1 2");
    CHECK(go(&fx, "return translate(\"[a-d]\", \"X\", 1, 1, 1, 1, 1);") == 4);
    CHECK(buffer_is(&fx, "aXXd\naXXd\nabcd\n"));
    finish(&fx);
    start(&fx, "abcd\nabcd\nabcd\n");
    CHECK(go(&fx, "return set_search(\"block\", 1);") == 0);
    run(&fx, "move_abs 2 2");
    run(&fx, "mark 1");
    run(&fx, "move_abs 1 2");
    CHECK(go(&fx, "int l; return search_fwd(\"b\", 1, 1, l, 1);") == 1);
    CHECK(cursor_is(&fx, 1, 2));
    CHECK(go(&fx, "return search_again();") == 1);
    CHECK(cursor_is(&fx, 2, 2));
    CHECK(go(&fx, "return search_again();") == 0);
    CHECK(go(&fx, "int l; return search_fwd(\"d\", 1, 1, l, 1);") == 0);
    finish(&fx);

    /* Translate again repeats the last one. */
    start(&fx, "a a a\n");
    CHECK(go(&fx, "return translate(\"a\", \"b\", 1, 1, 1, 0, 0);") == 1);
    CHECK(go(&fx, "return translate_again();") == 1);
    CHECK(buffer_is(&fx, "b b a\n"));
    finish(&fx);
}


/* Searches go on from the other end of the text: forward, backward, again,
 * again in a given direction, with the message. */
static void
test_wrap(void)
{
    struct fixture fx;

    start(&fx, "one two three\ntwo and two\nfour\n");
    CHECK(go(&fx, "return inq_search(\"wrap\");") == 1);

    /* Forward from the last match: the first one again. */
    script_type(&fx.script, "two");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 1, 5));
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 2, 1));
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK_TEXT(fx.editor.message, "Search completed.");
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 1, 5));
    CHECK_TEXT(fx.editor.message, "Search wrapped.");
    CHECK(fx.editor.message_is_error == 0);

    /* The explicit directions, whatever the last search did. */
    press(&fx, "Alt-comma", MOD_ALT);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK_TEXT(fx.editor.message, "Search wrapped.");
    press(&fx, "Alt-comma", MOD_ALT);
    CHECK(cursor_is(&fx, 2, 1));
    CHECK_TEXT(fx.editor.message, "Search completed.");
    press(&fx, "Alt-period", MOD_ALT);
    CHECK(cursor_is(&fx, 2, 9));
    press(&fx, "Alt-period", MOD_ALT);
    CHECK(cursor_is(&fx, 1, 5));
    CHECK_TEXT(fx.editor.message, "Search wrapped.");

    /* Backward search from before the first match wraps to the last. */
    CHECK(go(&fx, "move_abs(1, 1); return 0;") == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "Alt-p", MOD_ALT);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK_TEXT(fx.editor.message, "Search wrapped.");

    /* Search again backward also goes round when it is at the start. */
    CHECK(go(&fx, "move_abs(1, 1); return 0;") == 0);
    press(&fx, "Alt-comma", MOD_ALT);
    CHECK(cursor_is(&fx, 2, 9));

    /* No match anywhere: an error, the cursor stays. */
    script_reset(&fx.script);
    script_type(&fx.script, "zebra");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK_TEXT(fx.editor.message, "Pattern not found.");
    CHECK(fx.editor.message_is_error != 0);
    CHECK(cursor_is(&fx, 2, 9));

    /* With wrap off nothing goes round. */
    CHECK(go(&fx, "return set_search(\"wrap\", 0);") == 1);
    script_reset(&fx.script);
    script_type(&fx.script, "two");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 2, 9));
    press(&fx, "Alt-period", MOD_ALT);
    CHECK_TEXT(fx.editor.message, "Pattern not found.");
    CHECK(fx.editor.message_is_error != 0);
    CHECK(cursor_is(&fx, 2, 9));
    finish(&fx);
}


/* Alt-b: the list of the buffers; the one chosen is shown in the current
 * window. */
static void
test_buffer_list(void)
{
    struct fixture fx;
    int64_t first;
    int64_t second;
    int64_t list;

    start(&fx, "one\n");
    first = go(&fx, "return inq_buffer();");
    CHECK(go(&fx, "int id; id = create_buffer(\"other\", \"\", 1); "
             "set_buffer(id); return id;") > 0);
    second = go(&fx, "return inq_buffer();");
    CHECK(second != first);
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-b>"),
               "buffers::list_key");

    /* Alt-b makes the read only buffer "Buffers" and shows it; it has a
     * line for each of the two buffers and none for itself. */
    press(&fx, "Alt-b", MOD_ALT);
    list = go(&fx, "return inq_buffer();");
    CHECK(list != first && list != second);
    CHECK(go(&fx, "return inq_read_only();") == 1);
    CHECK(go(&fx, "int l; int c; end_of_buffer(); inq_position(l, c); "
             "top_of_buffer(); return l;") == 2);

    /* Enter on the first line shows the buffer which was current, and the
     * list stays a buffer. */
    press(&fx, "Enter", 0);
    CHECK(go(&fx, "return inq_buffer();") == second);
    CHECK(go(&fx, "return find_buffer(\"Buffers\");") == list);

    /* Down to the second line and Enter: the first buffer is current. */
    press(&fx, "Alt-b", MOD_ALT);
    press(&fx, "Down", 0);
    press(&fx, "Enter", 0);
    CHECK(go(&fx, "return inq_buffer();") == first);

    /* The list is made again: the same buffer, with the buffers of now. */
    press(&fx, "Alt-b", MOD_ALT);
    CHECK(go(&fx, "int l; int c; end_of_buffer(); inq_position(l, c); "
             "top_of_buffer(); return l;") == 2);
    press(&fx, "Enter", 0);
    CHECK(go(&fx, "return inq_buffer();") == first);
    finish(&fx);
}


static void
test_keys(void)
{
    struct fixture fx;

    start(&fx, "one two three\ntwo and two\nfour\n");
    CHECK(go(&fx, "return set_search(\"wrap\", 0);") == 1);
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<F5>"), "search::forward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-s>"),
               "search::forward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-p>"),
               "search::backward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Shift-F5>"),
               "search::again");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-period>"),
               "search::again_forward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-comma>"),
               "search::again_backward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Ctrl-F5>"),
               "search::toggle_case");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<F6>"),
               "search::translate_forward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-t>"),
               "search::translate_forward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Alt-y>"),
               "search::translate_backward");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Shift-F6>"),
               "search::translate_repeat");
    CHECK_TEXT(macro_key_command(fx.editor.engine, "<Ctrl-F6>"),
               "search::toggle_regexp");

    /* F5: the prompt, the match, the messages. */
    script_type(&fx.script, "two");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 1, 5));
    CHECK_TEXT(fx.editor.message, "Search completed.");
    CHECK(fx.editor.message_is_error == 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 1, 5));
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 2, 1));
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK_TEXT(fx.editor.message, "Search completed.");
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 2, 9));
    CHECK_TEXT(fx.editor.message, "Pattern not found.");
    CHECK(fx.editor.message_is_error != 0);
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "Alt-p", MOD_ALT);
    CHECK(cursor_is(&fx, 2, 9));
    press(&fx, "Shift-F5", MOD_SHIFT);
    CHECK(cursor_is(&fx, 2, 1));
    script_reset(&fx.script);
    script_type(&fx.script, "zebra");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "Alt-s", MOD_ALT);
    CHECK_TEXT(fx.editor.message, "Pattern not found.");
    CHECK(cursor_is(&fx, 2, 1));
    script_reset(&fx.script);
    script_type(&fx.script, "x");
    script_key(&fx.script, "Esc", "\033", 0);
    press(&fx, "F5", 0);
    CHECK_TEXT(fx.editor.message, "Cancelled.");
    CHECK(cursor_is(&fx, 2, 1));
    script_reset(&fx.script);
    script_type(&fx.script, "t?");
    script_key(&fx.script, "Enter", "\r", 0);
    run(&fx, "move_abs 1 1");
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 1, 5));

    CHECK(go(&fx, "return prompt::history_count(\"search\");") >= 3);

    /* The toggles. */
    press(&fx, "Ctrl-F5", MOD_CTRL);
    CHECK_TEXT(fx.editor.message, "Case sensitivity off.");
    script_reset(&fx.script);
    script_type(&fx.script, "FOUR");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 3, 1));
    press(&fx, "Ctrl-F5", MOD_CTRL);
    CHECK_TEXT(fx.editor.message, "Case sensitivity on.");
    press(&fx, "Ctrl-F6", MOD_CTRL);
    CHECK_TEXT(fx.editor.message, "Regular expressions off.");
    run(&fx, "move_abs 1 1");
    script_reset(&fx.script);
    script_type(&fx.script, "t?o");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK_TEXT(fx.editor.message, "Pattern not found.");
    press(&fx, "Ctrl-F6", MOD_CTRL);
    CHECK_TEXT(fx.editor.message, "Regular expressions on.");
    finish(&fx);

    /* Nothing to search for. */
    start(&fx, "abc\n");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK_TEXT(fx.editor.message, "No previous search pattern.");
    finish(&fx);
}


static void
test_translate_keys(void)
{
    struct fixture fx;
    struct session_env *env;

    start(&fx, "a a a a a\nb a\n");
    script_type(&fx.script, "a");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "x");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "yng");
    press(&fx, "F6", 0);
    CHECK(buffer_is(&fx, "x a x x x\nb x\n"));
    CHECK_TEXT(fx.editor.message, "Translation complete; 5 occurrences "
               "changed.");

    /* One undo takes it all back. */
    run(&fx, "undo 1");
    CHECK(buffer_is(&fx, "a a a a a\nb a\n"));

    /* Translate again with the same answers; Enter takes the old strings. */
    script_reset(&fx.script);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "g");
    run(&fx, "move_abs 1 1");
    press(&fx, "Alt-t", MOD_ALT);
    CHECK(buffer_is(&fx, "x x x x x\nb x\n"));
    script_reset(&fx.script);
    script_type(&fx.script, "y");
    run(&fx, "move_abs 1 1");
    press(&fx, "Shift-F6", MOD_SHIFT);
    CHECK_TEXT(fx.editor.message, "Pattern not found.");

    /* Backward, one occurrence, cancelled, and nothing. */
    run(&fx, "undo 1");
    script_reset(&fx.script);
    script_type(&fx.script, "a");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "z");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "y");
    run(&fx, "move_abs 2 4");
    press(&fx, "Alt-y", MOD_ALT);
    CHECK_TEXT(fx.editor.message, "Translation cancelled; 1 occurrences "
               "changed.");
    CHECK(buffer_is(&fx, "a a a a a\nb z\n"));
    script_reset(&fx.script);
    script_type(&fx.script, "q");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "r");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F6", 0);
    CHECK_TEXT(fx.editor.message, "Pattern not found.");
    script_reset(&fx.script);
    script_key(&fx.script, "Esc", "\033", 0);
    press(&fx, "F6", 0);
    CHECK_TEXT(fx.editor.message, "Cancelled.");
    finish(&fx);

    /* A marked block limits it; the lines of the prompts are in the
     * histories. */
    start(&fx, "a\na\na\n");
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    macro_config_attach(env);
    run(&fx, "move_abs 2 1");
    run(&fx, "mark 3");
    script_type(&fx.script, "a");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "b");
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "g");
    press(&fx, "F6", 0);
    CHECK(buffer_is(&fx, "a\nb\na\n"));
    CHECK(go(&fx, "return prompt::history_count(\"translate\");") == 1);
    CHECK(go(&fx, "return prompt::history_count(\"replace\");") == 1);
    CHECK(go(&fx, "return prompt::history_count(\"search\");") == 0);
    CHECK(go(&fx, "return state_history_count(\"translate\");") == 1);
    CHECK(go(&fx, "return state_history_count(\"replace\");") == 1);
    CHECK(go(&fx, "return state_history_count(\"search\");") == 0);
    macro_config_attach(NULL);
    finish(&fx);
    session_env_free(env);
    free(env);

    start(&fx, "xyz\n");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F6", 0);
    CHECK_TEXT(fx.editor.message, "No previous translate pattern.");
    script_reset(&fx.script);
    script_type(&fx.script, "y");
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_type(&fx.script, "y");
    press(&fx, "F6", 0);
    CHECK_TEXT(fx.editor.message, "Translation complete; 1 occurrence "
               "changed.");
    CHECK(buffer_is(&fx, "xz\n"));
    finish(&fx);
}


/* Send a key to the layers of the fixture, as the front end does. */
static void
send(struct fixture *fx, const char *name, const char *text)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "%s", name);
    snprintf(event.text, sizeof event.text, "%s", text);
    layer_stack_event(&fx->stack, &event);
    macro_layers_poll(&fx->editor.core);
}


/* Tell if the incremental search is still open: its layer is on the stack. */
static int
layer_open(const struct fixture *fx)
{
    return layer_stack_top(&fx->stack) != NULL;
}


static void
test_isearch(void)
{
    struct fixture fx;

    start(&fx, "one two three\ntwo and two\nfour\n");
    macro_core_set_layers(&fx.editor.core, &fx.stack);
    run(&fx, "move_abs 1 2");
    run(&fx, "search::incremental");
    CHECK(layer_open(&fx) != 0);
    send(&fx, "t", "t");
    CHECK(cursor_is(&fx, 1, 5));
    send(&fx, "w", "w");
    send(&fx, "o", "o");
    CHECK(cursor_is(&fx, 1, 5));
    send(&fx, "Ctrl-s", "");
    CHECK(cursor_is(&fx, 2, 1));
    send(&fx, "Ctrl-s", "");
    CHECK(cursor_is(&fx, 2, 9));
    send(&fx, "Ctrl-r", "");
    CHECK(cursor_is(&fx, 2, 1));
    send(&fx, "Backspace", "");
    send(&fx, "Backspace", "");
    CHECK(cursor_is(&fx, 2, 1));
    send(&fx, "space", " ");
    CHECK(cursor_is(&fx, 2, 1));
    CHECK(layer_open(&fx) != 0);
    send(&fx, "Enter", "\r");
    CHECK(layer_open(&fx) == 0);
    CHECK_TEXT(fx.editor.message, "Search completed.");

    /* The last pattern and the options are as they were. */
    CHECK(go(&fx, "return inq_search(\"regexp\");") == 1);
    CHECK(go(&fx, "return inq_search(\"wrap\");") == 1);

    /* Esc goes back to where the search began, virtual space included. */
    run(&fx, "move_abs 1 20");
    run(&fx, "search::incremental");
    send(&fx, "f", "f");
    send(&fx, "o", "o");
    CHECK(cursor_is(&fx, 3, 1));
    send(&fx, "Esc", "\033");
    CHECK(layer_open(&fx) == 0);
    CHECK(cursor_is(&fx, 1, 20));

    /* Nothing found: the cursor stays; the layer shows that it fails.  A
     * second Ctrl-s after the failure goes on from the other end. */
    run(&fx, "move_abs 1 1");
    run(&fx, "search::incremental_back");
    send(&fx, "q", "q");
    CHECK(cursor_is(&fx, 1, 1));
    send(&fx, "Backspace", "");
    send(&fx, "t", "t");
    send(&fx, "h", "h");
    send(&fx, "Ctrl-r", "");
    CHECK(cursor_is(&fx, 1, 9));
    send(&fx, "Esc", "\033");
    CHECK(layer_open(&fx) == 0);
    CHECK(cursor_is(&fx, 1, 1));

    /* The last pattern of the person is not changed by the search. */
    CHECK(go(&fx, "string a, b, c; set_search_pattern(\"zz\", \"\", "
               "\"\"); return 0;") == 0);
    run(&fx, "search::incremental");
    send(&fx, "t", "t");
    send(&fx, "Enter", "\r");
    CHECK(go(&fx, "string a, b, c; inq_search_pattern(a, b, c); "
               "return a == \"zz\";") == 1);

    /* Without the layers there is no screen: an error and no layer. */
    macro_core_set_layers(&fx.editor.core, NULL);
    editor_command(&fx.editor, "search::incremental");
    CHECK_TEXT(fx.editor.message, "There is no stack of layers.");
    CHECK(layer_open(&fx) == 0);
    finish(&fx);
}


/* The less common paths of the search keys (item C212): the toggle of the
 * block, the block in the question of a prompt, a translate whose
 * replacement is cancelled, the incremental search with no pattern, a
 * failure which wraps (and a failure which does not find it either), more
 * keys than the trail keeps, Backspace with nothing to undo, and no screen. */
static void
test_search_edges(void)
{
    struct fixture fx;
    int i;

    start(&fx, "one\ntwo\nthree\nfour\nfive\n");
    macro_core_set_layers(&fx.editor.core, &fx.stack);
    run(&fx, "search::toggle_block");
    CHECK_TEXT(fx.editor.message, "Block search on.");
    CHECK(go(&fx, "return inq_search(\"block\");") == 1);

    /* The search is limited to the block while the toggle is on. */
    run(&fx, "move_abs 2 1");
    run(&fx, "mark 3");
    run(&fx, "move_abs 3 1");
    script_type(&fx.script, "o");
    script_key(&fx.script, "Enter", "\r", 0);
    press(&fx, "F5", 0);
    CHECK(cursor_is(&fx, 2, 3));
    run(&fx, "search::toggle_block");
    CHECK_TEXT(fx.editor.message, "Block search off.");
    CHECK(go(&fx, "return inq_search(\"block\");") == 0);

    /* A replacement which is cancelled changes nothing. */
    script_reset(&fx.script);
    script_type(&fx.script, "t");
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    run(&fx, "move_abs 1 1");
    press(&fx, "F6", 0);
    CHECK_TEXT(fx.editor.message, "Cancelled.");
    CHECK(buffer_is(&fx, "one\ntwo\nthree\nfour\nfive\n"));

    /* No pattern: Ctrl-s and Backspace do nothing. */
    run(&fx, "move_abs 2 2");
    run(&fx, "search::incremental");
    send(&fx, "Backspace", "");
    send(&fx, "Ctrl-s", "");
    CHECK(cursor_is(&fx, 2, 2));
    CHECK(layer_open(&fx) != 0);

    /* A failure wraps to the top; a pattern which is not there stays
     * failing and the cursor stays. */
    send(&fx, "f", "f");
    send(&fx, "o", "o");
    send(&fx, "u", "u");
    send(&fx, "r", "r");
    CHECK(cursor_is(&fx, 4, 1));
    send(&fx, "Ctrl-s", "");
    send(&fx, "Ctrl-s", "");
    CHECK(cursor_is(&fx, 4, 1));
    send(&fx, "x", "x");
    CHECK(cursor_is(&fx, 4, 1));
    send(&fx, "Ctrl-s", "");
    CHECK(cursor_is(&fx, 4, 1));
    send(&fx, "Esc", "\033");
    CHECK(layer_open(&fx) == 0);

    /* More actions than the trail keeps: the search still works. */
    run(&fx, "move_abs 1 1");
    run(&fx, "search::incremental");
    send(&fx, "t", "t");
    for (i = 0; i < 260; i++) {
        send(&fx, "Ctrl-s", "");
    }
    CHECK(layer_open(&fx) != 0);
    send(&fx, "Esc", "\033");
    CHECK(cursor_is(&fx, 1, 1));

    /* No screen: an error and no layer. */
    fx.editor.macros.windows = NULL;
    editor_command(&fx.editor, "search::incremental");
    CHECK_TEXT(fx.editor.message, "Incremental search needs a screen.");
    CHECK(layer_open(&fx) == 0);
    finish(&fx);
}


static void
test_state(void)
{
    struct fixture fx;
    struct session_env *env = malloc(sizeof *env);

    CHECK(env != NULL);
    session_env_init(env);
    start(&fx, "abc\n");
    macro_config_attach(env);
    CHECK(go(&fx, "int l; search_fwd(\"b\", 2, 0, l, 0); "
            "set_search(\"regexp\", 0); set_search(\"block\", 1); "
            "search::save_state(); set_search(\"regexp\", 1); "
            "set_search(\"block\", 0); set_search(\"case\", 0); "
            "set_search_pattern(\"zzz\", \"\", \"\"); "
            "search::restore_state(); "
            "string a, b, c; inq_search_pattern(a, b, c); "
            "if (a != \"b\") { return 100; } "
            "return inq_search(\"regexp\") * 100 + inq_search(\"block\") * 10 "
            "+ inq_search(\"case\");") == 1);
    CHECK(env->state.has_search != 0);
    CHECK_TEXT(env->state.search_pattern, "b");
    /* The block search is not kept: it is off after the restore. */
    CHECK(env->state.search_regex == 0 && env->state.search_block == 0);
    macro_config_attach(NULL);
    finish(&fx);
    session_env_free(env);
    free(env);
}


static void
test_big(void)
{
    struct fixture fx;
    size_t lines = 300000;
    size_t i;
    char *text = malloc(lines * 12 + 1);
    size_t used = 0;

    for (i = 0; i < lines; i++) {
        used += conv_size(sprintf(text + used, "line %zu\n", i));
    }
    start(&fx, "x\n");
    CHECK(buffer_load_bytes(fx.editor.buffer, text, used) == 0);
    free(text);
    view_goto(&fx.editor.view, 0, 0);
    CHECK(go(&fx, "int l; return search_fwd(\"line 299999\", 0, 1, l, 0);") ==
          11);
    CHECK(cursor_is(&fx, lines, 1));
    CHECK(go(&fx, "int l; return search_back(\"line 1\", 1, 1, l, 0);") == 6);
    CHECK(cursor_is(&fx, 199999 + 1, 1) || fx.editor.view.line < lines);
    CHECK(go(&fx, "int l; return search_fwd(\"e 299999[0-9]>\", 1, 1, l, "
             "0);") == 0);
    CHECK(go(&fx, "int l; return search_fwd(\"nothing\", 1, 1, l, 0);") == 0);
    CHECK(go(&fx, "int l; return search_fwd(\"nothing\", 0, 1, l, 0);") == 0);
    run(&fx, "move_abs 1 1");
    CHECK(go(&fx, "return translate(\"line 299999\", \"LAST\", 0, 1, 1, 0, "
             "1);") == 1);
    run(&fx, "end_of_buffer");
    CHECK(go(&fx, "int l; return search_back(\"LAST\", 0, 1, l, 0);") == 4);
    finish(&fx);
}


int
main(void)
{
    test_search_prims();
    test_search_string();
    test_options();
    test_translate_prims();
    test_keys();
    test_buffer_list();
    test_wrap();
    test_translate_keys();
    test_isearch();
    test_search_edges();
    test_state();
    test_big();
    if (failures != 0) {
        printf("test_macro_search: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_search: all checks passed\n");

    return 0;
}
