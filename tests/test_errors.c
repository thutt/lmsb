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
 * Unit test of the error list and the parser of the output of tools
 * (src/errors.c) with the real format files of macros/tools: recorded sample
 * outputs of gcc and clang, make (the directories which it enters and
 * leaves), python (a traceback and a syntax error), rust, go and the macro
 * compiler of lmsb; the list with next, previous and first; the kinds; the
 * warnings only mode; names with UTF-8 and bytes which are not UTF-8; long
 * lines; and the loader of the format files with every mistake it reports.
 * No display is needed, nothing waits and nothing depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "errors.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static const char *const formats[] = {
    "lmsbcb", "gcc", "go", "make", "python", "rust"
};


/* Read a whole file; a block from malloc, or NULL. */
static char *
read_whole(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *text = malloc(100000);

    if (stream == NULL || text == NULL) {
        if (stream != NULL) {
            fclose(stream);
        }
        free(text);

        return NULL;
    }
    *length = fread(text, 1, 99999, stream);
    fclose(stream);
    text[*length] = '\0';

    return text;
}


/* Load the format files of the project into a parser. */
static void
load_formats(struct error_parser *parser)
{
    size_t i;

    error_parser_init(parser);
    for (i = 0; i < sizeof formats / sizeof formats[0]; i++) {
        char path[600];
        char message[300];
        size_t length = 0;
        char *text;

        snprintf(path, sizeof path, "%s/tools/%s.fmt", LMSB_MACROS_SOURCE,
                 formats[i]);
        text = read_whole(path, &length);
        CHECK(text != NULL);
        if (text != NULL) {
            int rc = error_parser_load(parser, path, text, length, message,
                                       sizeof message);

            if (rc != 0) {
                printf("FAILED: %s\n", message);
                failures++;
            }
            free(text);
        }
    }
}


/* Feed text, line by line, to a parser. */
static void
parse_text(struct error_parser *parser, struct error_list *list,
           const char *base, int warnings_only, const char *text)
{
    size_t number = 0;

    CHECK(error_parser_start(parser, base, warnings_only) == 0);
    while (*text != '\0') {
        size_t length = strcspn(text, "\n");
        char line[ERROR_LINE_MAX + 100];

        if (length >= sizeof line) {
            length = sizeof line - 1;
        }
        memcpy(line, text, length);
        line[length] = '\0';
        CHECK(error_parser_line(parser, list, line, number) == 0);
        number++;
        text += length;
        if (*text == '\n') {
            text++;
        }
    }
}


static void
check_entry(const struct error_list *list, size_t index, const char *file,
            size_t line, size_t column, enum error_kind kind,
            const char *text)
{
    const struct error_entry *entry;

    if (index >= list->count) {
        printf("FAILED: entry %zu is missing (%zu entries)\n", index,
               list->count);
        failures++;

        return;
    }
    entry = &list->entry[index];
    if (strcmp(entry->file, file) != 0 || entry->line != line ||
        entry->column != column || entry->kind != kind ||
        strcmp(entry->text, text) != 0) {
        printf("FAILED: entry %zu is %s:%zu:%zu %s \"%s\", wanted %s:%zu:%zu "
               "%s \"%s\"\n", index, entry->file, entry->line, entry->column,
               error_kind_name(entry->kind), entry->text, file, line, column,
               error_kind_name(kind), text);
        failures++;
    }
}


static void
check_counts(const struct error_list *list, size_t errors, size_t warnings,
             size_t notes)
{
    CHECK(list->found[ERROR_KIND_ERROR] == errors);
    CHECK(list->found[ERROR_KIND_WARNING] == warnings);
    CHECK(list->found[ERROR_KIND_NOTE] == notes);
}


