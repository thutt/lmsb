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
 * Test of the indent numbers of the original (item P02): the parameters
 * indent-open-brace, indent-close-brace and indent-function-braces of C, and
 * indent-begin-end, indent-block-contents, indent-block-end and
 * indent-declarations of Pascal, Lazarus and Modula-2.  The samples are those of the probes 55 and 56
 * (the probes, results in the results, summary in the probe notes): the
 * sample is typed key by key, with the parameters set by language_param, and
 * every line is compared with the level which the original gave it.  A level is
 * one indent width.  No display is needed.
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

#define MAX_LINES 16


/* An editor with the start-up file and the keys of the language package. */
static void
start(struct editor *editor, const char *language)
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
    snprintf(command, sizeof command, "set_language %s", language);
    CHECK(editor_command(editor, command) == 0);
}


/* Set a parameter of the language to true or false. */
static void
set_flag(struct editor *editor, const char *language, const char *name,
         int value)
{
    char command[160];

    snprintf(command, sizeof command, "language_param %s %s \"%s\"", language,
             name, value != 0 ? "true" : "false");
    CHECK(editor_command(editor, command) == 0);
}


/* Type a line and Enter, key by key. */
static void
type_line(struct editor *editor, const char *text)
{
    size_t length = strlen(text);
    size_t at = 0;

    while (at < length) {
        char one[8];
        size_t size = buffer_char_length(text, length, at);

        memcpy(one, text + at, size);
        one[size] = '\0';
        at += size;
        if (one[0] == ' ') {
            editor_key(editor, "space", " ", 0);
        } else {
            editor_key(editor, one, one, 0);
        }
    }
    editor_key(editor, "Enter", "\n", 0);
}


/* The text of the buffer as a block which the caller frees. */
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


/* One case: the parameters (as three booleans, in the order of the
 * parameters of the language), and the level of each line of the sample. */
struct combo {
    int first;
    int second;
    int third;
    int levels[MAX_LINES];
};

struct sample {
    const char *language;
    const char *names[3];       /* The three parameters. */
    int width;                  /* The columns of one level. */
    size_t count;               /* The lines of the sample. */
    const char *lines[MAX_LINES];
};


/* Type the sample with the parameters of the combination and compare each
 * line with its level. */
static void
run_combo(const struct sample *sample, const struct combo *combo,
          const char *label)
{
    struct editor editor;
    char *got;
    char expected[2048];
    size_t used = 0;
    size_t i;

    start(&editor, sample->language);
    set_flag(&editor, sample->language, sample->names[0], combo->first);
    set_flag(&editor, sample->language, sample->names[1], combo->second);
    set_flag(&editor, sample->language, sample->names[2], combo->third);
    for (i = 0; i < sample->count; i++) {
        type_line(&editor, sample->lines[i]);
    }
    for (i = 0; i < sample->count; i++) {
        int n = snprintf(expected + used, sizeof expected - used, "%*s%s\n",
                         combo->levels[i] * sample->width,
                         "", sample->lines[i]);

        used += conv_size(n);
    }
    got = contents(&editor);
    /* The line after the last Enter is empty, with its indent. */
    if (got != NULL) {
        size_t end = strlen(got);

        while (end > 0 && got[end - 1] == ' ') {
            end--;
        }
        got[end] = '\0';
    }
    if (got == NULL || strcmp(got, expected) != 0) {
        printf("FAILED %s %s\n--- got:\n%s--- expected:\n%s", sample->language,
               label, got != NULL ? got : "(null)\n", expected);
        failures++;
    }
    free(got);
    editor_free(&editor);
}


static void
run_table(const struct sample *sample, const struct combo *combos,
          size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        char label[64];

        snprintf(label, sizeof label, "%s=%d %s=%d %s=%d", sample->names[0],
                 combos[i].first, sample->names[1], combos[i].second,
                 sample->names[2], combos[i].third);
        run_combo(sample, &combos[i], label);
    }
}


/* The sample of the probe 55: the braces of a function, a body without braces
 * and a brace at the end of a line. */
