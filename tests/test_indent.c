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
 * Unit test of the indent engine, the templates, the slide and the comment
 * blocks of the language package, through the editor: the keys are typed
 * (Enter, Tab, Space and the closing keys) with the macros of lang_keys.cb,
 * and the text of the buffer is compared with the expected text.  There is a
 * table of cases for each language, a table for the block operations, tests
 * of tabs and UTF-8, a model test (programs of a tiny grammar keep their
 * meaning through unindent and indent) and a big file.  No display is
 * needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "lang.h"
#include "conv.h"
#include "test_tmp.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif


/* An editor with the start-up file and the keys of the language package. */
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
    CHECK(macro_load_file(editor->engine, "lang_keys.cb", &error) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    view_end_of_buffer(&editor->view);
    snprintf(command, sizeof command, "set_language %s", language);
    CHECK(editor_command(editor, command) == 0);
}


/* Type a string key by key: a newline is Enter, a tab is Tab. */
static void
type(struct editor *editor, const char *text)
{
    size_t length = strlen(text);
    size_t at = 0;

    while (at < length) {
        char one[8];
        size_t size = buffer_char_length(text, length, at);

        memcpy(one, text + at, size);
        one[size] = '\0';
        at += size;
        if (one[0] == '\n') {
            editor_key(editor, "Enter", "\n", 0);
        } else if (one[0] == '\t') {
            editor_key(editor, "Tab", "\t", 0);
        } else if (one[0] == ' ') {
            editor_key(editor, "space", " ", 0);
        } else {
            editor_key(editor, one, one, 0);
        }
    }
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
        printf("FAILED %s\n  got:      \"%s\"\n  expected: \"%s\"\n", where,
               got != NULL ? got : "(null)", expected);
        failures++;
    }
    free(got);

    return same;
}


/* The layout of the model programs puts every closing brace level with its
 * statement, so the C of those tests takes the numbers which do that. */
static void
classic_braces(struct editor *editor, const char *language)
{
    if (strcmp(language, "c") == 0) {
        CHECK(editor_command(editor, "language_param c indent-open-brace "
                             "\"false\"") == 0);
        CHECK(editor_command(editor, "language_param c indent-close-brace "
                             "\"false\"") == 0);
    }
}


struct key_case {
    const char *language;
    const char *before;     /* The text of the buffer; the cursor at its end. */
    const char *keys;       /* What is typed. */
    const char *after;      /* The text of the buffer then. */
};


/* A case which fails is named by its number in the table. */
static void
run_key_cases(const char *name, const struct key_case *cases, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        struct editor editor;
        char where[96];

        start(&editor, cases[i].language, cases[i].before);
        type(&editor, cases[i].keys);
        snprintf(where, sizeof where, "%s case %lu (%s)", name,
                 i, cases[i].language);
        text_is(&editor, cases[i].after, where);
        editor_free(&editor);
    }
}


/* ---- The tables of cases ---- */

static const struct key_case c_cases[] = {
    { "c", "", "int main(void)\n{\nfoo();\nreturn 0;\n}",
      "int main(void)\n{\n   foo();\n   return 0;\n}" },
    { "c", "", "if (x) {\ny();\n}", "if (x) {\n   y();\n}" },
    { "c", "", "while (a) {\nif (b) {\nc();\n}\nd();\n}",
      "while (a) {\n   if (b) {\n      c();\n      }\n   d();\n}" },
    { "c", "", "if (x)\ny();\nz();", "if (x)\n   y();\nz();" },
    { "c", "", "if (a)\nb();\nelse\nc();\nd();",
      "if (a)\n   b();\nelse\n   c();\nd();" },
    { "c", "", "foo(a,\nb);\nbar();", "foo(a,\n    b);\nbar();" },
    { "c", "", "switch (x) {\ncase 1:\nfoo();\nbreak;\ncase 2:\nbar();\n}",
      "switch (x) {\n   case 1:\n      foo();\n      break;\n   case 2:\n"
      "      bar();\n}" },
    { "c", "", "int f() {\nchar *s = \"{\";\nreturn 1;\n}",
      "int f() {\n   char *s = \"{\";\n   return 1;\n}" },
    { "c", "", "int f() {\n// {\nx();\n}", "int f() {\n   // {\n   x();\n}" },
    { "c", "", "int f() {\n/* } */\nx();\n}",
      "int f() {\n   /* } */\n   x();\n}" },
    { "c", "", "int f() {\nchar c = '}';\nx();\n}",
      "int f() {\n   char c = '}';\n   x();\n}" },
    { "c", "", "#define A {\nint x;", "#define A {\nint x;" },
    { "c", "", "int f() {\n#if X\nx();\n#endif\ny();\n}",
      "int f() {\n#if X\n   x();\n#endif\n   y();\n}" },
    { "c", "", "static int\nfoo(void)\n{\nreturn 1;\n}",
      "static int\nfoo(void)\n{\n   return 1;\n}" },
    { "c", "", "if (a)\n{\nb();\n}", "if (a)\n{\n   b();\n}" },
    { "c", "", "do {\nx();\n} while (y);\nz();",
      "do {\n   x();\n} while (y);\nz();" },
    { "c", "", "if (a) {\nb();\n} else {\nc();\n}",
      "if (a) {\n   b();\n} else {\n   c();\n}" },
    { "c", "", "if (a)\nif (b)\nc();\nd();",
      "if (a)\n   if (b)\n      c();\nd();" },
    { "c", "", "void f() {\nx = a +\nb;\ny();\n}",
      "void f() {\n   x = a +\n      b;\n   y();\n}" },
    { "c", "", "else\nx();\n", "else\n   x();\n" },
    { "c", "", "if (a)\nif (b &&\nc)\nd();\nelse\ne();",
      "if (a)\n   if (b &&\n       c)\n      d();\n   else\n      e();" },
    { "c", "", "if (a)\nb();\nelse if (c)\nd();\nelse\ne();\nf();",
      "if (a)\n   b();\nelse if (c)\n   d();\nelse\n   e();\nf();" },
    { "c", "", "void f() {\nif (a)\nwhile (b) {\nc();\n}\nd();\n}",
      "void f() {\n   if (a)\n      while (b) {\n         c();\n         }\n"
      "   d();\n}" },
    { "c", "", "void f() {\nif (a)\nb();\nelse\nif (c) {\nd();\n}\ne();\n}",
      "void f() {\n   if (a)\n      b();\n   else\n      if (c) {\n"
      "         d();\n         }\n   e();\n}" },
    { "c", "", "f(a,\nb(c,\nd),\ne);", "f(a,\n  b(c,\n    d),\n  e);" },
    { "c", "", "f(\na,\nb(c,\nd),\ne);\ng();",
      "f(\n   a,\n   b(c,\n     d),\n   e);\ng();" },
    { "c", "", "if (a &&\nb)\nc();\nd();", "if (a &&\n    b)\n   c();\nd();" },
    { "c", "", "struct s {\nint a;\nint b;\n};\nint c;",
      "struct s {\n   int a;\n   int b;\n};\nint c;" },
    { "c", "", "int a[] = {\n1,\n2,\n};\nint c;",
      "int a[] = {\n   1,\n   2,\n};\nint c;" },
    { "c", "", "f(g(a,\nb),\nc);\nd();", "f(g(a,\n    b),\n  c);\nd();" },
    { "c", "int x;\n  ", "y();", "int x;\n  y();" },
    { "c", "", "for (;;) {\nbreak;\n}\nfoo();",
      "for (;;) {\n   break;\n}\nfoo();" },
    { "c", "", "{\n{\nx();\n}\n}", "{\n      {\n      x();\n      }\n}" },
    { "c", "", "int x; /* c */\ny;", "int x; /* c */\ny;" },
    { "c", "", "foo(\na,\nb\n)", "foo(\n   a,\n   b\n)" },
    { "c", "", "x = {\n1,\n{2, 3}\n};\ny();",
      "x = {\n   1,\n   {2, 3}\n};\ny();" },
    { "c", "", "void f() {\nint a[2] = {1, 2};\nx = a[0] +\na[1];\n}",
      "void f() {\n   int a[2] = {1, 2};\n   x = a[0] +\n      a[1];\n}" },
    { "c", "", "f(a, {\nx\n});", "f(a, {\n   x\n});" },
    { "c", "", "switch (a) {\ncase 1:\nx();\n}\nswitch (b) {\ncase 2:\ny();\n}",
      "switch (a) {\n   case 1:\n      x();\n}\nswitch (b) {\n   case 2:\n"
      "      y();\n}" },
    { "c", "", "if (c) {\nswitch (a) {\ncase 1:\nx();\n}\n}\nswitch (b) {\n"
      "case 2:",
      "if (c) {\n   switch (a) {\n      case 1:\n         x();\n      }\n}\n"
      "switch (b) {\n   case 2:" },
    { "c", "", "switch (x) {\ncase 1:\nfoo();\ncase 2:",
      "switch (x) {\n   case 1:\n      foo();\n   case 2:" }
};


static const struct key_case python_cases[] = {
    { "python", "", "def f(x):\nreturn x", "def f(x):\n    return x" },
    { "python", "", "if a:\nb()\nelse:\nc()", "if a:\n    b()\nelse:\n"
      "    c()" },
    { "python", "", "class A:\ndef f(self):\npass\ndef g(self):\nreturn 1",
      "class A:\n    def f(self):\n        pass\n    def g(self):\n"
      "        return 1" },
    { "python", "", "x = foo(1,\n2)\ny = 1", "x = foo(1,\n        2)\ny = 1" },
    { "python", "", "x = [\n1,\n2,\n]\ny = 1", "x = [\n    1,\n    2,\n]\n"
      "y = 1" },
    { "python", "", "try:\nx()\nexcept E:\ny()\nfinally:\nz()",
      "try:\n    x()\nexcept E:\n    y()\nfinally:\n    z()" },
    { "python", "", "for i in a:\nif i:\nbreak\nfoo()",
      "for i in a:\n    if i:\n        break\n    foo()" },
    { "python", "", "s = \"\"\"\nabc\n  def\n\"\"\"\nx = 1",
      "s = \"\"\"\nabc\n  def\n\"\"\"\nx = 1" },
    { "python", "", "def f():\n# c\nx = 1", "def f():\n    # c\n    x = 1" },
    { "python", "", "if a:\nx = '#'\ny = 1", "if a:\n    x = '#'\n    y = 1" }
};


static const struct key_case shell_cases[] = {
    { "shell", "", "if true; then\necho x\nfi\n", "if true; then\n"
      "    echo x\nfi\n" },
    { "shell", "", "for i in a b; do\necho $i\ndone\n",
      "for i in a b; do\n    echo $i\ndone\n" },
    { "shell", "", "f() {\necho 1\n}", "f() {\n    echo 1\n}" },
    { "shell", "", "if a; then\nb\nelse\nc\nfi\n",
      "if a; then\n    b\nelse\n    c\nfi\n" },
    { "shell", "", "if a; then\nb\nelif c; then\nd\nfi\n",
      "if a; then\n    b\nelif c; then\n    d\nfi\n" },
    { "shell", "", "case $x in\na) echo a ;;\nb) echo b ;;\nesac\n",
      "case $x in\n    a) echo a ;;\n    b) echo b ;;\nesac\n" },
    { "shell", "", "while read l\ndo\necho $l\ndone\n",
      "while read l\ndo\n    echo $l\ndone\n" },
    { "shell", "", "x=\"{\"\necho a", "x=\"{\"\necho a" },
    { "shell", "", "if a; then\nif b; then\nc\nfi\nfi\n",
      "if a; then\n    if b; then\n        c\n    fi\nfi\n" }
};