static void
test_gcc(void)
{
    struct error_parser parser;
    struct error_list list;

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/work/proj", 0,
               "main.c: In function 'main':\n"
               "main.c:5:9: warning: unused variable 'x' [-Wunused-variable]\n"
               "    5 |     int x;\n"
               "      |         ^\n"
               "main.c:7:5: error: 'y' undeclared (first use in this "
               "function)\n"
               "main.c:7:5: note: each undeclared identifier is reported "
               "only once\n"
               "In file included from a.h:3,\n"
               "                 from main.c:1:\n"
               "b.h:10:1: fatal error: no such file: No such file or "
               "directory\n"
               "foo.c:12: error: old style without a column\n"
               "foo.c:13: warning: old style warning\n"
               "foo.c:30: undefined reference to `bar'\n"
               "foo.c:31: multiple definition of `baz'\n"
               "clang.c:3:7: remark: something remarked\n"
               "clang.c:4:1: info: some information\n"
               "compilation terminated.\n"
               "make: *** [Makefile:4: all] Error 1\n"
               "\n");
    CHECK(list.count == 10);
    check_entry(&list, 0, "/work/proj/main.c", 5, 9, ERROR_KIND_WARNING,
                "unused variable 'x' [-Wunused-variable]");
    check_entry(&list, 1, "/work/proj/main.c", 7, 5, ERROR_KIND_ERROR,
                "'y' undeclared (first use in this function)");
    check_entry(&list, 2, "/work/proj/main.c", 7, 5, ERROR_KIND_NOTE,
                "each undeclared identifier is reported only once");
    check_entry(&list, 3, "/work/proj/b.h", 10, 1, ERROR_KIND_ERROR,
                "no such file: No such file or directory");
    check_entry(&list, 4, "/work/proj/foo.c", 12, 0, ERROR_KIND_ERROR,
                "old style without a column");
    check_entry(&list, 5, "/work/proj/foo.c", 13, 0, ERROR_KIND_WARNING,
                "old style warning");
    check_entry(&list, 6, "/work/proj/foo.c", 30, 0, ERROR_KIND_ERROR,
                "undefined reference to `bar'");
    check_entry(&list, 7, "/work/proj/foo.c", 31, 0, ERROR_KIND_ERROR,
                "multiple definition of `baz'");
    check_entry(&list, 8, "/work/proj/clang.c", 3, 7, ERROR_KIND_NOTE,
                "something remarked");
    check_entry(&list, 9, "/work/proj/clang.c", 4, 1, ERROR_KIND_NOTE,
                "some information");
    CHECK(list.entry[0].output_line == 1);
    CHECK(list.entry[1].output_line == 4);
    CHECK(list.entry[3].output_line == 8);
    check_counts(&list, 5, 2, 3);
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_absolute_and_relative_names(void)
{
    struct error_parser parser;
    struct error_list list;

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/work/proj/src", 0,
               "/usr/include/stdio.h:5:1: error: absolute\n"
               "./a.c:1:1: error: dot\n"
               "../inc/h.h:2:3: error: parent\n"
               "sub/dir/../b.c:4:4: error: inside\n"
               "///x//y.c:1:1: error: slashes\n");
    check_entry(&list, 0, "/usr/include/stdio.h", 5, 1, ERROR_KIND_ERROR,
                "absolute");
    check_entry(&list, 1, "/work/proj/src/a.c", 1, 1, ERROR_KIND_ERROR, "dot");
    check_entry(&list, 2, "/work/proj/inc/h.h", 2, 3, ERROR_KIND_ERROR,
                "parent");
    check_entry(&list, 3, "/work/proj/src/sub/b.c", 4, 4, ERROR_KIND_ERROR,
                "inside");
    check_entry(&list, 4, "/x/y.c", 1, 1, ERROR_KIND_ERROR, "slashes");
    error_list_free(&list);

    /* No base: the names stay relative. */
    error_list_init(&list);
    parse_text(&parser, &list, NULL, 0,
               "a.c:1:1: error: plain\n./b.c:2:2: error: dot\n"
               "../c.c:3:3: error: up\n");
    check_entry(&list, 0, "a.c", 1, 1, ERROR_KIND_ERROR, "plain");
    check_entry(&list, 1, "b.c", 2, 2, ERROR_KIND_ERROR, "dot");
    check_entry(&list, 2, "../c.c", 3, 3, ERROR_KIND_ERROR, "up");
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_make_directories(void)
{
    struct error_parser parser;
    struct error_list list;

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/base", 0,
               "make[1]: Entering directory '/home/u/proj/src'\n"
               "gcc -c x.c\n"
               "x.c:3:1: error: expected ';' before '}' token\n"
               "make[2]: Entering directory `/home/u/proj/src/lib'\n"
               "lib.c:9:2: warning: implicit declaration of function 'f'\n"
               "../inc/h.h:1:1: error: in inc\n"
               "make[2]: Leaving directory `/home/u/proj/src/lib'\n"
               "y.c:4:4: error: stray\n"
               "make[1]: Leaving directory '/home/u/proj/src'\n"
               "z.c:1:1: error: after leave\n"
               "Makefile:12: *** missing separator.  Stop.\n"
               "make[3]: Leaving directory '/never/entered'\n"
               "w.c:2:2: error: too many leaves\n");
    CHECK(list.count == 7);
    check_entry(&list, 0, "/home/u/proj/src/x.c", 3, 1, ERROR_KIND_ERROR,
                "expected ';' before '}' token");
    check_entry(&list, 1, "/home/u/proj/src/lib/lib.c", 9, 2,
                ERROR_KIND_WARNING, "implicit declaration of function 'f'");
    check_entry(&list, 2, "/home/u/proj/src/inc/h.h", 1, 1, ERROR_KIND_ERROR,
                "in inc");
    check_entry(&list, 3, "/home/u/proj/src/y.c", 4, 4, ERROR_KIND_ERROR,
                "stray");
    check_entry(&list, 4, "/base/z.c", 1, 1, ERROR_KIND_ERROR, "after leave");
    check_entry(&list, 5, "/base/Makefile", 12, 0, ERROR_KIND_ERROR,
                "missing separator.  Stop.");
    check_entry(&list, 6, "/base/w.c", 2, 2, ERROR_KIND_ERROR,
                "too many leaves");
    error_list_free(&list);

    /* A relative directory is taken from the base; the stack of
     * directories has a limit, and past it nothing breaks. */
    error_list_init(&list);
    {
        char text[8192];
        size_t used = 0;
        size_t i;

        used += conv_size(snprintf(text + used, sizeof text - used,
                         "make: Entering directory 'rel'\n"
                         "a.c:1:1: error: relative\n"));
        for (i = 0; i < ERROR_DIRECTORIES + 5; i++) {
            used += conv_size(snprintf(text + used, sizeof text - used,
                             "make: Entering directory '/d%zu'\n", i));
        }
        snprintf(text + used, sizeof text - used, "b.c:1:1: error: deep\n");
        parse_text(&parser, &list, "/base", 0, text);
    }
    check_entry(&list, 0, "/base/rel/a.c", 1, 1, ERROR_KIND_ERROR, "relative");
    CHECK(list.count == 2);
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_python(void)
{
    struct error_parser parser;
    struct error_list list;

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/work", 0,
               "Traceback (most recent call last):\n"
               "  File \"/tmp/t.py\", line 10, in <module>\n"
               "    main()\n"
               "  File \"t2.py\", line 6, in main\n"
               "    return 1/0\n"
               "ZeroDivisionError: division by zero\n");
    CHECK(list.count == 2);
    check_entry(&list, 0, "/tmp/t.py", 10, 0, ERROR_KIND_NOTE, "in <module>");
    check_entry(&list, 1, "/work/t2.py", 6, 0, ERROR_KIND_ERROR,
                "ZeroDivisionError: division by zero");
    check_counts(&list, 1, 0, 1);
    error_list_free(&list);

    /* The form of py_compile for a syntax error. */
    error_list_init(&list);
    parse_text(&parser, &list, "/work", 0,
               "  File \"bad.py\", line 3\n"
               "    def f(\n"
               "         ^\n"
               "SyntaxError: '(' was never closed\n");
    CHECK(list.count == 1);
    check_entry(&list, 0, "/work/bad.py", 3, 0, ERROR_KIND_ERROR,
                "SyntaxError: '(' was never closed");
    check_counts(&list, 1, 0, 0);
    error_list_free(&list);

    /* A warning class is an exception line too. */
    error_list_init(&list);
    parse_text(&parser, &list, "/work", 0,
               "  File \"w.py\", line 4, in f\n"
               "UserWarning: careful\n");
    CHECK(list.count == 1);
    check_entry(&list, 0, "/work/w.py", 4, 0, ERROR_KIND_ERROR,
                "UserWarning: careful");
    error_list_free(&list);

    /* An exception line with no frame before it is nothing; one frame
     * gives text to one exception line only. */
    error_list_init(&list);
    parse_text(&parser, &list, "/work", 0,
               "ValueError: lonely\n"
               "  File \"a.py\", line 1\n"
               "IndentationError: unexpected indent\n"
               "TabError\n"
               "KeyboardInterrupt\n");
    CHECK(list.count == 1);
    check_entry(&list, 0, "/work/a.py", 1, 0, ERROR_KIND_ERROR,
                "IndentationError: unexpected indent");
    check_counts(&list, 1, 0, 0);
    error_list_free(&list);

    /* A frame which is followed by another error of another tool is not
     * completed by a later exception line. */
    error_list_init(&list);
    parse_text(&parser, &list, "/work", 0,
               "  File \"a.py\", line 1\n"
               "b.c:2:3: error: something else\n"
               "ValueError: late\n");
    CHECK(list.count == 2);
    check_entry(&list, 0, "/work/a.py", 1, 0, ERROR_KIND_NOTE, "");
    check_entry(&list, 1, "/work/b.c", 2, 3, ERROR_KIND_ERROR,
                "something else");
    check_counts(&list, 1, 0, 1);
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_rust(void)
{
    struct error_parser parser;
    struct error_list list;

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/work/hello", 0,
               "   Compiling hello v0.1.0 (/work/hello)\n"
               "error[E0425]: cannot find value `y` in this scope\n"
               " --> src/main.rs:3:20\n"
               "  |\n"
               "3 |     println!(\"{}\", y);\n"
               "  |                    ^ not found in this scope\n"
               "\n"
               "warning: unused variable: `x`\n"
               " --> src/main.rs:2:9\n"
               "  |\n"
               "error: aborting due to previous error\n"
               "error: could not compile `hello`\n");
    CHECK(list.count == 2);
    check_entry(&list, 0, "/work/hello/src/main.rs", 3, 20, ERROR_KIND_ERROR,
                "cannot find value `y` in this scope");
    check_entry(&list, 1, "/work/hello/src/main.rs", 2, 9, ERROR_KIND_WARNING,
                "unused variable: `x`");
    check_counts(&list, 1, 1, 0);

    /* A place with nothing held is not an error, and a place is used once. */
    error_list_clear(&list);
    parse_text(&parser, &list, "/w", 0,
               " --> a.rs:1:1\n"
               "error: first\n"
               "warning: second\n"
               " --> b.rs:2:2\n"
               " --> c.rs:3:3\n");
    CHECK(list.count == 1);
    check_entry(&list, 0, "/w/b.rs", 2, 2, ERROR_KIND_WARNING, "second");
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_go_and_lmsbcb(void)
{
    struct error_parser parser;
    struct error_list list;

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/work/g", 0,
               "# command-line-arguments\n"
               "./main.go:5:2: undefined: x\n"
               "./main.go:9:15: cannot use \"a\" (untyped string constant) as "
               "int value\n"
               "pkg/util.go:3: syntax error: unexpected newline\n"
               "notes.txt:3:4: not a go file\n");
    CHECK(list.count == 3);
    check_entry(&list, 0, "/work/g/main.go", 5, 2, ERROR_KIND_ERROR,
                "undefined: x");
    check_entry(&list, 1, "/work/g/main.go", 9, 15, ERROR_KIND_ERROR,
                "cannot use \"a\" (untyped string constant) as int value");
    check_entry(&list, 2, "/work/g/pkg/util.go", 3, 0, ERROR_KIND_ERROR,
                "syntax error: unexpected newline");
    error_list_free(&list);

    error_list_init(&list);
    parse_text(&parser, &list, "/work", 0,
               "/home/u/macros/bad.cb:4:9: 'x' is not declared in module "
               "'bad'\n"
               "foo.cb:12:3: expected ';' (in foo::bar)\n"
               "foo.cc:1:1: not a macro file\n");
    CHECK(list.count == 2);
    check_entry(&list, 0, "/home/u/macros/bad.cb", 4, 9, ERROR_KIND_ERROR,
                "'x' is not declared in module 'bad'");
    check_entry(&list, 1, "/work/foo.cb", 12, 3, ERROR_KIND_ERROR,
                "expected ';' (in foo::bar)");
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_bytes_and_limits(void)
{
    struct error_parser parser;
    struct error_list list;
    char *text;
    size_t i;

    load_formats(&parser);

    /* UTF-8 in the name and the text, and bytes which are not UTF-8. */
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 0,
               "caf\303\251.c:3:4: error: bad \377 byte \342\202\254\n"
               "ba\377d.c:5:6: warning: name \376 here\n"
               "ok.c:1:1: error: \303\251\n");
    CHECK(list.count == 3);
    check_entry(&list, 0, "/w/caf\303\251.c", 3, 4, ERROR_KIND_ERROR,
                "bad \377 byte \342\202\254");
    check_entry(&list, 1, "/w/ba\377d.c", 5, 6, ERROR_KIND_WARNING,
                "name \376 here");
    check_entry(&list, 2, "/w/ok.c", 1, 1, ERROR_KIND_ERROR, "\303\251");
    error_list_free(&list);

    /* A line of ERROR_LINE_MAX bytes is read, one byte more is not. */
    text = malloc(ERROR_LINE_MAX + 100);
    CHECK(text != NULL);
    if (text != NULL) {
        const char *head = "x.c:1:1: error: ";

        error_list_init(&list);
        memset(text, 'a', ERROR_LINE_MAX + 1);
        memcpy(text, head, strlen(head));
        text[ERROR_LINE_MAX] = '\0';
        CHECK(error_parser_start(&parser, "/w", 0) == 0);
        CHECK(error_parser_line(&parser, &list, text, 0) == 0);
        CHECK(list.count == 1);
        CHECK(list.count == 1 &&
              strlen(list.entry[0].text) == ERROR_LINE_MAX - strlen(head));
        text[ERROR_LINE_MAX] = 'a';
        text[ERROR_LINE_MAX + 1] = '\0';
        CHECK(error_parser_line(&parser, &list, text, 1) == 0);
        CHECK(list.count == 1);
        CHECK(error_parser_line(&parser, &list, "", 2) == 0);
        CHECK(list.count == 1);
        error_list_free(&list);
        free(text);
    }

    /* Numbers: zero stays zero, a huge number is clamped. */
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 0,
               "a.c:0:0: error: zero\n"
               "b.c:99999999999999999999:1: error: huge\n"
               "c.c:1000000000:1000000001: error: limit\n"
               "d.c:007:08: error: leading zeros\n");
    check_entry(&list, 0, "/w/a.c", 0, 0, ERROR_KIND_ERROR, "zero");
    check_entry(&list, 1, "/w/b.c", 1000000000, 1, ERROR_KIND_ERROR, "huge");
    check_entry(&list, 2, "/w/c.c", 1000000000, 1000000000, ERROR_KIND_ERROR,
                "limit");
    check_entry(&list, 3, "/w/d.c", 7, 8, ERROR_KIND_ERROR, "leading zeros");
    error_list_free(&list);

    /* Many errors. */
    error_list_init(&list);
    CHECK(error_parser_start(&parser, "/w", 0) == 0);
    for (i = 0; i < 5000; i++) {
        char line[64];

        snprintf(line, sizeof line, "m.c:%zu:1: warning: w%zu", i + 1, i);
        CHECK(error_parser_line(&parser, &list, line, i) == 0);
    }
    CHECK(list.count == 5000);
    CHECK(list.found[ERROR_KIND_WARNING] == 5000);
    check_entry(&list, 4999, "/w/m.c", 5000, 1, ERROR_KIND_WARNING, "w4999");
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_warnings_only(void)
{
    struct error_parser parser;
    struct error_list list;
    static const char sample[] =
        "a.c:1:1: error: e1\n"
        "a.c:2:1: warning: w1\n"
        "a.c:3:1: note: n1\n"
        "a.c:4:1: warning: w2\n"
        "  File \"p.py\", line 1, in <module>\n"
        "ValueError: bad\n"
        "warning: held warning\n"
        " --> r.rs:9:9\n";

    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 1, sample);
    CHECK(list.count == 3);
    check_entry(&list, 0, "/w/a.c", 2, 1, ERROR_KIND_WARNING, "w1");
    check_entry(&list, 1, "/w/a.c", 4, 1, ERROR_KIND_WARNING, "w2");
    check_entry(&list, 2, "/w/r.rs", 9, 9, ERROR_KIND_WARNING,
                "held warning");

    /* Everything is counted, also what the list does not keep. */
    check_counts(&list, 2, 3, 1);
    error_list_clear(&list);

    parse_text(&parser, &list, "/w", 0, sample);
    CHECK(list.count == 6);
    check_counts(&list, 2, 3, 1);
    error_list_free(&list);
    error_parser_free(&parser);
}


