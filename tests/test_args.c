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
 * Unit test of the command line.
 */

#include "args.h"
#include "check.h"

#include <stdio.h>
#include <string.h>


/*
 * The arguments of main are not constant, so the test copies each of its
 * argument strings into a pool, from which the copies are never freed.
 */
static char *
text(const char *string)
{
    static char pool[128][64];
    static size_t used = 0;
    char *copy = pool[used];

    used++;
    snprintf(copy, sizeof pool[0], "%s", string);

    return copy;
}


static int
parse(int argc, char **argv, struct args *args, char *error)
{
    return args_parse(argc, argv, args, error, 100);
}


static void
test_good(void)
{
    struct args args;
    char error[100];
    char *none[] = {text("lmsb")};
    char *one[] = {text("lmsb"), text("notes.txt")};
    char *help[] = {text("lmsb"), text("--help")};
    char *shorthand[] = {text("lmsb"), text("-h")};
    char *version[] = {text("lmsb"), text("--version")};
    char *both[] = {text("lmsb"), text("-h"), text("notes.txt")};
    char *dash[] = {text("lmsb"), text("-")};
    char *ended[] = {text("lmsb"), text("--"), text("-x")};
    char *ended_help[] = {text("lmsb"), text("--"), text("--help")};

    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.help == 0);
    CHECK(args.file_count == 0);

    CHECK(parse(2, one, &args, error) == 0);
    CHECK(args.help == 0);
    CHECK_TEXT(args.files[0], "notes.txt");

    CHECK(parse(2, help, &args, error) == 0);
    CHECK(args.help == 1);
    CHECK(args.file_count == 0);

    CHECK(parse(2, version, &args, error) == 0);
    CHECK(args.version == 1);
    CHECK(args.help == 0);
    CHECK(args.file_count == 0);

    CHECK(parse(2, shorthand, &args, error) == 0);
    CHECK(args.help == 1);

    CHECK(parse(3, both, &args, error) == 0);
    CHECK(args.help == 1);
    CHECK_TEXT(args.files[0], "notes.txt");

    CHECK(parse(2, dash, &args, error) == 0);
    CHECK_TEXT(args.files[0], "-");

    CHECK(parse(3, ended, &args, error) == 0);
    CHECK_TEXT(args.files[0], "-x");
    CHECK(args.help == 0);

    CHECK(parse(3, ended_help, &args, error) == 0);
    CHECK_TEXT(args.files[0], "--help");
    CHECK(args.help == 0);
}


