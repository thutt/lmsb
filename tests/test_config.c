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
 * Unit test of the configuration: the place of the file, reading with its
 * errors and line numbers, typed reads, setting and writing back (comments and
 * unknown keys kept), quoting, and the atomic write with failures of every
 * system call of a save.  No display is needed, nothing waits and nothing
 * depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "session_helpers.h"
#include "conv.h"

static char root[PATH_MAX];


/* Read a text into a fresh configuration. */
static void
parse_text(struct config *config, const char *text)
{
    config_init(config);
    CHECK(config_parse(config, text, strlen(text)) == 0);
}


static int
problem_on_line(const struct config *config, int line, const char *part)
{
    size_t i;

    for (i = 0; i < config_problem_count(config); i++) {
        const struct config_problem *problem = config_problem(config, i);

        if (problem->line == line && strstr(problem->text, part) != NULL) {
            return 1;
        }
    }

    return 0;
}


static void
test_default_path(void)
{
    char path[PATH_MAX];
    char tiny[8];

    CHECK(config_default_path("/x/c", "/home", path, sizeof path) == 0);
    CHECK_TEXT(path, "/x/c");
    CHECK(config_default_path("", "/home", path, sizeof path) == 0);
    CHECK_TEXT(path, "/home/.lmsb/config");
    CHECK(config_default_path(NULL, "/home/u", path, sizeof path) == 0);
    CHECK_TEXT(path, "/home/u/.lmsb/config");
    CHECK(config_default_path(NULL, NULL, path, sizeof path) != 0);
    CHECK(config_default_path("", "", path, sizeof path) != 0);
    CHECK(config_default_path("/a/very/long/name", NULL, tiny,
                              sizeof tiny) != 0);
}


static void
test_parse(void)
{
    struct config config;
    const char *text =
        "# A comment.\n"
        "\n"
        "font::family = Liberation Mono\n"
        "font::size=14\n"
        "  window::columns   =   90   \n"
        "tabs::c = 4\n"
        "note = \"  padded \\\"q\\\" \\n end\"\n";

    parse_text(&config, text);
    CHECK(config_problem_count(&config) == 1);
    CHECK(problem_on_line(&config, 7, "'note' is not known") != 0);
    CHECK_TEXT(config_get(&config, "font::family"), "Liberation Mono");
    CHECK_TEXT(config_get(&config, "font::size"), "14");
    CHECK_TEXT(config_get(&config, "window::columns"), "90");
    CHECK_TEXT(config_get(&config, "note"), "  padded \"q\" \n end");
    CHECK(config_get(&config, "window::rows") == NULL);
    CHECK(config_get(&config, "font") == NULL);
    CHECK(config_unknown_count(&config) == 1);
    CHECK_TEXT(config_unknown_key(&config, 0), "note");
    CHECK(config_unknown_key(&config, 1) == NULL);
    config_free(&config);

    /* An empty file, a file with no end of line at the end, and CR LF. */
    parse_text(&config, "");
    CHECK(config_problem_count(&config) == 0);
    CHECK(config_get(&config, "font::size") == NULL);
    config_free(&config);
    parse_text(&config, "backup = true");
    CHECK_TEXT(config_get(&config, "backup"), "true");
    config_free(&config);
    parse_text(&config, "backup = false\r\nfont::size = 9\r\n");
    CHECK_TEXT(config_get(&config, "backup"), "false");
    CHECK_TEXT(config_get(&config, "font::size"), "9");
    CHECK(config_problem_count(&config) == 0);
    config_free(&config);
}


