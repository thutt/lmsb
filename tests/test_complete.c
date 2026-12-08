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
 * Unit test of the completion of names (src/complete.c): the paths of files
 * and directories in a temporary tree (unique, ambiguous, none, directories,
 * tilde, variables, spaces and odd names, a symbolic link, a long list, an
 * unreadable directory, the case, the current directory), the matching and
 * the order of the buffers, a test against a simple reference matcher, and
 * the speed of the matching.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "complete.h"
#include "test_tmp.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>


/* The completion of "root/" followed by the text. */
static void
path_of(const char *text, int dirs_only, int ignore_case,
        struct completion *completion)
{
    char path[PATH_MAX * 2];

    snprintf(path, sizeof path, "%s/%s", root, text);
    CHECK(complete_path(path, dirs_only, ignore_case, completion) == 0);
}


/* Check that an item is "root/" and the name. */
static void
item_is(const struct completion *completion, size_t index, const char *name)
{
    char expected[PATH_MAX * 2];

    snprintf(expected, sizeof expected, "%s/%s", root, name);
    CHECK(index < completion->count);
    if (index < completion->count) {
        CHECK_TEXT(completion->items[index], expected);
    }
}


static void
make_tree(void)
{
    char name[64];
    size_t i;

    tmp_write("", "alpha.txt", "a", 0);
    tmp_write("", "alpha.c", "a", 0);
    tmp_write("", "beta", "b", 0);
    tmp_write("", ".hidden", "h", 0);
    tmp_write("", ".hush", "h", 0);
    tmp_write("", "with space.txt", "s", 0);
    tmp_write("", "with  two.txt", "s", 0);
    tmp_write("", "odd'$name\"x", "o", 0);
    tmp_write("", "UPPER.txt", "u", 0);
    tmp_write("", "upper2.txt", "u", 0);
    tmp_write("", "caf\xc3\xa9.txt", "c", 0);
    tmp_write("", "caf\xc3\xa8.txt", "c", 0);
    tmp_mkdir("src");
    tmp_write("src", "main.c", "m", 0);
    tmp_write("src", "main.h", "m", 0);
    tmp_write("src", ".dot", "m", 0);
    tmp_mkdir("src/deep");
    tmp_mkdir("sub dir");
    tmp_write("sub dir", "in side.txt", "x", 0);
    tmp_mkdir("empty");
    tmp_mkdir("many");
    for (i = 0; i < 5000; i++) {
        snprintf(name, sizeof name, "file%05zu.txt", i);
        tmp_write("many", name, "", 0);
    }
}


static void
test_common_and_names(void)
{
    struct completion c;
    char forward[] = "forward";
    char forget[] = "forget";
    char form[] = "form";
    char other[] = "other";
    char *names[] = { forward, forget, form, other, forward };

    CHECK(completion_names("for", names, 5, &c) == 0);
    CHECK(c.count == 3);
    CHECK_TEXT(c.items[0], "forget");
    CHECK_TEXT(c.items[1], "form");
    CHECK_TEXT(c.items[2], "forward");
    CHECK(completion_common(&c) == 3);
    completion_free(&c);
    CHECK(c.count == 0 && c.items == NULL);
    CHECK(completion_names("zzz", names, 5, &c) == 0);
    CHECK(c.count == 0);
    CHECK(completion_common(&c) == 0);

    /* The letters of two choices which differ in case. */
    CHECK(completion_add(&c, "Readme", "") == 0);
    CHECK(completion_add(&c, "readme.txt", "") == 0);
    CHECK(completion_common(&c) == 0);
    c.fold = 1;
    CHECK(completion_common(&c) == 6);
    completion_free(&c);

    /* The common part is cut at the start of a character. */
    CHECK(completion_add(&c, "caf\xc3\xa9", "") == 0);
    CHECK(completion_add(&c, "caf\xc3\xa8", "") == 0);
    CHECK(completion_common(&c) == 3);
    completion_free(&c);
}