static const struct key_case other_cases[] = {
    { "rust", "", "fn main() {\nlet x = 1;\nif x > 0 {\nfoo();\n}\n}",
      "fn main() {\n    let x = 1;\n    if x > 0 {\n        foo();\n    }\n}" },
    { "rust", "", "let c = '{';\nlet s: &'a str;\nfoo();",
      "let c = '{';\nlet s: &'a str;\nfoo();" },
    { "rust", "", "/* a /* } */ } */\nfoo();", "/* a /* } */ } */\nfoo();" },
    { "go", "", "func f() {\nswitch x {\ncase 1:\ny()\ncase 2:\nz()\n}\n}",
      "func f() {\n\tswitch x {\n\tcase 1:\n\t\ty()\n\tcase 2:\n"
      "\t\tz()\n\t}\n}" },
    { "go", "", "x := `{\n}`\ny()", "x := `{\n}`\ny()" },
    { "java", "", "class A {\nvoid f() {\nif (x) {\ny();\n}\n}\n}",
      "class A {\n    void f() {\n        if (x) {\n            y();\n"
      "        }\n    }\n}" },
    { "javascript", "", "function f(a) {\nreturn `${a}\n{`;\n}",
      "function f(a) {\n    return `${a}\n{`;\n}" },
    { "javascript", "", "if (a) {\nb();\n} else {\nc();\n}",
      "if (a) {\n    b();\n} else {\n    c();\n}" },
    { "json", "", "{\n\"a\": [\n1,\n2\n],\n\"b\": {\n\"c\": \"}\"\n}\n}",
      "{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": {\n    \"c\": \"}\"\n"
      "  }\n}" },
    { "xml", "", "<a>\n<b>\n<c/>\ntext\n</b>\n</a>\n",
      "<a>\n  <b>\n    <c/>\n    text\n  </b>\n</a>\n" },
    { "xml", "", "<a x=\"<\">\n<!-- <b> -->\n<d/>\n</a>\n",
      "<a x=\"<\">\n  <!-- <b> -->\n  <d/>\n</a>\n" },
    { "html", "", "<ul>\n<li>a\n<br>\nb</li>\n</ul>\n",
      "<ul>\n  <li>a\n    <br>\n    b</li>\n</ul>\n" },
    { "zig", "", "fn f() void {\nswitch (x) {\n.a => {},\nelse => {},\n}\n}",
      "fn f() void {\n    switch (x) {\n        .a => {},\n"
      "        else => {},\n    }\n}" },
    { "zig", "", "const s =\n\\\\ {\n;\nf();",
      "const s =\n    \\\\ {\n    ;\nf();" },
    { "csharp", "", "class A\n{\nvoid F()\n{\nif (x)\ny();\nz();\n}\n}",
      "class A\n{\n    void F()\n    {\n        if (x)\n            y();\n"
      "        z();\n    }\n}" },
    { "csharp", "", "s = @\"{\n}\";\ny();", "s = @\"{\n}\";\ny();" },
    { "swift", "", "switch x {\ncase .a:\nb()\ndefault:\nc()\n}\nd()",
      "switch x {\ncase .a:\n    b()\ndefault:\n    c()\n}\nd()" },
    { "swift", "", "enum E {\ncase a\ncase b\nfunc f() {}\n}",
      "enum E {\n    case a\n    case b\n    func f() {}\n}" },
    { "dart", "", "void f() {\nif (x) {\ny();\n} else {\nz();\n}\n}",
      "void f() {\n  if (x) {\n    y();\n  } else {\n    z();\n  }\n}" },
    { "d", "", "void f()\n{\nif (x)\n{\ny();\n}\nelse\n{\nz();\n}\n}",
      "void f()\n{\n    if (x)\n    {\n        y();\n    }\n    else\n"
      "    {\n        z();\n    }\n}" },
    { "d", "", "void f() {\nswitch (x) {\ncase 1:\ny();\nbreak;\ndefault:\n"
      "z();\n}\n}",
      "void f() {\n    switch (x) {\n        case 1:\n            y();\n"
      "            break;\n        default:\n            z();\n    }\n}" },
    { "d", "", "/+ { /+ { +/ +/ int f() {\nx(\"}\", `}`, '}');\n}",
      "/+ { /+ { +/ +/ int f() {\n    x(\"}\", `}`, '}');\n}" },
    { "d", "", "string s = q\"EOS\n{\nEOS\";\nint f() {\nx();\n}",
      "string s = q\"EOS\n{\nEOS\";\nint f() {\n    x();\n}" },
    { "d", "", "auto s = q\"(a {\n}\" ~ q{ ( };\nint x;",
      "auto s = q\"(a {\n}\" ~ q{ ( };\nint x;" },
    { "d", "", "void f() {\n@safe int x;\n@property int y;\n}",
      "void f() {\n    @safe int x;\n    @property int y;\n}" },
    { "d", "", "void f() {\nx = foo(a,\nb);\ny = [\n1,\n2\n];\n}",
      "void f() {\n    x = foo(a,\n            b);\n    y = [\n        1,\n"
      "        2\n    ];\n}" },
    { "d", "", "#!/usr/bin/rdmd\nvoid f() {\nx();\n}",
      "#!/usr/bin/rdmd\nvoid f() {\n    x();\n}" },
    { "d", "", "static if (x)\n{\ny();\n}\nelse\n{\nz();\n}",
      "static if (x)\n{\n    y();\n}\nelse\n{\n    z();\n}" },
    { "prolog", "", "foo(X) :-\nbar(X),\nbaz.\nqux(1).",
      "foo(X) :-\n    bar(X),\n    baz.\nqux(1)." },
    { "prolog", "", "foo(X) :-\n(   X > 0\n->  a\n;   b\n),\nc.",
      "foo(X) :-\n    (   X > 0\n    ->  a\n    ;   b\n    ),\n    c." },
    { "prolog", "", "f :-\n(   a\n->  (   b\n->  c\n;   d\n)\n;   e\n).",
      "f :-\n    (   a\n    ->  (   b\n        ->  c\n        ;   d\n"
      "    )\n    ;   e\n    )." },
    { "prolog", "", "f :-\nfindall(X,\nmember(X, L),\nR),\ng([\n1,\n2\n]).",
      "f :-\n    findall(X,\n            member(X, L),\n            R),\n"
      "    g([\n        1,\n        2\n    ])." },
    { "prolog", "", "s --> [a],\n{ x },\nb.\nt --> [].",
      "s --> [a],\n    { x },\n    b.\nt --> []." },
    { "prolog", "", "% a\nf :-\n% b\ng.\n% c\nh.",
      "% a\nf :-\n    % b\n    g.\n% c\nh." },
    { "prolog", "", "f(X) :- g(\")\", '.', 0'.).\nh(1).",
      "f(X) :- g(\")\", '.', 0'.).\nh(1)." },
    { "prolog", "", "f :-\n/* a.\nb */\ng.\n:- dynamic a/1.\nh :-\ni.",
      "f :-\n    /* a.\n    b */\n    g.\n:- dynamic a/1.\nh :-\n    i." },
    { "lisp", "", "(defun f (x)\n(let ((y 1))\n(foo y\nx)\n(bar)))\n(g)",
      "(defun f (x)\n  (let ((y 1))\n    (foo y\n      x)\n    (bar)))\n(g)" },
    { "lisp", "", "(a\n(b\nc))\n(g)", "(a\n  (b\n    c))\n(g)" },
    { "lisp", "", "(x\n(a (b\nc))\nd)\n(g)",
      "(x\n  (a (b\n      c))\n  d)\n(g)" },
    { "lisp", "", "(defun f ()\n\"doc (\"\n(g #\\( #\\)\n; (\n#| ( |# x))\n(h)",
      "(defun f ()\n  \"doc (\"\n  (g #\\( #\\)\n    ; (\n"
      "    #| ( |# x))\n(h)" },
    { "lisp", "", "(cond ((a)\n(b))\n((c)\n(d)))\n(e)",
      "(cond ((a)\n    (b))\n  ((c)\n    (d)))\n(e)" },
    { "pl1", "", "P: PROCEDURE;\nX = 1;\nDONE:\nRETURN;\nEND P;\nZ;",
      "P: PROCEDURE;\n    X = 1;\n    DONE:\n    RETURN;\nEND P;\nZ;" },
    { "pl1", "", "P: PROCEDURE;\nQ: PROCEDURE;\nX = 1;\nEND Q;\nEND P;\nZ;",
      "P: PROCEDURE;\n    Q: PROCEDURE;\n        X = 1;\n    END Q;\n"
      "END P;\nZ;" },
    { "pl1", "", "P: PROCEDURE;\nIF A THEN\nX = 1;\nELSE\nY = 2;\nZ = 3;\n"
      "END P;\nZ;",
      "P: PROCEDURE;\n    IF A THEN\n        X = 1;\n    ELSE\n"
      "        Y = 2;\n    Z = 3;\nEND P;\nZ;" },
    { "pl1", "", "P: PROCEDURE;\nSELECT (A);\nWHEN (1) DO;\nX = 1;\nEND;\n"
      "OTHERWISE\nY = 2;\nEND;\nEND P;\nZ;",
      "P: PROCEDURE;\n    SELECT (A);\n        WHEN (1) DO;\n"
      "            X = 1;\n        END;\n        OTHERWISE\n"
      "            Y = 2;\n    END;\nEND P;\nZ;" },
    { "pl1", "", "P: PROCEDURE;\nX = F(A,\nB);\nDCL 1 S,\n2 A,\n2 B;\n"
      "END P;\nZ;",
      "P: PROCEDURE;\n    X = F(A,\n          B);\n    DCL 1 S,\n"
      "        2 A,\n        2 B;\nEND P;\nZ;" },
    { "pl1", "", "/* DO; */ X = 'END;';\nY = 1;\nDO I = 1 TO 2;\nZ = 1;\n"
      "END;\nW;",
      "/* DO; */ X = 'END;';\nY = 1;\nDO I = 1 TO 2;\n    Z = 1;\nEND;\nW;" },
    { "pl1", "", "%IF A %THEN\n%DCL B;\nX = 1;\nON ERROR BEGIN;\nY = 2;\nEND;\n"
      "Z;",
      "%IF A %THEN\n%DCL B;\nX = 1;\nON ERROR BEGIN;\n    Y = 2;\nEND;\nZ;" },
    { "systemc", "", "SC_MODULE(M)\n{\nSC_CTOR(M)\n{\nSC_METHOD(f);\n"
      "sensitive << clk;\n}\n};",
      "SC_MODULE(M)\n{\n    SC_CTOR(M)\n    {\n        SC_METHOD(f);\n"
      "        sensitive << clk;\n    }\n};" },
    { "systemc", "", "void f() {\nswitch (x) {\ncase 1:\ny();\nbreak;\n"
      "default:\nz();\n}\n}",
      "void f() {\n    switch (x) {\n        case 1:\n            y();\n"
      "            break;\n        default:\n            z();\n    }\n}" },
    { "systemc", "", "auto s = R\"(a {\n)\";\nint f() {\nx(\"}\", '}');\n}",
      "auto s = R\"(a {\n)\";\nint f() {\n    x(\"}\", '}');\n}" },
    { "algol68", "", "BEGIN\nx;\nIF a\nTHEN\ny\nELIF b\nTHEN\nz\nELSE\nw\nFI;\n"
      "FOR i TO 3 DO\nu;\nOD\nEND;\nv",
      "BEGIN\n    x;\n    IF a\n    THEN\n        y\n    ELIF b\n    THEN\n"
      "        z\n    ELSE\n        w\n    FI;\n    FOR i TO 3 DO\n"
      "        u;\n    OD\nEND;\nv" },
    { "algol68", "", "CASE a\nIN b,\nc\nOUT d\nESAC;\nz",
      "CASE a\nIN b,\n    c\nOUT d\nESAC;\nz" },
    { "algol68", "", "PROC f = (INT a) INT:\nBEGIN\nx;\nFOR i TO a\nDO\ny\nOD\n"
      "END;\nz",
      "PROC f = (INT a) INT:\nBEGIN\n    x;\n    FOR i TO a\n    DO\n"
      "        y\n    OD\nEND;\nz" },
    { "algol68", "", "x := (a | b | c);\ny := foo(a,\nb);\nw",
      "x := (a | b | c);\ny := foo(a,\n         b);\nw" },
    { "algol68", "", "# { ( # BEGIN\nx;\nco ) co\ny\nEND;\nz",
      "# { ( # BEGIN\n    x;\n    co ) co\n    y\nEND;\nz" },
    { "algol68", "", "begin\nif a then\nb\nelse\nc\nfi\nend\nz",
      "begin\n    if a then\n        b\n    else\n        c\n    fi\nend\nz" },
    { "algol68", "", "BEGIN\ns := \"BEGIN\";\nCO BEGIN CO\nx\nEND;\ny",
      "BEGIN\n    s := \"BEGIN\";\n    CO BEGIN CO\n    x\nEND;\ny" },
    { "algol68", "", "PROC f = VOID:\nx;\ny", "PROC f = VOID:\nx;\ny" },
    { "algol68", "", "x := (a |\nb |\nc);\ny", "x := (a |\n      b |\n      c);\ny" },
    { "algol68", "", "#!/usr/bin/env a68g\nBEGIN\nx\nEND;\ny",
      "#!/usr/bin/env a68g\nBEGIN\n    x\nEND;\ny" },
    { "forth", "", ": f\ndup if\ndrop\nelse\nswap\nthen ;\n: g\n1 ;",
      ": f\n    dup if\n        drop\n    else\n        swap\n    then ;\n"
      ": g\n    1 ;" },
    { "forth", "", ": f\nbegin\ndup\nwhile\n1-",
      ": f\n    begin\n        dup\n    while\n        1-" },
    { "forth", "", ": f\n0 do\ni .\nloop ;\n: g\nbegin\n1 until ;",
      ": f\n    0 do\n        i .\n    loop ;\n: g\n    begin\n"
      "        1 until ;" },
    { "forth", "", ": f\ncase\n1 of 2 endof\n3 of 4 endof",
      ": f\n    case\n        1 of 2 endof\n        3 of 4 endof" },
    { "forth", "", ": f ( a -- b\nc ) \\ if\ndup ;\n: g s\" if\" type ;\n"
      "x",
      ": f ( a -- b\nc ) \\ if\n    dup ;\n: g s\" if\" type ;\nx" },
    { "forth", "", ": f\n1 if 2 then ;\n: g\n1 ;",
      ": f\n    1 if 2 then ;\n: g\n    1 ;" },
    { "forth", "", ": f\nbegin\ndup\nwhile\n1-\nrepeat ;\nx",
      ": f\n    begin\n        dup\n    while\n        1-\n    repeat ;\n"
      "x" },
    { "forth", "", ": f\nBEGIN\ndup\nWHILE\n1-\nREPEAT ;\n: g\n1 ;",
      ": f\n    BEGIN\n        dup\n    WHILE\n        1-\n    REPEAT ;\n"
      ": g\n    1 ;" },
    { "forth", "", ": f\ncase\n1 of 2 endof\n3\nendcase ;\n: g\n1 ;",
      ": f\n    case\n        1 of 2 endof\n        3\n    endcase ;\n"
      ": g\n    1 ;" },
    { "forth", "", ": f\n10 begin\ndup\nwhile\n1-\nrepeat ;\n: g\n1 ;",
      ": f\n    10 begin\n        dup\n    while\n        1-\n"
      "    repeat ;\n: g\n    1 ;" },
    { "text", "", "  one\ntwo\n\n three", "  one\n  two\n\n   three" },
    { "text", "\tone", "\ntwo", "\tone\n\ttwo" },
    { "zig", "", "fn g() void {\nconst s =\n\\\\a\n\\\\b\n\\\\c\n;\n}",
      "fn g() void {\n    const s =\n        \\\\a\n        \\\\b\n"
      "        \\\\c\n        ;\n}" },
    { "java", "", "void f() {\nint x = a +\nb;\ny();\nz = foo\n.bar()\n.baz();\nw();\n}",
      "void f() {\n    int x = a +\n        b;\n    y();\n    z = foo\n"
      "        .bar()\n        .baz();\n    w();\n}" },
    { "javascript", "", "function f() {\nlet x = a +\nb;\ny();\nz = foo\n.bar()\n"
      ".baz();\nw();\n}",
      "function f() {\n    let x = a +\n        b;\n    y();\n    z = foo\n"
      "        .bar()\n        .baz();\n    w();\n}" },
    { "rust", "", "fn f() {\nlet y = a +\nb;\ng();\nlet z = foo\n.bar()\n"
      ".baz();\nw();\n}",
      "fn f() {\n    let y = a +\n        b;\n    g();\n    let z = foo\n"
      "        .bar()\n        .baz();\n    w();\n}" },
    { "go", "", "func f() {\nx := a +\nb\ny()\n}",
      "func f() {\n\tx := a +\n\t\tb\n\ty()\n}" },
    { "java", "", "void f() {\nif (a &&\nb) {\nc();\n}\n}",
      "void f() {\n    if (a &&\n        b) {\n        c();\n    }\n}" }
};


/* The parts of a routine line up with those of the routine above. */
#define EIFFEL_ABOVE "\tf\n\t\trequire\n\t\tlocal\n\t\tdo\n\t\tend\n\n"

/* The scripting languages. */
static const struct key_case script_cases[] = {
    { "php", "", "<?php\nif ($x) {\ny();\n} else {\nz();\n}",
      "<?php\nif ($x) {\n    y();\n} else {\n    z();\n}" },
    { "php", "", "<?php\nif ($a):\nb();\nelse:\nc();\nendif;\n",
      "<?php\nif ($a):\n    b();\nelse:\n    c();\nendif;\n" },
    { "php", "", "<?php\nfunction f() {\n$s = <<<A\n{ x\nA;\ny();\n}",
      "<?php\nfunction f() {\n    $s = <<<A\n{ x\nA;\n    y();\n}" },
    { "php", "", "<?php\ni\tx", "<?php\nif (x) {\n    \n}" },
    { "perl", "", "sub f {\nmy %h = (\na => '{',\n);\n$x =~ s/\\{//;\n}",
      "sub f {\n    my %h = (\n        a => '{',\n    );\n"
      "    $x =~ s/\\{//;\n}" },
    { "perl", "", "if ($a) {\nb();\n} else {\nc(); # }\n}\nd();",
      "if ($a) {\n    b();\n} else {\n    c(); # }\n}\nd();" },
    { "perl", "", "sub f {\nprint <<EOF;\n{ x\nEOF\ng();\n}",
      "sub f {\n    print <<EOF;\n{ x\nEOF\n    g();\n}" },
    { "perl", "", "sub f {\n}\n=pod\n  code {\n=cut\nmy $x;",
      "sub f {\n}\n=pod\n  code {\n=cut\nmy $x;" },
    { "perl", "", "i\tx", "if (x) {\n    \n}" },
    { "powershell", "",
      "function Get-A {\nparam(\n$x\n)\nif ($x) {\n\"}\"\n} else {\n"
      "`{ # {\n}\n}",
      "function Get-A {\n    param(\n        $x\n    )\n    if ($x) {\n"
      "        \"}\"\n    } else {\n        `{ # {\n    }\n}" },
    { "powershell", "", "if ($a) {\n$s = @\"\n{ x\n\"@\nb\n}",
      "if ($a) {\n    $s = @\"\n{ x\n\"@\n    b\n}" },
    { "powershell", "", "i\tx", "if (x) {\n    \n}" },
    { "php", "",
      "<div>\n"
      "<p>if you like, for a while:</p>\n"
      "<?php if ($a): ?>\n"
      "<ul>\n"
      "<?php foreach ($b as $c): ?>\n"
      "<li><?= $c ?></li>\n"
      "<?php endforeach; ?>\n"
      "</ul>\n"
      "<?php else: ?>\n"
      "<br>\n"
      "<?php endif; ?>\n"
      "</div>\n",
      "<div>\n"
      "    <p>if you like, for a while:</p>\n"
      "    <?php if ($a): ?>\n"
      "        <ul>\n"
      "            <?php foreach ($b as $c): ?>\n"
      "                <li><?= $c ?></li>\n"
      "            <?php endforeach; ?>\n"
      "        </ul>\n"
      "    <?php else: ?>\n"
      "        <br>\n"
      "    <?php endif; ?>\n"
      "</div>\n" },
    { "php", "",
      "<div>\n"
      "<?php if ($a) { ?>\n"
      "<p>\n"
      "x\n"
      "</p>\n"
      "<?php } ?>\n"
      "<?php\n"
      "$x = 1;\n"
      "?>\n"
      "</div>\n",
      "<div>\n"
      "    <?php if ($a) { ?>\n"
      "        <p>\n"
      "            x\n"
      "        </p>\n"
      "    <?php } ?>\n"
      "    <?php\n"
      "    $x = 1;\n"
      "    ?>\n"
      "</div>\n" },
    { "php", "",
      "<body>\n"
      "<!-- a\n"
      "b -->\n"
      "<script>\n"
      "function f() {\n"
      "g();\n"
      "}\n"
      "</script>\n"
      "</body>\n",
      "<body>\n"
      "    <!-- a\n"
      "    b -->\n"
      "    <script>\n"
      "        function f() {\n"
      "            g();\n"
      "        }\n"
      "    </script>\n"
      "</body>\n" },
    { "php", "",
      "<?\n"
      "if ($a) {\n"
      "b();\n"
      "}\n"
      "?>\n",
      "<?\n"
      "if ($a) {\n"
      "    b();\n"
      "}\n"
      "?>\n" },
    { "php", "",
      "<?php\n"
      "switch ($a):\n"
      "case 1:\n"
      "switch ($b):\n"
      "case 2:\n"
      "break;\n"
      "endswitch;\n"
      "break;\n"
      "default:\n"
      "c();\n"
      "endswitch;\n"
      "d();\n",
      "<?php\n"
      "switch ($a):\n"
      "    case 1:\n"
      "        switch ($b):\n"
      "            case 2:\n"
      "                break;\n"
      "        endswitch;\n"
      "        break;\n"
      "    default:\n"
      "        c();\n"
      "endswitch;\n"
      "d();\n" },
    { "php", "",
      "<?php\n"
      "if ($a):\n"
      "if ($b):\n"
      "c();\n"
      "endif;\n"
      "elseif ($d):\n"
      "e();\n"
      "else:\n"
      "f();\n"
      "endif;\n",
      "<?php\n"
      "if ($a):\n"
      "    if ($b):\n"
      "        c();\n"
      "    endif;\n"
      "elseif ($d):\n"
      "    e();\n"
      "else:\n"
      "    f();\n"
      "endif;\n" },
    { "php", "",
      "<?php\n"
      "$a->if($b);\n"
      "c();\n"
      "$a->default();\n"
      "d();\n"
      "function list()\n"
      "{\n"
      "$x = A::while;\n"
      "e();\n"
      "}\n",
      "<?php\n"
      "$a->if($b);\n"
      "c();\n"
      "$a->default();\n"
      "d();\n"
      "function list()\n"
      "{\n"
      "    $x = A::while;\n"
      "    e();\n"
      "}\n" },
    { "php", "",
      "<?php\n"
      "$a = $q\n"
      "->where('x', [\n"
      "1,\n"
      "])\n"
      "->map(function ($x) {\n"
      "return $x;\n"
      "})\n"
      "->get();\n"
      "$b = 'c' .\n"
      "'d';\n"
      "$e = $f\n"
      "? 1\n"
      ": 2;\n"
      "g();\n",
      "<?php\n"
      "$a = $q\n"
      "    ->where('x', [\n"
      "        1,\n"
      "    ])\n"
      "    ->map(function ($x) {\n"
      "        return $x;\n"
      "    })\n"
      "    ->get();\n"
      "$b = 'c' .\n"
      "    'd';\n"
      "$e = $f\n"
      "    ? 1\n"
      "    : 2;\n"
      "g();\n" },
    { "php", "",
      "<?php\n"
      "return [\n"
      "'a' => array(\n"
      "'b' => $c\n"
      "?: 'd',\n"
      "),\n"
      "'e' => $f\n"
      ". 'g',\n"
      "];\n",
      "<?php\n"
      "return [\n"
      "    'a' => array(\n"
      "        'b' => $c\n"
      "            ?: 'd',\n"
      "    ),\n"
      "    'e' => $f\n"
      "        . 'g',\n"
      "];\n" },
    { "php", "",
      "<?php\n"
      "if ($a &&\n"
      "$b) {\n"
      "c();\n"
      "}\n"
      "$d = match ($e) {\n"
      "1 => 'f',\n"
      "default => 'g',\n"
      "};\n"
      "h();\n",
      "<?php\n"
      "if ($a &&\n"
      "    $b) {\n"
      "    c();\n"
      "}\n"
      "$d = match ($e) {\n"
      "    1 => 'f',\n"
      "    default => 'g',\n"
      "};\n"
      "h();\n" },
    { "php", "",
      "<?php\n"
      "function f() {\n"
      "g(<<<A, <<<B\n"
      "{\n"
      "A\n"
      "(\n"
      "B\n"
      ");\n"
      "h();\n"
      "}\n",
      "<?php\n"
      "function f() {\n"
      "    g(<<<A, <<<B\n"
      "{\n"
      "A\n"
      "(\n"
      "B\n"
      "    );\n"
      "    h();\n"
      "}\n" },
    { "powershell", "",
      "$a = Get-X |\n"
      "Where-Object {\n"
      "$_\n"
      "} |\n"
      "Sort-Object\n"
      "b\n",
      "$a = Get-X |\n"
      "    Where-Object {\n"
      "        $_\n"
      "    } |\n"
      "    Sort-Object\n"
      "b\n" },
    { "powershell", "",
      "$a = $b +\n"
      "$c -\n"
      "1\n"
      "$d = $e -and\n"
      "$f\n"
      "$g =\n"
      "2\n"
      "h\n",
      "$a = $b +\n"
      "    $c -\n"
      "    1\n"
      "$d = $e -and\n"
      "    $f\n"
      "$g =\n"
      "    2\n"
      "h\n" },
    { "powershell", "",
      "Get-A -B c `\n"
      "-D `\n"
      "-E\n"
      "f\n",
      "Get-A -B c `\n"
      "    -D `\n"
      "    -E\n"
      "f\n" },
    { "powershell", "",
      "if ($a) {\n"
      "Get-B\n"
      "| Sort-Object\n"
      "Get-Item *\n"
      "c\n"
      "}\n",
      "if ($a) {\n"
      "    Get-B\n"
      "        | Sort-Object\n"
      "    Get-Item *\n"
      "    c\n"
      "}\n" },
    { "powershell", "",
      "$s = \"$(f \")\" '{')\"\n$t = x#y\nif ($s) {\nb\n}\n",
      "$s = \"$(f \")\" '{')\"\n$t = x#y\nif ($s) {\n    b\n}\n" },
    { "powershell", "", "function a {\n<#\ntext {\n#>\nb\n}\n",
      "function a {\n    <#\n    text {\n    #>\n    b\n}\n" },
    { "batch", "",
      "if exist a (\necho ^)\n) else (\nrem )\n)\nfor %%i in (*) do (\n"
      "echo %%i\n)\n:end\ndir",
      "if exist a (\n    echo ^)\n) else (\n    rem )\n)\n"
      "for %%i in (*) do (\n    echo %%i\n)\n:end\ndir" },
    { "batch", "",
      "iff 1 == 1 then\necho a\nelse\necho b\nendiff\ndo i = 1 to 3\n"
      "echo %i\nenddo\n",
      "iff 1 == 1 then\n    echo a\nelse\n    echo b\nendiff\n"
      "do i = 1 to 3\n    echo %i\nenddo\n" },
    { "perl", "",
      "print \"a\"\n"
      "if $x;\n"
      "my $y = $a\n"
      "+ $b\n"
      "unless $c;\n"
      "more();\n",
      "print \"a\"\n"
      "    if $x;\n"
      "my $y = $a\n"
      "    + $b\n"
      "    unless $c;\n"
      "more();\n" },
    { "perl", "",
      "sub f {\n"
      "OUTER:\n"
      "for my $x (@y) {\n"
      "next OUTER\n"
      "unless $x;\n"
      "}\n"
      "return $x ?\n"
      "1 :\n"
      "0;\n"
      "}\n",
      "sub f {\n"
      "    OUTER:\n"
      "    for my $x (@y) {\n"
      "        next OUTER\n"
      "            unless $x;\n"
      "    }\n"
      "    return $x ?\n"
      "        1 :\n"
      "        0;\n"
      "}\n" },
    { "perl", "",
      "use List::Util qw(\n"
      "first\n"
      "max\n"
      ");\n"
      "my @a = qw{\n"
      "x y\n"
      "};\n"
      "g();\n",
      "use List::Util qw(\n"
      "    first\n"
      "    max\n"
      ");\n"
      "my @a = qw{\n"
      "    x y\n"
      "};\n"
      "g();\n" },
    { "perl", "",
      "sub f {\n"
      "$s =~ s{\n"
      "  a \\{ \"\n"
      "}{}x;\n"
      "if ($s =~ m{\n"
      "            ( # \"\n"
      "        }x) {\n"
      "g();\n"
      "}\n"
      "}\n",
      "sub f {\n"
      "    $s =~ s{\n"
      "  a \\{ \"\n"
      "}{}x;\n"
      "    if ($s =~ m{\n"
      "            ( # \"\n"
      "        }x) {\n"
      "        g();\n"
      "    }\n"
      "}\n" },
    { "perl", "",
      "sub f {\n"
      "print <<A, <<'B';\n"
      "{ x\n"
      "A\n"
      "( y\n"
      "B\n"
      "g();\n"
      "}\n",
      "sub f {\n"
      "    print <<A, <<'B';\n"
      "{ x\n"
      "A\n"
      "( y\n"
      "B\n"
      "    g();\n"
      "}\n" },
    { "perl", "",
      "format STDOUT =\n"
      "@<<<< {\n"
      "$name\n"
      ".\n"
      "my $x;\n",
      "format STDOUT =\n"
      "@<<<< {\n"
      "$name\n"
      ".\n"
      "my $x;\n" },
    { "perl", "",
      "my @s =\n"
      "sort { $a <=> $b }\n"
      "grep { $_ }\n"
      "map { $_ * 2 }\n"
      "@x;\n"
      "g();\n",
      "my @s =\n"
      "    sort { $a <=> $b }\n"
      "    grep { $_ }\n"
      "    map { $_ * 2 }\n"
      "    @x;\n"
      "g();\n" },
    { "perl", "",
      "sub f {\n"
      "my %h = (y => 1);\n"
      "$h{q} = \"@{[ g( ]}\";\n"
      "$x = $h{ s };\n"
      "}\n",
      "sub f {\n"
      "    my %h = (y => 1);\n"
      "    $h{q} = \"@{[ g( ]}\";\n"
      "    $x = $h{ s };\n"
      "}\n" },
    { "batch", "",
      "if exist a (\n"
      "echo %ProgramFiles(x86)% :-(\n"
      "if x rem (\n"
      "text\n"
      "  { ( as is\n"
      "endtext\n"
      "echo b\n"
      ")\n"
      "dir\n",
      "if exist a (\n"
      "    echo %ProgramFiles(x86)% :-(\n"
      "    if x rem (\n"
      "    text\n"
      "  { ( as is\n"
      "    endtext\n"
      "    echo b\n"
      ")\n"
      "dir\n" },
    { "perl", "",
      "sub f {\nmy $x = $h{a}\nif $y;\npush @a, map { $_ } @b\n"
      "unless $z;\nmy $w = $h{b}\nfor @c;\nif ($x) {\ng();\n}\n}",
      "sub f {\n    my $x = $h{a}\n        if $y;\n"
      "    push @a, map { $_ } @b\n        unless $z;\n"
      "    my $w = $h{b}\n        for @c;\n    if ($x) {\n"
      "        g();\n    }\n}" },
    { "batch", "", "i\tx", "if x (\n    \n)" }
};


static const struct key_case eiffel_cases[] = {
    { "eiffel", "", "if a then\nb\nelseif c then\nd\nelse\ne\nend\nz",
      "if a then\n\tb\nelseif c then\n\td\nelse\n\te\nend\nz" },
    { "eiffel", "", "if\na\nthen\nb\nend\nz", "if\n\ta\nthen\n\tb\n"
      "end\nz" },
    { "eiffel", "", "from\ni := 1\ninvariant\nok\nuntil\ndone\nloop\n"
      "step\nvariant\nn\nend\nz", "from\n\ti := 1\ninvariant\n\tok\n"
      "until\n\tdone\nloop\n\tstep\nvariant\n\tn\nend\nz" },
    { "eiffel", "", "inspect x\nwhen 1 then\na\nelse\nb\nend\nz",
      "inspect x\nwhen 1 then\n\ta\nelse\n\tb\nend\nz" },
    { "eiffel", "", "across l as c loop\nif a then\nb\nend\nend\nz",
      "across l as c loop\n\tif a then\n\t\tb\n\tend\nend\nz" },
    /* Blocks which open and end on one line, with the words of others. */
    { "eiffel", "", "do\ncheck x end\nacross l as c all c end\n"
      "debug print (1) end\ny\nend\nz", "do\n\tcheck x end\n"
      "\tacross l as c all c end\n\tdebug print (1) end\n\ty\nend\nz" },
    { "eiffel", "", "do\ns := \"if\"\nx -- do\nc := '('\ny\nend\nz",
      "do\n\ts := \"if\"\n\tx -- do\n\tc := '('\n\ty\nend\nz" },
    /* The lines of a verbatim string stay as they are typed. */
    { "eiffel", "", "do\ns := \"[\nif\n  end\n]\"\nend\nz",
      "do\n\ts := \"[\nif\n  end\n]\"\nend\nz" },
    { "eiffel", "", "do\ncreate x.make\ny\nend\nz", "do\n\tcreate x.make\n"
      "\ty\nend\nz" },
    { "eiffel", EIFFEL_ABOVE "\tg", "\n-- Doc.\nrequire\nok\nlocal\n"
      "x: T\ndo\ny\nensure\nz\nrescue\nretry\nend\nh",
      EIFFEL_ABOVE "\tg\n\t-- Doc.\n\t\trequire\n\t\t\tok\n"
      "\t\tlocal\n\t\t\tx: T\n\t\tdo\n\t\t\ty\n\t\tensure\n"
      "\t\t\tz\n\t\trescue\n\t\t\tretry\n\t\tend\n\th" },
    { "eiffel", "", "note\nd: \"x\"\nclass\nA\ninherit\nB\ncreate\n"
      "make\nfeature -- All\nx: T\ninvariant\nok", "note\n\td: \"x\"\n"
      "class\n\tA\ninherit\n\tB\ncreate\n\tmake\nfeature -- All\n"
      "\tx: T\ninvariant\n\tok" },
    { "eiffel", "", "deferred class\nA\nfeature\nx\ninvariant\nok\n"
      "end\nz", "deferred class\n\tA\nfeature\n\tx\ninvariant\n\tok\n"
      "end\nz" },
    { "eiffel", "\tANY\n\t\trename", "\nout as o\nredefine\ncopy\n"
      "end\nz", "\tANY\n\t\trename\n\t\t\tout as o\n\t\tredefine\n"
      "\t\t\tcopy\n\t\tend\n\t\tz" },
    { "eiffel", "", "i\tx", "if x then\n\t\nend" },
    { "eiffel", "", "IE\tx", "if x then\n\t\nelse\n\t\nend" },
    { "eiffel", "", "f\tx", "from\n\tx\nuntil\n\t\nloop\n\t\nend" },
    { "eiffel", "", "a\tl", "across l as ic loop\n\t\nend" },
    { "eiffel", "", "n\tx", "inspect x\nwhen then\n\t\nelse\n\t\n"
      "end" },
    { "eiffel", "", "ch\tx", "check\n\tx\nend" },
    { "eiffel", "", "db\tx", "debug\n\tx\nend" },
    { "eiffel", "", "feature\nr\tf", "feature\n\tf\n\t\t\t--\n\t\trequire\n"
      "\t\t\t\n\t\tlocal\n\t\t\t\n\t\tdo\n\t\t\t\n\t\tensure\n"
      "\t\t\t\n\t\tend" },
    { "eiffel", "", "c\tA", "class\n\tA\n\ncreate\n\tmake\n\n"
      "feature\n\nend" }
};


static const struct key_case r_cases[] = {
    { "r", "", "f <- function(x) {\nif (x) {\ny\n} else {\nz\n}\n}\nw",
      "f <- function(x) {\n  if (x) {\n    y\n  } else {\n    z\n  }\n}\n"
      "w" },
    { "r", "", "g(a,\nb)\nc", "g(a,\n  b)\nc" },
    { "r", "", "l(x, function(i) {\ni\n})\ny",
      "l(x, function(i) {\n  i\n})\ny" },
    { "r", "", "if (a) stop()\nz", "if (a) stop()\nz" },
    { "r", "", "s <- \"{\"\ny # {\nz", "s <- \"{\"\ny # {\nz" },
    { "r", "", "if\tx", "if (x) {\n  \n}" },
    { "r", "", "fun\tf", "f <- function() {\n  \n}" }
};


static const struct key_case verilog_cases[] = {
    { "verilog", "", "module m;\nlogic a;\nalways_comb begin\na = 1;\nend\n"
      "endmodule\nx",
      "module m;\n  logic a;\n  always_comb begin\n    a = 1;\n  end\n"
      "endmodule\nx" },
    { "verilog", "", "always @(posedge clk)\nq <= d;\nx;",
      "always @(posedge clk)\n  q <= d;\nx;" },
    { "verilog", "", "if (a)\nbegin\nb;\nend\nelse\nc;\nd;",
      "if (a)\nbegin\n  b;\nend\nelse\n  c;\nd;" },
    { "verilog", "", "if (a) begin\nb;\nend else begin\nc;\nend\nd;",
      "if (a) begin\n  b;\nend else begin\n  c;\nend\nd;" },
    { "verilog", "", "case (s)\n2'b00: x = 1;\n2'b01:\ny = 1;\nendcase\nz;",
      "case (s)\n  2'b00: x = 1;\n  2'b01:\n    y = 1;\nendcase\nz;" },
    { "verilog", "", "module m (\ninput a,\noutput b\n);",
      "module m (\n  input a,\n  output b\n);" },
    { "verilog", "", "function int f();\n`uvm_info(\"end\", x)\n"
      "fork\na();\njoin_none\nendfunction\nx",
      "function int f();\n  `uvm_info(\"end\", x)\n  fork\n    a();\n"
      "  join_none\nendfunction\nx" },
    { "verilog", "", "alc\tx", "always_comb begin\n  x\nend" },
    { "verilog", "", "case\ts", "case (s)\n  default: ;\nendcase" }
};


static const struct key_case hdl_cases[] = {
    { "verilog", "",
      "covergroup g with function s(bit a);\ncoverpoint a;\nendgroup\nx",
      "covergroup g with function s(bit a);\n  coverpoint a;\nendgroup\n"
      "x" },
    { "verilog", "",
      "unique if (a)\nx = 1;\nelse\nx = 2;\ny;",
      "unique if (a)\n  x = 1;\nelse\n  x = 2;\ny;" },
    { "verilog", "",
      "case (x)\nA,\nB: y = 1;\nendcase\nx",
      "case (x)\n  A,\n  B: y = 1;\nendcase\nx" },
    { "verilog", "",
      "module m (\ninput a,\noutput b\n);\nassign b = a;\nendmodule\n" "x",
      "module m (\n  input a,\n  output b\n);\n  assign b = a;\nendmodule\n"
      "" "x" },
    { "verilog", "",
      "function int f(input int a,\ninput int b);\nreturn a;\nendfunction\n"
      "" "x",
      "function int f(input int a,\n               input int b);\n"
      "  return a;\nendfunction\n" "x" },
    { "verilog", "",
      "class c;\nextern function new();\npure virtual task t();\n"
      "typedef class d;\nvirtual interface i v;\nint x;\nendclass\n" "x",
      "class c;\n  extern function new();\n  pure virtual task t();\n"
      "  typedef class d;\n  virtual interface i v;\n  int x;\nendclass\n"
      "" "x" },
    { "verilog", "",
      "initial begin\nwait fork;\ndisable fork;\nx = 1;\nend\n" "x",
      "initial begin\n  wait fork;\n  disable fork;\n  x = 1;\nend\n" "x" },
    { "verilog", "",
      "import \"DPI-C\" function void f();\nexport \"DPI-C\" task t;\n"
      "logic a;",
      "import \"DPI-C\" function void f();\nexport \"DPI-C\" task t;\n"
      "logic a;" },
    { "verilog", "",
      "interface class c;\nint a;\nendclass\nx;",
      "interface class c;\n  int a;\nendclass\nx;" },
    { "verilog", "",
      "property p;\n@(posedge clk)\na |-> b;\nendproperty\n"
      "assert property (p);\nx;",
      "property p;\n  @(posedge clk)\n    a |-> b;\nendproperty\n"
      "assert property (p);\nx;" },
    { "verilog", "",
      "sequence s;\na ##1 b;\nendsequence\nx;",
      "sequence s;\n  a ##1 b;\nendsequence\nx;" },
    { "verilog", "",
      "interface i;\nmodport m (\ninput a\n);\nmodport s (input a),\n"
      "t (input b);\nendinterface\n" "x",
      "interface i;\n  modport m (\n    input a\n  );\n"
      "  modport s (input a),\n    t (input b);\nendinterface\n" "x" },
    { "verilog", "",
      "module m;\n`define A \\\nbegin\n`ifdef B\nwire w;\n`endif\n"
      "endmodule\n" "x",
      "module m;\n  `define A \\\nbegin\n  `ifdef B\n  wire w;\n"
      "  `endif\nendmodule\n" "x" },
    { "verilog", "",
      "x = 'hFF;\ny = 'b1;",
      "x = 'hFF;\ny = 'b1;" },
    { "verilog", "",
      "always @(posedge clk)\nif (r)\nq <= 0;\nelse\nq <= d;\n"
      "assign z = q;",
      "always @(posedge clk)\n  if (r)\n    q <= 0;\n  else\n"
      "    q <= d;\nassign z = q;" },
    { "verilog", "",
      "case (x)\nC: if (a)\ny = 2;\ndefault: ;\nendcase\n" "x",
      "case (x)\n  C: if (a)\n    y = 2;\n  default: ;\nendcase\n" "x" },
    { "verilog", "",
      "initial begin : n\nx = 1;\nend : n\nalways @(a)\nq <= d;",
      "initial begin : n\n  x = 1;\nend : n\nalways @(a)\n  q <= d;" },
    { "verilog", "",
      "class c;\nconstraint k {\nif (a) {\nb < 4;\n}\n}\nint x;\nendclass\n"
      "" "x",
      "class c;\n  constraint k {\n    if (a) {\n      b < 4;\n    }\n"
      "  }\n  int x;\nendclass\n" "x" },
    { "vhdl", "",
      "entity e is\nport (\na : in bit\n);\nend entity;\nx",
      "entity e is\n  port (\n    a : in bit\n  );\nend entity;\nx" },
    { "vhdl", "",
      "package p is\nconstant c : bit := '0';\nend package;\n"
      "package body p is\nend package body;\nx",
      "package p is\n  constant c : bit := '0';\nend package;\n"
      "package body p is\nend package body;\nx" },
    { "vhdl", "",
      "architecture a of e is\ncomponent c\nport (a : in bit);\n"
      "end component;\nbegin\nend architecture;\n" "x",
      "architecture a of e is\n  component c\n    port (a : in bit);\n"
      "  end component;\nbegin\nend architecture;\n" "x" },
    { "vhdl", "",
      "begin\np : process (clk)\nvariable v : bit;\nbegin\nnull;\n"
      "end process;\nu : entity work.f\nport map (a => b);\nx <= y;\nend;\n"
      "" "x",
      "begin\n  p : process (clk)\n    variable v : bit;\n  begin\n"
      "    null;\n  end process;\n  u : entity work.f\n"
      "    port map (a => b);\n  x <= y;\nend;\n" "x" },
    { "vhdl", "",
      "g : if a generate\nx <= y;\nelse generate\nx <= z;\n"
      "end generate;\nq",
      "g : if a generate\n  x <= y;\nelse generate\n  x <= z;\n"
      "end generate;\nq" },
    { "vhdl", "",
      "g : case s generate\nwhen 0 =>\nx <= y;\nwhen others =>\nx <= z;\n"
      "end generate;\nq",
      "g : case s generate\n  when 0 =>\n    x <= y;\n  when others =>\n"
      "    x <= z;\nend generate;\nq" },
    { "vhdl", "",
      "g : for i in 0 to 3 generate\nbegin\nx <= y;\nend generate;\nq",
      "g : for i in 0 to 3 generate\nbegin\n  x <= y;\nend generate;\nq" },
    { "vhdl", "",
      "configuration c of e is\nfor rtl\nfor u : f\nuse entity work.g;\n"
      "end for;\nend for;\nend configuration;\nx",
      "configuration c of e is\n  for rtl\n    for u : f\n"
      "      use entity work.g;\n    end for;\n  end for;\n"
      "end configuration;\nx" },
    { "vhdl", "",
      "if a = '1' and\nb = '1' then\nx <= y;\nelsif c\nor d\nthen\n"
      "null;\nend if;\nq",
      "if a = '1' and\n  b = '1' then\n  x <= y;\nelsif c\n  or d\nthen\n"
      "  null;\nend if;\nq" },
    { "vhdl", "",
      "y <= a when s = '0' else\nb;\nq <= r;",
      "y <= a when s = '0' else\n  b;\nq <= r;" },
    { "vhdl", "",
      "architecture a of e is\nfunction f return bit is\nbegin\n"
      "return '0';\nend function;\nprocedure p;\nsignal s : bit;\nbegin\n"
      "s <= f;\nend architecture;\n" "x",
      "architecture a of e is\n  function f return bit is\n  begin\n"
      "    return '0';\n  end function;\n  procedure p;\n"
      "  signal s : bit;\nbegin\n  s <= f;\nend architecture;\n" "x" },
    { "vhdl", "",
      "architecture a of e is\nbegin\nassert a = b\nreport \"x\"\n"
      "severity note;\nc <= d;\nend;\n" "x",
      "architecture a of e is\nbegin\n  assert a = b\n    report \"x\"\n"
      "    severity note;\n  c <= d;\nend;\n" "x" }
};


static const struct key_case vhdl_cases[] = {
    { "vhdl", "", "architecture rtl of e is\nsignal s : bit;\nbegin\n"
      "p : process (clk)\nbegin\nif a then\nb;\nelsif c then\nd;\n"
      "else\ne;\nend if;\nend process;\nend architecture;\nx",
      "architecture rtl of e is\n  signal s : bit;\nbegin\n"
      "  p : process (clk)\n  begin\n    if a then\n      b;\n"
      "    elsif c then\n      d;\n    else\n      e;\n    end if;\n"
      "  end process;\nend architecture;\nx" },
    { "vhdl", "", "process is\nvariable v : bit;\nbegin\ncase s is\n"
      "when a =>\nnull;\nwhen others =>\nnull;\nend case;\n"
      "for i in 0 to 3 loop\nnull;\nend loop;\nend process;\nx",
      "process is\n  variable v : bit;\nbegin\n  case s is\n"
      "    when a =>\n      null;\n    when others =>\n      null;\n"
      "  end case;\n  for i in 0 to 3 loop\n    null;\n  end loop;\n"
      "end process;\nx" },
    { "vhdl", "", "begin\nu : entity work.f\nport map (a => b);\n"
      "g : for i in 0 to 3 generate\nx;\nend generate;\nend;\ny",
      "begin\n  u : entity work.f\n    port map (a => b);\n"
      "  g : for i in 0 to 3 generate\n    x;\n  end generate;\nend;\ny" },
    { "vhdl", "", "type r is record\na : bit;\nend record;\nx",
      "type r is record\n  a : bit;\nend record;\nx" },
    { "vhdl", "", "proc\tclk", "process (clk)\nbegin\n  \nend process;" },
    { "vhdl", "", "IF\ta", "if a then\n  \nend if;" }
};


static const struct key_case template_cases[] = {
    { "c", "", "i\t", "if () {\n   \n}" },
    { "c", "", "i\tx", "if (x) {\n   \n}" },
    { "c", "", "int f() {\ni\tx", "int f() {\n   if (x) {\n      \n   }" },
    { "c", "", "ie\t", "if () {\n   \n} else {\n   \n}" },
    { "c", "", "w\tx", "while (x) {\n   \n}" },
    { "c", "", "f\tx", "for (x; ; ) {\n   \n}" },
    { "c", "", "d\tx", "do {\n   \n} while (x);" },
    { "c", "", "sw\tx", "switch (x) {\n   case :\n      break;\n   default:\n"
      "      break;\n}" },
    { "c", "", "inc\tstdio.h", "#include <stdio.h>" },
    { "c", "", "m\tx", "int\nmain(int argc, char **argv)\n{\n   x\n\n"
      "   return 0;\n}" },
    { "c", "", "zz\t", "zz " },
    { "c", "", "x i\t", "x i   " },
    { "c", "", "i \t", "i  " },
    { "c", "", "I\t", "I  " },
    { "c", "", "  i\tx", "  if (x) {\n   \n  }" },
    { "python", "", "def\tf", "def f():\n    " },
    { "python", "", "if\ta", "if a:\n    " },
    { "python", "", "for\tx", "for x in :\n    " },
    { "python", "", "main\t", "if __name__ == \"__main__\":\n    " },
    { "python", "", "class A:\ndef\tf", "class A:\n    def f():\n        " },
    { "pascal", "", "b\t", "BEGIN\n  \nEND;" },
    { "pascal", "", "B\t", "BEGIN\n  \nEND;" },
    { "pascal", "", "wh\tx", "WHILE x DO\nBEGIN\n  \nEND;" },
    { "lazarus", "", "b\t", "BEGIN\n  \nEND;" },
    { "lazarus", "", "wh\tx", "WHILE x DO\nBEGIN\n  \nEND;" },
    { "oberon", "", "B\t", "BEGIN\n  \nEND;" },
    { "oberon", "", "b\t", "b " },
    { "oberon", "", "REP\t", "REPEAT\n  \nUNTIL ;" },
    { "modula2", "", "B\t", "BEGIN\n  \nEND;" },
    { "modula2", "", "b\t", "b " },
    { "ada", "", "i\tx", "if x then\n   \nend if;" },
    { "ada", "", "I\tx", "if x then\n   \nend if;" },
    { "basic", "", "su\tfoo", "SUB foo\n    \nEND SUB" },
    { "basic", "", "SU\tfoo", "SUB foo\n    \nEND SUB" },
    { "cobol", "", "\tid\t", "       IDENTIFICATION DIVISION.\n       PROGRAM-ID. \n"
      "       ENVIRONMENT DIVISION.\n       DATA DIVISION.\n"
      "       WORKING-STORAGE SECTION.\n       PROCEDURE DIVISION.\n"
      "           STOP RUN." },
    { "fortran", "", "\tpro\tx", "      PROGRAM x\n         \n      END" },
    { "shell", "", "if\tx", "if x; then\n    \nfi" },
    { "rust", "", "fn\tmain", "fn main() {\n    \n}" },
    { "zig", "", "fn\tmain", "fn main() void {\n    \n}" },
    { "csharp", "", "i\tx", "if (x)\n{\n    \n}" },
    { "swift", "", "gd\tx", "guard x else {\n    return\n}" },
    { "dart", "", "i\tx", "if (x) {\n  \n}" },
    { "d", "", "i\tx", "if (x)\n{\n    \n}" },
    { "d", "", "ie\tx", "if (x)\n{\n    \n}\nelse\n{\n    \n}" },
    { "d", "", "fe\tx", "foreach (x; )\n{\n    \n}" },
    { "d", "", "sw\tx", "switch (x)\n{\n    case :\n        break;\n"
      "    default:\n        break;\n}" },
    { "d", "", "ut\t", "unittest\n{\n    \n}" },
    { "d", "", "main\t", "void main()\n{\n    \n}" },
    { "prolog", "", "cl\t", " :-\n    " },
    { "prolog", "", "dc\t", " -->\n    " },
    { "prolog", "", "ite\t", "(   \n->\n;\n)" },
    { "prolog", "", "mod\t", ":- module(, [])." },
    { "lisp", "", "df\tf", "(defun f ()\n  nil)" },
    { "lisp", "", "dm\tf", "(defmacro f ()\n  nil)" },
    { "lisp", "", "lt\tx", "(let ((x))\n  nil)" },
    { "lisp", "", "cd\tx", "(cond ((x)\n    nil))" },
    { "pl1", "", "p\tx", "x: PROCEDURE;\n    \nEND;" },
    { "pl1", "", "P\tx", "x: PROCEDURE;\n    \nEND;" },
    { "pl1", "", "i\tx", "IF x THEN DO;\n    \nEND;" },
    { "pl1", "", "ie\tx", "IF x THEN DO;\n    \nEND;\nELSE DO;\n    \nEND;" },
    { "pl1", "", "dw\tx", "DO WHILE (x);\n    \nEND;" },
    { "pl1", "", "s\tx", "SELECT (x);\n    WHEN () DO;\n        \n    END;\n"
      "    OTHERWISE DO;\n        \n    END;\nEND;" },
    { "systemc", "", "i\tx", "if (x) {\n    \n}" },
    { "systemc", "", "mod\tM", "SC_MODULE(M)\n{\n    \n}" },
    { "systemc", "", "ctor\tM", "SC_CTOR(M)\n{\n    \n}" },
    { "systemc", "", "inc\tsystemc", "#include <systemc>" },
    { "algol68", "", "b\tx", "BEGIN\n    x\nEND" },
    { "algol68", "", "i\tx", "IF x THEN\n    \nFI" },
    { "algol68", "", "ie\tx", "IF x THEN\n    \nELSE\n    \nFI" },
    { "algol68", "", "c\tx", "CASE x IN\n    \nOUT\n    \nESAC" },
    { "algol68", "", "f\tx", "FOR x FROM 1 TO DO\n    \nOD" },
    { "algol68", "", "w\tx", "WHILE x DO\n    \nOD" },
    { "algol68", "", "p\tx", "PROC x = () VOID:\nBEGIN\n    \nEND" },
    { "forth", "", "i\tx", "if x\n    \nthen" },
    { "forth", "", "ie\tx", "if x\n    \nelse\n    \nthen" },
    { "forth", "", "d\tx", ": x\n    \n;" },
    { "forth", "", "do\tx", "do x\n    \nloop" },
    { "forth", "", "bu\t", "begin\n    \nuntil" },
    { "forth", "", "bw\t", "begin\n    \nwhile\n    \nrepeat" },
    { "forth", "", "ca\t", "case\n    \nendcase" },
    { "text", "", "i\t", "i\t" },
    { "xml", "", "i\t", "i " },
    { "swift", "", "sw\tx", "switch x {\ncase :\n    break\ndefault:\n"
      "    break\n}" }
};


static const struct key_case tab_cases[] = {
    { "c", "\xc3\xa9(a,", "\nb)", "\xc3\xa9(a,\n  b)" },
    { "c", "\tf(a,", "\nb)", "\tf(a,\n     b)" },
    { "c", "\tif (x) {", "\ny();\n}", "\tif (x) {\n      y();\n   }" },
    { "go", "\tif x {", "\ny()\n}", "\tif x {\n\t\ty()\n\t}" },
    { "text", "\t\tx", "\ny", "\t\tx\n\t\ty" },
    { "c", "s = \"\xc3\xa9{\";", "\nx();", "s = \"\xc3\xa9{\";\nx();" },
    { "c", "int f() {", "\n\xc3\xa9 = 1;\n}", "int f() {\n   \xc3\xa9 = 1;\n"
      "}" },
    { "python", "x = (\xc3\xa9,", "\n2)", "x = (\xc3\xa9,\n     2)" },
    { "c", "int f() {\n\tx();", "\ny();", "int f() {\n\tx();\n   y();" },
    { "c", "int f() {\n    x();", "\ny();", "int f() {\n    x();\n    y();" }
};


static const struct key_case six_cases[] = {
    { "pascal", "", "program P;\nvar\nx: integer;\nbegin\nx := 1;\nend.\n",
      "program P;\n  var\n    x: integer;\n  begin\n  x := 1;\n  end.\n  " },
    { "pascal", "", "if x then\ny := 1\nelse\ny := 2;\nz := 3;",
      "if x then\n  y := 1\nelse\n  y := 2;\nz := 3;" },
    { "pascal", "", "begin\nif a then begin\nb;\nend else begin\nc;\nend;\n"
      "end;\n", "begin\nif a then begin\nb;\nend else begin\nc;\n"
      "end;\nend;\n" },
    { "pascal", "", "case x of\n1: a;\n2: b;\nend;\n",
      "case x of\n  1: a;\n  2: b;\nend;\n" },
    { "pascal", "", "repeat\nx;\nuntil y;\nz;", "repeat\n  x;\nuntil y;\nz;" },
    { "pascal", "", "while a do\nb;\nc;", "while a do\n  b;\nc;" },
    { "pascal", "", "x := '{';\ny := 1;", "x := '{';\ny := 1;" },
    { "pascal", "", "begin\n{ end }\nx;\n(* end *)\ny;\nend;\n",
      "begin\n{ end }\nx;\n(* end *)\ny;\nend;\n" },
    { "lazarus", "", "begin\n{$IFDEF X}\nx := 'a';\n{$ENDIF}\n(*$H+*)\n"
      "asm\nmov ax, 1\nend;\nend;\n", "begin\n{$IFDEF X}\nx := 'a';\n"
      "{$ENDIF}\n(*$H+*)\nasm\n  mov ax, 1\nend;\nend;\n" },
    { "oberon", "", "MODULE M;\nVAR x: INTEGER;\nBEGIN\nIF x = 1 THEN\n"
      "x := 2;\nELSE\nx := 3;\nEND;\n(* a (* b *) END *)\nEND M.\n",
      "MODULE M;\nVAR x: INTEGER;\nBEGIN\n  IF x = 1 THEN\n    x := 2;\n"
      "  ELSE\n    x := 3;\n  END;\n  (* a (* b *) END *)\nEND M.\n" },
    { "ada", "", "begin\npragma Pack (R);\nX := A'Length;\nC := '(';\n"
      "null;\nend;\n", "begin\n   pragma Pack (R);\n   X := A'Length;\n"
      "   C := '(';\n   null;\nend;\n" },
    { "rust", "", "#[derive(Debug)]\nstruct S {\n#[allow(x)]\nx: i32,\n}\n"
      "fn f<'a>() {\nlet c = '{';\nfoo();\n}\n",
      "#[derive(Debug)]\nstruct S {\n    #[allow(x)]\n    x: i32,\n}\n"
      "fn f<'a>() {\n    let c = '{';\n    foo();\n}\n" },
    { "modula2", "", "MODULE M;\nVAR x: INTEGER;\nBEGIN\nIF x = 1 THEN\n"
      "x := 2;\n"
      "ELSE\nx := 3;\nEND;\nEND M.\n", "MODULE M;\nVAR x: INTEGER;\nBEGIN\n"
      "  IF x = 1 THEN\n    x := 2;\n  ELSE\n    x := 3;\n  END;\nEND M.\n" },
    { "modula2", "", "BEGIN\nWHILE a DO\nLOOP\nEXIT;\nEND;\nEND;\nEND M.\n",
      "BEGIN\n  WHILE a DO\n    LOOP\n      EXIT;\n    END;\n  END;\n"
      "END M.\n" },
    { "ada", "", "procedure Main is\nX : Integer;\nbegin\nif X = 1 then\n"
      "null;\n"
      "elsif X = 2 then\nnull;\nelse\nnull;\nend if;\nend Main;\n",
      "procedure Main is\n   X : Integer;\nbegin\n   if X = 1 then\n"
      "      null;\n"
      "   elsif X = 2 then\n      null;\n   else\n      null;\n   end if;\n"
      "end Main;\n" },
    { "ada", "", "begin\ncase X is\nwhen 1 =>\nnull;\nwhen others =>\nnull;\n"
      "end case;\nend;\n", "begin\n   case X is\n      when 1 =>\n"
      "         null;\n"
      "      when others =>\n         null;\n   end case;\nend;\n" },
    { "ada", "", "begin\nfor I in 1 .. 3 loop\nnull; -- end\nend loop;\nend;\n",
      "begin\n   for I in 1 .. 3 loop\n      null; -- end\n   end loop;\n"
      "end;\n" },
    { "basic", "", "SUB Foo\nFOR i = 1 TO 10\nIF i > 5 THEN\nPRINT i\nELSE\n"
      "PRINT 0\n"
      "END IF\nNEXT\nEND SUB\n",
      "SUB Foo\n    FOR i = 1 TO 10\n        IF i > 5 THEN\n"
      "            PRINT i\n"
      "        ELSE\n            PRINT 0\n        END IF\n    NEXT\n"
      "END SUB\n" },
    { "basic", "", "SELECT CASE x\nCASE 1\ny = 1\nCASE 2\ny = 2\nEND SELECT\n",
      "SELECT CASE x\nCASE 1\n    y = 1\nCASE 2\n    y = 2\nEND SELECT\n" },
    { "basic", "", "DO\nx = x + 1\nLOOP\nREM done\ny = 1",
      "DO\n    x = x + 1\nLOOP\nREM done\ny = 1" },
    { "cobol", "", "       IDENTIFICATION DIVISION.\nPROGRAM-ID. T.\n"
      "PROCEDURE DIVISION.\nDISPLAY 'X'.\nSTOP RUN.",
      "       IDENTIFICATION DIVISION.\n       PROGRAM-ID. T.\n"
      "       PROCEDURE DIVISION.\n           DISPLAY 'X'.\n"
      "           STOP RUN." },
    { "cobol", "           MOVE 1 TO X", "\nIF X = 1\nDISPLAY 'A'\nELSE\n"
      "DISPLAY 'B'\n"
      "END-IF\n", "           MOVE 1 TO X\n           IF X = 1\n"
      "               DISPLAY 'A'\n           ELSE\n"
      "               DISPLAY 'B'\n"
      "           END-IF\n           " },
    { "cobol", "      * comment", "\nMOVE", "      * comment\n       MOVE" },
    { "cobol", "000100 ", "MOVE A", "000100 MOVE A" },
    { "fortran", "", "      PROGRAM T\nX = 1\nIF (X .GT. 0) THEN\nY = 2\nELSE\n"
      "Y = 3\nENDIF\nEND\n", "      PROGRAM T\n         X = 1\n"
      "         IF (X .GT. 0) THEN\n            Y = 2\n         ELSE\n"
      "            Y = 3\n         ENDIF\n      END\n      " },
    { "fortran", "C comment", "\nX = 1", "C comment\n      X = 1" },
    { "fortran", "C comment\n      X = 1", "\nY = 2",
      "C comment\n      X = 1\n      Y = 2" },
    { "fortran", "      DO 10 I = 1, N", "\nX = I",
      "      DO 10 I = 1, N\n         X = I" }
};


/* ---- Block operations ---- */

struct block_case {
    const char *language;
    const char *text;
    const char *command;
    const char *after;
};


static const struct block_case block_cases[] = {
    { "c", "a\n  b\n\nc", "indent::slide_lines_in 1 4", "   a\n   b\n\n   c" },
    { "c", "a\nb", "indent::slide_lines_in 2 1", "   a\n   b" },
    { "c", "    x", "indent::slide_lines_out 1 1", "   x" },
    { "c", "   x\n      y\n x\nz", "indent::slide_lines_out 1 4",
      "x\n   y\nx\nz" },
    { "c", "x", "indent::slide_lines_out 1 1", "x" },
    { "c", "\tx", "indent::slide_lines_in 1 1", "      x" },
    { "c", "\tx", "indent::slide_lines_out 1 1", "x" },
    { "c", "a\n\tb", "indent::slide_lines_in 1 9", "   a\n      b" },
    { "c", "a\nb\nc", "indent::slide_lines_in 2 2", "a\n   b\nc" },
    { "c", "s = \"a\\\n  b\";\nc", "indent::slide_lines_in 1 3",
      "   s = \"a\\\n  b\";\n   c" },
    { "c", "/*\n a\n*/", "indent::slide_lines_in 1 3", "   /*\n   a\n   */" },
    { "c", "x\ny", "indent::slide_lines_in 5 7", "x\ny" },
    { "go", "\tx", "indent::slide_lines_in 1 1", "\t\tx" },
    { "go", "x\n\ty", "indent::slide_lines_in 1 2", "\tx\n\t\ty" },
    { "go", "\t\tx", "indent::slide_lines_out 1 1", "\tx" },
    { "python", "a\n    b", "indent::slide_lines_out 1 2", "a\nb" },
    { "python", "a\n    b", "indent::slide_lines_in 1 2", "    a\n        b" },
    { "text", "x", "indent::slide_lines_in 1 1", "\tx" },
    { "batch", "echo a", "lang_comment::block 1 1", "REM echo a" },
    { "batch", "rem a", "lang_comment::unblock 1 1", "a" },
    { "cobol", "       a", "indent::slide_lines_in 1 1", "           a" },
    { "cobol", "           a", "indent::slide_lines_out 1 1", "       a" },
    { "cobol", "       a", "indent::slide_lines_out 1 1", "       a" },
    { "c", "a\n  b\n  c\nd", "lang_comment::block 2 3", "a\n  /*\n  b\n  c\n  */\n"
      "d" },
    { "c", "a\n  /*\n  b\n  c\n  */\nd", "lang_comment::unblock 2 5",
      "a\n  b\n  c\nd" },
    { "c", "  x /* c */\n  y", "lang_comment::block 1 2",
      "  // x /* c */\n  // y" },
    { "c", "  // x /* c */\n  // y", "lang_comment::unblock 1 2",
      "  x /* c */\n  y" },
    { "c", "a\n\nb", "lang_comment::block 1 3", "/*\na\n\nb\n*/" },
    { "c", "a", "lang_comment::block 1 1", "/*\na\n*/" },
    { "c", "a\nb\n", "lang_comment::block 1 2", "/*\na\nb\n*/\n" },

    /* The macros of indent which give the same to the keys (worklist C212:
     * a macro needs a test which runs it). */
    { "c", "a\nb\nc", "indent::slide_lines_in 2 2", "a\n   b\nc" },
    { "c", "   x\n      y\n x\nz", "indent::slide_lines_out 1 4",
      "x\n   y\nx\nz" },
    { "c", "a", "indent::comment_lines 1 1", "/*\na\n*/" },
    { "c", "/*\na\n*/", "indent::uncomment_lines 1 3", "a" },
    { "c", "/*\na\n*/", "lang_comment::unblock 1 3", "a" },
    { "c", "a\n  b", "lang_comment::block 1 9", "/*\na\n  b\n*/" },
    { "c", "\n\n", "lang_comment::block 1 2", "\n\n" },
    { "c", "//a\n// b\nc", "lang_comment::unblock 1 3", "a\nb\nc" },
    { "c", "  //a\n    // b", "lang_comment::unblock 1 2", "  a\n    b" },
    { "c", "x // y", "lang_comment::unblock 1 1", "x // y" },
    { "c", "s = \"// a\";", "lang_comment::unblock 1 1", "s = \"// a\";" },
    { "python", "a\n  b\n\n    c\nd", "lang_comment::block 2 4",
      "a\n  # b\n\n  #   c\nd" },
    { "python", "a\n  # b\n\n  #   c\nd", "lang_comment::unblock 2 4",
      "a\n  b\n\n    c\nd" },
    { "python", "# a\nb\n# c", "lang_comment::unblock 1 3", "a\nb\nc" },
    { "python", "#a\n#  b", "lang_comment::unblock 1 2", "a\n b" },
    { "shell", "x", "lang_comment::block 1 1", "# x" },
    { "go", "\tx\n\ty", "lang_comment::block 1 2", "\t// x\n\t// y" },
    { "go", "\t// x\n\t// y", "lang_comment::unblock 1 2", "\tx\n\ty" },
    { "html", "<a>\n  <b/>\n</a>", "lang_comment::block 2 2",
      "<a>\n  <!--\n  <b/>\n  -->\n</a>" },
    { "html", "<a>\n  <!--\n  <b/>\n  -->\n</a>", "lang_comment::unblock 2 4",
      "<a>\n  <b/>\n</a>" },
    { "json", "x", "lang_comment::block 1 1", "x" },
    { "text", "x", "lang_comment::block 1 1", "x" },
    { "pascal", "a\nb", "lang_comment::block 1 2", "// a\n// b" },
    { "pascal", "a", "lang_comment::block 1 1", "// a" },
    { "rust", "a", "lang_comment::block 1 1", "// a" },
    { "ada", "a", "lang_comment::block 1 1", "-- a" },
    { "basic", "a", "lang_comment::block 1 1", "' a" },
    { "fortran", "      X = 1", "lang_comment::block 1 1", "      ! X = 1" },
    { "c", "int f() {\nx();\n   if (a) {\n  y();\n }\n}",
      "indent::indent_lines 1 6",
      "int f() {\n   x();\n   if (a) {\n      y();\n      }\n}" },
    { "c", "int f() {\nx();\n}\n", "indent::indent_lines 1 99",
      "int f() {\n   x();\n}\n" },
    { "c", "x\n y\n  z", "indent::slide_in_key", "x\n y\n   z" },
    { "c", "x\n y\n  z", "indent::slide_out_key", "x\n y\nz" },
    { "c", "x\n y\n  z", "indent::comment_key", "x\n y\n  /*\n  z\n  */" },
    { "c", "  // x", "indent::uncomment_key", "  x" },
    { "c", "x\n  y\n z", "indent::reindent_key", "x\n  y\n  z" },
    { "c", "x\n y", "indent::indent_current", "x\ny" },
    { "c", "x\n y", "indent_line 2", "x\ny" },
    { "c", "x\n y", "set_indent 2 4", "x\n    y" },
    { "c", "x\n y", "set_indent 2 0", "x\ny" },
    { "c", "x\n y", "set_indent 9 4", "x\n y" },
    { "go", "x\n y", "set_indent 2 8", "x\n\t\ty" },
    { "go", "x\n y", "set_indent 2 5", "x\n\t y" },
    { "cobol", "000100 MOVE A\n      * note\n      / page",
      "lang_comment::block 1 3",
      "000100 *> MOVE A\n      * note\n      / page" },
    { "fortran", "10    X = 1\nC note\n*note",
      "lang_comment::block 1 3", "10    ! X = 1\nC note\n*note" },
    { "cobol", "000100 MOVE A\n000200   B", "lang_comment::block 1 2",
      "000100 *> MOVE A\n000200 *>   B" },
    { "cobol", "       MOVE A\n      * note\n      / page\n       MOVE B",
      "indent_line 2",
      "       MOVE A\n      * note\n      / page\n       MOVE B" },
    { "cobol", "       MOVE A\n      * note\n      / page\n       MOVE B",
      "indent::indent_lines 1 4",
      "       MOVE A\n      * note\n      / page\n       MOVE B" },
    { "fortran", "      X = 1\nC note\n*note\n!note\n      Y = 2",
      "indent::indent_lines 1 5",
      "      X = 1\nC note\n*note\n!note\n      Y = 2" }
};


static void
test_blocks(void)
{
    size_t i;

    for (i = 0; i < sizeof block_cases / sizeof block_cases[0]; i++) {
        struct editor editor;
        char where[96];

        start(&editor, block_cases[i].language, block_cases[i].text);
        CHECK(editor_command(&editor, block_cases[i].command) == 0);
        snprintf(where, sizeof where, "block case %lu (%s %s)",
                 i, block_cases[i].language,
                 block_cases[i].command);
        text_is(&editor, block_cases[i].after, where);
        editor_free(&editor);
    }
}


/* The numbers which the primitives give back. */
static int64_t
number_of(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t number = -12345;

    memset(&result, 0, sizeof result);
    if (macro_execute(editor->engine, command, &result, &error) == 0 &&
        RESULT_IS_NUMBER(result)) {
        number = result.i;
    }
    macro_value_clear(&result);

    return number;
}


static void
test_numbers(void)
{
    struct editor editor;

    start(&editor, "c", "a\n   b\n\n\tc\nint f() {\n}\n");
    CHECK(number_of(&editor, "line_indent 1") == 0);
    CHECK(number_of(&editor, "line_indent 2") == 3);
    CHECK(number_of(&editor, "line_indent 3") == 0);
    CHECK(number_of(&editor, "line_indent 4") == 3);
    CHECK(number_of(&editor, "line_indent 99") == 0);
    CHECK(number_of(&editor, "calc_indent 6") == 0);
    CHECK(number_of(&editor, "calc_indent 7") == 0);
    CHECK(number_of(&editor, "calc_indent 1") == 0);
    CHECK(number_of(&editor, "set_indent 1 4") == 1);
    CHECK(number_of(&editor, "set_indent 1 -4") == 0);
    CHECK(number_of(&editor, "set_indent 99 4") == 0);
    CHECK(number_of(&editor, "indent_step 0 1") == 3);
    CHECK(number_of(&editor, "indent_step 3 2") == 9);
    CHECK(number_of(&editor, "indent_step 7 -1") == 6);
    CHECK(number_of(&editor, "indent_step 6 -1") == 3);
    CHECK(number_of(&editor, "indent_step 9 -2") == 3);
    CHECK(number_of(&editor, "indent_step 2 -1") == 0);
    CHECK(number_of(&editor, "indent_step 0 -3") == 0);
    CHECK(number_of(&editor, "indent_step 5 -65") == 5);
    CHECK(number_of(&editor, "line_keeps_indent 1") == 0);
    CHECK(number_of(&editor, "line_keeps_indent 3") == 1);
    CHECK(number_of(&editor, "line_keeps_indent 99") == 1);
    CHECK(number_of(&editor, "indent::slide_lines_in 1 1") == 1);
    CHECK(number_of(&editor, "indent::slide_lines_out 1 1") == 1);
    CHECK(number_of(&editor, "indent::slide_lines_out 3 3") == 0);
    CHECK(number_of(&editor, "indent::slide_lines_in 1 2") == 2);
    CHECK(number_of(&editor, "lang_comment::block 3 3") == 0);
    CHECK(number_of(&editor, "template::expand") == 0);
    CHECK(number_of(&editor, "indent_line 2") == 6);
    editor_free(&editor);

    /* Without a language file nothing is done and nothing fails. */
    start(&editor, "nonesuch", "x");
    CHECK(number_of(&editor, "calc_indent 1") == 0);
    editor_free(&editor);

    /* A line which starts inside a string stays; the others move. */
    start(&editor, "c", "s = \"a\\\n  b\";\n/*\n a\n*/\n");
    CHECK(number_of(&editor, "line_keeps_indent 1") == 0);
    CHECK(number_of(&editor, "line_keeps_indent 2") == 1);
    CHECK(number_of(&editor, "indent::slide_lines_in 1 5") == 4);
    editor_free(&editor);
}


/* The Enter key and the electric keys as macros: the cases which the key
 * tables do not reach. */
static void
test_enter_edges(void)
{
    struct editor editor;

    /* A cursor past the end of the line breaks it at its end: no padding. */
    start(&editor, "text", "ab");
    CHECK(editor_command(&editor, "move_abs 1 20") == 0);
    CHECK(editor_command(&editor, "indent::enter_key") == 0);
    text_is(&editor, "ab\n", "enter past the end of the line");
    editor_free(&editor);

    /* No language: the line is only broken. */
    start(&editor, "nonesuch", "  ab");
    CHECK(editor_command(&editor, "move_abs 1 4") == 0);
    CHECK(editor_command(&editor, "break_line") == 0);
    text_is(&editor, "  a\nb", "break_line");
    CHECK(editor.view.line == 1 && editor.view.column == 0);
    editor_free(&editor);

    /* Overwrite mode, a language which is not smart: first column below. */
    start(&editor, "text", "xy\nz");
    CHECK(editor_command(&editor, "insert_mode 0") == 0);
    CHECK(editor_command(&editor, "move_abs 1 2") == 0);
    CHECK(editor_command(&editor, "indent::enter_key") == 0);
    text_is(&editor, "xy\nz", "overwrite enter in text");
    CHECK(editor.view.line == 1 && editor.view.column == 0);
    editor_free(&editor);

    /* Overwrite mode, a smart language: a new line after the end. */
    start(&editor, "c", "if (x) {");
    CHECK(editor_command(&editor, "insert_mode 0") == 0);
    CHECK(editor_command(&editor, "move_abs 1 3") == 0);
    CHECK(editor_command(&editor, "indent::enter_key") == 0);
    text_is(&editor, "if (x) {\n   ", "overwrite enter in c");
    CHECK(editor.view.line == 1 && editor.view.column == 3);
    editor_free(&editor);

    /* A line of blanks is made empty. */
    start(&editor, "c", "x;\n    ");
    CHECK(editor_command(&editor, "move_abs 2 5") == 0);
    CHECK(editor_command(&editor, "indent::enter_key") == 0);
    text_is(&editor, "x;\n\n", "enter on a line of blanks");
    editor_free(&editor);

    /* The electric fix: only for an electric key of a smart language. */
    start(&editor, "c", "if (x) {\n      y;\n      }");
    CHECK(editor_command(&editor, "move_abs 3 7") == 0);
    CHECK(number_of(&editor, "indent::fix_electric \"}\"") == 1);
    text_is(&editor, "if (x) {\n      y;\n}", "fix_electric");
    CHECK(number_of(&editor, "indent::fix_electric \"}\"") == 0);
    CHECK(number_of(&editor, "indent::fix_electric \"a\"") == 0);
    CHECK(number_of(&editor, "line_electric 3") == 1);
    CHECK(number_of(&editor, "line_electric 2") == 0);
    CHECK(number_of(&editor, "line_electric 99") == 0);
    editor_free(&editor);
    start(&editor, "text", "  }");
    CHECK(number_of(&editor, "indent::fix_electric \"}\"") == 0);
    editor_free(&editor);
}


/* Expand at a place of a line: the result of the macro, and the cursor. */
static int64_t
expand_at(struct editor *editor, const char *place)
{
    CHECK(editor_command(editor, place) == 0);

    return number_of(editor, "template::expand");
}


static void
test_template_api(void)
{
    struct editor editor;

    /* Not at the end, or in the indent, or not an abbreviation. */
    start(&editor, "c", "  i");
    CHECK(expand_at(&editor, "move_abs 1 3") == 0);
    CHECK(expand_at(&editor, "move_abs 1 1") == 0);
    CHECK(expand_at(&editor, "move_abs 1 4") == 1);
    CHECK(editor.view.line == 0 && editor.view.column == 6);
    editor_free(&editor);
    start(&editor, "c", "i  ");
    CHECK(expand_at(&editor, "move_abs 1 2") == 1);
    CHECK(editor.view.line == 0 && editor.view.column == 4);
    editor_free(&editor);
    start(&editor, "c", "i x");
    CHECK(expand_at(&editor, "move_abs 1 2") == 0);
    CHECK(expand_at(&editor, "move_abs 1 4") == 0);
    text_is(&editor, "i x", "template which must not expand");
    editor_free(&editor);
}


static void
test_template_sequence_area(void)
{
    static const struct {
        const char *language;
        const char *text;
        const char *place;
        const char *first_line;
    } cases[] = {
        { "cobol", "mov", "move_abs 1 4", "       MOVE  TO" },
        { "cobol", "  MOV", "move_abs 1 6", "       MOVE  TO" },
        { "fortran", "pro", "move_abs 1 4", "      PROGRAM " }
    };
    size_t i;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct editor editor;
        char *text;
        size_t length = strlen(cases[i].first_line);

        start(&editor, cases[i].language, cases[i].text);
        CHECK(expand_at(&editor, cases[i].place) == 1);
        text = contents(&editor);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strncmp(text, cases[i].first_line, length) == 0);
            CHECK(text[length] == '\n' || text[length] == '\0');
        }
        free(text);
        editor_free(&editor);
    }
}


