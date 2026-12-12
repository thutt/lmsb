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
 * Test of the less common paths of the reformat macro (item C212): braces
 * which cannot be placed are left and counted, the cursor which follows its
 * text when a line is split or joined, a brace after a comment, and lines
 * inside a string which started on a line before.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "macro.h"
#include "edge_helpers.h"

#include <stdio.h>

static const char probe_module[] =
    "module probe {\n"
    "    string here(void)\n"
    "    {\n"
    "        return read(100);\n"
    "    }\n"
    "    int col(void)\n"
    "    {\n"
    "        int a;\n"
    "        int b;\n"
    "        inq_position(a, b);\n"
    "        return b;\n"
    "    }\n"
    "    int row(void)\n"
    "    {\n"
    "        int a;\n"
    "        int b;\n"
    "        inq_position(a, b);\n"
    "        return a;\n"
    "    }\n"
    "}\n";


/* Reformat a text in a style with the cursor at a place. */
static struct editor ed;

static void
begin(const char *language, const char *style, const char *text, int line,
      int column)
{
    char command[96];

    edge_start(&ed, language, text);
    edge_load(&ed, "probe.cb", probe_module);
    snprintf(command, sizeof command,
             "language_param %s brace-style \"%s\"", language, style);
    CHECK(editor_command(&ed, command) == 0);
    snprintf(command, sizeof command, "move_abs %d %d", line, column);
    CHECK(editor_command(&ed, command) == 0);
}


static void
test_cannot_place(void)
{
    /* An unbalanced parenthesis in the head, and a head ending in return. */
    begin("c", "allman", "int f(void)\n{\n    x = g((1 {\n    return {\n"
          "}\n}\n", 1, 1);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "reformat::lines_left", "2");
    edge_text_is(&ed, "int f(void)\n{\n   x = g((1 {\n      return {\n"
                 "      }\n   }\n", "unbalanced and return");
    editor_free(&ed);

    /* A head which only ends in the word return (no blank before it). */
    begin("c", "allman", "int f(void)\n{\nreturn {\n}\n}\n", 1, 1);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "reformat::lines_left", "1");
    editor_free(&ed);
}


static void
test_split_cursor(void)
{
    /* The cursor after the closing brace of a line which is split. */
    begin("c", "allman", "void f(void)\n{\n   if (a) {\n      b();\n"
          "   }   else {\n      c();\n   }\n}\n", 5, 10);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::row", "7");
    edge_run_is(&ed, "probe::here", "se\n");
    edge_run_is(&ed, "probe::col", "6");
    editor_free(&ed);

    /* The cursor in the blank after the brace: the column is not below 1. */
    begin("c", "allman", "void f(void)\n{\n   if (a) {\n      b();\n"
          "   }   else {\n      c();\n   }\n}\n", 5, 5);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::row", "7");
    edge_run_is(&ed, "probe::col", "4");
    editor_free(&ed);

    /* The cursor on a line below the split. */
    begin("c", "allman", "void f(void)\n{\n   if (a) {\n      b();\n"
          "   }   else {\n      c();\n   }\n}\n", 6, 7);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::here", "c();\n");
    editor_free(&ed);

    /* An opening brace with a comment after it keeps the comment. */
    begin("c", "allman", "void f(void)\n{\n   if (a) { // note\n      b();\n"
          "   }\n}\n", 3, 20);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_text_is(&ed, "void f(void)\n{\n   if (a)\n   {  // note\n"
                 "      b();\n   }\n}\n", "comment after the brace");
    editor_free(&ed);
}


static void
test_join_cursor(void)
{
    /* A lone brace after a comment line is left. */
    begin("c", "knr", "void f(void)\n{\n   if (a)\n   // note\n   {\n"
          "      b();\n   }\n}\n", 1, 1);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "reformat::lines_left", "1");
    editor_free(&ed);

    /* A brace after a preprocessor line, after a semicolon, after an
     * equal sign, and after a comment which ends the previous line. */
    begin("c", "knr", "void f(void)\n{\n#define X 1\n{\n}\nint a[] =\n{\n"
          "   1\n};\nif (a) // c\n{ // d\n}\nif (b)\n{ // e\n}\n}\n",
          1, 1);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "reformat::lines_left", "3");
    edge_text_is(&ed, "void f(void) {\n#define X 1\n   {\n   }\n"
                 "   int a[] =\n   {\n      1\n   };\n      if (a) // c\n"
                 "      { // d\n      }\n      if (b) {  // e\n      }\n}\n",
                 "left and joined");
    editor_free(&ed);

    /* A blank line before a lone brace is not counted. */
    begin("c", "knr", "int x;\n\n{\n}\n", 1, 1);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "reformat::lines_left", "0");
    editor_free(&ed);

    /* A lone brace after a statement is a block of its own: it stays. */
    begin("c", "knr", "void f(void) {\n   x();\n   {\n      y();\n   }\n}\n",
          1, 1);
    edge_run_is(&ed, "reformat::buffer", "0");
    edge_run_is(&ed, "reformat::lines_left", "0");
    edge_text_is(&ed, "void f(void) {\n   x();\n   {\n      y();\n   }\n}\n",
                 "block of its own");
    editor_free(&ed);

    /* The cursor on the brace which joins the line above. */
    begin("c", "knr", "void f(void)\n{\n   if (a)\n   {\n      b();\n"
          "   }\n}\n", 4, 4);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::row", "2");
    editor_free(&ed);

    /* The cursor on the else which joins the closing brace above it. */
    begin("c", "knr", "void f(void)\n{\n   if (a) {\n      b();\n   }\n"
          "   else {\n      c();\n   }\n}\n", 6, 6);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::row", "4");
    edge_run_is(&ed, "probe::here", "se {\n");
    editor_free(&ed);

    /* The cursor in the blank before the else (the column is clamped). */
    begin("c", "knr", "void f(void)\n{\n   if (a) {\n      b();\n   }\n"
          "         else {\n      c();\n   }\n}\n", 6, 2);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::row", "4");
    edge_run_is(&ed, "probe::col", "4");
    editor_free(&ed);

    /* The cursor below a joined line. */
    begin("c", "knr", "void f(void)\n{\n   if (a) {\n      b();\n   }\n"
          "   else {\n      c();\n   }\n}\n", 7, 7);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_run_is(&ed, "probe::row", "5");
    editor_free(&ed);
}


static void
test_string_lines(void)
{
    /* A line inside a string which started on a line before is not
     * indented. */
    const char *text = "def f():\n    s = \"\"\"a\n        b\n  c\"\"\"\n"
        "    return s\n";

    begin("python", "knr", text, 1, 1);
    CHECK(editor_command(&ed, "reformat::buffer") == 0);
    edge_text_is(&ed, text, "docstring lines kept");
    editor_free(&ed);
}


int
main(void)
{
    test_cannot_place();
    test_split_cursor();
    test_join_cursor();
    test_string_lines();
    if (failures != 0) {
        printf("test_reformat_edges: %d failures\n", failures);

        return 1;
    }
    printf("test_reformat_edges: all checks passed\n");

    return 0;
}
