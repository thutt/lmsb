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
    char *both[] = {text("lmsb"), text("-h"), text("notes.txt")};
    char *dash[] = {text("lmsb"), text("-")};
    char *ended[] = {text("lmsb"), text("--"), text("-x")};
    char *ended_help[] = {text("lmsb"), text("--"), text("--help")};

    CHECK(parse(1, none, &args, error) == 0);
    CHECK(args.help == 0);
    CHECK(args.file == NULL);

    CHECK(parse(2, one, &args, error) == 0);
    CHECK(args.help == 0);
    CHECK_TEXT(args.file, "notes.txt");

    CHECK(parse(2, help, &args, error) == 0);
    CHECK(args.help == 1);
    CHECK(args.file == NULL);

    CHECK(parse(2, shorthand, &args, error) == 0);
    CHECK(args.help == 1);

    CHECK(parse(3, both, &args, error) == 0);
    CHECK(args.help == 1);
    CHECK_TEXT(args.file, "notes.txt");

    CHECK(parse(2, dash, &args, error) == 0);
    CHECK_TEXT(args.file, "-");

    CHECK(parse(3, ended, &args, error) == 0);
    CHECK_TEXT(args.file, "-x");
    CHECK(args.help == 0);

    CHECK(parse(3, ended_help, &args, error) == 0);
    CHECK_TEXT(args.file, "--help");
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
    char *two[] = {text("lmsb"), text("one.txt"), text("two.txt")};
    char *small[] = {text("lmsb"),
                     text("--a-very-long-option-name-that-does-not-fit")};
    char tiny[8];

    CHECK(parse(2, unknown, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--frobnicate'");

    CHECK(parse(3, letter, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '-x'");

    CHECK(parse(3, late, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--bogus'");

    CHECK(parse(3, two, &args, error) != 0);
    CHECK_TEXT(error,
               "lmsb: only one file can be edited; extra file 'two.txt'");

    /* A message which does not fit is cut, and is still a string. */
    CHECK(args_parse(2, small, &args, tiny, sizeof tiny) != 0);
    CHECK(strlen(tiny) == sizeof tiny - 1);
    CHECK(strncmp(tiny, "lmsb: unkn", 7) == 0);

    /* No room at all for a message is allowed. */
    CHECK(args_parse(2, small, &args, NULL, 0) != 0);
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
    CHECK(args.file == NULL);

    CHECK(parse(3, before, &args, error) == 0);
    CHECK(args.default_size == 1);
    CHECK_TEXT(args.file, "a.txt");

    CHECK(parse(3, after, &args, error) == 0);
    CHECK(args.default_size == 1);
    CHECK_TEXT(args.file, "a.txt");

    /* After "--" the word is a file name, not an option. */
    CHECK(parse(3, ended, &args, error) == 0);
    CHECK(args.default_size == 0);
    CHECK_TEXT(args.file, "--default-size");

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
    CHECK_TEXT(args.file, "a.txt");
    CHECK(parse(3, whole, &args, error) == 0);
    CHECK(args.read_only == 1);
    CHECK_TEXT(args.file, "a.txt");
    CHECK(parse(3, ended, &args, error) == 0);
    CHECK(args.read_only == 0);
    CHECK_TEXT(args.file, "-R");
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
    CHECK(args.ide == 1 && args.ide_path == NULL && args.file == NULL);
    CHECK(parse(3, named, &args, error) == 0);
    CHECK(args.ide == 1);
    CHECK_TEXT(args.ide_path, "/run/lmsb.sock");
    CHECK_TEXT(args.file, "a.txt");
    CHECK(parse(2, empty, &args, error) != 0);
    CHECK_TEXT(error, "lmsb: unknown option '--ide='");
    CHECK(parse(2, near, &args, error) != 0);
    CHECK(parse(3, ended, &args, error) == 0);
    CHECK(args.ide == 0);
    CHECK_TEXT(args.file, "--ide");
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
    CHECK(help[strlen(help) - 1] == '\n');

    CHECK(strstr(shorter, "Usage: lmsb") != NULL);
    CHECK(strstr(shorter, "lmsb --help") != NULL);
    CHECK(shorter[strlen(shorter) - 1] == '\n');
    CHECK(strlen(shorter) < strlen(help));
}


int
main(void)
{
    test_good();
    test_bad();
    test_default_size();
    test_read_only_option();
    test_ide_option();
    test_texts();

    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