/* A language of the test: a fixed form with a number area and the default
 * code column, and templates with a first line which is indented, a backslash, an
 * unknown escape and no place for the cursor. */
static const char tpl_language[] =
    "language tpl\n"
    "extensions tpl\n"
    "tabs 4\n"
    "use-tabs false\n"
    "indent-mode smart\n"
    "sequence-end 6\n"
    "template-keys tab\n"
    "template st\n"
    "    |> top\n"
    "    | next\n"
    "end\n"
    "template bs\n"
    "    | a\\\\b\\qc \\c|\n"
    "end\n"
    "template nc\n"
    "    | plain\n"
    "end\n";


/* An editor whose language files are the real ones and the ones of a
 * directory of the test. */
static void
start_tpl(struct editor *editor, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_error error;

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    tmp_path(dirs[1], PATH_MAX, "", "tpl");
    editor_set_dirs(editor, dirs, 2);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(macro_load_file(editor->engine, "lang_keys.cb", &error) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    view_end_of_buffer(&editor->view);
    CHECK(editor_command(editor, "set_language tpl") == 0);
}


/* Item C212: the escapes of a template, a first line with an indent step,
 * the number area of a language with no code column (it is column 1), a
 * template with no place for the cursor, and an empty buffer. */
static void
test_template_edges(void)
{
    struct editor editor;

    tmp_mkdir("tpl");
    tmp_mkdir("tpl/lang");
    tmp_write("tpl/lang", "tpl.lang", tpl_language, 0);

    /* The first line is indented by a step; the next one is not. */
    start_tpl(&editor, "      st");
    CHECK(expand_at(&editor, "move_abs 1 9") == 1);
    text_is(&editor, "        top\n      next", "template st");
    CHECK(editor.view.line == 1 && editor.view.column == 10);
    editor_free(&editor);

    /* A double backslash is one backslash, another escape keeps its
     * backslash, and \c marks the cursor. */
    start_tpl(&editor, "      bs");
    CHECK(expand_at(&editor, "move_abs 1 9") == 1);
    text_is(&editor, "      a\\b\\qc |", "template bs");
    CHECK(editor.view.line == 0 && editor.view.column == 13);
    editor_free(&editor);

    /* Without a mark the cursor goes to the end of the text. */
    start_tpl(&editor, "      nc");
    CHECK(expand_at(&editor, "move_abs 1 9") == 1);
    text_is(&editor, "      plain", "template nc");
    CHECK(editor.view.line == 0 && editor.view.column == 11);
    editor_free(&editor);

    /* In the number area, with no column for the code, the text starts at
     * the first column. */
    start_tpl(&editor, "bs");
    CHECK(expand_at(&editor, "move_abs 1 3") == 1);
    text_is(&editor, "a\\b\\qc |", "template in the number area");
    editor_free(&editor);

    /* An empty buffer has no line to expand. */
    start(&editor, "c", "");
    CHECK(expand_at(&editor, "move_abs 1 1") == 0);
    text_is(&editor, "", "template in an empty buffer");
    editor_free(&editor);

    /* A buffer with no language (no data file of a language at all) has no
     * template; the module is loaded first, with the real directory. */
    start(&editor, "c", "i");
    CHECK(expand_at(&editor, "move_abs 1 2") == 1);
    CHECK(editor_command(&editor, "undo 1") == 0);
    {
        char dirs[EDITOR_DIRS][PATH_MAX];

        tmp_path(dirs[0], PATH_MAX, "", "tpl");
        editor_set_dirs(&editor, dirs, 1);
    }
    CHECK(expand_at(&editor, "move_abs 1 2") == 0);
    text_is(&editor, "i", "template without a language");
    editor_free(&editor);

}


/* ---- The speed of the rules which are macros ---- */

/* The time in milliseconds of a clock which never goes back. */
static long
milliseconds(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}


/*
 * A comment block of 200 lines, in both forms, and 50 expansions of a
 * template must not take a time which a person notices.  The limits are
 * loose, so that a debug build on a busy machine passes; the times are
 * printed so that a release build can be measured.
 */
static void
test_rule_speed(void)
{
    struct editor editor;
    char text[200 * 9 + 1];
    long begin;
    long block_ms;
    long lines_ms;
    long template_ms;
    size_t i;

    for (i = 0; i < 200; i++) {
        memcpy(text + i * 9, "  x = 1;\n", 9);
    }
    text[200 * 9] = '\0';
    start(&editor, "c", text);
    begin = milliseconds();
    CHECK(number_of(&editor, "lang_comment::block 1 200") == 202);
    CHECK(number_of(&editor, "lang_comment::unblock 1 202") == 2);
    block_ms = milliseconds() - begin;
    editor_free(&editor);

    start(&editor, "python", text);
    begin = milliseconds();
    CHECK(number_of(&editor, "lang_comment::block 1 200") == 200);
    CHECK(number_of(&editor, "lang_comment::unblock 1 200") == 200);
    lines_ms = milliseconds() - begin;
    editor_free(&editor);

    start(&editor, "c", "i");
    begin = milliseconds();
    for (i = 0; i < 50; i++) {
        CHECK(editor_command(&editor, "move_abs 1 2") == 0);
        CHECK(number_of(&editor, "template::expand") == 1);
        CHECK(editor_command(&editor, "undo 1") == 0);
    }
    template_ms = milliseconds() - begin;
    editor_free(&editor);
    printf("comment block of 200 lines (block form): %ld ms\n", block_ms);
    printf("comment block of 200 lines (line marks): %ld ms\n", lines_ms);
    printf("50 expansions of a template: %ld ms\n", template_ms);
    CHECK(block_ms < 2000);
    CHECK(lines_ms < 2000);
    CHECK(template_ms < 2000);
}


/* ---- The model test ---- */

/* The programs of a tiny grammar are written already indented as the
 * engine indents them; unindenting every line and indenting again, or
 * giving every line another indent first, must give the same text back, and
 * sliding in and out must keep the text itself. */

struct flavor {
    const char *language;
    size_t step;
    const char *open[3];
    const char *middle;
    const char *close;
    const char *simple[4];
    const char *hazard[3];
    int calls;
    int comments;
    int unbraced;
    int use_tabs;
};

static const struct flavor flavors[] = {
    { "c", 3, { "if (c) {", "while (c) {", "for (;;) {" }, "} else {", "}",
      { "x();", "y = 1;", "return;", "z = foo(a, b);" },
      { "s = \"{\";", "c = '}';", "// }" }, 1, 1, 1, 0 },
    { "shell", 4, { "if c; then", "while c; do", "for i in a b; do" }, "else",
      NULL, { "echo x", "x=1", "exit", "y=\"$(foo)\"" },
      { "s='fi'", "# done", "echo \"fi\"" }, 0, 0, 0, 0 },
    { "json", 2, { "\"a\": {", "\"b\": [", "{" }, NULL, "}",
      { "\"k\": 1,", "\"s\": \"}\",", "\"t\": true,", "\"n\": null," },
      { "\"x\": \"]\",", "\"y\": \"{\",", "\"z\": 1" }, 0, 0, 0, 0 },
    { "xml", 2, { "<a>", "<b x=\"1\">", "<c>" }, NULL, "</>",
      { "<d/>", "text", "<e x=\"y\"/>", "<f>t</f>" },
      { "<!-- <g> -->", "<h/>", "t" }, 0, 0, 0, 0 },
    { "rust", 4, { "if c {", "while c {", "loop {" }, "} else {", "}",
      { "x();", "let y = 1;", "return;", "z(a, b);" },
      { "let s = \"{\";", "let c = '}';", "// }" }, 1, 0, 0, 0 },
    { "go", 4, { "if c {", "for {", "switch c {" }, "} else {", "}",
      { "x()", "y := 1", "return", "z(a, b)" },
      { "s := \"{\"", "c := '}'", "// }" }, 1, 0, 0, 1 }
};


struct generator {
    unsigned long seed;
    char *text;
    size_t length;
    size_t capacity;
    const struct flavor *flavor;
    size_t budget;
};


static unsigned long
random_of(struct generator *g, unsigned long range)
{
    g->seed = g->seed * 1103515245UL + 12345UL;

    return (g->seed >> 16) % range;
}


static void
put(struct generator *g, size_t depth_columns, const char *line)
{
    size_t need = depth_columns + strlen(line) + 2;

    if (g->length + need >= g->capacity) {
        g->capacity = (g->capacity + need) * 2;
        g->text = realloc(g->text, g->capacity);
    }
    if (g->flavor->use_tabs != 0) {
        memset(g->text + g->length, '\t', depth_columns / 4);
        g->length += depth_columns / 4;
        depth_columns %= 4;
    }
    memset(g->text + g->length, ' ', depth_columns);
    g->length += depth_columns;
    memcpy(g->text + g->length, line, strlen(line));
    g->length += strlen(line);
    g->text[g->length] = '\n';
    g->length++;
}


static void
make_block(struct generator *g, size_t depth, size_t limit)
{
    const struct flavor *f = g->flavor;
    size_t step = f->step;
    size_t count = 1 + random_of(g, 5);
    size_t i;

    for (i = 0; i < count && g->budget > 0; i++) {
        unsigned long kind = random_of(g, 12);

        g->budget--;
        if (kind < 3 || depth >= limit) {
            put(g, depth * step, f->simple[random_of(g, 4)]);
        } else if (kind < 5) {
            const char *open = f->open[random_of(g, 3)];

            put(g, depth * step, open);
            make_block(g, depth + 1, limit);
            if (f->middle != NULL && open == f->open[0] &&
                random_of(g, 3) == 0) {
                put(g, depth * step, f->middle);
                make_block(g, depth + 1, limit);
            }
            if (strcmp(f->language, "xml") == 0) {
                /* The closing tag is made from the opening tag. */
                char tag[32];
                size_t n = 0;
                const char *p = open + 1;

                while (*p != '\0' && *p != ' ' && *p != '>' && n < 20) {
                    tag[n] = *p;
                    n++;
                    p++;
                }
                tag[n] = '\0';
                {
                    char closing[48];

                    snprintf(closing, sizeof closing, "</%s>", tag);
                    put(g, depth * step, closing);
                }
            } else if (strcmp(f->language, "shell") == 0) {
                put(g, depth * step, strncmp(open, "if", 2) == 0 ? "fi" :
                    "done");
            } else if (strcmp(f->language, "json") == 0) {
                put(g, depth * step, open[0] == '"' && open[3] == '[' ?
                    "]," : "},");
            } else {
                put(g, depth * step, f->close);
            }
        } else if (kind < 7) {
            put(g, depth * step, f->hazard[random_of(g, 3)]);
        } else if (kind < 8 && f->calls != 0) {
            char call[64];

            snprintf(call, sizeof call, "foo(a%lu,", random_of(g, 100));
            put(g, depth * step, call);
            put(g, depth * step + 4, "b);");
        } else if (kind < 9 && f->unbraced != 0) {
            put(g, depth * step, "if (c)");
            put(g, (depth + 1) * step, f->simple[random_of(g, 4)]);
        } else if (kind < 10 && f->comments != 0) {
            put(g, depth * step, "/* a {");
            put(g, depth * step + 1, "* b }");
            put(g, depth * step + 1, "*/");
        } else {
            put(g, depth * step, f->simple[random_of(g, 4)]);
        }
    }
}


/* The text of a program, as the engine indents it; a block closes with the
 * closing line of its own kind.  The "json" flavor wraps in braces. */
static char *
make_program(const struct flavor *flavor, unsigned long seed, size_t lines,
             size_t limit)
{
    struct generator g;
    size_t base = 0;

    memset(&g, 0, sizeof g);
    g.seed = seed;
    g.flavor = flavor;
    g.budget = lines;
    if (strcmp(flavor->language, "json") == 0) {
        put(&g, 0, "{");
        base = 1;
    } else if (strcmp(flavor->language, "xml") == 0) {
        put(&g, 0, "<r>");
        base = 1;
    } else if (strcmp(flavor->language, "c") == 0) {
        put(&g, 0, "int");
        put(&g, 0, "f(void)");
        put(&g, 0, "{");
        base = 1;
    } else if (strcmp(flavor->language, "rust") == 0 ||
               strcmp(flavor->language, "go") == 0) {
        put(&g, 0, strcmp(flavor->language, "go") == 0 ? "func f() {" :
            "fn f() {");
        base = 1;
    }
    do {
        make_block(&g, base, limit);
    } while (g.budget > 0);
    if (strcmp(flavor->language, "json") == 0) {
        put(&g, 0, "}");
    } else if (strcmp(flavor->language, "xml") == 0) {
        put(&g, 0, "</r>");
    } else if (base != 0) {
        put(&g, 0, "}");
    }
    g.text[g.length] = '\0';

    return g.text;
}


/* The lines of a text, each as a pointer into a copy. */
static size_t
count_lines(const char *text)
{
    size_t n = 0;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\n') {
            n++;
        }
    }

    return n;
}


