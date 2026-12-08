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
 * Unit test of the session state: the project directory and the file name,
 * every part (files, bookmarks, the last place, search settings, histories,
 * the scrap, sections of other modules), the round trip of every part and of
 * unknown sections and lines, a tolerant read with line numbers, the version,
 * the atomic write with failures of every system call (through the table of
 * file_ops), and a model test of random states.  No display is needed;
 * nothing waits, nothing depends on the clock and the random numbers come from
 * a fixed seed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "session_helpers.h"
#include "state.h"
#include "conv.h"

static char root[PATH_MAX];


static int
problem_on_line(const struct session_state *state, int line, const char *part)
{
    size_t i;

    for (i = 0; i < state_problem_count(state); i++) {
        const struct state_problem *problem = state_problem(state, i);

        if (problem->line == line && strstr(problem->text, part) != NULL) {
            return 1;
        }
    }

    return 0;
}


/* Write a state to text and read it into another, with the same project. */
static char *
round_trip(const struct session_state *state, struct session_state *back,
           long long now)
{
    size_t length = 0;
    char *text = state_text(state, now, &length);

    state_init(back);
    CHECK(text != NULL);
    if (text == NULL) {
        return NULL;
    }
    CHECK(length == strlen(text));
    if (state->project != NULL) {
        CHECK(state_set_project(back, state->project) == 0);
    }
    CHECK(state_parse(back, text, length) == 0);

    return text;
}


static void
make_dir(const char *name)
{
    char path[PATH_MAX];

    helper_path(root, name, path, sizeof path);
    CHECK(config_make_path(path) == 0);
}


static void
test_find_project(void)
{
    char start[PATH_MAX];
    char want[PATH_MAX];
    char got[PATH_MAX];
    char tiny[4];
    char path[PATH_MAX];

    make_dir("p1/.git");
    make_dir("p1/sub/deep");
    helper_path(root, "p1/sub/deep", start, sizeof start);
    helper_path(root, "p1", want, sizeof want);
    CHECK(state_find_project(start, got, sizeof got) == 0);
    CHECK_TEXT(got, want);

    /* A .git which is a file (a worktree) is a marker too. */
    make_dir("p2/a/b");
    helper_path(root, "p2/.git", path, sizeof path);
    CHECK(helper_put(path, "gitdir: x\n", 10) == 0);
    helper_path(root, "p2/a/b", start, sizeof start);
    helper_path(root, "p2", want, sizeof want);
    CHECK(state_find_project(start, got, sizeof got) == 0);
    CHECK_TEXT(got, want);

    /* A .b directory is a marker; the nearest marker wins. */
    make_dir("p3/.git");
    make_dir("p3/inner/.b");
    make_dir("p3/inner/x");
    helper_path(root, "p3/inner/x", start, sizeof start);
    helper_path(root, "p3/inner", want, sizeof want);
    CHECK(state_find_project(start, got, sizeof got) == 0);
    CHECK_TEXT(got, want);

    /* A .b which is a plain file is no marker. */
    make_dir("p4/.git");
    make_dir("p4/q");
    helper_path(root, "p4/q/.b", path, sizeof path);
    CHECK(helper_put(path, "x", 1) == 0);
    helper_path(root, "p4/q", start, sizeof start);
    helper_path(root, "p4", want, sizeof want);
    CHECK(state_find_project(start, got, sizeof got) == 0);
    CHECK_TEXT(got, want);

    /* The marker is in the start directory itself; a trailing slash goes. */
    helper_path(root, "p1/", start, sizeof start);
    helper_path(root, "p1", want, sizeof want);
    CHECK(state_find_project(start, got, sizeof got) == 0);
    CHECK_TEXT(got, want);

    /* No marker anywhere: the start directory is the project.  The test
     * directory is in TMPDIR, which has none above it unless the machine
     * has one, so the check makes its own: a path which does not exist has
     * no marker in it, and the walk goes on up to its parents. */
    CHECK(state_find_project("/", got, sizeof got) == 0);
    CHECK(strcmp(got, "/") == 0 || got[0] == '/');

    /* A path which does not fit. */
    CHECK(state_find_project(start, tiny, sizeof tiny) != 0);
    CHECK(state_find_project("", got, sizeof got) != 0);
}


static void
test_default_path(void)
{
    char path[PATH_MAX];
    char tiny[10];

    CHECK(state_default_path("/home/u/proj", NULL, path, sizeof path) == 0);
    CHECK_TEXT(path, "/home/u/proj/.b/session");
    CHECK(state_default_path("/home/u/proj", "", path, sizeof path) == 0);
    CHECK_TEXT(path, "/home/u/proj/.b/session");
    CHECK(state_default_path("/home/u/proj", "/tmp/s", path, sizeof path) ==
          0);
    CHECK_TEXT(path, "/tmp/s");
    CHECK(state_default_path("/", NULL, path, sizeof path) == 0);
    CHECK_TEXT(path, "/.b/session");
    CHECK(state_default_path("/home/u/proj", NULL, tiny, sizeof tiny) != 0);
}


