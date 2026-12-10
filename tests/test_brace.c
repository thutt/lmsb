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
 * Unit test of the matching of brackets: lang_match_bracket and
 * lang_check_brackets on buffers, with the strings and comments of each
 * language skipped, nesting, brackets of other pairs, angle brackets,
 * unmatched and mismatched brackets with their positions, tabs and UTF-8
 * (the primitives count screen columns), the macros of module brace through
 * keys, and big files.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "lang.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct lang_set set;


static const struct language *
find(const char *name)
{
    const struct language *lang = lang_set_find(&set, name);

    CHECK(lang != NULL);

    return lang;
}


struct match_case {
    const char *language;
    const char *text;
    size_t line;            /* Where the bracket is (from zero). */
    size_t offset;
    int angles;
    int result;             /* 0 found, 1 not a bracket, 2 no partner. */
    size_t match_line;
    size_t match_offset;
};


static const struct match_case match_cases[] = {
    /* Nesting and the pairs. */
    { "c", "(a)", 0, 0, 0, 0, 0, 2 },
    { "c", "(a)", 0, 2, 0, 0, 0, 0 },
    { "c", "((a))", 0, 0, 0, 0, 0, 4 },
    { "c", "((a))", 0, 1, 0, 0, 0, 3 },
    { "c", "((a))", 0, 4, 0, 0, 0, 0 },
    { "c", "f(a, g(b), [c])", 0, 1, 0, 0, 0, 14 },
    { "c", "f(a, g(b), [c])", 0, 6, 0, 0, 0, 8 },
    { "c", "f(a, g(b), [c])", 0, 11, 0, 0, 0, 13 },
    { "c", "f(a, g(b), [c])", 0, 10, 0, 1, 0, 0 },
    { "c", "( [ ) ]", 0, 0, 0, 0, 0, 4 },
    { "c", "( [ ) ]", 0, 2, 0, 0, 0, 6 },
    { "c", "{ ( } )", 0, 0, 0, 0, 0, 4 },
    { "c", "{\n  {\n  }\n}", 0, 0, 0, 0, 3, 0 },
    { "c", "{\n  {\n  }\n}", 1, 2, 0, 0, 2, 2 },
    { "c", "{\n  {\n  }\n}", 3, 0, 0, 0, 0, 0 },
    { "c", "{\n  {\n  }\n}", 2, 2, 0, 0, 1, 2 },
    /* Nothing to match. */
    { "c", "abc", 0, 1, 0, 1, 0, 0 },
    { "c", "abc", 0, 3, 0, 1, 0, 0 },
    { "c", "abc", 0, 99, 0, 1, 0, 0 },
    { "c", "", 0, 0, 0, 1, 0, 0 },
    { "c", "a < b", 0, 2, 0, 1, 0, 0 },
    /* No partner. */
    { "c", "(a", 0, 0, 0, 2, 0, 0 },
    { "c", "a)", 0, 1, 0, 2, 0, 0 },
    { "c", "{ ( }", 0, 2, 0, 2, 0, 0 },
    { "c", "((a)", 0, 0, 0, 2, 0, 0 },
    { "c", "((a)", 0, 1, 0, 0, 0, 3 },
    /* Strings, characters and comments hide brackets. */
    { "c", "( \")\" )", 0, 0, 0, 0, 0, 6 },
    { "c", "( \"\\\")\" )", 0, 0, 0, 0, 0, 8 },
    { "c", "( ')' )", 0, 0, 0, 0, 0, 6 },
    { "c", "( '\\'' ')' )", 0, 0, 0, 0, 0, 11 },
    { "c", "( /* ) */ )", 0, 0, 0, 0, 0, 10 },
    { "c", "( // )\n)", 0, 0, 0, 0, 1, 0 },
    { "c", "(\n/*\n)\n*/\n)", 0, 0, 0, 0, 4, 0 },
    { "c", "(\n/*\n)\n*/\n)", 4, 0, 0, 0, 0, 0 },
    { "c", "( \")\" )", 0, 6, 0, 0, 0, 0 },
    { "c", "\"(\" )", 0, 4, 0, 2, 0, 0 },
    { "c", "\"(\"", 0, 1, 0, 1, 0, 0 },
    { "c", "/* ( */", 0, 3, 0, 1, 0, 0 },
    { "c", "// (", 0, 3, 0, 1, 0, 0 },
    { "c", "#define A (\n)", 0, 10, 0, 1, 0, 0 },
    { "c", "(\n#define A )\n)", 0, 0, 0, 0, 2, 0 },
    { "c", "s = \"a\\\n(\"; (x)", 1, 0, 0, 1, 0, 0 },
    { "c", "s = \"a\\\n(\"; (x)", 1, 4, 0, 0, 1, 6 },
    /* Angle brackets only where the language says so, or when asked. */
    { "c", "vector<int>", 0, 6, 0, 1, 0, 0 },
    { "c", "vector<int>", 0, 6, 1, 0, 0, 10 },
    { "c", "vector<int>", 0, 10, 1, 0, 0, 6 },
    { "c", "m<a, n<b>>", 0, 1, 1, 0, 0, 9 },
    { "c", "m<a, n<b>>", 0, 6, 1, 0, 0, 8 },
    { "xml", "<a x=\"b\">t</a>", 0, 0, 0, 0, 0, 10 },
    { "xml", "<a x=\">\">t</a>", 0, 0, 0, 0, 0, 10 },
    { "xml", "<a><!-- > --></a>", 0, 0, 0, 0, 0, 13 },
    { "xml", "<a><!-- > --></a>", 0, 16, 0, 0, 0, 2 },
    /* The tags of a markup language match as tags (C141). */
    { "html", "<p>a</p>", 0, 0, 0, 0, 0, 4 },
    { "html", "<p>a</p>", 0, 2, 0, 0, 0, 7 },
    { "html", "<p>a</p>", 0, 4, 0, 0, 0, 0 },
    { "html", "<p>a</p>", 0, 7, 0, 0, 0, 2 },
    { "html", "a > b", 0, 2, 0, 1, 0, 0 },
    { "html", "a < b <i>x</i>", 0, 2, 0, 1, 0, 0 },
    { "html", "a < b <i>x</i>", 0, 6, 0, 0, 0, 10 },
    { "html", "<br>x<br/>", 0, 0, 0, 0, 0, 3 },
    { "html", "<br>x<br/>", 0, 3, 0, 0, 0, 0 },
    { "html", "<br>x<br/>", 0, 9, 0, 0, 0, 5 },
    { "html", "<P>a</p>", 0, 0, 0, 0, 0, 4 },
    { "xml", "<P>a</p>", 0, 0, 0, 2, 0, 0 },
    { "html", "<div><div></div></div>", 0, 0, 0, 0, 0, 16 },
    { "html", "<div><div></div></div>", 0, 5, 0, 0, 0, 10 },
    { "html", "<div><div></div></div>", 0, 16, 0, 0, 0, 0 },
    { "xml", "<a\n x=\">\">\nt</a>", 0, 0, 0, 0, 2, 1 },
    { "xml", "<a\n x=\">\">\nt</a>", 1, 6, 0, 0, 2, 4 },
    { "html", "<p><!-- </p> --></p>", 0, 0, 0, 0, 0, 16 },
    { "xml", "<?xml version=\"1.0\"?><a/>", 0, 0, 0, 0, 0, 20 },
    /* The other languages. */
    { "python", "f(\"\"\"\n)\n\"\"\")", 0, 1, 0, 0, 2, 3 },
    { "python", "x = '(' + (1)", 0, 10, 0, 0, 0, 12 },
    { "python", "# (\n(1)", 1, 0, 0, 0, 1, 2 },
    { "rust", "(/* ( /* ) */ ) */)", 0, 0, 0, 0, 0, 18 },
    { "rust", "('(' + 1)", 0, 0, 0, 0, 0, 8 },
    { "rust", "fn f<'a>(x: &'a str) {}", 0, 8, 0, 0, 0, 19 },
    { "shell", "x=\"(\"; { y; }", 0, 7, 0, 0, 0, 12 },
    { "shell", "echo '{' }", 0, 9, 0, 2, 0, 0 },
    { "go", "x := `(\n)`\n(y)", 2, 0, 0, 0, 2, 2 },
    { "json", "{\"a\": \"}\", \"b\": [1]}", 0, 0, 0, 0, 0, 19 },
    { "pascal", "( (* ) *) )", 0, 0, 0, 0, 0, 10 },
    { "pascal", "( { ) } )", 0, 0, 0, 0, 0, 8 },
    { "pascal", "( ')' )", 0, 0, 0, 0, 0, 6 },
    { "basic", "( \")\" ' )\n)", 0, 0, 0, 0, 1, 0 },
    { "text", "( )", 0, 0, 0, 1, 0, 0 },
    { "fortran", "C (\n      X = (1)", 1, 10, 0, 0, 1, 12 }
};