/* The text with all white space at the start of the lines taken away. */
static char *
stripped(const char *text)
{
    char *out = malloc(strlen(text) + 1);
    size_t used = 0;
    int at_start = 1;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\n') {
            at_start = 1;
        } else if (at_start != 0 && (text[i] == ' ' || text[i] == '\t')) {
            continue;
        } else {
            at_start = 0;
        }
        out[used] = text[i];
        used++;
    }
    out[used] = '\0';

    return out;
}


static void
indent_all(struct editor *editor, size_t lines)
{
    size_t l;
    char command[48];

    for (l = 1; l <= lines; l++) {
        snprintf(command, sizeof command, "indent_line %lu",
                 l);
        CHECK(editor_command(editor, command) == 0);
    }
}


static void
test_model(size_t seeds, size_t lines, size_t limit, int check_slide)
{
    size_t f;
    size_t seed;

    for (f = 0; f < sizeof flavors / sizeof flavors[0]; f++) {
        for (seed = 1; seed <= seeds; seed++) {
            char *program = make_program(&flavors[f], seed * 7919 + f, lines,
                                         limit);
            size_t n = count_lines(program);
            char *plain = stripped(program);
            struct editor editor;
            char where[96];
            size_t l;
            char command[64];
            char *got;
            char *got_plain;
            unsigned long mix = seed * 31 + f;

            snprintf(where, sizeof where, "model %s seed %lu",
                     flavors[f].language, seed);
            start(&editor, flavors[f].language, program);
            classic_braces(&editor, flavors[f].language);

            /* The program as it is, indented again, stays the same. */
            indent_all(&editor, n);
            if (text_is(&editor, program, where) == 0) {
                printf("  program:\n%s", program);
            }

            /* Every line with another indent, then indented again. */
            for (l = 1; l <= n; l++) {
                mix = mix * 1103515245UL + 12345UL;
                snprintf(command, sizeof command, "set_indent %lu %lu",
                         l, (mix >> 16) % 23);
                CHECK(editor_command(&editor, command) == 0);
            }
            got = contents(&editor);
            got_plain = stripped(got);
            CHECK_TEXT(got_plain, plain);
            free(got);
            free(got_plain);
            indent_all(&editor, n);
            text_is(&editor, program, where);

            /* Unindented to the first column, then indented again. */
            for (l = 1; l <= n; l++) {
                snprintf(command, sizeof command, "set_indent %lu 0",
                         l);
                CHECK(editor_command(&editor, command) == 0);
            }
            got = contents(&editor);
            CHECK_TEXT(got, plain);
            free(got);
            indent_all(&editor, n);
            text_is(&editor, program, where);

            if (check_slide != 0 && flavors[f].calls == 0 &&
                flavors[f].comments == 0) {
                snprintf(command, sizeof command,
                         "indent::slide_lines_in 1 %lu", n);
                CHECK(editor_command(&editor, command) == 0);
                got = contents(&editor);
                got_plain = stripped(got);
                CHECK_TEXT(got_plain, plain);
                free(got);
                free(got_plain);
                snprintf(command, sizeof command,
                         "indent::slide_lines_out 1 %lu", n);
                CHECK(editor_command(&editor, command) == 0);
                text_is(&editor, program, where);
            }
            editor_free(&editor);
            free(program);
            free(plain);
        }
    }
}