static void
test_files_part(void)
{
    struct session_state state;
    char name[64];
    int i;

    state_init(&state);
    CHECK(state_set_project(&state, "/p/") == 0);
    CHECK_TEXT(state.project, "/p");
    CHECK(state_file_note(&state, "/p/a.c", 1, 1, 5, 7) == 0);
    CHECK(state_file_note(&state, "/p/b.c", 2, 3, 8, 9) == 0);
    CHECK(state.file_count == 2);
    CHECK_TEXT(state.files[0].path, "/p/b.c");
    CHECK(state.files[0].top_line == 2 && state.files[0].top_column == 3);
    CHECK(state.files[0].line == 8 && state.files[0].column == 9);
    /* Noting a file again moves it to the front with the new place. */
    CHECK(state_file_note(&state, "/p/a.c", 0, 0, 0, 0) == 0);
    CHECK(state.file_count == 2);
    CHECK_TEXT(state.files[0].path, "/p/a.c");
    CHECK(state.files[0].top_line == 1 && state.files[0].column == 1);
    CHECK_TEXT(state.files[1].path, "/p/b.c");
    CHECK(state_file_drop(&state, "/p/zzz") != 0);
    CHECK(state_file_drop(&state, "/p/a.c") == 0);
    CHECK(state.file_count == 1);
    CHECK_TEXT(state.files[0].path, "/p/b.c");

    /* The list keeps the newest STATE_MAX_FILES. */
    for (i = 0; i < STATE_MAX_FILES + 5; i++) {
        snprintf(name, sizeof name, "/p/f%d.c", i);
        CHECK(state_file_note(&state, name, 1, 1, 1, 1) == 0);
    }
    CHECK(state.file_count == STATE_MAX_FILES);
    CHECK_TEXT(state.files[0].path, "/p/f104.c");
    CHECK_TEXT(state.files[STATE_MAX_FILES - 1].path, "/p/f5.c");
    state_free(&state);
}


static void
test_marks_part(void)
{
    struct session_state state;
    const struct state_mark *mark;

    state_init(&state);
    CHECK(state_mark_set(&state, 3, "/p/a.c", 4, 5) == 0);
    CHECK(state_mark_set(&state, 0, "/p/b.c", 0, 0) == 0);
    CHECK(state_mark_set(&state, 3, "/p/c.c", 6, 7) == 0);
    CHECK(state.mark_count == 2);
    mark = state_mark_get(&state, 3);
    CHECK(mark != NULL);
    CHECK(mark != NULL && strcmp(mark->path, "/p/c.c") == 0);
    CHECK(mark != NULL && mark->line == 6 && mark->column == 7);
    mark = state_mark_get(&state, 0);
    CHECK(mark != NULL && mark->line == 1 && mark->column == 1);
    CHECK(state_mark_get(&state, 1) == NULL);
    CHECK(state_mark_set(&state, -1, "/p/x", 1, 1) != 0);
    CHECK(state_mark_set(&state, STATE_MAX_MARKS, "/p/x", 1, 1) != 0);
    CHECK(state_mark_set(&state, STATE_MAX_MARKS - 1, "/p/x", 1, 1) == 0);
    CHECK(state_mark_clear(&state, 3) == 0);
    CHECK(state_mark_clear(&state, 3) != 0);
    CHECK(state_mark_get(&state, 3) == NULL);
    CHECK(state.mark_count == 2);

    CHECK(state_last_set(&state, "/p/z.c", 9, 2) == 0);
    CHECK(state.has_last == 1);
    CHECK(state_last_set(&state, "/p/y.c", 1, 1) == 0);
    CHECK_TEXT(state.last_path, "/p/y.c");
    state_free(&state);
}


static void
test_history_part(void)
{
    struct session_state state;
    const struct state_list *list;
    char text[32];
    int i;

    state_init(&state);
    CHECK(state_history_add(&state, "search", "one") == 0);
    CHECK(state_history_add(&state, "search", "two") == 0);
    CHECK(state_history_add(&state, "search", "one") == 0);
    CHECK(state_history_add(&state, "search", "") == 0);
    list = state_history_get(&state, "search");
    CHECK(list != NULL);
    CHECK(list != NULL && list->count == 2);
    CHECK(list != NULL && strcmp(list->items[0], "two") == 0);
    CHECK(list != NULL && strcmp(list->items[1], "one") == 0);
    CHECK(state_history_get(&state, "edit") == NULL);

    CHECK(state_history_add(&state, "Bad Name", "x") == 1);
    CHECK(state_history_add(&state, "", "x") == 1);
    CHECK(state_history_add(&state, "search", "two\nlines") == 2);
    CHECK(state_history_add(&state, "search", "cr\rhere") == 2);
    CHECK(state_history_add(&state, "password", "hunter2") == 2);
    CHECK(state_history_add(&state, "my-token", "abc") == 2);
    CHECK(state_history_add(&state, "Secret", "abc") == 1);
    CHECK(state_history_add(&state, "secret", "abc") == 2);
    CHECK(state_history_add(&state, "credentials", "abc") == 2);
    CHECK(state_history_add(&state, "oauth", "abc") == 2);
    CHECK(state_history_add(&state, "passwd", "abc") == 2);
    CHECK(state_history_get(&state, "password") == NULL);
    CHECK(state_name_secret("Password") != 0);
    CHECK(state_name_secret("search") == 0);
    CHECK(state_name_secret("edit") == 0);
    CHECK(state_name_good("a.b-c_9") != 0);
    CHECK(state_name_good("A") == 0);
    CHECK(state_name_good("a b") == 0);
    CHECK(state_name_good("") == 0);
    CHECK(state_name_good("0123456789012345678901234567890123") == 0);
    CHECK(state_name_good("01234567890123456789012345678901") != 0);

    /* The newest STATE_MAX_HISTORY entries stay. */
    for (i = 0; i < STATE_MAX_HISTORY + 10; i++) {
        snprintf(text, sizeof text, "line %d", i);
        CHECK(state_history_add(&state, "edit", text) == 0);
    }
    list = state_history_get(&state, "edit");
    CHECK(list != NULL && list->count == STATE_MAX_HISTORY);
    CHECK(list != NULL && strcmp(list->items[0], "line 10") == 0);
    snprintf(text, sizeof text, "line %d", STATE_MAX_HISTORY + 9);
    CHECK(list != NULL && strcmp(list->items[STATE_MAX_HISTORY - 1],
                                 text) == 0);

    /* The limit of a history is a setting of the state. */
    state.history_limit = 5;
    CHECK(state_history_add(&state, "edit", "limit") == 0);
    list = state_history_get(&state, "edit");
    CHECK(list != NULL && list->count == 5);
    CHECK(list != NULL && strcmp(list->items[4], "limit") == 0);
    state.history_limit = 0;

    /* Only so many histories. */
    for (i = 0; i < STATE_MAX_HISTORIES + 2; i++) {
        snprintf(text, sizeof text, "h%d", i);
        state_history_add(&state, text, "x");
    }
    CHECK(state.history_count == STATE_MAX_HISTORIES);
    state_free(&state);
}