static struct buffer *
make_buffer(const char *text)
{
    struct buffer *buffer = buffer_new();

    CHECK(buffer != NULL);
    CHECK(buffer_load_bytes(buffer, text, strlen(text)) == 0);

    return buffer;
}


static void
test_match(void)
{
    size_t i;

    for (i = 0; i < sizeof match_cases / sizeof match_cases[0]; i++) {
        const struct match_case *c = &match_cases[i];
        struct buffer *buffer = make_buffer(c->text);
        struct lang_an an;
        size_t line = 99;
        size_t offset = 99;
        enum lang_match result;

        lang_an_init(&an);
        lang_an_bind(&an, find(c->language), buffer);
        result = lang_match_bracket(&an, c->line, c->offset, c->angles, &line,
                                    &offset);
        if (conv_int(result) != c->result ||
            (result == LANG_MATCH_FOUND &&
             (line != c->match_line || offset != c->match_offset))) {
            printf("FAILED match case %lu (%s \"%s\" at %lu:%lu): result %d "
                   "at %lu:%lu, wanted %d at %lu:%lu\n", i,
                   c->language, c->text, c->line,
                   c->offset, conv_int(result),
                   line, offset, c->result,
                   c->match_line,
                   c->match_offset);
            failures++;
        }
        lang_an_free(&an);
        buffer_free(buffer);
    }
}


