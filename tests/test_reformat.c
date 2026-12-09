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
 * Test of the reformat engine (item C180, macros/reformat.cb).  An ugly C
 * file comes out in the chosen brace style (knr, allman, whitesmiths), a
 * well formed file of one style comes out as the same file in another style,
 * and a second run changes nothing.  Strings, comments and preprocessor
 * lines are not touched.  The same for Java (try, catch and finally) and for
 * Python, which has no braces (the indent only).  Also the block and the
 * cursor line, the cursor which stays on its text, the mark, one step of
 * undo, a buffer without a language, and the lines which are counted as left.
 * No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "lang.h"
#include "macro.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static const char *const styles[] = { "knr", "allman", "whitesmiths" };
#define STYLES (sizeof styles / sizeof styles[0])


static const char c_ugly[] =
    "#include <stdio.h>\n"
    "  #define TWO(a) \\\n"
    "        ((a) * 2)\n"
    "\n"
    "/* A comment with { braces }\n"
    "        and an odd indent. */\n"
    "struct point {\n"
    "int x;\n"
    "      int y;\n"
    "};\n"
    "\n"
    "int main(int argc, char **argv)\n"
    "     {\n"
    "int i;\n"
    "    const char *s = \"a { b\";\n"
    "\n"
    "      for (i = 0; i < argc; i++) {\n"
    "if (argv[i][0] == '{')\n"
    "   {\n"
    "             puts(s); // end {\n"
    "}\n"
    "else\n"
    "{\n"
    "     i += 2;\n"
    "}\n"
    "    }\n"
    "   if (i) { i++; } else { i--; }\n"
    "    do\n"
    "  {\n"
    "i--;\n"
    "  } while (i > 0);\n"
    "    return 0;\n"
    "     }\n";

static const char c_knr[] =
    "#include <stdio.h>\n"
    "  #define TWO(a) \\\n"
    "        ((a) * 2)\n"
    "\n"
    "/* A comment with { braces }\n"
    "        and an odd indent. */\n"
    "struct point {\n"
    "   int x;\n"
    "   int y;\n"
    "};\n"
    "\n"
    "int main(int argc, char **argv) {\n"
    "   int i;\n"
    "   const char *s = \"a { b\";\n"
    "\n"
    "   for (i = 0; i < argc; i++) {\n"
    "      if (argv[i][0] == '{') {\n"
    "         puts(s); // end {\n"
    "      } else {\n"
    "         i += 2;\n"
    "      }\n"
    "   }\n"
    "   if (i) { i++; } else { i--; }\n"
    "   do {\n"
    "      i--;\n"
    "   } while (i > 0);\n"
    "   return 0;\n"
    "}\n";

static const char c_allman[] =
    "#include <stdio.h>\n"
    "  #define TWO(a) \\\n"
    "        ((a) * 2)\n"
    "\n"
    "/* A comment with { braces }\n"
    "        and an odd indent. */\n"
    "struct point\n"
    "{\n"
    "   int x;\n"
    "   int y;\n"
    "};\n"
    "\n"
    "int main(int argc, char **argv)\n"
    "{\n"
    "   int i;\n"
    "   const char *s = \"a { b\";\n"
    "\n"
    "   for (i = 0; i < argc; i++)\n"
    "   {\n"
    "      if (argv[i][0] == '{')\n"
    "      {\n"
    "         puts(s); // end {\n"
    "      }\n"
    "      else\n"
    "      {\n"
    "         i += 2;\n"
    "      }\n"
    "   }\n"
    "   if (i) { i++; } else { i--; }\n"
    "   do\n"
    "   {\n"
    "      i--;\n"
    "   } while (i > 0);\n"
    "   return 0;\n"
    "}\n";

static const char c_whitesmiths[] =
    "#include <stdio.h>\n"
    "  #define TWO(a) \\\n"
    "        ((a) * 2)\n"
    "\n"
    "/* A comment with { braces }\n"
    "        and an odd indent. */\n"
    "struct point\n"
    "   {\n"
    "   int x;\n"
    "   int y;\n"
    "   };\n"
    "\n"
    "int main(int argc, char **argv)\n"
    "   {\n"
    "   int i;\n"
    "   const char *s = \"a { b\";\n"
    "\n"
    "   for (i = 0; i < argc; i++)\n"
    "      {\n"
    "      if (argv[i][0] == '{')\n"
    "         {\n"
    "         puts(s); // end {\n"
    "         }\n"
    "      else\n"
    "         {\n"
    "         i += 2;\n"
    "         }\n"
    "      }\n"
    "   if (i) { i++; } else { i--; }\n"
    "   do\n"
    "      {\n"
    "      i--;\n"
    "      } while (i > 0);\n"
    "   return 0;\n"
    "   }\n";