static void
test_list_movement(void)
{
    struct error_list list;
    const struct error_entry *entry;

    error_list_init(&list);
    CHECK(error_list_current(&list) == NULL);
    CHECK(error_list_next(&list) == 0);
    CHECK(error_list_previous(&list) == 0);
    CHECK(error_list_first(&list) == 0);
    CHECK(error_list_current(&list) == NULL);
    CHECK(list.position == 0);

    CHECK(error_list_add(&list, "a", 1, 1, ERROR_KIND_ERROR, "one", 0) == 0);
    CHECK(error_list_add(&list, "b", 2, 2, ERROR_KIND_WARNING, "two", 1) == 0);
    CHECK(error_list_add(&list, "c", 3, 3, ERROR_KIND_NOTE, "three", 2) == 0);
    CHECK(list.count == 3);

    /* No current error yet: previous has nothing, next goes to the first. */
    CHECK(error_list_current(&list) == NULL);
    CHECK(error_list_previous(&list) == 0);
    CHECK(error_list_current(&list) == NULL);
    CHECK(error_list_next(&list) == 1);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "one") == 0);
    CHECK(error_list_previous(&list) == 0);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "one") == 0);
    CHECK(error_list_next(&list) == 1);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "two") == 0);
    CHECK(error_list_next(&list) == 1);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "three") == 0);
    CHECK(error_list_next(&list) == 0);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "three") == 0);
    CHECK(error_list_previous(&list) == 1);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "two") == 0);
    CHECK(error_list_first(&list) == 1);
    entry = error_list_current(&list);
    CHECK(entry != NULL && strcmp(entry->text, "one") == 0);
    CHECK(list.position == 1);

    /* Clearing forgets the current error. */
    error_list_clear(&list);
    CHECK(list.count == 0);
    CHECK(list.position == 0);
    CHECK(error_list_current(&list) == NULL);
    CHECK(list.found[ERROR_KIND_ERROR] == 0);
    error_list_free(&list);

    CHECK_TEXT(error_kind_name(ERROR_KIND_ERROR), "error");
    CHECK_TEXT(error_kind_name(ERROR_KIND_WARNING), "warning");
    CHECK_TEXT(error_kind_name(ERROR_KIND_NOTE), "note");
}