static void
test_bad(void)
{
    struct args args;
    char error[100];
    char *unknown[] = {text("lmsb"), text("--frobnicate")};
    char *letter[] = {text("lmsb"), text("-x"), text("notes.txt")};
    char *late[] = {text("lmsb"), text("notes.txt"), text("--bogus")};
    char *dash_one[] = {text("lmsb"), text("one.txt"), text("-z")};
    char *small[] = {text("lmsb"),
                     text("--a-very-long-option-name-that-does-not-fit")};
    char tiny[8];

    CHECK(parse(2, unknown, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--frobnicate'");

    CHECK(parse(3, letter, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '-x'");

    CHECK(parse(3, late, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--bogus'");

    CHECK(parse(3, dash_one, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '-z'");

    /* A message which does not fit is cut, and is still a string. */
    CHECK(args_parse(2, small, &args, tiny, sizeof tiny) != 0);
    CHECK(strlen(tiny) == sizeof tiny - 1);
    CHECK(strncmp(tiny, "lmsb: unkn", 7) == 0);

    /* No room at all for a message is allowed. */
    CHECK(args_parse(2, small, &args, NULL, 0) != 0);
}


static void
test_many_files(void)
{
    struct args args;
    char error[100];
    char *three[] = {text("lmsb"), text("a.txt"), text("b.txt"),
                     text("c.txt")};
    char *mixed[] = {text("lmsb"), text("a.txt"), text("-R"), text("b.txt"),
                     text("--"), text("-x")};
    char *none[] = {text("lmsb"), text("--default-size")};
    static char names[ARGS_MAX_FILES + 2][16];
    static char *many[ARGS_MAX_FILES + 2];
    size_t i;

    CHECK(parse(4, three, &args, error) == 0);
    CHECK(args.file_count == 3);
    CHECK_TEXT(args.files[0], "a.txt");
    CHECK_TEXT(args.files[1], "b.txt");
    CHECK_TEXT(args.files[2], "c.txt");
    CHECK(args.read_only == 0);

    /* The options may come between the names, and a name after "--" is a
     * file even when it begins with a dash. */
    CHECK(parse(6, mixed, &args, error) == 0);
    CHECK(args.file_count == 3);
    CHECK_TEXT(args.files[0], "a.txt");
    CHECK_TEXT(args.files[1], "b.txt");
    CHECK_TEXT(args.files[2], "-x");
    CHECK(args.read_only == 1);

    CHECK(parse(2, none, &args, error) == 0);
    CHECK(args.file_count == 0);

    /* The names are kept in the order given, and the limit is ARGS_MAX_FILES
     * of them. */
    snprintf(names[0], sizeof names[0], "lmsb");
    many[0] = names[0];
    for (i = 1; i < ARGS_MAX_FILES + 2; i++) {
        snprintf(names[i], sizeof names[i], "f%zu.txt", i);
        many[i] = names[i];
    }
    CHECK(parse(ARGS_MAX_FILES + 1, many, &args, error) == 0);
    CHECK(args.file_count == ARGS_MAX_FILES);
    CHECK_TEXT(args.files[0], "f1.txt");
    CHECK_TEXT(args.files[ARGS_MAX_FILES - 1], "f200.txt");
    CHECK(parse(ARGS_MAX_FILES + 2, many, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: too many files; extra file 'f201.txt'");
}


/* A name which is a directory is parsed as a file: whether it is one is
 * decided when the program opens it, not by the arguments. */
static void
test_directory_names(void)
{
    struct args args;
    char error[100];
    char *dirs[] = {text("lmsb"), text("sub"), text("b.txt"), text("."),
                    text("-R"), text("..")};

    CHECK(parse(6, dirs, &args, error) == 0);
    CHECK(args.file_count == 4);
    CHECK_TEXT(args.files[0], "sub");
    CHECK_TEXT(args.files[1], "b.txt");
    CHECK_TEXT(args.files[2], ".");
    CHECK_TEXT(args.files[3], "..");
    CHECK(args.read_only == 1);
}


static void
test_default_size(void)
{
    struct args args;
    char error[100];
    char *none[] = {text("lmsb")};
    char *alone[] = {text("lmsb"), text("--default-size")};
    char *before[] = {text("lmsb"), text("--default-size"), text("a.txt")};
    char *after[] = {text("lmsb"), text("a.txt"), text("--default-size")};
    char *ended[] = {text("lmsb"), text("--"), text("--default-size")};
    char *near[] = {text("lmsb"), text("--default-sizes")};

    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.default_size == 0);

    CHECK(parse(2, alone, &args, error) == 0);
    CHECK(args.default_size == 1);
    CHECK(args.file_count == 0);

    CHECK(parse(3, before, &args, error) == 0);
    CHECK(args.default_size == 1);
    CHECK_TEXT(args.files[0], "a.txt");

    CHECK(parse(3, after, &args, error) == 0);
    CHECK(args.default_size == 1);
    CHECK_TEXT(args.files[0], "a.txt");

    /* After "--" the word is a file name, not an option. */
    CHECK(parse(3, ended, &args, error) == 0);
    CHECK(args.default_size == 0);
    CHECK_TEXT(args.files[0], "--default-size");

    /* The option is an exact word; the parse starts from "not given". */
    CHECK(parse(2, near, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--default-sizes'");
    args.default_size = 1;
    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.default_size == 0);
}


static void
test_read_only_option(void)
{
    struct args args;
    char error[100];
    char *none[] = {text("lmsb")};
    char *brief[] = {text("lmsb"), text("-R"), text("a.txt")};
    char *whole[] = {text("lmsb"), text("a.txt"), text("--read-only")};
    char *ended[] = {text("lmsb"), text("--"), text("-R")};
    char *near[] = {text("lmsb"), text("--read-onl")};

    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.read_only == 0);
    CHECK(parse(3, brief, &args, error) == 0);
    CHECK(args.read_only == 1);
    CHECK_TEXT(args.files[0], "a.txt");
    CHECK(parse(3, whole, &args, error) == 0);
    CHECK(args.read_only == 1);
    CHECK_TEXT(args.files[0], "a.txt");
    CHECK(parse(3, ended, &args, error) == 0);
    CHECK(args.read_only == 0);
    CHECK_TEXT(args.files[0], "-R");
    CHECK(parse(2, near, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--read-onl'");
    args.read_only = 1;
    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.read_only == 0);
    CHECK(strstr(args_help_text(), "-R, --read-only") != NULL);
}


static void
test_ide_option(void)
{
    struct args args;
    char error[100];
    char *none[] = {text("lmsb")};
    char *plain[] = {text("lmsb"), text("--ide")};
    char *named[] = {text("lmsb"), text("--ide=/run/lmsb.sock"), text("a.txt")};
    char *empty[] = {text("lmsb"), text("--ide=")};
    char *near[] = {text("lmsb"), text("--ides")};
    char *ended[] = {text("lmsb"), text("--"), text("--ide")};

    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.ide == 0 && args.ide_path == NULL);
    CHECK(parse(2, plain, &args, error) == 0);
    CHECK(args.ide == 1 && args.ide_path == NULL && args.file_count == 0);
    CHECK(parse(3, named, &args, error) == 0);
    CHECK(args.ide == 1);
    CHECK_TEXT(args.ide_path, "/run/lmsb.sock");
    CHECK_TEXT(args.files[0], "a.txt");
    CHECK(parse(2, empty, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--ide='");
    CHECK(parse(2, near, &args, error) != 0);
    CHECK(parse(3, ended, &args, error) == 0);
    CHECK(args.ide == 0);
    CHECK_TEXT(args.files[0], "--ide");
    CHECK(strstr(args_help_text(), "--ide[=PATH]") != NULL);
}


static void
test_texts(void)
{
    const char *help = args_help_text();
    const char *shorter = args_short_usage();

    CHECK(strstr(help, "Usage: lmsb") != NULL);
    CHECK(strstr(help, "--help") != NULL);
    CHECK(strstr(help, "-h") != NULL);
    CHECK(strstr(help, "--  ") != NULL);
    CHECK(strstr(help, "--default-size") != NULL);
    CHECK(strstr(help, "80 columns by 50 rows") != NULL);
    CHECK(strstr(help, "[FILE]...") != NULL);
    CHECK(strstr(help, "is a directory") != NULL);
    CHECK(strstr(help, "dired") != NULL);
    CHECK(help[strlen(help) - 1] == '\n');

    CHECK(strstr(shorter, "Usage: lmsb") != NULL);
    CHECK(strstr(shorter, "[FILE]...") != NULL);
    CHECK(strstr(shorter, "lmsb --help") != NULL);
    CHECK(shorter[strlen(shorter) - 1] == '\n');
    CHECK(strlen(shorter) < strlen(help));
}


int
main(void)
{
    test_good();
    test_bad();
    test_many_files();
    test_directory_names();
    test_default_size();
    test_read_only_option();
    test_ide_option();
    test_texts();

    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