/* A big file: tens of thousands of lines. */
static void
test_big(void)
{
    char *program = make_program(&flavors[0], 99, 40000, 8);
    size_t n = count_lines(program);
    struct editor editor;
    char command[64];

    CHECK(n > 40000);
    start(&editor, "c", program);
    classic_braces(&editor, "c");
    indent_all(&editor, n);
    text_is(&editor, program, "big C file indented again");
    snprintf(command, sizeof command, "lang_comment::block 1 %lu", n);
    CHECK(editor_command(&editor, command) == 0);
    snprintf(command, sizeof command, "lang_comment::unblock 1 %lu",
             n);
    CHECK(editor_command(&editor, command) == 0);
    text_is(&editor, program, "big C file after comment and uncomment");
    editor_free(&editor);
    free(program);

    program = make_program(&flavors[1], 98, 40000, 8);
    n = count_lines(program);
    CHECK(n > 40000);
    start(&editor, "shell", program);
    snprintf(command, sizeof command, "indent::slide_lines_in 1 %lu", n);
    CHECK(editor_command(&editor, command) == 0);
    snprintf(command, sizeof command, "indent::slide_lines_out 1 %lu", n);
    CHECK(editor_command(&editor, command) == 0);
    text_is(&editor, program, "big shell file after slide in and out");
    editor_free(&editor);
    free(program);
}