static void
test_problems(void)
{
    struct config config;
    const char *text =
        "# line 1\n"
        "this line has no equals\n"
        "bad key = 1\n"
        "colour.scheme = dark\n"
        "font::size = huge\n"
        "window::rows = 3\n"
        "backup = maybe\n"
        "note = \"unterminated\n"
        "note2 = \"ok\" trailing\n"
        "margins::left = 2\n"
        "margins::left = 3\n"
        "= novalue\n"
        "autosave::idle = 0\n";

    parse_text(&config, text);
    CHECK(problem_on_line(&config, 2, "no '='") != 0);
    CHECK(problem_on_line(&config, 3, "not a good name") != 0);
    CHECK(problem_on_line(&config, 4, "not known") != 0);
    CHECK(problem_on_line(&config, 4, "colour.scheme") != 0);
    CHECK(problem_on_line(&config, 5, "not good") != 0);
    CHECK(problem_on_line(&config, 6, "window::rows") != 0);
    CHECK(problem_on_line(&config, 7, "backup") != 0);
    CHECK(problem_on_line(&config, 8, "quoted") != 0);
    CHECK(problem_on_line(&config, 9, "quoted") != 0);
    CHECK(problem_on_line(&config, 11, "repeated") != 0);
    CHECK(problem_on_line(&config, 11, "line 10") != 0);
    CHECK(problem_on_line(&config, 12, "not a good name") != 0);
    CHECK(problem_on_line(&config, 13, "autosave::idle") != 0);
    CHECK(config_problem_count(&config) == 11);
    CHECK(config_problem(&config, 11) == NULL);

    /* The later of two equal keys wins. */
    CHECK_TEXT(config_get(&config, "margins::left"), "3");
    /* Bad values are kept but give the fallback. */
    CHECK(config_int(&config, "window::rows", 50) == 50);
    CHECK(same_number(config_number(&config, "font::size", 12.0), 12.0));
    CHECK(config_bool(&config, "backup", 1) == 1);
    CHECK(config_int(&config, "autosave::idle", 30) == 30);
    CHECK_TEXT(config_string(&config, "font::size", "x"), "x");
    /* A line which was not understood is written back as it was. */
    {
        size_t length = 0;
        char *again = config_text(&config, &length);

        CHECK(again != NULL);
        CHECK(length == strlen(text));
        CHECK(again != NULL && strcmp(again, text) == 0);
        free(again);
    }
    config_free(&config);

    /* A NUL byte in a line is reported and shown as a question mark. */
    config_init(&config);
    CHECK(config_parse(&config, "a\0b = 1\nfont::size = 9\n", 22) == 0);
    CHECK(problem_on_line(&config, 1, "NUL") != 0);
    CHECK_TEXT(config_get(&config, "font::size"), "9");
    config_free(&config);
}


static void
test_typed(void)
{
    struct config config;
    size_t values[8];

    parse_text(&config,
               "font::size = 11.5\n"
               "window::columns = 120\n"
               "window::rows = 1000\n"
               "margins::left = 0\n"
               "margins::right = 1001\n"
               "backup = Yes\n"
               "autosave = false\n"
               "autosave::idle = 45\n"
               "autosave::interval = 86400\n"
               "colors::scheme = my-scheme_2\n"
               "macro::path = /a:/b\n"
               "tabs::c = 4\n"
               "tabs::py = 5 9 13\n"
               "tabs::go = 8 4\n"
               "tabs::h = 3 x\n"
               "tabs::txt = 0\n"
               "tabs::rs = 1001\n"
               "tabs::long = 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 "
               "20 21 22 23 24 25 26 27 28 29 30 31 32 33\n");
    CHECK(same_number(config_number(&config, "font::size", 0), 11.5));
    CHECK(config_int(&config, "window::columns", 0) == 120);
    CHECK(config_int(&config, "window::rows", 0) == 1000);
    CHECK(config_int(&config, "margins::left", 7) == 0);
    CHECK(config_int(&config, "margins::right", 7) == 7);
    /* "Yes" is no boolean, so the key reads as its default. */
    CHECK(config_bool(&config, "backup", 0) == 0);
    CHECK(config_bool(&config, "backup", 1) == 1);
    CHECK(config_bool(&config, "autosave", 1) == 0);
    CHECK(config_int(&config, "autosave::idle", 0) == 45);
    CHECK(config_int(&config, "autosave::interval", 0) == 86400);
    CHECK_TEXT(config_string(&config, "colors::scheme", ""), "my-scheme_2");
    CHECK_TEXT(config_string(&config, "macro::path", ""), "/a:/b");
    CHECK_TEXT(config_string(&config, "missing", "fallback"), "fallback");
    CHECK(config_int(&config, "missing", 3) == 3);
    /* A key of another type does not read as a number. */
    CHECK(config_int(&config, "font::size", 99) == 99);
    CHECK(config_int(&config, "macro::path", 98) == 98);

    CHECK(config_tabs(&config, "c", values, 8) == 1);
    CHECK(values[0] == 4);
    CHECK(config_tabs(&config, "py", values, 8) == 3);
    CHECK(values[0] == 5 && values[1] == 9 && values[2] == 13);
    CHECK(config_tabs(&config, "py", values, 2) == 2);
    CHECK(config_tabs(&config, "go", values, 8) == 0);
    CHECK(config_tabs(&config, "h", values, 8) == 0);
    CHECK(config_tabs(&config, "txt", values, 8) == 0);
    CHECK(config_tabs(&config, "rs", values, 8) == 0);
    CHECK(config_tabs(&config, "long", values, 8) == 0);
    CHECK(config_tabs(&config, "none", values, 8) == 0);
    CHECK(config_tabs(&config, "", values, 8) == 0);
    config_free(&config);

    /* The extension may hold a plus sign; 32 stops are the most. */
    parse_text(&config, "tabs::c++ = 4\ntabs::max = 1 2 3 4 5 6 7 8 9 10 11 12 "
               "13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 "
               "32\nx = 1\nx = 2\ny = 3\n");
    {
        size_t stops[40];

        CHECK(config_tabs(&config, "c++", stops, 40) == 1);
        CHECK(config_tabs(&config, "max", stops, 40) == 32);
        CHECK(stops[31] == 32);
    }
    /* A key which is repeated is one unknown key. */
    CHECK(config_unknown_count(&config) == 2);
    CHECK_TEXT(config_unknown_key(&config, 0), "x");
    CHECK_TEXT(config_unknown_key(&config, 1), "y");
    config_free(&config);

    /* Equal stops are not rising. */
    parse_text(&config, "tabs::eq = 4 4\ntabs::up = 4 5\nfont::size = 12\n");
    CHECK(config_tabs(&config, "eq", values, 8) == 0);
    CHECK(config_tabs(&config, "up", values, 8) == 2);
    /* The reader for whole numbers is not for a key of another type. */
    CHECK(config_int(&config, "font::size", 99) == 99);
    CHECK(same_number(config_number(&config, "font::size", 99), 12.0));
    config_free(&config);

    /* Numbers which are not numbers, and not whole numbers. */
    parse_text(&config, "window::columns = 80.5\nfont::size = 12abc\n"
               "window::rows = \n");
    CHECK(config_int(&config, "window::columns", 1) == 1);
    CHECK(same_number(config_number(&config, "font::size", 1.5), 1.5));
    CHECK(config_int(&config, "window::rows", 2) == 2);
    config_free(&config);
}