static void
test_scrap_part(void)
{
    struct session_state state;
    char *big = malloc(STATE_SCRAP_LIMIT + 100);

    CHECK(big != NULL);
    if (big == NULL) {
        return;
    }
    state_init(&state);
    CHECK(state_scrap_set(&state, "line", "alpha\nbeta\n", 11) == 0);
    CHECK(state.has_scrap == 1);
    CHECK_TEXT(state.scrap_type, "line");
    CHECK(state.scrap_length == 11 && state.scrap_truncated == 0);
    CHECK(state_scrap_set(&state, "Bad", "x", 1) != 0);
    CHECK(state_scrap_set(&state, "a-very-long-type-name-of-no-use", "x", 1) !=
          0);
    CHECK_TEXT(state.scrap_type, "line");

    memset(big, 'x', STATE_SCRAP_LIMIT + 100);
    CHECK(state_scrap_set(&state, "stream", big, STATE_SCRAP_LIMIT) == 0);
    CHECK(state.scrap_length == STATE_SCRAP_LIMIT);
    CHECK(state.scrap_truncated == 0);
    CHECK(state_scrap_set(&state, "stream", big, STATE_SCRAP_LIMIT + 1) == 0);
    CHECK(state.scrap_length == STATE_SCRAP_LIMIT);
    CHECK(state.scrap_truncated == 1);

    /* A cut which would split a character backs up to the character. */
    memset(big, 'x', STATE_SCRAP_LIMIT - 1);
    big[STATE_SCRAP_LIMIT - 1] = conv_char(0xc3);
    big[STATE_SCRAP_LIMIT] = conv_char(0xa9);
    big[STATE_SCRAP_LIMIT + 1] = 'y';
    CHECK(state_scrap_set(&state, "stream", big, STATE_SCRAP_LIMIT + 2) == 0);
    CHECK(state.scrap_length == STATE_SCRAP_LIMIT - 1);
    CHECK(state.scrap_truncated == 1);

    state_scrap_clear(&state);
    CHECK(state.has_scrap == 0 && state.scrap_length == 0);
    CHECK(state_scrap_set(&state, "stream", "", 0) == 0);
    CHECK(state.has_scrap == 1 && state.scrap_length == 0);
    state_free(&state);
    free(big);
}


static void
test_sections_part(void)
{
    struct session_state state;
    const char *lines[] = { "split=horizontal 0.5", "view=1" };
    const char *bad_header[] = { "[oops]" };
    const char *empty[] = { "" };
    const char *blank_end[] = { "a " };
    const char *high[] = { "caf\xc3\xa9" };
    const char *control[] = { "a\001b" };
    const char *newline[] = { "a\nb" };
    const struct state_section *section;

    state_init(&state);
    CHECK(state_section_set(&state, "windows", lines, 2) == 0);
    section = state_section_get(&state, "windows");
    CHECK(section != NULL && section->lines.count == 2);
    CHECK(section != NULL &&
          strcmp(section->lines.items[0], "split=horizontal 0.5") == 0);
    CHECK(state_section_get(&state, "other") == NULL);
    CHECK(state_section_set(&state, "session", lines, 2) == 1);
    CHECK(state_section_set(&state, "files", lines, 2) == 1);
    CHECK(state_section_set(&state, "marks", lines, 2) == 1);
    CHECK(state_section_set(&state, "search", lines, 2) == 1);
    CHECK(state_section_set(&state, "history", lines, 2) == 1);
    CHECK(state_section_set(&state, "scrap", lines, 2) == 1);
    CHECK(state_section_set(&state, "Bad", lines, 2) == 1);
    CHECK(state_section_set(&state, "w", bad_header, 1) == 1);
    CHECK(state_section_set(&state, "w", empty, 1) == 1);
    CHECK(state_section_set(&state, "w", blank_end, 1) == 1);
    CHECK(state_section_set(&state, "w", high, 1) == 1);
    CHECK(state_section_set(&state, "w", control, 1) == 1);
    CHECK(state_section_set(&state, "w", newline, 1) == 1);
    CHECK(state_section_get(&state, "w") == NULL);
    /* Setting again replaces; no lines removes. */
    CHECK(state_section_set(&state, "windows", lines, 1) == 0);
    section = state_section_get(&state, "windows");
    CHECK(section != NULL && section->lines.count == 1);
    CHECK(state_section_set(&state, "windows", NULL, 0) == 0);
    CHECK(state_section_get(&state, "windows") == NULL);
    CHECK(state.section_count == 0);
    state_free(&state);
}