struct check_case {
    const char *language;
    const char *text;
    int angles;
    int problem;            /* 0 none, 1 open, 2 close, 3 mismatch. */
    size_t line;
    size_t offset;
    int bracket;
};


static const struct check_case check_cases[] = {
    { "c", "", 0, 0, 0, 0, 0 },
    { "c", "int main(void) { return (1); }", 0, 0, 0, 0, 0 },
    { "c", "int f() {\n  if (x) {\n  }\n", 0, 1, 0, 8, '{' },
    { "c", "int f() {\n  if (x) {\n  \n}\n", 0, 1, 0, 8, '{' },
    { "c", "int f() }\n", 0, 2, 0, 8, '}' },
    { "c", "a)", 0, 2, 0, 1, ')' },
    { "c", "(]", 0, 3, 0, 1, ']' },
    { "c", "{ ( ] }", 0, 3, 0, 4, ']' },
    { "c", "( ( (", 0, 1, 0, 4, '(' },
    { "c", "f(\n  \")\"\n  /* ( */\n  // )\n)", 0, 0, 0, 0, 0 },
    { "c", "f(\n  \")\"\n  /* ( */\n  // )\n", 0, 1, 0, 1, '(' },
    { "c", "\"unterminated (\n(", 0, 1, 1, 0, '(' },
    { "c", "#define A )\nx", 0, 0, 0, 0, 0 },
    { "c", "a < b > c", 1, 0, 0, 0, 0 },
    { "c", "a < b", 1, 1, 0, 2, '<' },
    { "c", "a > b", 1, 2, 0, 2, '>' },
    { "c", "a < b", 0, 0, 0, 0, 0 },
    { "xml", "<a><b></a></b>", 0, 3, 0, 6, '<' },
    { "xml", "<a><b></b>", 0, 1, 0, 0, '<' },
    { "xml", "</a>", 0, 2, 0, 0, '<' },
    { "xml", "<a><b></b></a>", 0, 0, 0, 0, 0 },
    { "html", "<p>a > b</p>", 0, 0, 0, 0, 0 },
    { "html", "<p>a < b</p>", 0, 0, 0, 0, 0 },
    { "html", "<ul><li>a</li></ul>", 0, 0, 0, 0, 0 },
    { "html", "<br><hr/><p>x</p>", 0, 0, 0, 0, 0 },
    { "html", "<p>x</p></div>", 0, 2, 0, 8, '<' },
    { "xml", "<a", 0, 1, 0, 0, '<' },
    { "python", "x = [1, (2, 3)]\ny = {1: 2}\n", 0, 0, 0, 0, 0 },
    { "python", "x = [1, (2, 3]\n", 0, 3, 0, 13, ']' },
    { "python", "s = '''(\n'''\nx = (", 0, 1, 2, 4, '(' },
    { "rust", "/* ( /* ) */ ) */ fn f() {}", 0, 0, 0, 0, 0 },
    { "json", "{\"a\": [1, 2}", 0, 3, 0, 11, '}' },
    { "text", "( ] }", 0, 0, 0, 0, 0 }
};