static void
test_c_end_of_line(void)
{
    static const struct sample sample = {
        "c", { "indent-open-brace", "indent-close-brace",
               "indent-function-braces" }, 3, 8,
        { "int main()", "{", "if (x)", "y();", "while (z) {", "q();", "}",
          "}" }
    };
    static const struct combo combos[] = {
        { 1, 1, 0, { 0, 0, 1, 2, 1, 2, 2, 0 } },
        { 0, 0, 0, { 0, 0, 1, 2, 1, 2, 1, 0 } },
        { 0, 1, 0, { 0, 0, 1, 2, 1, 2, 2, 0 } },
        { 1, 0, 0, { 0, 0, 1, 2, 1, 2, 1, 0 } },
        { 1, 1, 1, { 0, 1, 1, 2, 1, 2, 2, 1 } },
        { 0, 0, 1, { 0, 0, 1, 2, 1, 2, 1, 0 } }
    };

    run_table(&sample, combos, sizeof combos / sizeof combos[0]);
}


/* The sample of the probe 56: braces on their own lines. */
static void
test_c_own_lines(void)
{
    static const struct sample sample = {
        "c", { "indent-open-brace", "indent-close-brace",
               "indent-function-braces" }, 3, 11,
        { "int main()", "{", "if (x)", "{", "y();", "}", "else", "{", "z();",
          "}", "}" }
    };
    static const struct combo combos[] = {
        { 1, 1, 0, { 0, 0, 1, 2, 2, 2, 1, 2, 2, 2, 0 } },
        { 0, 0, 0, { 0, 0, 1, 1, 2, 1, 1, 1, 2, 1, 0 } },
        { 0, 1, 0, { 0, 0, 1, 1, 2, 2, 1, 1, 2, 2, 0 } },
        { 1, 0, 0, { 0, 0, 1, 2, 2, 1, 1, 2, 2, 1, 0 } },
        { 1, 1, 1, { 0, 1, 1, 2, 2, 2, 1, 2, 2, 2, 1 } },
        { 0, 0, 1, { 0, 0, 1, 1, 2, 1, 1, 1, 2, 1, 0 } }
    };

    run_table(&sample, combos, sizeof combos / sizeof combos[0]);
}


/* The sample of the probe 55 for Pascal.  The numbers are, in this order,
 * BEGIN and END with the code, the contents one more than BEGIN, and the
 * declarations indented. */
static void
test_pascal(const char *language)
{
    static const struct combo combos[] = {
        { 1, 0, 1, { 0, 1, 1, 2, 2, 3, 2, 3, 3, 3, 2, 1, 1, 1 } },
        { 0, 1, 1, { 0, 1, 1, 2, 3, 4, 3, 3, 4, 3, 2, 1, 2, 1 } },
        { 0, 0, 0, { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 } }
    };
    struct sample sample = {
        "pascal", { "indent-begin-end", "indent-block-contents",
                    "indent-declarations" }, 2, 14,
        { "program p;", "var a: integer;", "procedure q;", "begin",
          "if a then", "b;", "while c do", "begin", "d;", "end;", "end;",
          "begin", "q;", "end." }
    };

    sample.language = language;
    run_table(&sample, combos, sizeof combos / sizeof combos[0]);
}


/* The sample of the probe 55 for Modula-2. */
static void
test_modula(void)
{
    static const struct sample sample = {
        "modula2", { "indent-block-contents", "indent-block-end",
                     "indent-declarations" }, 2, 14,
        { "MODULE m;", "VAR a: INTEGER;", "PROCEDURE q;", "BEGIN",
          "IF a THEN", "b;", "END;", "WHILE c DO", "d;", "END;", "END q;",
          "BEGIN", "q;", "END m." }
    };
    static const struct combo combos[] = {
        { 1, 0, 0, { 0, 0, 0, 0, 1, 2, 1, 1, 2, 1, 0, 0, 1, 0 } },
        { 0, 0, 0, { 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0 } },
        { 1, 1, 1, { 0, 1, 1, 2, 3, 4, 4, 3, 4, 4, 2, 1, 2, 1 } }
    };

    run_table(&sample, combos, sizeof combos / sizeof combos[0]);
}


/* Item C154: a declaration section ends at the next section word, routine
 * or begin, so the sections and the routines stand level and nothing
 * climbs like a staircase.  The sample has sections with their lines, a
 * routine with a section of its own, and the body of the program. */