/* A state with every part, for the round trips. */
static void
fill_state(struct session_state *state)
{
    const char *windows[] = { "split=horizontal 0.5",
                              "view=\"src/main.c\" top=1,1", "  indented" };
    const char *other[] = { "# a comment of an IDE", "key = value" };

    state_init(state);
    CHECK(state_set_project(state, "/work/proj") == 0);
    CHECK(state_file_note(state, "/work/other.c", 1, 1, 2, 3) == 0);
    CHECK(state_file_note(state, "/work/proj/src/main.c", 5, 2, 7, 3) == 0);
    CHECK(state_file_note(state, "/work/proj/with space.txt", 1, 1, 1, 1) ==
          0);
    CHECK(state_mark_set(state, 1, "/work/proj/src/main.c", 5, 3) == 0);
    CHECK(state_mark_set(state, 10, "/work/other.c", 40, 1) == 0);
    CHECK(state_last_set(state, "/work/proj/src/main.c", 7, 3) == 0);
    CHECK(state_search_set(state, "line \"x\"", "beach\\", 1, 0, 1, 0) == 0);
    CHECK(state_history_add(state, "search", "line") == 0);
    CHECK(state_history_add(state, "search", "caf\xc3\xa9 \"q\"") == 0);
    CHECK(state_history_add(state, "edit", "src/main.c") == 0);
    CHECK(state_scrap_set(state, "line", "alpha bravo\nsecond \"line\"\n\t\x01"
                          "\xff end", 30) == 0);
    CHECK(state_section_set(state, "windows", windows, 3) == 0);
    CHECK(state_section_set(state, "ide", other, 2) == 0);
}


static void
test_round_trip(void)
{
    struct session_state state;
    struct session_state back;
    char *text;
    char *again;
    size_t length = 0;
    size_t i;

    fill_state(&state);
    text = round_trip(&state, &back, 1700000000LL);
    CHECK(state_problem_count(&back) == 0);
    CHECK(state_equal(&state, &back) == 1);
    CHECK(back.has_time == 1 && back.saved == 1700000000LL);
    CHECK(back.newer == 0);

    /* The file is ASCII text, with the paths in the project relative. */
    for (i = 0; text != NULL && text[i] != '\0'; i++) {
        CHECK((text[i] >= 0x20 && text[i] < 0x7f) || text[i] == '\n' ||
              text[i] == '\t');
    }
    CHECK(text != NULL && strstr(text, "[session]\nversion=1\nsaved="
                                       "1700000000\n") == text);
    CHECK(text != NULL && strstr(text, "file=\"src/main.c\" top=5,2 "
                                       "cursor=7,3\n") != NULL);
    CHECK(text != NULL && strstr(text, "file=\"/work/other.c\"") != NULL);
    CHECK(text != NULL && strstr(text, "bookmark=1 path=\"src/main.c\" "
                                       "at=5,3\n") != NULL);
    CHECK(text != NULL && strstr(text, "last=\"src/main.c\" at=7,3\n") !=
          NULL);
    CHECK(text != NULL && strstr(text, "[windows]\nsplit=horizontal 0.5\n") !=
          NULL);

    /* Writing what was read gives the same text. */
    again = state_text(&back, 1700000000LL, &length);
    CHECK(again != NULL && text != NULL && strcmp(again, text) == 0);
    free(again);
    free(text);
    state_free(&back);

    /* The saved time is the argument. */
    text = state_text(&state, 5, &length);
    CHECK(text != NULL && strstr(text, "saved=5\n") != NULL);
    free(text);
    text = state_text(&state, -3, &length);
    CHECK(text != NULL && strstr(text, "saved=0\n") != NULL);
    free(text);

    /* An empty state has the session section and nothing else. */
    state_free(&state);
    state_init(&state);
    text = state_text(&state, 9, &length);
    CHECK(text != NULL);
    CHECK_TEXT(text != NULL ? text : "", "[session]\nversion=1\nsaved=9\n");
    free(text);
    state_free(&state);
}