static void
test_ranges(void)
{
    struct config config;

    /* The ends of a range are in it, the numbers just outside are not. */
    parse_text(&config, "font::size = 5.9\n");
    CHECK(same_number(config_number(&config, "font::size", 77.0), 77.0));
    config_free(&config);
    parse_text(&config, "font::size = 6\n");
    CHECK(same_number(config_number(&config, "font::size", 77.0), 6.0));
    config_free(&config);
    parse_text(&config, "font::size = 48\n");
    CHECK(same_number(config_number(&config, "font::size", 77.0), 48.0));
    config_free(&config);
    parse_text(&config, "font::size = 48.5\n");
    CHECK(same_number(config_number(&config, "font::size", 77.0), 77.0));
    config_free(&config);
    parse_text(&config, "window::columns = 19\nwindow::rows = 4\n"
               "margins::left = -1\n");
    CHECK(config_int(&config, "window::columns", 55) == 55);
    CHECK(config_int(&config, "window::rows", 55) == 55);
    CHECK(config_int(&config, "margins::left", 55) == 55);
    config_free(&config);
    parse_text(&config,
               "window::columns = 20\nwindow::rows = 5\nmargins::left = 0\n");
    CHECK(config_int(&config, "window::columns", 55) == 20);
    CHECK(config_int(&config, "window::rows", 55) == 5);
    CHECK(config_int(&config, "margins::left", 55) == 0);
    config_free(&config);
}