static const char java_ugly[] =
    "package a;\n"
    "\n"
    "   public class Ugly\n"
    "{\n"
    "public static int f(int n) throws Exception {\n"
    "          try\n"
    "       {\n"
    "   if (n < 0) { return 1; }\n"
    "       if (n == 0)\n"
    "{\n"
    "return 2;\n"
    "} else if (n == 1) {\n"
    "      return 3;\n"
    "   }\n"
    "else\n"
    "         {\n"
    "      return n;\n"
    "        }\n"
    "}\n"
    "catch (Exception e)\n"
    "    {\n"
    "   return -1; // { not code\n"
    "  } finally {\n"
    "        n++;\n"
    "}\n"
    " }\n"
    "\n"
    "   String s = \"x { y\";\n"
    "      int[] a = {\n"
    "   1, 2,\n"
    "         3\n"
    "};\n"
    "}\n";

static const char java_knr[] =
    "package a;\n"
    "\n"
    "public class Ugly {\n"
    "    public static int f(int n) throws Exception {\n"
    "        try {\n"
    "            if (n < 0) { return 1; }\n"
    "            if (n == 0) {\n"
    "                return 2;\n"
    "            } else if (n == 1) {\n"
    "                return 3;\n"
    "            } else {\n"
    "                return n;\n"
    "            }\n"
    "        } catch (Exception e) {\n"
    "            return -1; // { not code\n"
    "        } finally {\n"
    "            n++;\n"
    "        }\n"
    "    }\n"
    "\n"
    "    String s = \"x { y\";\n"
    "    int[] a = {\n"
    "        1, 2,\n"
    "        3\n"
    "    };\n"
    "}\n";

static const char java_allman[] =
    "package a;\n"
    "\n"
    "public class Ugly\n"
    "{\n"
    "    public static int f(int n) throws Exception\n"
    "    {\n"
    "        try\n"
    "        {\n"
    "            if (n < 0) { return 1; }\n"
    "            if (n == 0)\n"
    "            {\n"
    "                return 2;\n"
    "            }\n"
    "            else if (n == 1)\n"
    "            {\n"
    "                return 3;\n"
    "            }\n"
    "            else\n"
    "            {\n"
    "                return n;\n"
    "            }\n"
    "        }\n"
    "        catch (Exception e)\n"
    "        {\n"
    "            return -1; // { not code\n"
    "        }\n"
    "        finally\n"
    "        {\n"
    "            n++;\n"
    "        }\n"
    "    }\n"
    "\n"
    "    String s = \"x { y\";\n"
    "    int[] a = {\n"
    "        1, 2,\n"
    "        3\n"
    "    };\n"
    "}\n";

static const char java_whitesmiths[] =
    "package a;\n"
    "\n"
    "public class Ugly\n"
    "    {\n"
    "    public static int f(int n) throws Exception\n"
    "        {\n"
    "        try\n"
    "            {\n"
    "            if (n < 0) { return 1; }\n"
    "            if (n == 0)\n"
    "                {\n"
    "                return 2;\n"
    "                }\n"
    "            else if (n == 1)\n"
    "                {\n"
    "                return 3;\n"
    "                }\n"
    "            else\n"
    "                {\n"
    "                return n;\n"
    "                }\n"
    "            }\n"
    "        catch (Exception e)\n"
    "            {\n"
    "            return -1; // { not code\n"
    "            }\n"
    "        finally\n"
    "            {\n"
    "            n++;\n"
    "            }\n"
    "        }\n"
    "\n"
    "    String s = \"x { y\";\n"
    "    int[] a = {\n"
    "        1, 2,\n"
    "        3\n"
    "        };\n"
    "    }\n";

static const char py_ugly[] =
    "import os\n"
    "\n"
    "def f(n):\n"
    "  if n < 0:\n"
    "          return 1\n"
    "  else:\n"
    "      return n\n";

static const char py_good[] =
    "import os\n"
    "\n"
    "def f(n):\n"
    "    if n < 0:\n"
    "        return 1\n"
    "    else:\n"
    "        return n\n";


/* Two helpers which need variables: the kind of the mark, and the text from
 * the cursor to the end of its line. */