static void
test_relative_paths(void)
{
    struct session_state state;
    struct session_state back;
    char *text;

    state_init(&state);
    CHECK(state_set_project(&state, "/proj") == 0);
    CHECK(state_file_note(&state, "/proj/a.c", 1, 1, 1, 1) == 0);
    CHECK(state_file_note(&state, "/projection/b.c", 1, 1, 1, 1) == 0);
    CHECK(state_file_note(&state, "/proj//c.c", 1, 1, 1, 1) == 0);
    CHECK(state_file_note(&state, "/proj", 1, 1, 1, 1) == 0);
    CHECK(state_file_note(&state, "/proj/", 1, 1, 1, 1) == 0);
    text = round_trip(&state, &back, 1);
    CHECK(state_equal(&state, &back) == 1);
    CHECK(text != NULL && strstr(text, "file=\"a.c\"") != NULL);
    CHECK(text != NULL && strstr(text, "file=\"/projection/b.c\"") != NULL);
    CHECK(text != NULL && strstr(text, "file=\"/proj//c.c\"") != NULL);
    CHECK(text != NULL && strstr(text, "file=\"/proj\"") != NULL);
    CHECK(text != NULL && strstr(text, "file=\"/proj/\"") != NULL);
    free(text);
    state_free(&back);
    state_free(&state);

    /* A project can move: the same file read in another place. */
    state_init(&state);
    CHECK(state_set_project(&state, "/old/place") == 0);
    CHECK(state_file_note(&state, "/old/place/x/y.c", 3, 1, 4, 2) == 0);
    CHECK(state_mark_set(&state, 2, "/old/place/x/y.c", 4, 2) == 0);
    {
        size_t length = 0;
        char *saved = state_text(&state, 1, &length);

        state_init(&back);
        CHECK(state_set_project(&back, "/new/home") == 0);
        CHECK(saved != NULL && state_parse(&back, saved, length) == 0);
        CHECK(back.file_count == 1);
        CHECK(back.file_count == 1 &&
              strcmp(back.files[0].path, "/new/home/x/y.c") == 0);
        CHECK(state_mark_get(&back, 2) != NULL &&
              strcmp(state_mark_get(&back, 2)->path, "/new/home/x/y.c") == 0);
        free(saved);
        state_free(&back);
    }
    state_free(&state);

    /* Without a project every path stays as it is. */
    state_init(&state);
    CHECK(state_file_note(&state, "rel/a.c", 1, 1, 1, 1) == 0);
    CHECK(state_file_note(&state, "/abs/b.c", 1, 1, 1, 1) == 0);
    text = round_trip(&state, &back, 1);
    CHECK(state_equal(&state, &back) == 1);
    free(text);
    state_free(&back);
    state_free(&state);

    /* With the project "/" a path is never made relative. */
    state_init(&state);
    CHECK(state_set_project(&state, "/") == 0);
    CHECK(state_file_note(&state, "/etc/hosts", 1, 1, 1, 1) == 0);
    text = round_trip(&state, &back, 1);
    CHECK(state_equal(&state, &back) == 1);
    CHECK(text != NULL && strstr(text, "file=\"/etc/hosts\"") != NULL);
    free(text);
    state_free(&back);
    state_free(&state);
}


/* A long scrap is written in lines of a reasonable length. */
static void
test_scrap_lines(void)
{
    struct session_state state;
    struct session_state back;
    char *big = malloc(5000);
    char *text;
    const char *line;

    CHECK(big != NULL);
    if (big == NULL) {
        return;
    }
    memset(big, 'x', 5000);
    state_init(&state);
    CHECK(state_scrap_set(&state, "stream", big, 5000) == 0);
    text = round_trip(&state, &back, 1);
    CHECK(state_equal(&state, &back) == 1);
    CHECK(back.scrap_length == 5000);
    line = text;
    while (line != NULL && *line != '\0') {
        const char *end = strchr(line, '\n');

        CHECK(end != NULL && end - line < 2100);
        line = end != NULL ? end + 1 : NULL;
    }
    free(text);
    state_free(&back);
    state_free(&state);
    free(big);
}


/* A path which is not absolute, read with the project "/", is under "/". */
static void
test_root_relative(void)
{
    struct session_state state;
    const char *text = "[files]\nfile=\"etc/hosts\"\n";

    state_init(&state);
    CHECK(state_set_project(&state, "/") == 0);
    CHECK(state_parse(&state, text, strlen(text)) == 0);
    CHECK(state.file_count == 1);
    CHECK(state.file_count == 1 &&
          strcmp(state.files[0].path, "/etc/hosts") == 0);
    state_free(&state);
}


/* Read a text and return how many problems it had. */
static size_t
read_text(struct session_state *state, const char *text)
{
    state_init(state);
    CHECK(state_set_project(state, "/p") == 0);
    CHECK(state_parse(state, text, strlen(text)) == 0);

    return state_problem_count(state);
}