static void
test_set_and_text(void)
{
    struct config config;
    size_t length = 0;
    char *text;

    parse_text(&config,
               "# Keep me.\n"
               "font::size = 12\n"
               "\n"
               "mine = 1\n"
               "# Keep me too.\n");
    CHECK(config.modified == 0);
    CHECK(config_set(&config, "font::size", "12") == CONFIG_SET_OK);
    CHECK(config.modified == 0);
    CHECK(config_set(&config, "font::size", "13") == CONFIG_SET_OK);
    CHECK(config.modified == 1);
    CHECK(config_set(&config, "window::rows", "40") == CONFIG_SET_OK);
    CHECK(config_set(&config, "other.thing", "a b") == CONFIG_SET_OK);
    CHECK(config_set(&config, "mine", " two ") == CONFIG_SET_OK);
    CHECK(config_set(&config, "empty", "") == CONFIG_SET_OK);
    CHECK(config_set(&config, "bad key", "1") == CONFIG_SET_BAD_KEY);
    CHECK(config_set(&config, "", "1") == CONFIG_SET_BAD_KEY);
    CHECK(config_set(&config, "font::size", "tiny") == CONFIG_SET_BAD_VALUE);
    CHECK(config_set(&config, "window::columns", "19") ==
          CONFIG_SET_BAD_VALUE);
    CHECK(config_set(&config, "backup", "perhaps") == CONFIG_SET_BAD_VALUE);
    CHECK(config_set(&config, "colors::scheme", "a b") ==
          CONFIG_SET_BAD_VALUE);
    CHECK(config_set(&config, "tabs::c", "9 4") == CONFIG_SET_BAD_VALUE);
    CHECK_TEXT(config_get(&config, "font::size"), "13");
    text = config_text(&config, &length);
    CHECK(text != NULL);
    CHECK(text != NULL && length == strlen(text));
    CHECK_TEXT(text,
               "# Keep me.\n"
               "font::size = 13\n"
               "\n"
               "mine = \" two \"\n"
               "# Keep me too.\n"
               "window::rows = 40\n"
               "other.thing = a b\n"
               "empty =\n");
    free(text);
    CHECK(config_unknown_count(&config) == 3);
    CHECK_TEXT(config_unknown_key(&config, 0), "mine");
    CHECK_TEXT(config_unknown_key(&config, 1), "other.thing");
    CHECK_TEXT(config_unknown_key(&config, 2), "empty");

    /* What was written is read back the same. */
    CHECK_TEXT(config_get(&config, "mine"), " two ");
    CHECK_TEXT(config_get(&config, "empty"), "");
    config_free(&config);

    /* Values which need quotes. */
    config_init(&config);
    CHECK(config_set(&config, "q1", "line\nbreak") == CONFIG_SET_OK);
    CHECK(config_set(&config, "q2", "say \"hi\"") == CONFIG_SET_OK);
    CHECK(config_set(&config, "q3", "\"starts") == CONFIG_SET_OK);
    CHECK(config_set(&config, "q4", "tab\there") == CONFIG_SET_OK);
    CHECK(config_set(&config, "q5", "caf\xc3\xa9") == CONFIG_SET_OK);
    CHECK(config_set(&config, "q6", "back\\slash") == CONFIG_SET_OK);
    CHECK(config_set(&config, "q7", "del\x7f") == CONFIG_SET_OK);
    text = config_text(&config, &length);
    CHECK(text != NULL);
    CHECK(text != NULL && strstr(text, "q7 = \"del\\x7f\"\n") != NULL);
    {
        struct config again;

        parse_text(&again, text != NULL ? text : "");
        CHECK(config_problem_count(&again) == 3 + 4);
        CHECK_TEXT(config_get(&again, "q1"), "line\nbreak");
        CHECK_TEXT(config_get(&again, "q2"), "say \"hi\"");
        CHECK_TEXT(config_get(&again, "q3"), "\"starts");
        CHECK_TEXT(config_get(&again, "q4"), "tab\there");
        CHECK_TEXT(config_get(&again, "q5"), "caf\xc3\xa9");
        CHECK_TEXT(config_get(&again, "q6"), "back\\slash");
        CHECK_TEXT(config_get(&again, "q7"), "del\x7f");
        config_free(&again);
    }
    free(text);
    config_free(&config);
}