static const char probe_module[] =
    "module probe {\n"
    "    int marked(void)\n"
    "    {\n"
    "        int a;\n"
    "        int b;\n"
    "        int c;\n"
    "        int d;\n"
    "        return inq_marked(a, b, c, d);\n"
    "    }\n"
    "    string here(void)\n"
    "    {\n"
    "        return read(100);\n"
    "    }\n"
    "}\n";


static void
start(struct editor *editor, const char *language, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char command[96];
    struct macro_error error;

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(macro_load_string(editor->engine, "probe.cb", probe_module,
                            sizeof probe_module - 1, &error) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    snprintf(command, sizeof command, "set_language %s", language);
    CHECK(editor_command(editor, command) == 0);
}


static void
set_style(struct editor *editor, const char *language, const char *style)
{
    char command[96];

    snprintf(command, sizeof command, "language_param %s brace-style \"%s\"",
             language, style);
    CHECK(editor_command(editor, command) == 0);
}


static char *
contents(const struct editor *editor)
{
    size_t length = 0;
    char *text = buffer_to_bytes(editor->buffer, &length);
    char *copy = realloc(text, length + 1);

    if (copy == NULL) {
        return text;
    }
    copy[length] = '\0';

    return copy;
}


static int
text_is(const struct editor *editor, const char *expected, const char *where)
{
    char *got = contents(editor);
    int same = got != NULL && strcmp(got, expected) == 0;

    if (same == 0) {
        printf("FAILED %s\n  got:\n%s  expected:\n%s", where,
               got != NULL ? got : "(null)\n", expected);
        failures++;
    }
    free(got);

    return same;
}


/* Run a command and return its value as text (the caller frees it). */
static char *
run(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    char text[600];

    memset(&result, 0, sizeof result);
    if (macro_execute(editor->engine, command, &result, &error) != 0) {
        macro_error_format(&error, text, sizeof text);
    } else if (result.type == MACRO_INT) {
        snprintf(text, sizeof text, "%ld", conv_long(result.i));
    } else if (result.type == MACRO_STRING) {
        snprintf(text, sizeof text, "%s", result.s);
    } else {
        snprintf(text, sizeof text, "void");
    }
    macro_value_clear(&result);

    return strdup(text);
}


static int
run_is(struct editor *editor, const char *command, const char *expected)
{
    char *got = run(editor, command);
    int same = strcmp(got, expected) == 0;

    if (same == 0) {
        printf("FAILED %s: got \"%s\", wanted \"%s\"\n", command, got,
               expected);
        failures++;
    }
    free(got);

    return same;
}


/* Reformat the text in a style; the text must come out as wanted, and a
 * second run must change nothing (it reports 0 lines changed). */
static void
check_style(const char *language, const char *style, const char *text,
            const char *wanted, const char *where)
{
    struct editor editor;
    char name[160];

    start(&editor, language, text);
    set_style(&editor, language, style);
    snprintf(name, sizeof name, "%s: %s %s", language, style, where);
    CHECK(editor_command(&editor, "reformat::buffer") == 0);
    text_is(&editor, wanted, name);
    snprintf(name, sizeof name, "%s: %s %s, second run", language, style,
             where);
    run_is(&editor, "reformat::buffer", "0");
    text_is(&editor, wanted, name);
    editor_free(&editor);
}


/* The ugly file in every style, and every style into every other. */
static void
check_language(const char *language, const char *ugly,
               const char *const wanted[STYLES])
{
    size_t from;
    size_t to;

    for (to = 0; to < STYLES; to++) {
        check_style(language, styles[to], ugly, wanted[to], "from ugly");
        for (from = 0; from < STYLES; from++) {
            check_style(language, styles[to], wanted[from], wanted[to],
                        styles[from]);
        }
    }
}


static void
test_c(void)
{
    const char *const wanted[STYLES] = { c_knr, c_allman, c_whitesmiths };

    check_language("c", c_ugly, wanted);
}


static void
test_java(void)
{
    const char *const wanted[STYLES] = { java_knr, java_allman,
                                         java_whitesmiths };

    check_language("java", java_ugly, wanted);
}


/* Python has no braces: the indent only, whatever the style says. */
static void
test_python(void)
{
    size_t i;

    for (i = 0; i < STYLES; i++) {
        check_style("python", styles[i], py_ugly, py_good, "indent only");
    }
}


/* The style "default" moves no brace, and a buffer without a language is
 * not changed at all. */
static void
test_default_and_none(void)
{
    struct editor editor;
    const char *text = "int f(void)\n    {\nint a;\n  }\n";

    start(&editor, "c", text);
    set_style(&editor, "c", "default");
    CHECK(editor_command(&editor, "reformat::buffer") == 0);
    text_is(&editor, "int f(void)\n{\n   int a;\n}\n", "default style");
    editor_free(&editor);

    start(&editor, "text", text);
    run_is(&editor, "reformat::buffer", "0");
    text_is(&editor, text, "no language");
    editor_free(&editor);
}


/* The block, the cursor line, the cursor, the mark and undo. */
static void
test_block_and_cursor(void)
{
    struct editor editor;
    const char *text =
        "int f(int a)\n"
        "{\n"
        "      if (a) {\n"
        "   a++;\n"
        "  }\n"
        "   if (a)\n"
        "   {\n"
        "a--;\n"
        "   }\n"
        "}\n";

    /* The cursor line only. */
    start(&editor, "c", text);
    set_style(&editor, "c", "allman");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "reformat::block_key") == 0);
    text_is(&editor,
            "int f(int a)\n{\n   if (a)\n   {\n   a++;\n  }\n"
            "   if (a)\n   {\na--;\n   }\n}\n", "cursor line");
    editor_free(&editor);

    /* The cursor inside the text of a line which moves stays on its text,
     * in a style which adds lines above it and in one which joins them. */
    start(&editor, "c", text);
    set_style(&editor, "c", "allman");
    CHECK(editor_command(&editor, "move_abs 8 3") == 0);
    CHECK(editor_command(&editor, "reformat::buffer") == 0);
    run_is(&editor, "probe::here", "-;\n");
    set_style(&editor, "c", "knr");
    CHECK(editor_command(&editor, "reformat::buffer") == 0);
    run_is(&editor, "probe::here", "-;\n");
    editor_free(&editor);

    /* A marked block: lines 3 to 5 only, and the mark stays. */
    start(&editor, "c", text);
    set_style(&editor, "c", "allman");
    CHECK(editor_command(&editor, "move_abs 3 1") == 0);
    CHECK(editor_command(&editor, "mark 3") == 0);
    CHECK(editor_command(&editor, "move_abs 5 1") == 0);
    CHECK(editor_command(&editor, "reformat::key") == 0);
    text_is(&editor,
            "int f(int a)\n{\n   if (a)\n   {\n      a++;\n   }\n"
            "   if (a)\n   {\na--;\n   }\n}\n", "marked block");
    run_is(&editor, "probe::marked", "3");
    editor_free(&editor);

    /* The whole buffer with no mark; the cursor stays on its text, and the
     * whole run is one step of undo. */
    start(&editor, "c", text);
    set_style(&editor, "c", "allman");
    CHECK(editor_command(&editor, "move_abs 8 1") == 0);
    CHECK(editor_command(&editor, "reformat::key") == 0);
    run_is(&editor, "probe::marked", "0");
    run_is(&editor, "probe::here", "a--;\n");
    text_is(&editor,
            "int f(int a)\n{\n   if (a)\n   {\n      a++;\n   }\n"
            "   if (a)\n   {\n      a--;\n   }\n}\n", "whole buffer");
    CHECK(editor_command(&editor, "undo 1") == 0);
    text_is(&editor, text, "one step of undo");
    editor_free(&editor);
}