static void
check_path(const char *path, const char *wanted)
{
    char result[100];

    CHECK(error_normalize_path(path, result, sizeof result) == 0);
    if (strcmp(result, wanted) != 0) {
        printf("FAILED: normalize \"%s\" gave \"%s\", wanted \"%s\"\n", path,
               result, wanted);
        failures++;
    }
}


static void
test_normalize_path(void)
{
    char tiny[4];

    check_path("/", "/");
    check_path("//", "/");
    check_path("/a", "/a");
    check_path("/a/b/c", "/a/b/c");
    check_path("/a//b///c/", "/a/b/c");
    check_path("/a/./b/.", "/a/b");
    check_path("/a/b/../c", "/a/c");
    check_path("/a/b/../../c", "/c");
    check_path("/a/../..", "/");
    check_path("/../a", "/a");
    check_path("/..", "/");
    check_path("a", "a");
    check_path("a/b", "a/b");
    check_path("./a", "a");
    check_path(".", ".");
    check_path("", ".");
    check_path("./", ".");
    check_path("a/..", ".");
    check_path("a/../..", "..");
    check_path("../a", "../a");
    check_path("../../a", "../../a");
    check_path("a/../../b", "../b");
    check_path("a/b/../../../c", "../c");
    check_path(".../a", ".../a");
    check_path("a/..b/c", "a/..b/c");
    check_path("a/.b", "a/.b");
    check_path("/a/b/..", "/a");
    check_path("/a/b/../", "/a");

    /* A result which does not fit is refused. */
    CHECK(error_normalize_path("/abcdef", tiny, sizeof tiny) != 0);
    CHECK(error_normalize_path("", tiny, 1) != 0);
}


