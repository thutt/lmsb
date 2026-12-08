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


/* Load one file.  Returns 0 if it loaded, else 1 after writing the error. */
static int
check_file(const char *name, const char *argv0)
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
    }
    editor_free(&editor);

    return rc;
}


int
main(int argc, char **argv)
{
    int status = 0;
    int i;

    if (argc < 2 || strcmp(argv[1], "-h") == 0 ||
        strcmp(argv[1], "--help") == 0) {
        fputs("Usage: lmsbcb FILE.cb...\n"
              "Load each macro file, and write its errors as "
              "file:line:column: message.\n", argc < 2 ? stderr : stdout);

        return argc < 2 ? 2 : 0;
    }
    for (i = 1; i < argc; i++) {
        if (check_file(argv[i], argv[0]) != 0) {
            status = 1;
        }
    }

    return status;
}