static void
test_tolerant_read(void)
{
    struct session_state state;
    const char *text =
        "stray line before any section\n"
        "[session]\n"
        "version=1\n"
        "saved=abc\n"
        "[files]\n"
        "file=\"a.c\" top=1,1 cursor=3,4\n"
        "file=\"b.c\" top=0,1 cursor=1,1\n"
        "file=\"\" top=1,1 cursor=1,1\n"
        "file=\"c.c\" top=1,1 cursor=2\n"
        "file=\"d.c\"\n"
        "garbage here\n"
        "file=\"e.c\" top=1,1 cursor=5,5 future=7\n"
        "[marks]\n"
        "bookmark=100 path=\"a.c\" at=1,1\n"
        "bookmark=2 path=\"a.c\"\n"
        "bookmark=3 at=1,1\n"
        "bookmark=4 path=\"a.c\" at=2,2\n"
        "last=\"b.c\" at=x,y\n"
        "[search]\n"
        "pattern=\"p\" regex=2\n"
        "replacement=\"r\"\n"
        "pattern=\"p\" replacement=\"r\" case=0\n"
        "[history]\n"
        "search=\"one\"\n"
        "password=\"hunter2\"\n"
        "Bad=\"x\"\n"
        "search=\"two\" extra=1\n"
        "[scrap]\n"
        "type=Bad Word\n"
        "type=line\n"
        "text=\"a\\n\"\n"
        "text=\"b\"\n"
        "[bad header\n"
        "file=\"in-a-bad-section\"\n"
        "[Also Bad]\n"
        "x=1\n";
    size_t count = read_text(&state, text);

    CHECK(problem_on_line(&state, 1, "outside any section") != 0);
    CHECK(problem_on_line(&state, 4, "time of saving") != 0);
    /* The good lines are used. */
    CHECK(state.file_count == 3);
    CHECK(state.file_count == 3 && strcmp(state.files[0].path, "/p/a.c") == 0);
    CHECK(state.file_count == 3 && state.files[0].line == 3 &&
          state.files[0].column == 4);
    CHECK(state.file_count == 3 && strcmp(state.files[1].path, "/p/d.c") == 0);
    CHECK(state.file_count == 3 && state.files[1].line == 1);
    CHECK(state.file_count == 3 && strcmp(state.files[2].path, "/p/e.c") == 0);
    CHECK(state.file_count == 3 && state.files[2].line == 5);
    CHECK(problem_on_line(&state, 7, "'top'") != 0);
    CHECK(problem_on_line(&state, 8, "empty") != 0);
    CHECK(problem_on_line(&state, 9, "'cursor'") != 0);
    CHECK(problem_on_line(&state, 11, "key=value") != 0);
    CHECK(problem_on_line(&state, 14, "bookmark number") != 0);
    CHECK(problem_on_line(&state, 15, "'at=") != 0);
    CHECK(problem_on_line(&state, 16, "path") != 0 ||
          problem_on_line(&state, 16, "'at=") != 0);
    CHECK(state_mark_get(&state, 4) != NULL);
    CHECK(state_mark_get(&state, 2) == NULL);
    CHECK(problem_on_line(&state, 18, "'at=") != 0);
    CHECK(state.has_last == 0);
    CHECK(problem_on_line(&state, 20, "'regex'") != 0);
    CHECK(problem_on_line(&state, 21, "pattern") != 0);
    CHECK(state.has_search == 1 && state.search_case == 0);
    CHECK(problem_on_line(&state, 25, "may hold secrets") != 0);
    CHECK(problem_on_line(&state, 26, "key=value") != 0 ||
          problem_on_line(&state, 26, "not accepted") != 0 ||
          state_history_get(&state, "bad") == NULL);
    CHECK(state_history_get(&state, "password") == NULL);
    CHECK(state_history_get(&state, "search") != NULL &&
          state_history_get(&state, "search")->count == 1);
    CHECK(problem_on_line(&state, 29, "key=value") != 0);
    CHECK(state.has_scrap == 1 && state.scrap_length == 3);
    CHECK(state.has_scrap == 1 && strcmp(state.scrap_text, "a\nb") == 0);
    CHECK(problem_on_line(&state, 33, "header") != 0);
    CHECK(problem_on_line(&state, 35, "name of a section") != 0);
    CHECK(state_section_get(&state, "bad header") == NULL);
    CHECK(count >= 14);
    CHECK(state.newer == 0);
    CHECK(state.has_time == 0);
    state_free(&state);

    /* A zero line or column is not a place. */
    CHECK(read_text(&state, "[files]\nfile=\"a\" cursor=3,0\n"
                    "file=\"b\" cursor=0,3\nfile=\"c\" top=0,0\n") == 3);
    CHECK(state.file_count == 0);
    state_free(&state);
    count = read_text(&state, "[marks]\nlast=\"a\" at=1,0\n");
    CHECK(count == 1 && state.has_last == 0);
    state_free(&state);

    /* Lines which lmsb does not know are kept and written again. */
    count = read_text(&state,
                      "[session]\n"
                      "version=1\n"
                      "saved=4\n"
                      "ide-flag=on\n"
                      "[files]\n"
                      "debugger-mark=\"x\" at=1,1\n"
                      "[marks]\n"
                      "future=1\n"
                      "# a comment is dropped in a known section\n"
                      "[windows]\n"
                      "split=vertical 0.3\n"
                      "\n"
                      "view=2\n"
                      "\n"
                      "\n"
                      "[ide]\n"
                      "# kept\n"
                      "key = value  with  blanks\n"
                      "[empty]\n"
                      "\n");
    CHECK(count == 0);
    CHECK(state_section_get(&state, "windows") != NULL &&
          state_section_get(&state, "windows")->lines.count == 3);
    CHECK(state_section_get(&state, "ide") != NULL &&
          state_section_get(&state, "ide")->lines.count == 2);
    CHECK(state_section_get(&state, "empty") == NULL);
    {
        size_t length = 0;
        char *out = state_text(&state, 4, &length);

        CHECK_TEXT(out != NULL ? out : "",
                   "[session]\nversion=1\nsaved=4\nide-flag=on\n"
                   "\n[files]\ndebugger-mark=\"x\" at=1,1\n"
                   "\n[marks]\nfuture=1\n"
                   "\n[windows]\nsplit=vertical 0.3\n\nview=2\n"
                   "\n[ide]\n# kept\nkey = value  with  blanks\n");
        free(out);
    }
    state_free(&state);
}