/* The Tab key follows the use-tabs of the language (C142): blanks when it
 * is false, a tab character when it is true.  A call of use_tab_char changes
 * the buffer afterwards, and the parameters given again set it anew. */
static void
test_tab_follows_use_tabs(void)
{
    struct editor editor;

    start(&editor, "c", "");
    type(&editor, "\t");
    text_is(&editor, "   ", "use-tabs false: blanks (c)");
    editor_free(&editor);

    start(&editor, "python", "");
    type(&editor, "\t");
    text_is(&editor, "    ", "use-tabs false: blanks (python)");
    editor_free(&editor);

    start(&editor, "text", "");
    type(&editor, "\t");
    text_is(&editor, "\t", "use-tabs true: tab character (text)");
    editor_free(&editor);

    start(&editor, "go", "");
    type(&editor, "\t");
    text_is(&editor, "\t", "use-tabs true: tab character (go)");
    editor_free(&editor);

    /* A later call of use_tab_char still changes the buffer. */
    start(&editor, "c", "");
    CHECK(editor_command(&editor, "use_tab_char \"y\"") == 0);
    type(&editor, "\t");
    text_is(&editor, "\t", "use_tab_char y after c");
    editor_free(&editor);

    start(&editor, "text", "");
    CHECK(editor_command(&editor, "use_tab_char \"n\"") == 0);
    type(&editor, "\t");
    text_is(&editor, "        ", "use_tab_char n after text");
    editor_free(&editor);

    /* A parameter changed by a command, and the parameters applied again,
     * give the buffer the setting of the language anew. */
    start(&editor, "c", "");
    CHECK(editor_command(&editor, "language_param c use-tabs \"true\"") == 0);
    type(&editor, "\t");
    text_is(&editor, "\t", "use-tabs set true for c");
    CHECK(editor_command(&editor, "language_param c use-tabs \"false\"") ==
          0);
    CHECK(editor_command(&editor, "use_tab_char \"y\"") == 0);
    CHECK(editor_command(&editor, "reapply_language") == 0);
    type(&editor, "\t");
    text_is(&editor, "\t   ", "reapply_language: blanks again");
    editor_free(&editor);
}