static void
test_check(void)
{
    size_t i;

    for (i = 0; i < sizeof check_cases / sizeof check_cases[0]; i++) {
        const struct check_case *c = &check_cases[i];
        struct buffer *buffer = make_buffer(c->text);
        struct lang_an an;
        size_t line = 99;
        size_t offset = 99;
        int bracket = 0;
        enum lang_problem problem;

        lang_an_init(&an);
        lang_an_bind(&an, find(c->language), buffer);
        problem = lang_check_brackets(&an, c->angles, &line, &offset,
                                      &bracket);
        if (conv_int(problem) != c->problem ||
            (problem != LANG_PROBLEM_NONE &&
             (line != c->line || offset != c->offset ||
              bracket != c->bracket))) {
            printf("FAILED check case %lu (%s \"%s\"): problem %d at %lu:%lu "
                   "'%c', wanted %d at %lu:%lu '%c'\n", i,
                   c->language, c->text, conv_int(problem), line,
                   offset, bracket != 0 ? bracket : '-',
                   c->problem, c->line,
                   c->offset,
                   c->bracket != 0 ? c->bracket : '-');
            failures++;
        }
        lang_an_free(&an);
        buffer_free(buffer);
    }
}


/* A change of the buffer is seen by the next call. */
static void
test_changes(void)
{
    struct buffer *buffer = make_buffer("( /* x */ )\n");
    struct lang_an an;
    size_t line;
    size_t offset;

    lang_an_init(&an);
    lang_an_bind(&an, find("c"), buffer);
    CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
          LANG_MATCH_FOUND);
    CHECK(line == 0 && offset == 10);
    CHECK(buffer_replace(buffer, 0, 2, 0, 9, "\")\"", 3) == 0);
    lang_an_bind(&an, find("c"), buffer);
    CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
          LANG_MATCH_FOUND);
    CHECK(offset == 6);
    CHECK(buffer_replace(buffer, 0, 2, 0, 5, "/*", 2) == 0);
    lang_an_bind(&an, find("c"), buffer);
    CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
          LANG_MATCH_NONE);
    /* The same text with another language is another reading. */
    lang_an_bind(&an, find("python"), buffer);
    CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
          LANG_MATCH_FOUND);
    lang_an_free(&an);
    buffer_free(buffer);
}


/* ---- Through the editor: columns, keys and messages ---- */