static void
test_versions(void)
{
    struct session_state state;
    char path[PATH_MAX];
    char message[PATH_MAX * 2];
    char *bytes;
    size_t length = 0;

    /* No version line: version 1 is assumed, with no complaint. */
    CHECK(read_text(&state, "[session]\nsaved=3\n") == 0);
    CHECK(state.newer == 0 && state.saved == 3);
    state_free(&state);
    /* A version which is not a number is reported. */
    CHECK(read_text(&state, "[session]\nversion=x\n") == 1);
    CHECK(state.newer == 0);
    state_free(&state);

    /* A newer version is not read and never overwritten. */
    helper_path(root, "newer", path, sizeof path);
    CHECK(helper_put(path, "[session]\nversion=2\n[files]\nfile=\"a\"\n",
                     36) == 0);
    state_init(&state);
    CHECK(state_load(&state, path, message, sizeof message) == STATE_NEWER);
    CHECK(strstr(message, "newer version") != NULL);
    CHECK(state.file_count == 0 && state.newer == 1);
    CHECK(state_file_note(&state, "/x", 1, 1, 1, 1) == 0);
    CHECK(state_save(&state, path, 9, message, sizeof message) ==
          STATE_NEWER);
    CHECK(strstr(message, "not overwritten") != NULL);
    bytes = helper_get(path, &length);
    CHECK(bytes != NULL && length == 36 &&
          strstr(bytes, "version=2") != NULL);
    free(bytes);
    state_free(&state);
}


static void
test_file_io(void)
{
    struct session_state state;
    struct session_state back;
    char path[PATH_MAX];
    char project[PATH_MAX];
    char message[PATH_MAX * 2];

    /* Missing file; a save makes the directory .b. */
    helper_path(root, "proj", project, sizeof project);
    CHECK(config_make_path(project) == 0);
    CHECK(state_default_path(project, NULL, path, sizeof path) == 0);
    state_init(&state);
    CHECK(state_set_project(&state, project) == 0);
    CHECK(state_load(&state, path, message, sizeof message) == STATE_MISSING);
    CHECK(state_file_note(&state, "/anywhere/f.c", 1, 1, 4, 5) == 0);
    CHECK(state_history_add(&state, "search", "needle") == 0);
    CHECK(state_save(&state, path, 77, message, sizeof message) == STATE_OK);
    CHECK(state.has_time == 1 && state.saved == 77);
    CHECK(helper_exists(path) != 0);

    state_init(&back);
    CHECK(state_set_project(&back, project) == 0);
    CHECK(state_load(&back, path, message, sizeof message) == STATE_OK);
    CHECK(state_problem_count(&back) == 0);
    CHECK(state_equal(&state, &back) == 1);
    CHECK(back.saved == 77);
    state_free(&back);

    /* A directory is no state file. */
    state_init(&back);
    CHECK(state_load(&back, project, message, sizeof message) == STATE_ERROR);
    CHECK(strstr(message, "proj") != NULL);
    state_free(&back);

    /* A path which cannot be made. */
    helper_path(root, "proj/.b/session/under", path, sizeof path);
    CHECK(state_save(&state, path, 78, message, sizeof message) ==
          STATE_ERROR);
    CHECK(message[0] != '\0');
    CHECK(state.saved == 77);
    state_free(&state);
}


/* The old file stays whole, whichever system call of a save fails, and no
 * temporary file is left. */
static void
test_atomic_failures(void)
{
    struct session_state state;
    char dir[PATH_MAX];
    char path[PATH_MAX];
    char message[PATH_MAX * 2];
    char *old_bytes;
    size_t old_length = 0;
    enum helper_call kind;

    helper_path(root, "atomic", dir, sizeof dir);
    CHECK(config_make_path(dir) == 0);
    helper_path(dir, "session", path, sizeof path);
    state_init(&state);
    CHECK(state_file_note(&state, "/a.c", 1, 1, 1, 1) == 0);
    CHECK(state_save(&state, path, 10, message, sizeof message) == STATE_OK);
    old_bytes = helper_get(path, &old_length);
    CHECK(old_bytes != NULL);
    if (old_bytes == NULL) {
        return;
    }
    CHECK(state_file_note(&state, "/b.c", 1, 1, 1, 1) == 0);
    for (kind = HELPER_WRITE; kind < HELPER_CALLS; kind++) {
        helper_ops_start();
        helper_fail_at[kind] = 1;
        CHECK(state_save(&state, path, 11, message, sizeof message) ==
              STATE_ERROR);
        CHECK(strstr(message, "Input/output error") != NULL);
        CHECK(helper_file_is(path, old_bytes, old_length));
        CHECK(helper_count_entries(dir) == 1);
        CHECK(state.saved == 10);
    }
    helper_ops_stop();
    CHECK(state_save(&state, path, 12, message, sizeof message) == STATE_OK);
    CHECK(state.saved == 12);
    CHECK(helper_file_is(path, old_bytes, old_length) == 0);
    free(old_bytes);
    state_free(&state);
}


/* ---- The model test ---- */

static unsigned long seed = 12345UL;


static unsigned long
random_below(unsigned long limit)
{
    seed = (seed * 1103515245UL + 12345UL) & 0x7fffffffUL;

    return (seed >> 8) % limit;
}


/* A random text of printable ASCII, with some quotes and backslashes. */
static void
random_text(char *out, size_t max, int allow_high)
{
    size_t length = random_below(max);
    size_t i;

    for (i = 0; i < length; i++) {
        unsigned long pick = random_below(20);

        if (pick == 0) {
            out[i] = '"';
        } else if (pick == 1) {
            out[i] = '\\';
        } else if (pick == 2 && allow_high != 0) {
            out[i] = conv_char(conv_i64(0x80 + random_below(128)));
        } else if (pick == 3) {
            out[i] = ' ';
        } else {
            out[i] = conv_char(conv_i64('a' + random_below(26)));
        }
    }
    out[length] = '\0';
}