static void
test_expand(void)
{
    char out[PATH_MAX * 2];
    char small[8];

    setenv("HOME", "/home/me", 1);
    setenv("LMT_VAR", "/var/x", 1);
    setenv("LMT_EMPTY", "", 1);
    unsetenv("LMT_UNSET");
    CHECK(complete_expand("~", out, sizeof out) == 0);
    CHECK_TEXT(out, "/home/me");
    CHECK(complete_expand("~/src/a.c", out, sizeof out) == 0);
    CHECK_TEXT(out, "/home/me/src/a.c");
    CHECK(complete_expand("~other/x", out, sizeof out) == 0);
    CHECK_TEXT(out, "~other/x");
    CHECK(complete_expand("a/~/b", out, sizeof out) == 0);
    CHECK_TEXT(out, "a/~/b");
    CHECK(complete_expand("$LMT_VAR/y", out, sizeof out) == 0);
    CHECK_TEXT(out, "/var/x/y");
    CHECK(complete_expand("${LMT_VAR}y/z", out, sizeof out) == 0);
    CHECK_TEXT(out, "/var/xy/z");
    CHECK(complete_expand("$LMT_VARy/z", out, sizeof out) == 0);
    CHECK_TEXT(out, "$LMT_VARy/z");
    CHECK(complete_expand("$LMT_UNSET/z", out, sizeof out) == 0);
    CHECK_TEXT(out, "$LMT_UNSET/z");
    CHECK(complete_expand("${LMT_UNSET}/z", out, sizeof out) == 0);
    CHECK_TEXT(out, "${LMT_UNSET}/z");
    CHECK(complete_expand("$LMT_EMPTY/z", out, sizeof out) == 0);
    CHECK_TEXT(out, "/z");
    CHECK(complete_expand("cost $5 and $ and ${} and ${x", out,
                          sizeof out) == 0);
    CHECK_TEXT(out, "cost $5 and $ and ${} and ${x");
    CHECK(complete_expand("", out, sizeof out) == 0);
    CHECK_TEXT(out, "");
    unsetenv("HOME");
    CHECK(complete_expand("~/x", out, sizeof out) == 0);
    CHECK_TEXT(out, "~/x");
    setenv("HOME", "", 1);
    CHECK(complete_expand("~/x", out, sizeof out) == 0);
    CHECK_TEXT(out, "~/x");

    /* The result must fit. */
    CHECK(complete_expand("1234567", small, sizeof small) == 0);
    CHECK_TEXT(small, "1234567");
    CHECK(complete_expand("12345678", small, sizeof small) != 0);
    CHECK(complete_expand("$LMT_VAR", small, 6) != 0);
    CHECK(complete_expand("$LMT_VAR", small, 7) == 0);
    CHECK(complete_expand("x", small, 0) != 0);
}