static const struct key_case brace_cases[] = {
    { "c", "", "if (x)\n{", "if (x)\n{" },
    { "c", "", "if (x)\n{\ny();\n}", "if (x)\n{\n   y();\n}" },
    { "java", "", "if (x)\n{", "if (x)\n{" },
    { "javascript", "", "if (x)\n{", "if (x)\n{" },
    { "d", "", "if (x)\n{", "if (x)\n{" },
    { "dart", "", "if (x)\n{", "if (x)\n{" },
    { "php", "", "if (x)\n{", "if (x)\n{" },
    { "csharp", "", "if (x)\n{", "if (x)\n{" },
    { "swift", "", "if (x)\n{", "if (x)\n{" },
    { "r", "", "if (x)\n{", "if (x)\n{" },
    { "zig", "", "if (x)\n{", "if (x)\n{" },
    { "perl", "", "if (x)\n{", "if (x)\n{" },
    { "powershell", "", "if (x)\n{", "if (x)\n{" },
    { "cb", "", "if (x)\n{", "if (x)\n{" },
};


/* The indent in constructs which went wrong (item C140): a bracket which
 * closes in the middle of a later line, a tag which ends on a later line, a
 * directive with a string, a string of several lines, the parts of Ada and
 * Eiffel.  The keys are typed without indent; the text is what the rules
 * give. */