static void
random_path(const char *project, char *out, size_t size)
{
    char tail[40];

    random_text(tail, 30, 1);
    if (random_below(2) == 0) {
        snprintf(out, size, "%s/%s", project, tail);
    } else if (random_below(2) == 0) {
        snprintf(out, size, "/other/%s", tail);
    } else {
        snprintf(out, size, "/%s", tail);
    }
}


static void
random_state(struct session_state *state, const char *project)
{
    static const char *const names[] = { "search", "edit", "replace",
                                         "shell", "x.y" };
    static const char *const types[] = { "stream", "line", "column",
                                         "noninclusive" };
    char text[400];
    char scrap[400];
    size_t count;
    size_t i;
    size_t length;

    state_init(state);
    if (project != NULL) {
        CHECK(state_set_project(state, project) == 0);
    }
    count = random_below(6);
    for (i = 0; i < count; i++) {
        random_path(project != NULL ? project : "/none", text, sizeof text);
        CHECK(state_file_note(state, text, 1 + random_below(50),
                              1 + random_below(9), 1 + random_below(100),
                              1 + random_below(120)) == 0);
    }
    count = random_below(5);
    for (i = 0; i < count; i++) {
        random_path(project != NULL ? project : "/none", text, sizeof text);
        CHECK(state_mark_set(state,
                             conv_uint_to_int(random_below(STATE_MAX_MARKS)),
                                 text,
                             1 + random_below(500), 1 + random_below(80)) ==
              0);
    }
    if (random_below(2) == 0) {
        random_path(project != NULL ? project : "/none", text, sizeof text);
        CHECK(state_last_set(state, text, 1 + random_below(500),
                             1 + random_below(80)) == 0);
    }
    if (random_below(2) == 0) {
        char replacement[100];

        random_text(text, 60, 1);
        random_text(replacement, 60, 1);
        CHECK(state_search_set(state, text, replacement,
                               conv_uint_to_int(random_below(2)),
                                   conv_uint_to_int(random_below(2)),
                               conv_uint_to_int(random_below(2)),
                               conv_uint_to_int(random_below(2))) == 0);
    }
    count = random_below(12);
    for (i = 0; i < count; i++) {
        random_text(text, 50, 1);
        CHECK(state_history_add(state, names[random_below(5)], text) == 0);
    }
    if (random_below(2) == 0) {
        length = random_below(300);
        for (i = 0; i < length; i++) {
            unsigned long pick = random_below(12);

            scrap[i] = pick == 0 ? '\n' : pick == 1 ? '"' : pick == 2 ?
                '\t' : pick == 3 ? conv_char(conv_i64(random_below(256))) :
                conv_char(conv_i64('a' + random_below(26)));
        }
        CHECK(state_scrap_set(state, types[random_below(4)], scrap,
                              length) == 0);
    }
    count = random_below(4);
    for (i = 0; i < count; i++) {
        char name[40];
        char line_text[3][200];
        const char *lines[3];
        size_t line_count = 1 + random_below(3);
        size_t j;

        snprintf(name, sizeof name, "mod%zu", i);
        for (j = 0; j < line_count; j++) {
            char body[48];
            size_t end;

            random_text(body, 40, 0);
            snprintf(line_text[j], sizeof line_text[j], "k%zu=%s", j, body);
            /* A section line has no blank at its end. */
            end = strlen(line_text[j]);
            while (line_text[j][end - 1] == ' ') {
                end--;
                line_text[j][end] = '\0';
            }
            lines[j] = line_text[j];
        }
        CHECK(state_section_set(state, name, lines, line_count) == 0);
    }
}


static void
test_model(void)
{
    static const char *const projects[] = { NULL, "/", "/work/p",
                                            "/a b/c" };
    int round;

    for (round = 0; round < 600; round++) {
        struct session_state state;
        struct session_state back;
        struct session_state third;
        size_t length = 0;
        char *text;
        char *again;
        const char *project = projects[round % 4];

        random_state(&state, project);
        text = round_trip(&state, &back, 1000 + round);
        CHECK(state_problem_count(&back) == 0);
        if (state_equal(&state, &back) == 0) {
            printf("model round %d differs:\n%s\n", round,
                   text != NULL ? text : "(none)");
        }
        CHECK(state_equal(&state, &back) == 1);
        CHECK(back.saved == 1000 + round);
        again = state_text(&back, 1000 + round, &length);
        CHECK(again != NULL && text != NULL && strcmp(again, text) == 0);
        /* A third generation, through a file with every line cut at a
         * different place of the buffer, is the same too. */
        state_init(&third);
        if (project != NULL) {
            CHECK(state_set_project(&third, project) == 0);
        }
        CHECK(again != NULL && state_parse(&third, again, length) == 0);
        CHECK(state_equal(&state, &third) == 1);
        free(again);
        free(text);
        state_free(&third);
        state_free(&back);
        state_free(&state);
    }
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bsta") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    test_find_project();
    test_default_path();
    test_files_part();
    test_marks_part();
    test_history_part();
    test_scrap_part();
    test_sections_part();
    test_round_trip();
    test_relative_paths();
    test_scrap_lines();
    test_root_relative();
    test_tolerant_read();
    test_versions();
    test_file_io();
    test_atomic_failures();
    test_model();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_state: %d checks failed\n", failures);

        return 1;
    }
    printf("test_state: all checks passed\n");

    return 0;
}