/* Load a text of rules and return the result; the message is kept. */
static char loader_message[300];

static int
load_text(struct error_parser *parser, const char *text)
{
    return error_parser_load(parser, "t.fmt", text, strlen(text),
                             loader_message, sizeof loader_message);
}


static void
test_loader_good(void)
{
    struct error_parser parser;
    struct error_list list;

    /* Blank lines, comments, tabs, CR LF, blanks at the end, a regex with
     * spaces, the tool name, every attribute, any order. */
    error_parser_init(&parser);
    CHECK(load_text(&parser,
                    "# A comment.\r\n"
                    "\n"
                    "tool mine\r\n"
                    "rule first   \r\n"
                    "\ttext 4\r\n"
                    "\tregex ^([a-z]+) at l([0-9]+) col ([0-9]+) -- (.*)$  \r\n"
                    "\tcolumn 3\n"
                    "\tline 2\n"
                    "\tfile 1\n"
                    "\tkind warning\n"
                    "\topen false\n"
                    "\taction emit\n"
                    "   # Another comment.\n"
                    "rule second\n"
                    "action enter\n"
                    "regex ^in ([a-z/]+)$\n"
                    "dir 1\n") == 0);
    CHECK(parser.rule_count == 2);
    CHECK_TEXT(parser.rule[0].tool, "mine");
    CHECK_TEXT(parser.rule[0].name, "first");
    CHECK(parser.rule[0].action == ERROR_ACTION_EMIT);
    CHECK(parser.rule[0].file == 1);
    CHECK(parser.rule[0].line == 2);
    CHECK(parser.rule[0].column == 3);
    CHECK(parser.rule[0].text == 4);
    CHECK(parser.rule[0].kind == -1);
    CHECK(parser.rule[0].fixed_kind == ERROR_KIND_WARNING);
    CHECK(parser.rule[0].open == 0);
    CHECK(parser.rule[1].action == ERROR_ACTION_ENTER);
    CHECK(parser.rule[1].directory == 1);
    CHECK(parser.rule[1].fixed_kind == -1);
    error_list_init(&list);
    CHECK(error_parser_start(&parser, "/b", 0) == 0);
    CHECK(error_parser_line(&parser, &list, "in sub/dir", 0) == 0);
    CHECK(error_parser_line(&parser, &list, "main at l7 col 3 -- hello  there",
                            1) == 0);
    CHECK(list.count == 1);
    check_entry(&list, 0, "/b/sub/dir/main", 7, 3, ERROR_KIND_WARNING,
                "hello  there");
    error_list_free(&list);
    error_parser_free(&parser);

    /* A line which ends with a backslash goes on in the next line; the
     * blanks before the backslash stay, those in front of the next line go. */
    error_parser_init(&parser);
    CHECK(load_text(&parser,
                    "rule cont\n"
                    "  action emit\n"
                    "  regex ^([a-z]+):  \\\n"
                    "      ([0-9]+)  \\\n"
                    "\t\t(.*)$\n"
                    "  file 1\n  line 2\n  text 3\n") == 0);
    CHECK(parser.rule_count == 1);
    error_list_init(&list);
    CHECK(error_parser_start(&parser, "/b", 0) == 0);
    CHECK(error_parser_line(&parser, &list, "ab:  12  hello", 0) == 0);
    CHECK(error_parser_line(&parser, &list, "ab:12 hello", 1) == 0);
    CHECK(list.count == 1);
    check_entry(&list, 0, "/b/ab", 12, 0, ERROR_KIND_ERROR, "hello");
    error_list_free(&list);
    error_parser_free(&parser);

    /* An empty text is good: no rules. */
    error_parser_init(&parser);
    CHECK(load_text(&parser, "") == 0);
    CHECK(load_text(&parser, "\n\n# nothing\n") == 0);
    CHECK(parser.rule_count == 0);
    error_parser_free(&parser);
}


