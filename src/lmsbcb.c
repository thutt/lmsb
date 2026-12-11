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
 * The program lmsbcb is the macro compiler of lmsb.  It loads each macro file
 * given on the command line into an engine with the primitives of the editor
 * (the same load which lmsb does at start-up), writes every error as
 * "file:line:column: message (in module::macro)" on the standard error, and
 * exits with status 1 if there was one.  The command of the build for .cb
 * files runs it, and the form of its messages is read by tools/lmsbcb.fmt.
 *
 * A file is loaded, not only compiled, so that its _init runs; the engine
 * lives only for this run, so nothing of it stays.
 */

#define _XOPEN_SOURCE 700

#include "editor.h"
#include "macro_parse.h"
#include "macro_vm.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BCB_COLUMNS 80
#define BCB_ROWS 24


/* The name of the running program, for the directory of the macros. */
static void
program_path(const char *argv0, char *path, size_t size)
{
    ssize_t length = readlink("/proc/self/exe", path, size - 1);

    if (length <= 0) {
        snprintf(path, size, "%s", argv0);

        return;
    }
    path[length] = '\0';
}


/* The modes of lmsbcb. */
enum mode {
    MODE_LOAD,
    MODE_CHECK,
    MODE_COVERAGE
};


/* The totals of a run of --check or --coverage over the files. */
struct totals {
    enum mode mode;
    size_t macros;
    size_t findings;
    size_t lines;
    size_t never;
};


/* Writes one finding of the static check of the types. */
static void
print_finding(void *context, const char *file, int line, int column,
              const char *message)
{
    struct totals *t = context;

    t->findings++;
    printf("%s:%d:%d: %s\n", file, line, column, message);
}


/* Writes one line of the coverage report: the macro, the line and the state. */
static void
print_coverage(void *context, const char *macro, int line, int ran)
{
    struct totals *t = context;

    t->lines++;
    if (ran == 0) {
        t->never++;
    }
    printf("%s:%d: %s\n", macro, line, ran != 0 ? "ran" : "never");
}


/*
 * Run each macro of the file which takes no argument, once, with coverage
 * on.  Its result and its error are dropped: the count is what matters.
 */
static void
run_macros(struct macro_engine *engine, const char *file)
{
    struct macro_module *module;

    for (module = engine->modules; module != NULL; module = module->next) {
        size_t i;

        if (strcmp(module->file, file) != 0) {
            continue;
        }
        for (i = 0; i < module->func_count; i++) {
            const struct macro_func *func = module->funcs[i];
            struct macro_value result;
            struct macro_error error;

            if (func->kind != FUNC_USER || func->param_count != 0 ||
                func->is_static != 0 || func == module->init ||
                func == module->final) {
                continue;
            }
            memset(&result, 0, sizeof result);
            macro_call(engine, func->full, NULL, 0, &result, &error);
            macro_value_clear(&result);
        }
    }
}


/*
 * Load one file.  Returns 0 if it loaded, else 1 after writing the error.
 * When "t" is not NULL, the types of the macros of the file are checked, or
 * the macros are run for the coverage, as the mode of "t" says.
 */