static void
test_paths(void)
{
    struct completion c;
    char path[PATH_MAX * 2];
    size_t i;

    /* Unique, ambiguous and none. */
    path_of("be", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "beta");
    completion_free(&c);
    path_of("alpha.", 0, 0, &c);
    CHECK(c.count == 2);
    item_is(&c, 0, "alpha.c");
    item_is(&c, 1, "alpha.txt");
    snprintf(path, sizeof path, "%s/alpha.", root);
    CHECK(completion_common(&c) == strlen(path));
    completion_free(&c);
    path_of("nothing", 0, 0, &c);
    CHECK(c.count == 0 && c.items == NULL);

    /* A directory has a slash; a typed slash goes into it. */
    path_of("sr", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "src/");
    completion_free(&c);
    path_of("src/", 0, 0, &c);
    CHECK(c.count == 3);
    item_is(&c, 0, "src/deep/");
    item_is(&c, 1, "src/main.c");
    item_is(&c, 2, "src/main.h");
    completion_free(&c);
    path_of("src/m", 0, 0, &c);
    CHECK(c.count == 2);
    completion_free(&c);
    path_of("empty/", 0, 0, &c);
    CHECK(c.count == 0);

    /* Names with a dot first only when a dot was typed. */
    path_of("", 0, 0, &c);
    for (i = 0; i < c.count; i++) {
        const char *base = strrchr(c.items[i], '/');

        CHECK(base != NULL && base[1] != '.');
    }
    completion_free(&c);
    path_of(".h", 0, 0, &c);
    CHECK(c.count == 2);
    item_is(&c, 0, ".hidden");
    item_is(&c, 1, ".hush");
    completion_free(&c);
    path_of("src/.", 0, 0, &c);
    CHECK(c.count == 2);
    item_is(&c, 0, "src/../");
    item_is(&c, 1, "src/.dot");
    completion_free(&c);

    /* A single dot and two dots complete to the parent directory. */
    path_of("src/..", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "src/../");
    completion_free(&c);
    CHECK(complete_path(".", 0, 0, &c) == 0);
    CHECK(c.count >= 1);
    CHECK_TEXT(c.items[0], "../");
    completion_free(&c);
    CHECK(complete_path("..", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "../");
    completion_free(&c);
    CHECK(complete_path("../", 0, 0, &c) == 0);
    completion_free(&c);

    /* Spaces and odd characters. */
    path_of("with", 0, 0, &c);
    CHECK(c.count == 2);
    item_is(&c, 0, "with  two.txt");
    item_is(&c, 1, "with space.txt");
    completion_free(&c);
    path_of("with s", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "with space.txt");
    completion_free(&c);
    path_of("sub dir/", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "sub dir/in side.txt");
    completion_free(&c);
    path_of("sub", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "sub dir/");
    completion_free(&c);
    path_of("odd", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "odd'$name\"x");
    completion_free(&c);
    path_of("caf", 0, 0, &c);
    CHECK(c.count == 2);
    CHECK(completion_common(&c) == strlen(root) + 4);
    completion_free(&c);

    /* Only directories. */
    path_of("", 1, 0, &c);
    CHECK(c.count == 4);
    item_is(&c, 0, "empty/");
    item_is(&c, 1, "many/");
    item_is(&c, 2, "src/");
    item_is(&c, 3, "sub dir/");
    completion_free(&c);
    path_of("src/", 1, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "src/deep/");
    completion_free(&c);
    path_of("be", 1, 0, &c);
    CHECK(c.count == 0);

    /* The case of the letters. */
    path_of("up", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "upper2.txt");
    completion_free(&c);
    path_of("UP", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "UPPER.txt");
    completion_free(&c);
    path_of("up", 0, 1, &c);
    CHECK(c.count == 2);
    item_is(&c, 0, "UPPER.txt");
    item_is(&c, 1, "upper2.txt");
    snprintf(path, sizeof path, "%s/upper", root);
    CHECK(completion_common(&c) == strlen(path));
    completion_free(&c);
    path_of("SRC/M", 0, 1, &c);
    CHECK(c.count == 0);
    path_of("SR", 0, 1, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "src/");
    completion_free(&c);
}


static void
test_special_places(void)
{
    struct completion c;
    char path[PATH_MAX * 2];
    char saved[PATH_MAX];

    /* A link to a directory has a slash; a broken link has none. */
    tmp_path(path, sizeof path, "", "lnk");
    CHECK(symlink("src", path) == 0);
    tmp_path(path, sizeof path, "", "broken");
    CHECK(symlink("nowhere", path) == 0);
    path_of("ln", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "lnk/");
    completion_free(&c);
    path_of("lnk/m", 0, 0, &c);
    CHECK(c.count == 2);
    item_is(&c, 0, "lnk/main.c");
    completion_free(&c);
    path_of("br", 0, 0, &c);
    CHECK(c.count == 1);
    item_is(&c, 0, "broken");
    completion_free(&c);
    path_of("br", 1, 0, &c);
    CHECK(c.count == 0);
    path_of("ln", 1, 0, &c);
    CHECK(c.count == 1);
    completion_free(&c);

    /* The tilde and the variables. */
    setenv("HOME", root, 1);
    CHECK(complete_path("~/al", 0, 0, &c) == 0);
    CHECK(c.count == 2);
    CHECK_TEXT(c.items[0], "~/alpha.c");
    completion_free(&c);
    CHECK(complete_path("~/src/ma", 0, 0, &c) == 0);
    CHECK(c.count == 2);
    CHECK_TEXT(c.items[1], "~/src/main.h");
    completion_free(&c);
    CHECK(complete_path("~", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "~/");
    completion_free(&c);
    setenv("LMT_ROOT", root, 1);
    CHECK(complete_path("$LMT_ROOT/be", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "$LMT_ROOT/beta");
    completion_free(&c);
    CHECK(complete_path("${LMT_ROOT}/sr", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "${LMT_ROOT}/src/");
    completion_free(&c);
    CHECK(complete_path("$LMT_ROOT", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "$LMT_ROOT/");
    completion_free(&c);
    CHECK(complete_path("$LMT_NOT_SET/be", 0, 0, &c) == 0);
    CHECK(c.count == 0);
    CHECK(complete_path("$LMT_NOT_SET", 0, 0, &c) == 0);
    CHECK(c.count == 0);
    unsetenv("HOME");
    CHECK(complete_path("~", 0, 0, &c) == 0);
    CHECK(c.count == 0);

    /* A relative name is relative to the current directory. */
    CHECK(getcwd(saved, sizeof saved) != NULL);
    CHECK(chdir(root) == 0);
    CHECK(complete_path("be", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "beta");
    completion_free(&c);
    CHECK(complete_path("src/ma", 0, 0, &c) == 0);
    CHECK(c.count == 2);
    CHECK_TEXT(c.items[0], "src/main.c");
    completion_free(&c);
    CHECK(complete_path("./sr", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "./src/");
    completion_free(&c);
    CHECK(complete_path("src/../sr", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "src/../src/");
    completion_free(&c);
    CHECK(chdir("src") == 0);
    CHECK(complete_path("ma", 0, 0, &c) == 0);
    CHECK(c.count == 2);
    completion_free(&c);
    CHECK(complete_path("../be", 0, 0, &c) == 0);
    CHECK(c.count == 1);
    CHECK_TEXT(c.items[0], "../beta");
    completion_free(&c);
    CHECK(chdir(saved) == 0);

    /* A directory which does not exist or cannot be read gives nothing. */
    path_of("none/x", 0, 0, &c);
    CHECK(c.count == 0 && c.items == NULL);
    path_of("beta/x", 0, 0, &c);
    CHECK(c.count == 0);
    tmp_mkdir("locked");
    tmp_write("locked", "secret", "s", 0);
    tmp_path(path, sizeof path, "", "locked");
    CHECK(chmod(path, 0) == 0);
    path_of("locked/", 0, 0, &c);
    CHECK(c.count == 0 || geteuid() == 0);
    completion_free(&c);
    CHECK(chmod(path, 0700) == 0);

    /* A text too long for a path gives nothing, and does not overflow. */
    {
        char *long_text = malloc(PATH_MAX * 3);

        CHECK(long_text != NULL);
        if (long_text != NULL) {
            memset(long_text, 'a', PATH_MAX * 2);
            long_text[PATH_MAX * 2] = '/';
            long_text[PATH_MAX * 2 + 1] = 'b';
            long_text[PATH_MAX * 2 + 2] = '\0';
            CHECK(complete_path(long_text, 0, 0, &c) == 0);
            CHECK(c.count == 0);
            long_text[PATH_MAX * 2] = '\0';
            CHECK(complete_path(long_text, 0, 0, &c) == 0);
            CHECK(c.count == 0);
            free(long_text);
        }
    }
}


static void
test_long_list(void)
{
    struct completion c;
    size_t i;

    path_of("many/", 0, 0, &c);
    CHECK(c.count == 5000);
    item_is(&c, 0, "many/file00000.txt");
    item_is(&c, 4999, "many/file04999.txt");
    for (i = 1; i < c.count; i++) {
        if (strcmp(c.items[i - 1], c.items[i]) >= 0) {
            CHECK(0);
            break;
        }
    }
    completion_free(&c);
    path_of("many/file0499", 0, 0, &c);
    CHECK(c.count == 10);
    completion_free(&c);
}


/* Buffers for the tests of the ranking. */
static struct complete_buffer
buffer_of(const char *name, const char *path, unsigned long order,
          int current)
{
    struct complete_buffer buffer;

    buffer.name = name;
    buffer.path = path;
    buffer.order = order;
    buffer.current = current;

    return buffer;
}


static void
test_buffers(void)
{
    struct complete_buffer list[8];
    size_t out[8];
    size_t found;
    char text[64];

    list[0] = buffer_of("main.c", "/home/me/src/main.c", 0, 1);
    list[1] = buffer_of("makefile", "/home/me/Makefile", 1, 0);
    list[2] = buffer_of("notes.txt", "/home/me/doc/notes.txt", 2, 0);
    list[3] = buffer_of("MAIN.h", "/home/me/src/MAIN.h", 3, 0);
    list[4] = buffer_of("scratch", NULL, 4, 0);
    list[5] = buffer_of("a b.c", "", 5, 0);
    list[6] = buffer_of("remain", "/tmp/remain", 6, 0);

    /* A prefix first, ordered by use with the current one last. */
    found = complete_buffers("ma", list, 7, out);
    CHECK(found == 4);
    CHECK(out[0] == 1 && out[1] == 3 && out[2] == 0 && out[3] == 6);
    CHECK(complete_buffer_class("ma", &list[1]) == COMPLETE_PREFIX);
    CHECK(complete_buffer_class("ma", &list[6]) == COMPLETE_SUBSTRING);
    CHECK(complete_buffer_class("sr", &list[0]) == COMPLETE_PATH);
    CHECK(complete_buffer_class("zz", &list[0]) == COMPLETE_NONE);
    CHECK(complete_buffer_class("zz", &list[4]) == COMPLETE_NONE);

    /* The path, and a slash. */
    found = complete_buffers("src/ma", list, 7, out);
    CHECK(found == 2);
    CHECK(out[0] == 3 && out[1] == 0);
    found = complete_buffers("DOC", list, 7, out);
    CHECK(found == 1 && out[0] == 2);
    found = complete_buffers("/tmp", list, 7, out);
    CHECK(found == 1 && out[0] == 6);

    /* A part of the name, without the start. */
    found = complete_buffers("c", list, 7, out);
    CHECK(found == 5);
    CHECK(out[0] == 4 && out[1] == 5 && out[2] == 0);
    found = complete_buffers("b.c", list, 7, out);
    CHECK(found == 1 && out[0] == 5);
    found = complete_buffers("a b", list, 7, out);
    CHECK(found == 1 && out[0] == 5);
    found = complete_buffers("nothing", list, 7, out);
    CHECK(found == 0);

    /* Nothing typed: every buffer, the current one last. */
    found = complete_buffers("", list, 7, out);
    CHECK(found == 7);
    CHECK(out[0] == 1 && out[1] == 2 && out[5] == 6 && out[6] == 0);

    /* An exact name is first even when it was used long ago. */
    list[1] = buffer_of("ma", NULL, 1, 0);
    list[6] = buffer_of("mad", NULL, 6, 0);
    list[0] = buffer_of("main.c", NULL, 0, 0);
    found = complete_buffers("ma", list, 7, out);
    CHECK(found >= 3 && out[0] == 1);
    list[1] = buffer_of("makefile", "/home/me/Makefile", 1, 0);
    list[6] = buffer_of("remain", "/tmp/remain", 6, 0);
    list[0] = buffer_of("main.c", "/home/me/src/main.c", 0, 1);

    /* The text which Tab adds. */
    found = complete_buffers("m", list, 7, out);
    CHECK(complete_buffer_text("m", list, out, found, text, sizeof text) == 0);
    CHECK_TEXT(text, "ma");
    found = complete_buffers("mak", list, 7, out);
    CHECK(complete_buffer_text("mak", list, out, found, text,
                               sizeof text) == 0);
    CHECK_TEXT(text, "makefile");
    found = complete_buffers("ma", list, 7, out);
    CHECK(complete_buffer_text("ma", list, out, found, text, sizeof text) == 0);
    CHECK_TEXT(text, "");
    found = complete_buffers("note", list, 7, out);
    CHECK(complete_buffer_text("note", list, out, found, text,
                               sizeof text) == 0);
    CHECK_TEXT(text, "notes.txt");
    found = complete_buffers("ota", list, 7, out);
    CHECK(found == 0);
    CHECK(complete_buffer_text("ota", list, out, found, text,
                               sizeof text) == 0);
    CHECK_TEXT(text, "");
    found = complete_buffers("tes", list, 7, out);
    CHECK(found == 1);
    CHECK(complete_buffer_text("tes", list, out, found, text,
                               sizeof text) == 0);
    CHECK_TEXT(text, "notes.txt");
    found = complete_buffers("MA", list, 7, out);
    CHECK(complete_buffer_text("MA", list, out, found, text, sizeof text) == 0);
    CHECK_TEXT(text, "");
    found = complete_buffers("MAK", list, 7, out);
    CHECK(complete_buffer_text("MAK", list, out, found, text,
                               sizeof text) == 0);
    CHECK_TEXT(text, "makefile");
    found = complete_buffers("mak", list, 7, out);
    CHECK(complete_buffer_text("mak", list, out, found, text, 5) != 0);
    CHECK(complete_buffer_text("mak", list, out, found, text, 0) != 0);
}


/* The letters of the text made small, as the reference wants them. */
static void
lower_copy(const char *text, char *out)
{
    static const char lower[] = "abcdefghijklmnopqrstuvwxyz";
    size_t i;

    for (i = 0; text != NULL && text[i] != '\0'; i++) {
        out[i] = text[i] >= 'A' && text[i] <= 'Z' ? lower[text[i] - 'A'] :
            text[i];
        out[i + 1] = '\0';
    }
    if (text == NULL || text[0] == '\0') {
        out[0] = '\0';
    }
}


/* The reference: a buffer matches a text by a plain search of the small
 * letters; the result is the class, or -1 for no match. */
static int
reference_class(const char *typed, const struct complete_buffer *buffer)
{
    char name[64];
    char path[64];
    char text[64];

    lower_copy(typed, text);
    lower_copy(buffer->name, name);
    lower_copy(buffer->path, path);
    if (strncmp(name, text, strlen(text)) == 0) {
        return 0;
    }
    if (strstr(name, text) != NULL) {
        return 1;
    }
    if (strstr(path, text) != NULL) {
        return 2;
    }

    return -1;
}


/* The order of two buffers by the reference rules: the class, then an exact
 * name, then the current buffer last, then the order of use, then the place.
 * Returns less than zero if the first goes first. */
static int
reference_compare(const char *typed, const struct complete_buffer *list,
                  size_t first, size_t second)
{
    int class_first = reference_class(typed, &list[first]);
    int class_second = reference_class(typed, &list[second]);
    int exact_first = typed[0] != '\0' &&
        strcmp(list[first].name, typed) == 0;
    int exact_second = typed[0] != '\0' &&
        strcmp(list[second].name, typed) == 0;

    if (class_first != class_second) {
        return class_first < class_second ? -1 : 1;
    }
    if (exact_first != exact_second) {
        return exact_first != 0 ? -1 : 1;
    }
    if (list[first].current != list[second].current) {
        return list[first].current == 0 ? -1 : 1;
    }
    if (list[first].order != list[second].order) {
        return list[first].order < list[second].order ? -1 : 1;
    }

    return first < second ? -1 : 1;
}


static unsigned long
next_random(unsigned long *state)
{
    *state = *state * 1103515245UL + 12345UL;

    return (*state >> 8) & 0xffffUL;
}


static void
random_text(unsigned long *state, char *out, size_t length)
{
    static const char alphabet[] = "abAB./ _x";
    size_t i;

    for (i = 0; i < length; i++) {
        out[i] = alphabet[next_random(state) % (sizeof alphabet - 1)];
    }
    out[length] = '\0';
}


static void
test_model(void)
{
    enum { COUNT = 12, ROUNDS = 400 };
    struct complete_buffer list[COUNT];
    char names[COUNT][8];
    char paths[COUNT][16];
    unsigned long state = 12345;
    size_t out[COUNT];
    size_t round_number;

    for (round_number = 0; round_number < ROUNDS; round_number++) {
        char typed[8];
        size_t i;
        size_t found;
        size_t expected = 0;
        size_t previous = 0;
        int have_previous = 0;
        int bad = 0;

        for (i = 0; i < COUNT; i++) {
            random_text(&state, names[i], 1 + next_random(&state) % 5);
            random_text(&state, paths[i], next_random(&state) % 10);
            list[i] = buffer_of(names[i], paths[i], (i * 7) % COUNT,
                                i == round_number % COUNT);
        }
        random_text(&state, typed, next_random(&state) % 4);
        found = complete_buffers(typed, list, COUNT, out);
        for (i = 0; i < COUNT; i++) {
            if (reference_class(typed, &list[i]) >= 0) {
                expected++;
            }
        }
        CHECK(found == expected);
        for (i = 0; i < found; i++) {
            if (reference_class(typed, &list[out[i]]) < 0) {
                bad = 1;
            }
            if (have_previous != 0 &&
                reference_compare(typed, list, previous, out[i]) >= 0) {
                bad = 1;
            }
            previous = out[i];
            have_previous = 1;
        }
        CHECK(bad == 0);
    }
}


/* The time in nanoseconds. */
static long
nanoseconds(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return now.tv_sec * 1000000000L + now.tv_nsec;
}


static void
test_speed(void)
{
    enum { COUNT = 1000 };
    static char names[COUNT][32];
    static char paths[COUNT][64];
    static struct complete_buffer list[COUNT];
    static size_t out[COUNT];
    const char *typed = "src/module_0042.c";
    size_t i;
    size_t length;
    long start;
    long spent;
    size_t total = 0;

    for (i = 0; i < COUNT; i++) {
        snprintf(names[i], sizeof names[i], "module_%04zu.c", i);
        snprintf(paths[i], sizeof paths[i], "/home/me/src/module_%04zu.c", i);
        list[i] = buffer_of(names[i], paths[i], i, i == 0);
    }

    /* The letters of a name, typed one after the other. */
    start = nanoseconds();
    for (length = 1; length <= 17; length++) {
        char part[32];

        memcpy(part, typed, length);
        part[length] = '\0';
        total += complete_buffers(part, list, COUNT, out);
    }
    for (length = 1; length <= 3; length++) {
        char part[32];

        memcpy(part, "module_0042.c", length);
        part[length] = '\0';
        total += complete_buffers(part, list, 100, out);
    }
    spent = nanoseconds() - start;
    CHECK(total > 0);
    CHECK(spent < 50000000L);
    if (spent >= 50000000L) {
        printf("  20 matches took %ld nanoseconds\n", spent);
    }
}


int
main(void)
{
    char saved[PATH_MAX];

    if (tmp_make_root("bcompl") != 0) {
        return 1;
    }
    CHECK(getcwd(saved, sizeof saved) != NULL);
    make_tree();
    test_common_and_names();
    test_expand();
    test_paths();
    test_special_places();
    test_long_list();
    test_buffers();
    test_model();
    test_speed();
    CHECK(chdir(saved) == 0);
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_complete: %d checks failed\n", failures);

        return 1;
    }
    printf("test_complete: all checks passed\n");

    return 0;
}