static void
start_editor(struct editor *editor, const char *language, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char command[96];
    struct macro_error error;

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(macro_load_file(editor->engine, "lang_keys.cb", &error) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    snprintf(command, sizeof command, "set_language %s", language);
    CHECK(editor_command(editor, command) == 0);
}


static void
position_is(struct editor *editor, size_t line, size_t column,
            const char *where)
{
    if (editor->view.line != line || editor->view.column != column) {
        printf("FAILED %s: cursor at %lu:%lu, wanted %lu:%lu\n", where,
               editor->view.line,
               editor->view.column, line,
               column);
        failures++;
    }
}


static char *
run(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    char text[600];

    memset(&result, 0, sizeof result);
    if (macro_execute(editor->engine, command, &result, &error) != 0) {
        macro_error_format(&error, text, sizeof text);
    } else if (RESULT_IS_NUMBER(result)) {
        snprintf(text, sizeof text, "%ld", conv_long(result.i));
    } else {
        snprintf(text, sizeof text, "void");
    }
    macro_value_clear(&result);

    return strdup(text);
}


static void
run_is(struct editor *editor, const char *command, const char *expected)
{
    char *got = run(editor, command);

    if (strcmp(got, expected) != 0) {
        printf("FAILED %s: got \"%s\", wanted \"%s\"\n", command, got,
               expected);
        failures++;
    }
    free(got);
}


static void
test_editor(void)
{
    struct editor editor;

    /* A tab counts to the next tab stop of the language (3 for C). */
    start_editor(&editor, "c", "\t(a)\n\xc3\xa9(\"\xc3\xa9\") (x)\n");
    run_is(&editor, "match_bracket 1 4 x y",
           "argument 3 of 'match_bracket' must be a variable");
    view_goto(&editor.view, 0, 3);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 0, 5, "tab: ( to )");
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 0, 3, "tab: ) back to (");
    /* On a bracket or just after it. */
    view_goto(&editor.view, 0, 6);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 0, 3, "after the bracket");
    /* UTF-8: the column counts characters. */
    view_goto(&editor.view, 1, 1);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 1, 5, "UTF-8 before the bracket");
    view_goto(&editor.view, 1, 7);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 1, 9, "second pair");
    /* Not on a bracket: the message, the cursor stays. */
    view_goto(&editor.view, 0, 0);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 0, 0, "not a bracket");
    CHECK(strstr(editor.message, "not on a bracket") != NULL);
    editor_free(&editor);

    start_editor(&editor, "c", "int f() {\n    (\n}\n");
    view_goto(&editor.view, 1, 4);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    CHECK(strstr(editor.message, "no partner") != NULL);
    position_is(&editor, 1, 4, "no partner");
    /* The check goes to the first unmatched bracket and says so. */
    view_goto(&editor.view, 0, 0);
    editor_key(&editor, "Ctrl-bracketleft", "", 0x4);
    CHECK(strstr(editor.message, "Mismatched } at line 3, column 1.") !=
          NULL);
    position_is(&editor, 2, 0, "mismatch");
    editor_free(&editor);

    start_editor(&editor, "c", "int f() {\n  x(\n");
    editor_key(&editor, "Ctrl-bracketleft", "", 0x4);
    CHECK(strstr(editor.message, "Unmatched ( at line 2, column 4.") != NULL);
    position_is(&editor, 1, 3, "unmatched open");
    editor_free(&editor);

    start_editor(&editor, "c", "x )\n");
    editor_key(&editor, "Ctrl-bracketleft", "", 0x4);
    CHECK(strstr(editor.message, "Unmatched ) at line 1, column 3.") != NULL);
    editor_free(&editor);

    start_editor(&editor, "c", "int f(void) { return 1; }\n");
    editor_key(&editor, "Ctrl-bracketleft", "", 0x4);
    CHECK(strstr(editor.message, "All brackets match.") != NULL);
    editor_free(&editor);

    start_editor(&editor, "c", "(a)\n");
    view_goto(&editor.view, 0, 1);
    editor_key(&editor, "Ctrl-bracketright", "", 0x4);
    position_is(&editor, 0, 2, "bracket just before the cursor");
    editor_free(&editor);

    {
        static const char probe[] =
            "module probe {\n"
            "    int code(void)\n"
            "    {\n"
            "        int l;\n"
            "        int c;\n"
            "        string s;\n"
            "        return check_brackets(0, l, c, s);\n"
            "    }\n"
            "}\n";
        struct macro_error error;

        start_editor(&editor, "c", "x (\n");
        CHECK(macro_load_string(editor.engine, "probe.cb", probe,
                                sizeof probe - 1, &error) == 0);
        run_is(&editor, "probe::code", "1");
        editor_free(&editor);
        start_editor(&editor, "c", "x )\n");
        CHECK(macro_load_string(editor.engine, "probe.cb", probe,
                                sizeof probe - 1, &error) == 0);
        run_is(&editor, "probe::code", "2");
        editor_free(&editor);
        start_editor(&editor, "c", "( ]\n");
        CHECK(macro_load_string(editor.engine, "probe.cb", probe,
                                sizeof probe - 1, &error) == 0);
        run_is(&editor, "probe::code", "3");
        editor_free(&editor);
        start_editor(&editor, "c", "x\n");
        CHECK(macro_load_string(editor.engine, "probe.cb", probe,
                                sizeof probe - 1, &error) == 0);
        run_is(&editor, "probe::code", "0");
        editor_free(&editor);
    }

    /* check_brackets with the angle flag through a macro of a test. */
    start_editor(&editor, "c", "vector<int> v;\n");
    run_is(&editor, "check_brackets 0 a b c",
           "argument 2 of 'check_brackets' must be a variable");
    editor_free(&editor);
}