/* A text which the loader refuses, with the message it gives. */
static void
bad_text(const char *text, const char *wanted)
{
    struct error_parser parser;

    error_parser_init(&parser);
    CHECK(load_text(&parser, text) != 0);
    if (strcmp(loader_message, wanted) != 0) {
        printf("FAILED: message \"%s\", wanted \"%s\"\n", loader_message,
               wanted);
        failures++;
    }
    error_parser_free(&parser);
}


static void
test_loader_errors(void)
{
    struct error_parser parser;
    struct error_parser broken;
    char big[ERROR_RULES * 100 + 100];
    size_t used = 0;
    size_t i;
    char name[100];

    bad_text("regex x\n", "t.fmt:1: a line of a rule comes before any rule.");
    bad_text("tool\n", "t.fmt:1: a name is needed (at most 31 bytes).");
    bad_text("rule\n", "t.fmt:1: a name is needed (at most 31 bytes).");
    memset(name, 'n', 40);
    name[40] = '\0';
    {
        char text[200];

        snprintf(text, sizeof text, "rule %s\n", name);
        bad_text(text, "t.fmt:1: a name is needed (at most 31 bytes).");
    }
    bad_text("rule r\nbogus 1\n",
             "t.fmt:2: the word at the start of the line is not known.");
    bad_text("rule r\n  action emit\n",
             "t.fmt:1: the rule has no regex.");
    bad_text("\n\nrule r\n  regex ^a\n",
             "t.fmt:3: the rule has no action.");
    bad_text("rule r\n  action jump\n",
             "t.fmt:2: the action is not emit, hold, finish, attach, enter or "
             "leave.");
    {
        error_parser_init(&broken);
        CHECK(load_text(&broken, "rule r\n  regex ^(a\n  action leave\n"
                        "  dir 0\n") != 0);
        CHECK(strncmp(loader_message, "t.fmt:1: the regex is wrong: ", 29) ==
              0);
        CHECK(broken.rule_count == 0);
        error_parser_free(&broken);
    }
    bad_text("rule r\n  regex\n",
             "t.fmt:2: the regex is empty or too long.");
    bad_text("rule r\n  open maybe\n", "t.fmt:2: open is true or false.");
    bad_text("rule r\n  file x\n",
             "t.fmt:2: a group is a number from 0 to 9 (kind may also be "
             "error, warning or note).");
    bad_text("rule r\n  line 10\n",
             "t.fmt:2: a group is a number from 0 to 9 (kind may also be "
             "error, warning or note).");
    bad_text("rule r\n  kind fatal\n",
             "t.fmt:2: a group is a number from 0 to 9 (kind may also be "
             "error, warning or note).");
    bad_text("rule r\n  regex ^a\n  action emit\n  line 1\n",
             "t.fmt:1: this action needs a file and a line.");
    bad_text("rule r\n  regex ^(a)\n  action emit\n  file 1\n",
             "t.fmt:1: this action needs a file and a line.");
    bad_text("rule r\n  regex ^(a)\n  action finish\n  line 1\n",
             "t.fmt:1: this action needs a file and a line.");
    bad_text("rule r\n  regex ^(a)\n  action attach\n",
             "t.fmt:1: attach needs a text.");
    bad_text("rule r\n  regex ^(a)\n  action enter\n",
             "t.fmt:1: enter and leave need a dir.");
    bad_text("rule r\n  regex ^(a)\n  action leave\n",
             "t.fmt:1: enter and leave need a dir.");
    bad_text("rule r\n  regex ^(a)\n  action emit\n  file 1\n  line 2\n",
             "t.fmt:1: a group number is larger than the groups of the "
             "regex.");
    bad_text("rule r\n  regex ^(a)\n  action emit\n  file 1\n  line 1\n"
             "  column 2\n",
             "t.fmt:1: a group number is larger than the groups of the "
             "regex.");
    bad_text("rule r\n  regex ^(a)\n  action emit\n  file 1\n  line 1\n"
             "  kind 2\n",
             "t.fmt:1: a group number is larger than the groups of the "
             "regex.");
    bad_text("rule r\n  regex ^(a)\n  action emit\n  file 1\n  line 1\n"
             "  text 2\n",
             "t.fmt:1: a group number is larger than the groups of the "
             "regex.");
    bad_text("rule r\n  regex ^(a)\n  action enter\n  dir 2\n",
             "t.fmt:1: a group number is larger than the groups of the "
             "regex.");
    bad_text("rule r\n  regex ^(a)\n  action emit\n  file 2\n  line 1\n",
             "t.fmt:1: a group number is larger than the groups of the "
             "regex.");

    /* The number of a line which was continued is that of its first line,
     * and the lines which follow are counted. */
    bad_text("rule r\n regex ^(x)\\\n  \n action jump\n",
             "t.fmt:4: the action is not emit, hold, finish, attach, enter or "
             "leave.");
    bad_text("rule r\n regex ^(x)\\\n  \n action leave\n dir 0\n"
             "rule r2\n regex ^\\\n x\\\n y\n action emit\n",
             "t.fmt:6: this action needs a file and a line.");

    /* A backslash in the last line has nothing to go on with: it is the
     * expression's, and the expression is wrong. */
    error_parser_init(&broken);
    CHECK(load_text(&broken, "rule r\n action leave\n dir 0\n regex ^a\\") !=
          0);
    CHECK(strncmp(loader_message, "t.fmt:1: the regex is wrong: ", 29) == 0);
    error_parser_free(&broken);

    /* A line which is too long, also when it is made of several. */
    {
        char *text = malloc(2200);

        CHECK(text != NULL);
        if (text != NULL) {
            size_t head;

            strcpy(text, "rule r\n  regex ^");
            head = strlen(text);
            memset(text + head, 'a', 1500);
            strcpy(text + head + 1500, "\n");
            bad_text(text, "t.fmt:2: the line is too long.");
            free(text);
        }
    }

    /* A line of rules at the limit, and one rule more. */
    error_parser_init(&parser);
    big[0] = '\0';
    for (i = 0; i < ERROR_RULES; i++) {
        used += conv_size(snprintf(big + used, sizeof big - used,
                         "rule r%zu\n regex ^(a)\n action enter\n dir 1\n", i));
    }
    CHECK(load_text(&parser, big) == 0);
    CHECK(parser.rule_count == ERROR_RULES);
    used += conv_size(snprintf(big + used, sizeof big - used,
                     "rule extra\n regex ^(a)\n action enter\n dir 1\n"));
    error_parser_clear_rules(&parser);
    CHECK(load_text(&parser, big) != 0);
    CHECK_TEXT(loader_message, "t.fmt:257: there are too many rules.");
    CHECK(parser.rule_count == ERROR_RULES);
    error_parser_free(&parser);

    /* The rules before a mistake stay. */
    error_parser_init(&parser);
    CHECK(load_text(&parser,
                    "rule good\n regex ^(a)\n action enter\n dir 1\n"
                    "rule bad\n action enter\n") != 0);
    CHECK(parser.rule_count == 1);
    CHECK_TEXT(parser.rule[0].name, "good");
    error_parser_free(&parser);
}