static void
test_quote(void)
{
    char out[2048];
    char bytes[256];
    char *back = NULL;
    size_t back_length = 0;
    const char *end = NULL;
    size_t needed;
    size_t i;
    char small[6];

    for (i = 0; i < 256; i++) {
        bytes[i] = conv_char(conv_i64(i));
    }
    /* Every byte survives, with and without the escapes of high bytes. */
    needed = config_quote(bytes, 256, 1, out, sizeof out);
    CHECK(needed == strlen(out));
    for (i = 0; i < needed; i++) {
        CHECK(conv_uchar(out[i]) >= 0x20 && conv_uchar(out[i]) < 0x7f);
    }
    CHECK(config_unquote(out, &back, &back_length, &end) == 0);
    CHECK(back_length == 256);
    CHECK(back != NULL && memcmp(back, bytes, 256) == 0);
    CHECK(end != NULL && *end == '\0');
    free(back);
    needed = config_quote(bytes, 256, 0, out, sizeof out);
    CHECK(strchr(out, '\n') == NULL);
    CHECK(strstr(out, "\\x00") != NULL);
    CHECK(strstr(out, "\\x7f") != NULL);
    CHECK(strstr(out, "\\x80") == NULL);
    CHECK(config_unquote(out, &back, &back_length, &end) == 0);
    CHECK(back_length == 256);
    CHECK(back != NULL && memcmp(back, bytes, 256) == 0);
    free(back);

    CHECK(config_quote("ab", 2, 1, out, sizeof out) == 4);
    CHECK_TEXT(out, "\"ab\"");
    CHECK(config_quote("", 0, 1, out, sizeof out) == 2);
    CHECK_TEXT(out, "\"\"");

    /* A small output is cut and ends with NUL; the length is still full. */
    CHECK(config_quote("abcdefghij", 10, 1, small, sizeof small) == 12);
    CHECK(strlen(small) == sizeof small - 1);
    CHECK_TEXT(small, "\"abcd");
    CHECK(config_quote("abc", 3, 1, NULL, 0) == 5);

    /* The text after the closing quote is left to the caller. */
    CHECK(config_unquote("\"a\\\\b\" rest", &back, &back_length, &end) == 0);
    CHECK_TEXT(back, "a\\b");
    CHECK_TEXT(end, " rest");
    free(back);

    /* Bad ones. */
    CHECK(config_unquote("abc", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"abc", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"a\\q\"", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"a\\x4\"", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"a\\xg1\"", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"a\\", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"\\x41\\X\"", &back, &back_length, &end) == 1);
    CHECK(config_unquote("\"\\x41\\x4a\"", &back, &back_length, &end) == 0);
    CHECK_TEXT(back, "AJ");
    free(back);
}


static void
test_files(void)
{
    char path[PATH_MAX];
    char deep[PATH_MAX];
    char message[PATH_MAX * 2];
    struct config config;
    struct config again;
    char *bytes = NULL;
    size_t length = 0;

    /* A missing file is an empty configuration; saving makes the file and
     * the directories above it. */
    helper_path(root, "home/.lmsb/config", path, sizeof path);
    config_init(&config);
    CHECK(config_load(&config, path, message, sizeof message) ==
          CONFIG_MISSING);
    CHECK_TEXT(config.path, path);
    CHECK(config_get(&config, "font::size") == NULL);
    CHECK(config_set(&config, "font::size", "13") == CONFIG_SET_OK);
    CHECK(config_set(&config, "mystery", "x") == CONFIG_SET_OK);
    CHECK(config.modified == 1);
    CHECK(config_save(&config, message, sizeof message) == CONFIG_OK);
    CHECK(config.modified == 0);
    CHECK(helper_file_is(path, "font::size = 13\nmystery = x\n", 28));
    config_free(&config);

    /* Reading it again: the unknown key is kept and reported, and a second
     * save keeps it. */
    config_init(&again);
    CHECK(config_load(&again, path, message, sizeof message) == CONFIG_OK);
    CHECK_TEXT(config_get(&again, "font::size"), "13");
    CHECK(config_problem_count(&again) == 1);
    CHECK(problem_on_line(&again, 2, "mystery") != 0);
    CHECK(config_set(&again, "font::size", "14") == CONFIG_SET_OK);
    CHECK(config_save(&again, message, sizeof message) == CONFIG_OK);
    CHECK(helper_file_is(path, "font::size = 14\nmystery = x\n", 28));
    config_free(&again);
    CHECK(helper_count_entries(root) == 1);

    /* No file name: nothing to write. */
    config_init(&config);
    CHECK(config_set(&config, "font::size", "9") == CONFIG_SET_OK);
    CHECK(config_save(&config, message, sizeof message) == CONFIG_ERROR);
    CHECK(strstr(message, "no configuration file") != NULL);
    config_free(&config);

    /* A directory where the file should be cannot be read. */
    helper_path(root, "adir", deep, sizeof deep);
    CHECK(mkdir(deep, 0777) == 0);
    config_init(&config);
    CHECK(config_load(&config, deep, message, sizeof message) ==
          CONFIG_ERROR);
    CHECK(strstr(message, "adir") != NULL);
    config_free(&config);

    /* A file where a directory should be: saving fails with a message. */
    helper_path(root, "afile", deep, sizeof deep);
    CHECK(helper_put(deep, "x", 1) == 0);
    helper_path(root, "afile/sub/config", path, sizeof path);
    config_init(&config);
    snprintf(config.path, sizeof config.path, "%s", path);
    CHECK(config_set(&config, "font::size", "9") == CONFIG_SET_OK);
    CHECK(config_save(&config, message, sizeof message) == CONFIG_ERROR);
    CHECK(message[0] != '\0');
    CHECK(config.modified == 1);
    config_free(&config);

    CHECK(config_read_file(deep, &bytes, &length) == 0);
    CHECK(length == 1 && bytes != NULL && bytes[0] == 'x');
    free(bytes);
    helper_path(root, "nothing", path, sizeof path);
    CHECK(config_read_file(path, &bytes, &length) == 1);
    CHECK(config_read_file(root, &bytes, &length) == 2);
    /* A file below a file cannot be opened, which is not "missing". */
    helper_path(root, "afile/below", path, sizeof path);
    CHECK(config_read_file(path, &bytes, &length) == 2);
    config_init(&config);
    CHECK(config_load(&config, path, message, sizeof message) ==
          CONFIG_ERROR);
    config_free(&config);
}