static void
test_sections(void)
{
    static const struct sample pascal = {
        "pascal", { "indent-begin-end", "indent-block-contents",
                    "indent-declarations" }, 2, 16,
        { "program p;", "const", "n = 1;", "type", "t = integer;", "var",
          "a : integer;", "procedure q;", "var", "b : integer;", "begin",
          "b := 1;", "end;", "begin", "q;", "end." }
    };
    static const struct combo pascal_combo = {
        1, 0, 1, { 0, 1, 2, 1, 2, 1, 2, 1, 1, 2, 2, 2, 2, 1, 1, 1 }
    };
    static const struct combo pascal_plain = {
        0, 0, 0, { 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0 }
    };
    static const struct sample modula = {
        "modula2", { "indent-block-contents", "indent-block-end",
                     "indent-declarations" }, 2, 16,
        { "MODULE m;", "CONST", "n = 1;", "TYPE", "t = INTEGER;", "VAR",
          "a : INTEGER;", "PROCEDURE q;", "VAR", "b : INTEGER;", "BEGIN",
          "b := 1;", "END q;", "BEGIN", "q;", "END m." }
    };
    static const struct combo modula_combo = {
        1, 0, 0, { 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0 }
    };
    static const struct combo modula_in = {
        1, 0, 1, { 0, 1, 2, 1, 2, 1, 2, 1, 1, 2, 2, 3, 2, 1, 2, 1 }
    };
    struct sample lazarus;
    static const struct sample oberon = {
        "oberon", { "indent-begin-end", "indent-block-contents",
                    "indent-declarations" }, 2, 16,
        { "MODULE m;", "CONST", "n = 1;", "TYPE", "t = INTEGER;", "VAR",
          "a : INTEGER;", "PROCEDURE q;", "VAR", "b : INTEGER;", "BEGIN",
          "b := 1;", "END q;", "BEGIN", "q;", "END m." }
    };
    static const struct combo oberon_combo = {
        0, 0, 0, { 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0 }
    };

    run_combo(&pascal, &pascal_combo, "sections, declarations indented");
    run_combo(&pascal, &pascal_plain, "sections, all numbers false");

    lazarus = pascal;
    lazarus.language = "lazarus";
    run_combo(&lazarus, &pascal_combo, "sections, declarations indented");
    run_combo(&lazarus, &pascal_plain, "sections, all numbers false");
    run_combo(&modula, &modula_combo, "sections, defaults");
    run_combo(&modula, &modula_in, "sections, declarations indented");
    run_combo(&oberon, &oberon_combo, "sections");
}


/* Another language with braces has none of the numbers set, so its braces
 * stay where the engine puts them; with the numbers set it follows them. */
static void
test_other_braces(void)
{
    static const struct sample sample = {
        "java", { "indent-open-brace", "indent-close-brace",
                  "indent-function-braces" }, 4, 6,
        { "void f()", "{", "if (x)", "{", "y();", "}" }
    };
    static const struct combo off = { 0, 0, 0, { 0, 0, 1, 1, 2, 1 } };
    static const struct combo on = { 1, 1, 0, { 0, 0, 1, 2, 2, 2 } };
    struct editor editor;
    size_t i;
    char *got;

    run_combo(&sample, &off, "defaults of java set false");
    run_combo(&sample, &on, "open and close brace true");

    /* A new language has them all false. */
    start(&editor, "java");
    for (i = 0; i < LANG_INDENT_FLAG_COUNT; i++) {
        char command[96];

        snprintf(command, sizeof command, "language_param java %s \"true\"",
                 lang_indent_flag_names[i]);
        CHECK(editor_command(&editor, command) == 0);
    }
    type_line(&editor, "if (a)");
    got = contents(&editor);
    CHECK(got != NULL && strncmp(got, "if (a)\n", 7) == 0);
    free(got);
    editor_free(&editor);
}


int
main(void)
{
    test_c_end_of_line();
    test_c_own_lines();
    test_pascal("pascal");
    test_pascal("lazarus");
    test_modula();
    test_sections();
    test_other_braces();
    if (failures != 0) {
        printf("test_indentparams: %d checks failed\n", failures);

        return 1;
    }
    printf("test_indentparams: all checks passed\n");

    return 0;
}