static void
test_kind_words_and_actions(void)
{
    struct error_parser parser;
    struct error_list list;
    static const char sample[] =
        "a.c:1:Warning: w\n"
        "a.c:2:NOTE: n\n"
        "a.c:3:remark: r\n"
        "a.c:4:help: h\n"
        "a.c:5:hint: t\n"
        "a.c:6:info: i\n"
        "a.c:7:Fatal: f\n"
        "a.c:8:warnings: x\n"
        "a.c:9:Nota: x\n"
        "a.c:10:err: x\n"
        "a.c:11:in: x\n"
        "a.c:12:ne: x\n"
        "a.c:13:wa: x\n";

    error_parser_init(&parser);
    CHECK(load_text(&parser,
                    "rule k\n action emit\n"
                    " regex ^([a-z.]+):([0-9]+):([A-Za-z]+): (.*)$\n"
                    " file 1\n line 2\n kind 3\n text 4\n") == 0);
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 0, sample);
    CHECK(list.count == 13);
    check_entry(&list, 0, "/w/a.c", 1, 0, ERROR_KIND_WARNING, "w");
    check_entry(&list, 1, "/w/a.c", 2, 0, ERROR_KIND_NOTE, "n");
    check_entry(&list, 2, "/w/a.c", 3, 0, ERROR_KIND_NOTE, "r");
    check_entry(&list, 3, "/w/a.c", 4, 0, ERROR_KIND_NOTE, "h");
    check_entry(&list, 4, "/w/a.c", 5, 0, ERROR_KIND_NOTE, "t");
    check_entry(&list, 5, "/w/a.c", 6, 0, ERROR_KIND_NOTE, "i");
    check_entry(&list, 6, "/w/a.c", 7, 0, ERROR_KIND_ERROR, "f");
    check_entry(&list, 7, "/w/a.c", 8, 0, ERROR_KIND_WARNING, "x");
    check_entry(&list, 8, "/w/a.c", 9, 0, ERROR_KIND_ERROR, "x");
    check_entry(&list, 9, "/w/a.c", 10, 0, ERROR_KIND_ERROR, "x");
    check_entry(&list, 10, "/w/a.c", 11, 0, ERROR_KIND_ERROR, "x");
    check_entry(&list, 11, "/w/a.c", 12, 0, ERROR_KIND_ERROR, "x");
    check_entry(&list, 12, "/w/a.c", 13, 0, ERROR_KIND_ERROR, "x");
    check_counts(&list, 6, 2, 5);
    error_list_free(&list);
    error_parser_free(&parser);

    /* A kind group which does not take part in the match gives an error. */
    error_parser_init(&parser);
    CHECK(load_text(&parser,
                    "rule k\n action emit\n"
                    " regex ^([a-z.]+):([0-9]+):(note)?(.*)$\n"
                    " file 1\n line 2\n kind 3\n text 4\n") == 0);
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 0, "a.c:1:text\na.c:2:note\n");
    CHECK(list.count == 2);
    check_entry(&list, 0, "/w/a.c", 1, 0, ERROR_KIND_ERROR, "text");
    check_entry(&list, 1, "/w/a.c", 2, 0, ERROR_KIND_NOTE, "");
    error_list_free(&list);
    error_parser_free(&parser);

    /* The first rule which matches wins, also when it does nothing. */
    error_parser_init(&parser);
    CHECK(load_text(&parser,
                    "rule leave-first\n action leave\n regex ^x\n dir 0\n"
                    "rule emit-second\n action emit\n regex ^(x)(y)$\n"
                    " file 1\n line 2\n") == 0);
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 0, "xy\n");
    CHECK(list.count == 0);
    error_list_free(&list);
    error_parser_free(&parser);

    /* Starting again forgets the directories, the held error and the open
     * frame of the output before. */
    load_formats(&parser);
    error_list_init(&list);
    parse_text(&parser, &list, "/w", 0,
               "make: Entering directory '/old'\n"
               "error: held\n"
               "  File \"f.py\", line 1\n");
    CHECK(list.count == 1);
    error_list_clear(&list);
    parse_text(&parser, &list, "/new", 0,
               " --> held.rs:1:1\n"
               "ValueError: not attached\n"
               "x.c:1:1: error: e\n");
    CHECK(list.count == 1);
    check_entry(&list, 0, "/new/x.c", 1, 1, ERROR_KIND_ERROR, "e");
    check_counts(&list, 1, 0, 0);
    error_list_free(&list);
    error_parser_free(&parser);
}


int
main(void)
{
    test_gcc();
    test_absolute_and_relative_names();
    test_make_directories();
    test_python();
    test_rust();
    test_go_and_lmsbcb();
    test_bytes_and_limits();
    test_warnings_only();
    test_list_movement();
    test_normalize_path();
    test_loader_good();
    test_loader_errors();
    test_kind_words_and_actions();

    if (failures != 0) {
        printf("test_errors: %d checks failed\n", failures);

        return 1;
    }
    printf("test_errors: all checks passed\n");

    return 0;
}