/* A brace which cannot be placed is left and counted, and the open buffers
 * of a language are reformatted and counted. */
static void
test_counts(void)
{
    struct editor editor;
    const char *text =
        "void f(void) {\n"
        "   g(1, {\n"
        "      2\n"
        "   });\n"
        "}\n";

    start(&editor, "c", text);
    set_style(&editor, "c", "allman");
    run_is(&editor, "reformat::open_buffers c", "1");
    run_is(&editor, "reformat::total_changed", "1");
    run_is(&editor, "reformat::total_left", "1");
    text_is(&editor,
            "void f(void)\n{\n   g(1, {\n      2\n   });\n}\n",
            "left as it is");
    editor_free(&editor);

    /* The others do not count: another language, and a read only buffer. */
    start(&editor, "c", text);
    set_style(&editor, "c", "allman");
    run_is(&editor, "reformat::open_buffers java", "0");
    text_is(&editor, text, "other language");
    CHECK(editor_command(&editor, "set_read_only 1") == 0);
    run_is(&editor, "reformat::open_buffers c", "0");
    text_is(&editor, text, "read only");
    editor_free(&editor);
}


int
main(void)
{
    test_c();
    test_java();
    test_python();
    test_default_and_none();
    test_block_and_cursor();
    test_counts();
    if (failures != 0) {
        printf("test_reformat: %d failures\n", failures);

        return 1;
    }
    printf("test_reformat: all checks passed\n");

    return 0;
}