static int
check_file(const char *name, const char *argv0, struct totals *t)
{
    static struct editor editor;
    char whole[PATH_MAX];
    char program[PATH_MAX];
    char dirs[EDITOR_DIRS][PATH_MAX];
    char text[PATH_MAX + EDITOR_MESSAGE];
    struct macro_error error;
    char *slash;
    size_t count;
    int rc = 0;

    if (realpath(name, whole) == NULL) {
        fprintf(stderr, "%s:1:1: cannot read the file\n", name);

        return 1;
    }
    if (editor_init(&editor, BCB_COLUMNS, BCB_ROWS) != 0) {
        fprintf(stderr, "%s:1:1: out of memory\n", name);

        return 1;
    }
    program_path(argv0, program, sizeof program);
    snprintf(dirs[0], PATH_MAX, "%s", whole);
    slash = strrchr(dirs[0], '/');
    if (slash == dirs[0]) {
        slash++;
    }
    if (slash != NULL) {
        *slash = '\0';
    }
    count = macro_dirs(program, getenv("LMSB_MACRO_PATH"), dirs + 1,
                       EDITOR_DIRS - 1);
    editor_set_dirs(&editor, dirs, count + 1);
    if (macro_load_file(editor.engine, whole, &error) != 0) {
        size_t shown = strlen(error.file);

        /* The engine keeps the last 79 bytes of a file name; the file which
         * was given is shown whole, so that a long name stays one which can
         * be found again. */
        if (shown > 0 && shown < strlen(whole) &&
            strcmp(whole + strlen(whole) - shown, error.file) == 0) {
            snprintf(text, sizeof text, "%s:%d:%d: %s%s%s%s", whole,
                     error.line, error.column, error.message,
                     error.function[0] != '\0' ? " (in " : "",
                     error.function, error.function[0] != '\0' ? ")" : "");
        } else {
            macro_error_format(&error, text, sizeof text);
        }
        fprintf(stderr, "%s\n", text);
        rc = 1;
    } else if (t != NULL && t->mode == MODE_COVERAGE) {
        size_t macros = 0;

        macro_set_coverage(editor.engine, 1);
        run_macros(editor.engine, whole);
        if (macro_coverage_report(editor.engine, whole, print_coverage, t,
                                  &macros) != 0) {
            fprintf(stderr, "%s:1:1: the file is not loaded\n", name);
            rc = 1;
        }
        t->macros += macros;
    } else if (t != NULL) {
        size_t macros = 0;
        size_t before = t->findings;

        if (macro_check_types(editor.engine, whole, print_finding, t,
                              &macros) != 0) {
            fprintf(stderr, "%s:1:1: the file is not loaded\n", name);
            rc = 1;
        }
        t->macros += macros;
        if (t->findings != before) {
            rc = 1;
        }
    }
    editor_free(&editor);

    return rc;
}


int
main(int argc, char **argv)
{
    struct totals totals;
    int status = 0;
    int first = 1;
    int i;

    memset(&totals, 0, sizeof totals);
    totals.mode = MODE_LOAD;
    if (argc < 2 || strcmp(argv[1], "-h") == 0 ||
        strcmp(argv[1], "--help") == 0) {
        fputs("Usage: lmsbcb [--check|--coverage] FILE.cb...\n"
              "Load each macro file, and write its errors as "
              "file:line:column: message.\n"
              "With --check, also check the types of its macros without "
              "running them,\n"
              "and write the count of macros checked.\n"
              "With --coverage, run each macro of the file which takes no "
              "argument,\n"
              "and write each line of each macro with \"ran\" or "
              "\"never\".\n",
              argc < 2 ? stderr : stdout);

        return argc < 2 ? 2 : 0;
    }
    if (strcmp(argv[1], "--check") == 0) {
        totals.mode = MODE_CHECK;
        first = 2;
    } else if (strcmp(argv[1], "--coverage") == 0) {
        totals.mode = MODE_COVERAGE;
        first = 2;
    }
    if (first >= argc) {
        fputs("lmsbcb: no file to check\n", stderr);

        return 2;
    }
    for (i = first; i < argc; i++) {
        struct totals *t = totals.mode == MODE_LOAD ? NULL : &totals;

        if (check_file(argv[i], argv[0], t) != 0) {
            status = 1;
        }
    }
    if (totals.mode == MODE_CHECK) {
        printf("lmsbcb: checked %zu macros, %zu findings\n", totals.macros,
               totals.findings);
    }
    if (totals.mode == MODE_COVERAGE) {
        printf("lmsbcb: coverage of %zu macros, %zu lines, %zu never run\n",
               totals.macros, totals.lines, totals.never);
    }

    return status;
}