static const struct key_case c140_cases[] = {
    { "json", "", "{\n\"a\": [\n1,\n2],\n\"b\": 1\n}",
      "{\n  \"a\": [\n    1,\n    2],\n  \"b\": 1\n}" },
    { "cb", "", "void f(void)\n{\nlist l = {\n1,\n2 };\ny();\nz();\n}",
      "void f(void)\n{\n    list l = {\n        1,\n        2 };\n"
      "    y();\n    z();\n}" },
    { "cb", "", "void f(void)\n{\nx();\n#include \"a.cb\"\ny();\nz();\n}",
      "void f(void)\n{\n    x();\n#include \"a.cb\"\n    y();\n    z();\n}" },
    { "html", "", "<div>\n<img src=\"a\"\nalt=\"b\"\n/>\n<p>x</p>\ny",
      "<div>\n  <img src=\"a\"\n    alt=\"b\"\n    />\n  <p>x</p>\n  y" },
    { "xml", "", "<a>\n<b x=\"1\"\ny=\"2\"\n/>\n<c/>\nd",
      "<a>\n  <b x=\"1\"\n    y=\"2\"\n    />\n  <c/>\n  d" },
    { "html", "", "<div>\n<br\n>\n<p\nclass=\"a\">\nx\n</p>\ny",
      "<div>\n  <br\n    >\n  <p\n    class=\"a\">\n    x\n  </p>\n  y" },
    { "python", "", "def f():\nif a:\nx = \"\"\"a\n  b\"\"\"\ny = 1\nz = 2",
      "def f():\n    if a:\n        x = \"\"\"a\n  b\"\"\"\n        y = 1\n"
      "        z = 2" },
    { "shell", "", "f() {\nx=\"a\n  b\"\ny=1\nz=2\n}",
      "f() {\n    x=\"a\n  b\"\n    y=1\n    z=2\n}" },
    { "ada", "", "package body Pk is\nprocedure Outer is\n"
      "procedure Inner is\nbegin\nnull;\nend Inner;\nbegin\nInner;\n"
      "end Outer;\nend Pk;\nx;",
      "package body Pk is\n   procedure Outer is\n      procedure Inner is\n"
      "      begin\n         null;\n      end Inner;\n   begin\n"
      "      Inner;\n   end Outer;\nend Pk;\nx;" },
    { "ada", "", "package Pk is\nprocedure P;\nend Pk;\nx;",
      "package Pk is\n   procedure P;\nend Pk;\nx;" },
    { "ada", "", "package body Pk is\nX : Integer;\nbegin\nnull;\nend Pk;\nx;",
      "package body Pk is\n   X : Integer;\nbegin\n   null;\nend Pk;\nx;" },
    { "ada", "", "package Pk is new G (T);\nx;", "package Pk is new G (T);\nx;" },
    { "eiffel", "", "class A\nfeature\nf\nrequire\nok\nlocal\nx: T\ndo\ny\n"
      "end\ng\ndo\nz\nend\nend\nx",
      "class A\nfeature\n\tf\n\t\trequire\n\t\t\tok\n\t\tlocal\n\t\t\tx: T\n"
      "\t\tdo\n\t\t\ty\n\t\tend\n\tg\n\t\tdo\n\t\t\tz\n\t\tend\nend\nx" }
};


/* A brace which is no block has no brace number: with indent-open-brace
 * true the lines of an Eiffel set or a Verilog concatenation stay where
 * they are with false. */
static void
test_c140_braces(void)
{
    static const struct {
        const char *language;
        const char *text;
    } samples[] = {
        { "eiffel", "class A\nfeature\n\tf\n\t\tdo\n\t\t\tx :=\n\t\t\t{\n"
          "\t\t\t\ta\n\t\t\t}\n\t\t\ty\n\t\tend\nend\n" },
        { "verilog", "module m;\n  assign x =\n    {\n    a,\n    b\n  };\n"
          "  assign y = 1;\nendmodule\n" }
    };
    size_t i;

    for (i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        size_t value;

        for (value = 0; value < 2; value++) {
            struct editor editor;
            char command[96];
            size_t lines = 0;
            size_t k;
            char where[96];

            start(&editor, samples[i].language, "");
            snprintf(command, sizeof command,
                     "language_param %s indent-open-brace \"%s\"",
                     samples[i].language, value == 0 ? "false" : "true");
            CHECK(editor_command(&editor, command) == 0);
            CHECK(buffer_load_bytes(editor.buffer, samples[i].text,
                                    strlen(samples[i].text)) == 0);
            for (k = 0; samples[i].text[k] != '\0'; k++) {
                if (samples[i].text[k] == '\n') {
                    lines++;
                }
            }
            for (k = 1; k <= lines; k++) {
                snprintf(command, sizeof command, "indent_line %lu", k);
                CHECK(editor_command(&editor, command) == 0);
            }
            snprintf(where, sizeof where, "c140 braces %s open %lu",
                     samples[i].language, value);
            text_is(&editor, samples[i].text, where);
            editor_free(&editor);
        }
    }
}


/* A line typed in the middle of a text is moved into place by Enter as it is
 * by the reindent: "repeat" and "endcase" of Forth, typed in a gap. */
static void
test_forth_closers(void)
{
    static const char *const texts[] = {
        ": f\n    begin\n        dup\n    while\n        1-\n\n: g\n    1 ;",
        ": f\n    case\n        1 of 2 endof\n        3\n\n: g\n    1 ;"
    };
    static const char *const typed[] = { "  repeat\n", "endcase\n" };
    static const char *const after[] = {
        ": f\n    begin\n        dup\n    while\n        1-\n    repeat\n"
        "    \n: g\n    1 ;",
        ": f\n    case\n        1 of 2 endof\n        3\n    endcase\n"
        "    \n: g\n    1 ;"
    };
    size_t i;

    for (i = 0; i < 2; i++) {
        struct editor editor;
        char where[64];

        start(&editor, "forth", texts[i]);
        CHECK(editor_command(&editor, i == 0 ? "goto_line 6" :
                             "goto_line 5") == 0);
        editor_key(&editor, "End", "", 0);
        type(&editor, typed[i]);
        snprintf(where, sizeof where, "forth closer %lu", i);
        text_is(&editor, after[i], where);
        editor_free(&editor);
    }
}


/* The text of Forth typed with Enter has the indent which the reindent of
 * the same lines gives (the texts have no comment over lines). */
static void
test_forth_typed_equals_reindent(void)
{
    static const char *const texts[] = {
        ": f\nbegin\ndup\nwhile\ndup if\n1\nelse\n2\nthen\n1-\nrepeat ;\n",
        ": f\ncase\n1 of\nbegin\n1 while\nrepeat\nendof\n2 of 3 endof\n4\n"
        "endcase ;\n",
        ": f\nbegin\ncase\n1 of 2 endof\nendcase\ndup\nwhile\nbegin\n"
        "1 until\nrepeat ;\n",
        ": f\n0 do\nbegin\ndup\nwhile\nrepeat\nloop ;\n",
        ": f\nbegin\ns\" a repeat\" type\nwhile\nrepeat\n;\n",
        ": f\nbegin\ndup\nwhile\n1-\nrepeat\n;\n: g\ncase\nendcase\n;\n"
    };
    size_t i;

    for (i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        struct editor typed;
        struct editor reindented;
        char where[64];
        char *got;

        start(&typed, "forth", "");
        type(&typed, texts[i]);
        got = contents(&typed);
        start(&reindented, "forth", texts[i]);
        CHECK(editor_command(&reindented, "indent::indent_lines 1 20") == 0);
        snprintf(where, sizeof where, "forth typed text %lu", i);
        text_is(&reindented, got != NULL ? got : "", where);
        free(got);
        editor_free(&typed);
        editor_free(&reindented);
    }
}


int
main(void)
{
    if (tmp_make_root("tind") != 0) {
        return 1;
    }
    run_key_cases("c", c_cases, sizeof c_cases / sizeof c_cases[0]);
    run_key_cases("python", python_cases,
                  sizeof python_cases / sizeof python_cases[0]);
    run_key_cases("shell", shell_cases,
                  sizeof shell_cases / sizeof shell_cases[0]);
    run_key_cases("other", other_cases,
                  sizeof other_cases / sizeof other_cases[0]);
    run_key_cases("script", script_cases,
                  sizeof script_cases / sizeof script_cases[0]);
    run_key_cases("eiffel", eiffel_cases,
                  sizeof eiffel_cases / sizeof eiffel_cases[0]);
    run_key_cases("r", r_cases, sizeof r_cases / sizeof r_cases[0]);
    run_key_cases("verilog", verilog_cases,
                  sizeof verilog_cases / sizeof verilog_cases[0]);
    run_key_cases("hdl", hdl_cases, sizeof hdl_cases / sizeof hdl_cases[0]);
    run_key_cases("vhdl", vhdl_cases,
                  sizeof vhdl_cases / sizeof vhdl_cases[0]);
    run_key_cases("template", template_cases,
                  sizeof template_cases / sizeof template_cases[0]);
    run_key_cases("tab", tab_cases, sizeof tab_cases / sizeof tab_cases[0]);
    run_key_cases("six", six_cases, sizeof six_cases / sizeof six_cases[0]);
    run_key_cases("brace", brace_cases,
                  sizeof brace_cases / sizeof brace_cases[0]);
    test_blocks();
    test_forth_closers();
    test_forth_typed_equals_reindent();
    test_numbers();
    test_enter_edges();
    test_tab_follows_use_tabs();
    run_key_cases("c140", c140_cases,
                  sizeof c140_cases / sizeof c140_cases[0]);
    test_c140_braces();
    test_template_api();
    test_template_sequence_area();
    test_template_edges();
    test_rule_speed();
    test_model(40, 30, 4, 1);
    test_big();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_indent: %d failures\n", failures);

        return 1;
    }
    printf("test_indent: all checks passed\n");

    return 0;
}