/* ---- Big files ---- */

static void
test_big(void)
{
    const size_t count = 60000;
    struct buffer *buffer = buffer_new();
    struct lang_an an;
    size_t i;
    size_t line;
    size_t offset;
    int bracket;
    char text[80];

    CHECK(buffer != NULL);
    /* A block of many lines around many small ones. */
    CHECK(buffer_insert(buffer, 0, 0, "{\n", 2) == 0);
    for (i = 0; i < count; i++) {
        size_t n = conv_size(snprintf(text, sizeof text,
                                     "  f(%lu, \"(\", [x]); /* ) */\n",
                                     i));

        CHECK(buffer_insert_lines(buffer, buffer_line_count(buffer), text,
                                  n) == 0);
    }
    CHECK(buffer_insert_lines(buffer, buffer_line_count(buffer), "}\n", 2) ==
          0);
    lang_an_init(&an);
    lang_an_bind(&an, find("c"), buffer);
    CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
          LANG_MATCH_FOUND);
    CHECK(line == count + 1 && offset == 0);
    CHECK(lang_match_bracket(&an, count + 1, 0, 0, &line, &offset) ==
          LANG_MATCH_FOUND);
    CHECK(line == 0 && offset == 0);
    CHECK(lang_check_brackets(&an, 0, &line, &offset, &bracket) ==
          LANG_PROBLEM_NONE);
    lang_an_free(&an);
    buffer_free(buffer);

    /* Very deep nesting. */
    buffer = buffer_new();
    CHECK(buffer != NULL);
    {
        size_t depth = 100000;
        char *deep = malloc(depth * 2 + 2);

        CHECK(deep != NULL);
        memset(deep, '(', depth);
        memset(deep + depth, ')', depth);
        deep[depth * 2] = '\n';
        CHECK(buffer_load_bytes(buffer, deep, depth * 2 + 1) == 0);
        free(deep);
        lang_an_init(&an);
        lang_an_bind(&an, find("c"), buffer);
        CHECK(lang_match_bracket(&an, 0, 0, 0, &line, &offset) ==
              LANG_MATCH_FOUND);
        CHECK(offset == depth * 2 - 1);
        CHECK(lang_match_bracket(&an, 0, depth - 1, 0, &line, &offset) ==
              LANG_MATCH_FOUND);
        CHECK(offset == depth);
        CHECK(lang_check_brackets(&an, 0, &line, &offset, &bracket) ==
              LANG_PROBLEM_NONE);
        lang_an_free(&an);
    }
    buffer_free(buffer);
}


int
main(void)
{
    char dir[600];

    lang_set_init(&set);
    snprintf(dir, sizeof dir, "%s/lang", LMSB_MACROS_SOURCE);
    lang_set_scan(&set, dir);
    test_match();
    test_check();
    test_changes();
    test_editor();
    test_big();
    lang_set_free(&set);
    if (failures != 0) {
        printf("test_brace: %d failures\n", failures);

        return 1;
    }
    printf("test_brace: all checks passed\n");

    return 0;
}