static void
test_make_path(void)
{
    char path[PATH_MAX];

    helper_path(root, "m/n/o/p", path, sizeof path);
    CHECK(config_make_path(path) == 0);
    CHECK(config_make_path(path) == 0);
    helper_path(root, "m/n/o/p/file", path, sizeof path);
    CHECK(helper_put(path, "x", 1) == 0);
    CHECK(config_make_path(path) == ENOTDIR);
    helper_path(root, "m/n/o/p/file/more", path, sizeof path);
    CHECK(config_make_path(path) != 0);
    CHECK(config_make_path("") != 0);
}


/* The old file stays whole and no temporary file stays behind, whichever
 * system call of a save fails. */
static void
test_atomic_failures(void)
{
    char dir[PATH_MAX];
    char path[PATH_MAX];
    char message[PATH_MAX * 2];
    enum helper_call kind;
    int result;

    helper_path(root, "atomic", dir, sizeof dir);
    CHECK(mkdir(dir, 0777) == 0);
    helper_path(dir, "file", path, sizeof path);
    CHECK(helper_put(path, "old\n", 4) == 0);

    helper_ops_start();
    for (kind = HELPER_WRITE; kind < HELPER_CALLS; kind++) {
        helper_ops_start();
        helper_fail_at[kind] = 1;
        result = config_write_atomic(path, "new\n", 4, message,
                                     sizeof message);
        CHECK(result != 0);
        CHECK(strstr(message, "Input/output error") != NULL);
        CHECK(helper_file_is(path, "old\n", 4));
        CHECK(helper_count_entries(dir) == 1);
        CHECK(helper_calls[kind] >= 1);
    }

    /* With nothing failing the same call works, in this order. */
    helper_ops_start();
    result = config_write_atomic(path, "new\n", 4, message, sizeof message);
    CHECK(result == 0);
    CHECK(message[0] == '\0');
    CHECK(helper_file_is(path, "new\n", 4));
    CHECK(helper_count_entries(dir) == 1);
    CHECK(helper_calls[HELPER_WRITE] >= 1);
    CHECK(helper_calls[HELPER_FSYNC] == 1);
    CHECK(helper_calls[HELPER_CLOSE] == 1);
    CHECK(helper_calls[HELPER_RENAME] == 1);

    /* An empty file is written too. */
    result = config_write_atomic(path, "", 0, message, sizeof message);
    CHECK(result == 0);
    CHECK(helper_file_is(path, "", 0));
    helper_ops_stop();
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bcfg") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    test_default_path();
    test_parse();
    test_problems();
    test_typed();
    test_ranges();
    test_set_and_text();
    test_quote();
    test_files();
    test_make_path();
    test_atomic_failures();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_config: %d checks failed\n", failures);

        return 1;
    }
    printf("test_config: all checks passed\n");

    return 0;
}
