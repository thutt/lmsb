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
 * Test of the layout of the build directory (item C80): every file of the
 * directory macros of the source tree is in the directory macros of the build,
 * none of them is beside the program, and the built program finds them with no
 * variable of the environment.  The makefile builds the program and the macro
 * files before this test runs.  The build directory is the one above the one
 * of this test.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "test_tmp.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char build_dir[PATH_MAX];


/* Tells whether two files can be read and hold the same bytes. */
static int
same_file(const char *first, const char *second)
{
    FILE *one = fopen(first, "rb");
    FILE *two = fopen(second, "rb");
    int same = one != NULL && two != NULL;

    while (same != 0) {
        int a = getc(one);
        int b = getc(two);

        same = a == b;
        if (a == EOF) {
            break;
        }
    }
    if (one != NULL) {
        fclose(one);
    }
    if (two != NULL) {
        fclose(two);
    }

    return same;
}


/* Look at every file below the directory "relative" of the macros of the
 * source tree ("" is the directory macros itself).  Returns how many files
 * were seen. */
static size_t
check_tree(const char *relative)
{
    char path[PATH_MAX * 2];
    DIR *stream;
    struct dirent *entry;
    size_t seen = 0;

    snprintf(path, sizeof path, "%s/%s", LMSB_MACROS_SOURCE, relative);
    stream = opendir(path);
    CHECK(stream != NULL);
    if (stream == NULL) {
        return 0;
    }
    while ((entry = readdir(stream)) != NULL) {
        char name[PATH_MAX];
        char source[PATH_MAX * 3];
        char built[PATH_MAX * 3];
        char beside[PATH_MAX * 3];
        size_t length = strlen(entry->d_name);
        struct stat status;

        /* Hidden files and the backups of an editor are not shipped. */
        if (entry->d_name[0] == '.' || entry->d_name[length - 1] == '~') {
            continue;
        }
        snprintf(name, sizeof name, "%s%s%s", relative,
                 relative[0] != '\0' ? "/" : "", entry->d_name);
        snprintf(source, sizeof source, "%s/%s", LMSB_MACROS_SOURCE, name);
        snprintf(built, sizeof built, "%s/macros/%s", build_dir, name);
        snprintf(beside, sizeof beside, "%s/%s", build_dir, name);
        CHECK(stat(source, &status) == 0);
        if (S_ISDIR(status.st_mode)) {
            seen += check_tree(name);
            continue;
        }
        seen++;
        if (same_file(source, built) == 0) {
            printf("FAILED: %s is not a copy of %s\n", built, source);
            failures++;
        }
        if (access(beside, F_OK) == 0) {
            printf("FAILED: %s is beside the program\n", beside);
            failures++;
        }
    }
    closedir(stream);

    return seen;
}


/* No macro file of any name is beside the program. */
static void
test_beside_program(void)
{
    DIR *stream = opendir(build_dir);
    struct dirent *entry;

    CHECK(stream != NULL);
    if (stream == NULL) {
        return;
    }
    while ((entry = readdir(stream)) != NULL) {
        const char *dot = strrchr(entry->d_name, '.');

        if (dot != NULL && strcmp(dot, ".cb") == 0) {
            printf("FAILED: %s is beside the program\n", entry->d_name);
            failures++;
        }
    }
    closedir(stream);
}


/* The editor finds the start-up file, and what it loads, in the directories
 * which the place of the built program gives. */
static void
test_startup_from_build(void)
{
    static struct editor editor;
    char program[PATH_MAX + 8];
    char wanted[PATH_MAX + 8];
    char generated[PATH_MAX + 40];
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    size_t count;

    snprintf(program, sizeof program, "%s/lmsb", build_dir);
    snprintf(wanted, sizeof wanted, "%s/macros", build_dir);
    snprintf(generated, sizeof generated, "%s/macros/help/generated.hlp",
             build_dir);
    CHECK(access(program, X_OK) == 0);
    CHECK(access(generated, R_OK) == 0);
    count = macro_dirs(program, NULL, dirs, EDITOR_DIRS);
    CHECK(count == 2);
    CHECK_TEXT(dirs[0], wanted);
    CHECK(editor_init(&editor, 80, 24) == 0);
    editor_set_dirs(&editor, dirs, count);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
    editor_free(&editor);
}


/* Run the built macro compiler on a file with the text, with no macro path;
 * returns what system gives. */
static int
compile(const char *text)
{
    char file[PATH_MAX * 2];
    char command[PATH_MAX * 4];

    tmp_write("", "probe.cb", text, 0);
    tmp_path(file, sizeof file, "", "probe.cb");
    snprintf(command, sizeof command,
             "env -u LMSB_MACRO_PATH '%s/lmsbcb' '%s' 2>/dev/null",
             build_dir, file);

    return system(command);
}


/* The built program of the macro compiler finds a shipped module. */
static void
test_program_finds_modules(void)
{
    CHECK(compile("#include \"words\"\nmodule probe { }\n") == 0);
    CHECK(compile("#include \"no_such_module\"\nmodule probe { }\n") != 0);
}


int
main(void)
{
    ssize_t length = readlink("/proc/self/exe", build_dir,
                              sizeof build_dir - 1);
    size_t i;

    if (length <= 0) {
        printf("FAILED: cannot find this program\n");

        return 1;
    }
    build_dir[length] = '\0';
    for (i = 0; i < 2; i++) {
        char *slash = strrchr(build_dir, '/');

        if (slash != NULL) {
            *slash = '\0';
        }
    }
    if (tmp_make_root("blayout") != 0) {
        return 1;
    }
    CHECK(check_tree("") > 0);
    test_beside_program();
    test_startup_from_build();
    test_program_finds_modules();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_layout: %d failures\n", failures);

        return 1;
    }

    return 0;
}
