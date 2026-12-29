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
 * Test of the lists of routines (worklist item C181): the time which the scan
 * of one buffer takes (printed when the environment variable
 * LMSB_ROUTINE_TIMES is set to true, for the table of docs/LIMITS-NOTES.txt),
 * the scan in slices, and the lists of the routines of the current buffer and
 * of all buffers, which a macro makes in idle tasks.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "events.h"
#include "layer.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "mouse_text.h"
#include "session_helpers.h"
#include "session_prims.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static char top[PATH_MAX];
static char project[PATH_MAX];
static char state_dir[PATH_MAX];

static struct editor editor;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static struct session_env *env;
static char dirs[1][PATH_MAX];
static char message_text[EDITOR_MESSAGE];
static char result_text[1 << 20];

static const char probe_source[] =
    "module probe {\n"
    "    int n(void)\n"
    "    {\n"
    "        list found;\n"
    "        found = routines::entries();\n"
    "        return list_count(found) / 3;\n"
    "    }\n"
    "    string language(void)\n"
    "    {\n"
    "        return inq_language();\n"
    "    }\n"
    "    string lines(int first, int count)\n"
    "    {\n"
    "        int i;\n"
    "        int l;\n"
    "        int c;\n"
    "        string all;\n"
    "        all = \"\";\n"
    "        i = first;\n"
    "        while (i < first + count) {\n"
    "            move_abs(i, 1);\n"
    "            inq_position(l, c);\n"
    "            if (l != i) {\n"
    "                break;\n"
    "            }\n"
    "            all = all + read(300);\n"
    "            i = i + 1;\n"
    "        }\n"
    "        return all;\n"
    "    }\n"
    "    int read_only(void)\n"
    "    {\n"
    "        return inq_buffer_read_only(inq_buffer());\n"
    "    }\n"
    "    string bname(void)\n"
    "    {\n"
    "        string name;\n"
    "        string file;\n"
    "        int modified;\n"
    "        int scratch;\n"
    "        int views;\n"
    "        inq_buffer_info(inq_buffer(), name, file, modified, scratch,\n"
    "                        views);\n"
    "        return name;\n"
    "    }\n"
    "}\n";


static void
start(void)
{
    struct macro_error error;
    struct session_places places;
    static char config_path[PATH_MAX * 2];

    CHECK(editor_init(&editor, 80, 24) == 0);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    snprintf(config_path, sizeof config_path, "%s/config", top);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = top;
    places.state_override = state_dir;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    macro_config_attach(env);
    CHECK(editor_startup(&editor, message_text, sizeof message_text) == 0);
    CHECK(macro_load_string(editor.engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    editor_command(&editor, "nothing");
}


static void
stop(void)
{
    macro_config_attach(NULL);
    macro_dialog_free(&dialogs);
    editor_free(&editor);
    session_env_free(env);
    free(env);
    env = NULL;
}


/* Run a command; returns its int result or -999, and keeps a string result. */
static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999;

    memset(&result, 0, sizeof result);
    result_text[0] = '\0';
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    } else if (result.type == MACRO_STRING) {
        snprintf(result_text, sizeof result_text, "%s", result.s);
    }
    macro_value_clear(&result);
    editor_command(&editor, "nothing");

    return value;
}


static long long
now_us(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
}


/* ---- The time of a scan ---- */

/* Text of about "bytes" bytes: a routine and some code, again and again. */
static char *
make_text(const char *kind, size_t bytes, int *routines)
{
    char *text = malloc(bytes + 256);
    size_t used = 0;
    int n = 0;

    CHECK(text != NULL);
    while (used < bytes) {
        int written;

        if (strcmp(kind, "c") == 0) {
            written = snprintf(text + used, 256,
                               "static int f%d(int a)\n{\n"
                               "    if (a > %d) {\n        return a;\n    }\n"
                               "    return a + %d;\n}\n\n", n, n, n);
        } else if (strcmp(kind, "py") == 0) {
            written = snprintf(text + used, 256,
                               "def f%d(a):\n    if a > %d:\n"
                               "        return a\n    return a + %d\n\n",
                               n, n, n);
        } else if (strcmp(kind, "pas") == 0) {
            written = snprintf(text + used, 256,
                               "procedure P%d(a: integer);\nbegin\n"
                               "  a := a + %d;\nend;\n\n", n, n);
        } else {
            written = snprintf(text + used, 256,
                               "module m%d {\n    int x;\n"
                               "    int f(int a)\n    {\n"
                               "        return a + %d;\n    }\n}\n\n", n, n);
        }
        used += conv_size(written);
        n++;
    }
    text[used] = '\0';
    *routines = n;

    return text;
}


static void pump_timed(void);
static void press_ctrl_g(void);
static void press_shift_ctrl_g(void);
static void fetch_rows(void);
static long long longest_us;
static size_t slices;
static char **rows;
static size_t row_count;


static void
measure(const char *kind, const char *label, size_t bytes)
{
    char name[64];
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    char language[64];
    int routines;
    char *text;
    const char *skip = getenv("LMSB_ROUTINE_SKIP");
    char which[64];
    long long began;
    long long blocked;
    long long total = 0;
    double longest = 0.0;

    snprintf(which, sizeof which, "%s:%s", kind, label);
    if (skip != NULL && strstr(skip, which) != NULL) {
        printf("MEASURE %-4s %-7s skipped\n", kind, label);

        return;
    }
    text = make_text(kind, bytes, &routines);
    snprintf(name, sizeof name, "m_%s_%zu.%s", kind, bytes, kind);
    helper_path(project, name, path, sizeof path);
    CHECK(helper_put(path, text, strlen(text)) == 0);
    free(text);
    snprintf(command, sizeof command, "open_buffer \"%s\"", path);
    CHECK(run(command) == 1);
    run("probe::language");
    snprintf(language, sizeof language, "%.60s", result_text);

    /* The key: the time until the editor takes the next key.  A dialog (the
     * editor before the change) is given the key Esc at once. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    began = now_us();
    press_ctrl_g();
    blocked = now_us() - began;
    script_reset(&script);
    /* BEGIN-NEW */
    pump_timed();
    total = now_us() - began;
    longest = conv_double(longest_us) / 1000.0;
    /* END-NEW */
    printf("MEASURE %-4s %-7s %-8s routines %6d  key %9.1f ms  "
           "all %9.1f ms  longest %7.1f ms\n", kind, label, language,
           routines, conv_double(blocked) / 1000.0,
           conv_double(total) / 1000.0, longest);
}


static void
test_times(void)
{
    static const char *kinds[] = { "c", "py", "pas", "cb" };
    size_t i;

    start();
    run("highlight_set_limit 0");
    for (i = 0; i < 4; i++) {
        measure(kinds[i], "100KiB", 100 * 1024);
        measure(kinds[i], "1MiB", 1024 * 1024);
        measure(kinds[i], "4MiB", 4 * 1024 * 1024);
    }
    stop();
    /* BEGIN-NEW */
    /* The lists of all the buffers, read for the first time. */
    start();
    run("highlight_set_limit 0");
    for (i = 0; i < 4; i++) {
        static const size_t sizes[3] = { 100 * 1024, 1024 * 1024,
                                         4 * 1024 * 1024 };
        size_t k;

        for (k = 0; k < 3; k++) {
            char command[PATH_MAX * 3];
            char path[PATH_MAX * 2];
            char name[64];
            const char *skip = getenv("LMSB_ROUTINE_SKIP");
            char which[64];

            snprintf(which, sizeof which, "%s:%s", kinds[i],
                     k == 0 ? "100KiB" : k == 1 ? "1MiB" : "4MiB");
            if (skip != NULL && strstr(skip, which) != NULL) {
                continue;
            }
            snprintf(name, sizeof name, "m_%s_%zu.%s", kinds[i], sizes[k],
                     kinds[i]);
            helper_path(project, name, path, sizeof path);
            snprintf(command, sizeof command, "open_buffer \"%s\"", path);
            CHECK(run(command) == 1);
        }
    }
    {
        long long began = now_us();

        press_shift_ctrl_g();
        pump_timed();
        printf("MEASURE all buffers, first time: all %9.1f ms  longest "
               "%7.1f ms  slices %zu\n",
               conv_double(now_us() - began) / 1000.0,
               conv_double(longest_us) / 1000.0, slices);
        fetch_rows();
        printf("MEASURE all buffers: %zu lines\n", row_count);
    }
    /* END-NEW */
    stop();
}


/* BEGIN-NEW */
/* ---- The lists ---- */

static void
free_rows(void)
{
    size_t i;

    for (i = 0; i < row_count; i++) {
        free(rows[i]);
    }
    free(rows);
    rows = NULL;
    row_count = 0;
}


/* Read the lines of the current buffer into "rows". */
static void
fetch_rows(void)
{
    size_t capacity = 1024;
    int first = 1;

    free_rows();
    rows = malloc(capacity * sizeof *rows);
    CHECK(rows != NULL);
    for (;;) {
        char command[64];
        char *text;
        char *line;
        size_t got = 0;

        snprintf(command, sizeof command, "probe::lines %d 200", first);
        run(command);
        if (result_text[0] == '\0') {
            break;
        }
        text = result_text;
        while (*text != '\0') {
            size_t length = strcspn(text, "\n");

            if (row_count == capacity) {
                capacity *= 2;
                rows = realloc(rows, capacity * sizeof *rows);
                CHECK(rows != NULL);
            }
            line = malloc(length + 1);
            CHECK(line != NULL);
            memcpy(line, text, length);
            line[length] = '\0';
            rows[row_count] = line;
            row_count++;
            got++;
            text += length;
            if (*text == '\n') {
                text++;
            }
        }
        first += 200;
        if (got < 200) {
            break;
        }
    }
}


/* Run the slices until no task is left; the time of the longest is kept. */
static void
pump_timed(void)
{
    slices = 0;
    longest_us = 0;
    while (editor.idle.count != 0 && slices < 10000000) {
        long long began = now_us();
        long long took;

        CHECK(editor_wait_ms(&editor) == 0);
        editor_idle_run(&editor, IDLE_BUDGET_MS);
        took = now_us() - began;
        if (took > longest_us) {
            longest_us = took;
        }
        slices++;
    }
    CHECK(editor.idle.count == 0);
}


static void
press_shift_ctrl_g(void)
{
    CHECK(editor_key(&editor, "Shift-Ctrl-g", "\007",
                     MOD_CTRL | MOD_SHIFT) == 0);
}


static void
press_ctrl_g(void)
{
    CHECK(editor_key(&editor, "Ctrl-g", "\007", MOD_CTRL) == 0);
}


/* Make "count" files of C with "per" functions each, and open them. */
static void
open_files(size_t count, size_t per)
{
    size_t i;

    for (i = 0; i < count; i++) {
        char name[64];
        char path[PATH_MAX * 2];
        char command[PATH_MAX * 3];
        char *text = malloc(per * 64 + 16);
        size_t used = 0;
        size_t k;

        CHECK(text != NULL);
        for (k = 0; k < per; k++) {
            used += conv_size(snprintf(text + used, 64,
                                       "int f%zu_%zu(int a)\n{\n"
                                       "    return a;\n}\n\n", i, k));
        }
        text[used] = '\0';
        snprintf(name, sizeof name, "lst_%02zu.c", i);
        helper_path(project, name, path, sizeof path);
        CHECK(helper_put(path, text, used) == 0);
        free(text);
        snprintf(command, sizeof command, "open_buffer \"%s\"", path);
        CHECK(run(command) == 1);
    }
}


/* The text of an entry of the list of all buffers, as the list of one
 * buffer has it: "(name:N)" becomes "(line N)".  Returns zero if the row
 * names that buffer. */
static int
as_single(const char *row, const char *name, char *out, size_t size)
{
    char mark[96];
    const char *open;
    const char *colon;

    snprintf(mark, sizeof mark, "(%s:", name);
    open = strstr(row, mark);
    if (open == NULL) {
        return 1;
    }
    colon = open + strlen(mark) - 1;
    snprintf(out, size, "%.*s(line %s", conv_int(open - row), row,
             colon + 1);

    return 0;
}


/* The list of all buffers is complete, is the same as the lists of the
 * single buffers, no slice is longer than the limit, the lists are read
 * only and the buffers are as they were. */
static void
test_all_lists(size_t buffers, size_t per)
{
    size_t i;
    char **all;
    size_t all_count;
    size_t at = 0;
    long long all_longest;

    start();
    open_files(buffers, per);
    press_shift_ctrl_g();
    run("probe::bname");
    CHECK_TEXT(result_text, "All routines");
    CHECK(run("probe::read_only") == 1);
    CHECK(editor.idle.count == 1);
    pump_timed();
    all_longest = longest_us;
    printf("all lists: %zu buffers of %zu routines: %zu slices, longest "
           "%.1f ms\n", buffers, per, slices, conv_double(all_longest) /
           1000.0);
    CHECK(all_longest < (IDLE_BUDGET_MS + 130) * 1000);
    CHECK(slices > 1);
    CHECK(strstr(editor.message, "All routines:") != NULL);
    fetch_rows();
    all = rows;
    all_count = row_count;
    rows = NULL;
    row_count = 0;
    CHECK(all_count == buffers * per);

    /* The lists of the single buffers are the same, buffer by buffer, and
     * the rows of a buffer stay together. */
    for (i = buffers; i > 0 && at < all_count; i--) {
        char name[64];
        char command[128];
        char out[400];
        size_t k;
        int64_t id;

        snprintf(name, sizeof name, "lst_%02zu.c", i - 1);
        snprintf(command, sizeof command, "find_buffer \"%s\"", name);
        id = run(command);
        CHECK(id > 0);
        snprintf(command, sizeof command, "set_buffer %d", conv_int(id));
        run(command);
        press_ctrl_g();
        run("probe::bname");
        CHECK_TEXT(result_text, "Routines");
        pump_timed();
        CHECK(longest_us < (IDLE_BUDGET_MS + 130) * 1000);
        fetch_rows();
        CHECK(row_count == per);
        for (k = 0; k < row_count && at < all_count; k++) {
            if (as_single(all[at], name, out, sizeof out) != 0 ||
                strcmp(out, rows[k]) != 0) {
                printf("MISMATCH %s row %zu: [%s] [%s]\n", name, k, all[at],
                       rows[k]);
                failures++;
                break;
            }
            at++;
        }
    }
    CHECK(at == all_count);
    for (i = 0; i < all_count; i++) {
        free(all[i]);
    }
    free(all);
    free_rows();

    /* The buffers are as they were: no buffer was deleted. */
    CHECK(run("inq_buffer_count") >= conv_i64(buffers));
    stop();
}


/* More than 100000 routines: the list stops and says so. */
static void
test_limit(void)
{
    start();
    open_files(25, 5000);
    press_shift_ctrl_g();
    pump_timed();
    CHECK(longest_us < (IDLE_BUDGET_MS + 130) * 1000);
    fetch_rows();
    CHECK(row_count == 100001);
    CHECK(row_count > 0 && strstr(rows[row_count - 1], "100000 entries") !=
          NULL);
    free_rows();
    stop();
}


/* Esc stops the work, a closed list ends it, a buffer which is too big is
 * skipped with a line which says so. */
static void
test_stop_and_big(void)
{
    int64_t list;
    char command[64];

    start();
    open_files(6, 2000);
    press_shift_ctrl_g();
    list = run("inq_buffer");
    editor_idle_run(&editor, IDLE_BUDGET_MS);
    editor_idle_run(&editor, IDLE_BUDGET_MS);
    CHECK(editor.idle.count == 1);
    CHECK(editor_key(&editor, "Esc", "\033", 0) == 0);
    CHECK(editor.idle.count == 0);
    CHECK(strstr(editor.message, "Stopped") != NULL);
    fetch_rows();
    CHECK(row_count < 6 * 2000);
    CHECK(editor_idle_run(&editor, IDLE_BUDGET_MS) == 0);

    /* The list is closed while the work goes on: the task ends. */
    press_shift_ctrl_g();
    list = run("inq_buffer");
    editor_idle_run(&editor, IDLE_BUDGET_MS);
    CHECK(editor.idle.count == 1);
    snprintf(command, sizeof command, "delete_buffer %d", conv_int(list));
    run(command);
    pump_timed();
    CHECK(editor.idle.count == 0);
    CHECK(editor.message_is_error == 0);

    /* A buffer over highlight::limit is skipped. */
    run("highlight_set_limit 20000");
    press_shift_ctrl_g();
    pump_timed();
    fetch_rows();
    CHECK(row_count >= 6);
    CHECK(strstr(rows[0], "Too big to read") != NULL);
    free_rows();
    stop();
}

/* The macro language (C210): the list has each module and, after it in the
 * order of the file, its macros with the module name as a prefix, a static
 * macro with its own kind; Ctrl-PgDn and Ctrl-PgUp walk the same list;
 * Shift-Ctrl-G shows the macros of every open macro file; a buffer over
 * highlight::limit is skipped with a line which says so. */
static void
test_cb_macros(void)
{
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    const char *first =
        "module alpha {\n"
        "    int x;\n"
        "    int one(int a)\n"
        "    {\n"
        "        if (a > 0) {\n"
        "            return a;\n"
        "        }\n"
        "        return 0;\n"
        "    }\n"
        "}\n"
        "\n"
        "module beta {\n"
        "    static int two(void)\n"
        "    {\n"
        "        return 2;\n"
        "    }\n"
        "}\n";
    const char *second =
        "module gamma {\n"
        "    void three(void)\n"
        "    {\n"
        "    }\n"
        "}\n";
    size_t i;
    int found = 0;

    start();
    helper_path(project, "w.cb", path, sizeof path);
    CHECK(helper_put(path, first, strlen(first)) == 0);
    snprintf(command, sizeof command, "open_buffer \"%s\"", path);
    CHECK(run(command) == 1);
    run("probe::language");
    CHECK_TEXT(result_text, "cb");

    /* The routine of a name, and the routine which holds a line (worklist
     * C212: the macros find and at_line need a test which runs them). */
    CHECK(run("routines::find \"alpha\"") == 1);
    CHECK(run("routines::find \"beta\"") == 12);
    CHECK(run("routines::find \"nothing\"") == 0);
    run("routines::at_line 6");
    CHECK_TEXT(result_text, "alpha");
    run("routines::at_line 14");
    CHECK_TEXT(result_text, "beta");
    run("routines::at_line 0");
    CHECK_TEXT(result_text, "");
    press_ctrl_g();
    pump_timed();
    fetch_rows();
    CHECK(row_count == 4);
    CHECK(row_count == 4 && strcmp(rows[0], "module     alpha  (line 1)") == 0);
    CHECK(row_count == 4 &&
          strcmp(rows[1], "macro      alpha::one  (line 3)") == 0);
    CHECK(row_count == 4 && strcmp(rows[2], "module     beta  (line 12)") == 0);
    CHECK(row_count == 4 &&
          strcmp(rows[3], "static     beta::two  (line 13)") == 0);
    free_rows();

    /* The keys walk the list, from the macro file and not from the list. */
    snprintf(command, sizeof command, "set_buffer %d",
             conv_int(run("find_buffer \"w.cb\"")));
    run(command);
    run("move_abs 1 1");
    CHECK(run("routines::next_key") == 3);
    CHECK(run("routines::next_key") == 12);
    CHECK(run("routines::next_key") == 13);
    CHECK(run("routines::next_key") == 0);
    CHECK(run("routines::prev_key") == 12);
    CHECK(run("routines::prev_key") == 3);
    CHECK(run("routines::prev_key") == 1);
    CHECK(run("routines::prev_key") == 0);

    /* All the buffers: the macros of every macro file. */
    helper_path(project, "v.cb", path, sizeof path);
    CHECK(helper_put(path, second, strlen(second)) == 0);
    snprintf(command, sizeof command, "open_buffer \"%s\"", path);
    CHECK(run(command) == 1);
    press_shift_ctrl_g();
    pump_timed();
    fetch_rows();
    for (i = 0; i < row_count; i++) {
        if (strcmp(rows[i], "macro      gamma::three  (v.cb:2)") == 0 ||
            strcmp(rows[i], "macro      alpha::one  (w.cb:3)") == 0 ||
            strcmp(rows[i], "static     beta::two  (w.cb:13)") == 0 ||
            strcmp(rows[i], "module     gamma  (v.cb:1)") == 0) {
            found++;
        }
    }
    CHECK(found == 4);
    free_rows();

    snprintf(command, sizeof command, "set_buffer %d",
             conv_int(run("find_buffer \"v.cb\"")));
    run(command);
    run("highlight_set_limit 10");
    press_ctrl_g();
    pump_timed();
    fetch_rows();
    CHECK(row_count == 1);
    CHECK(row_count == 1 && strstr(rows[0], "Too big to read: v.cb") != NULL);
    free_rows();
    stop();
}


/* ---- The less common paths of the lists (item C212) ---- */

static const char edge_source[] =
    "module edge {\n"
    "    list filler;\n"
    "    list tasks;\n"
    "    int fill_buffers(void)\n"
    "    {\n"
    "        int id;\n"
    "        id = create_buffer(\"filler\", \"\", 1);\n"
    "        while (id != 0) {\n"
    "            list_append(filler, id);\n"
    "            id = create_buffer(\"filler\", \"\", 1);\n"
    "        }\n"
    "        return list_count(filler);\n"
    "    }\n"
    "    int drop_buffers(void)\n"
    "    {\n"
    "        int at;\n"
    "        at = 1;\n"
    "        while (at <= list_count(filler)) {\n"
    "            delete_buffer(list_get(filler, at));\n"
    "            at = at + 1;\n"
    "        }\n"
    "        return list_count(filler);\n"
    "    }\n"
    "    bool drop(string name)\n"
    "    {\n"
    "        return delete_buffer(find_buffer(name));\n"
    "    }\n"
    "    int list_size(void)\n"
    "    {\n"
    "        return inq_buffer_size(find_buffer(\"Routines\"));\n"
    "    }\n"
    "    int line(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "        inq_position(l, c);\n"
    "        return l;\n"
    "    }\n"
    "    int nothing(void)\n"
    "    {\n"
    "        return 0;\n"
    "    }\n"
    "    int hog_tasks(void)\n"
    "    {\n"
    "        int id;\n"
    "        id = idle_task(\"edge::nothing\");\n"
    "        while (id != 0) {\n"
    "            list_append(tasks, id);\n"
    "            id = idle_task(\"edge::nothing\");\n"
    "        }\n"
    "        return inq_idle_count();\n"
    "    }\n"
    "    int free_tasks(void)\n"
    "    {\n"
    "        int at;\n"
    "        at = 1;\n"
    "        while (at <= list_count(tasks)) {\n"
    "            idle_cancel(list_get(tasks, at));\n"
    "            at = at + 1;\n"
    "        }\n"
    "        return inq_idle_count();\n"
    "    }\n"
    "    int touch_all(void)\n"
    "    {\n"
    "        int home;\n"
    "        int at;\n"
    "        int id;\n"
    "        int n;\n"
    "        string name;\n"
    "        string file;\n"
    "        int modified;\n"
    "        int scratch;\n"
    "        int views;\n"
    "        home = inq_buffer();\n"
    "        n = 0;\n"
    "        at = 1;\n"
    "        while (at <= inq_buffer_count()) {\n"
    "            id = inq_buffer_at(at);\n"
    "            inq_buffer_info(id, name, file, modified, scratch, views);\n"
    "            if (substr(name, 1, 4) == \"lst_\") {\n"
    "                set_buffer(id);\n"
    "                move_abs(1, 1);\n"
    "                insert(\"/* x */\\n\");\n"
    "                n = n + 1;\n"
    "            }\n"
    "            at = at + 1;\n"
    "        }\n"
    "        set_buffer(home);\n"
    "        return n;\n"
    "    }\n"
    "}\n";


/* A message of the last key, for a check. */
static int
said(const char *part)
{
    return strstr(editor.message, part) != NULL;
}


static void
test_edges(void)
{
    struct macro_error error;
    char command[PATH_MAX * 3];
    char path[PATH_MAX * 2];
    int64_t source;
    int64_t list;
    int64_t id;
    size_t i;
    size_t found = 0;

    start();
    CHECK(macro_load_string(editor.engine, "edge.cb", edge_source,
                            strlen(edge_source), &error) == 0);

    /* A buffer with no routine: the list says so, a line which is no
     * routine goes nowhere, and Ctrl-G in the list reads the buffer again. */
    helper_path(project, "empty.c", path, sizeof path);
    CHECK(helper_put(path, "", 0) == 0);
    snprintf(command, sizeof command, "open_buffer \"%s\"", path);
    CHECK(run(command) == 1);
    source = run("inq_buffer");
    CHECK(run("routines::choose_key") == 0);
    press_ctrl_g();
    pump_timed();
    list = run("inq_buffer");
    CHECK(list != source);
    fetch_rows();
    CHECK(row_count == 1 && strcmp(rows[0],
          "There are no routines in this buffer.") == 0);
    free_rows();
    run("move_abs 1 1");
    CHECK(run("routines::choose_key") == 0);
    CHECK(said("There is no routine on this line."));
    press_ctrl_g();
    pump_timed();
    CHECK(run("inq_buffer") != source);
    fetch_rows();
    CHECK(row_count == 1);
    free_rows();

    /* The buffer of the list is gone: Ctrl-G in the list says so. */
    snprintf(command, sizeof command, "delete_buffer %d", conv_int(source));
    run(command);
    press_ctrl_g();
    CHECK(said("The buffer of this list is gone."));
    CHECK(editor.idle.count == 0);

    /* A list of one buffer: Enter goes to the routine, and when the buffer
     * is gone a line of the list says so. */
    open_files(1, 3);
    source = run("inq_buffer");
    press_ctrl_g();
    pump_timed();
    run("move_abs 2 1");
    CHECK(run("routines::choose_key") == 6);
    CHECK(run("inq_buffer") == source);
    press_ctrl_g();
    pump_timed();

    /* A click on a line of the list goes to its routine too. */
    {
        struct mouse_event event;
        int tx;
        int ty;
        int width;
        int height;

        windows_text_rect(&editor.windows, editor.windows.current, &tx, &ty,
                          &width, &height);
        memset(&event, 0, sizeof event);
        event.action = MOUSE_PRESS;
        event.button = 1;
        event.column = tx + 2;
        event.row = ty + 1;
        event.clicks = 1;
        mouse_handle(&editor, &event);
        event.action = MOUSE_RELEASE;
        mouse_handle(&editor, &event);
        CHECK(run("inq_buffer") == source);
        CHECK(run("edge::line") == 6);
    }
    press_ctrl_g();
    pump_timed();
    snprintf(command, sizeof command, "delete_buffer %d", conv_int(source));
    run(command);
    run("move_abs 2 1");
    CHECK(run("routines::choose_key") == 0);
    CHECK(said("The buffer of this routine is gone."));
    run("routines::stop_key");

    /* The buffer changes while its rows are written: the list is read
     * again and is whole in the end. */
    open_files(1, 30000);
    press_ctrl_g();
    for (i = 0; i < 4000 && run("edge::list_size") <= 0; i++) {
        editor_idle_run(&editor, IDLE_BUDGET_MS);
    }
    CHECK(i < 4000);
    CHECK(run("edge::touch_all") == 1);
    pump_timed();
    fetch_rows();
    CHECK(row_count == 30000);
    free_rows();
    run("edge::drop \"lst_00.c\"");

    /* A buffer which goes away before the list of all buffers reads it is
     * skipped. */
    open_files(3, 4);
    press_shift_ctrl_g();
    id = run("find_buffer \"lst_01.c\"");
    snprintf(command, sizeof command, "delete_buffer %d", conv_int(id));
    run(command);
    pump_timed();
    fetch_rows();
    CHECK(row_count == 8);
    for (i = 0; i < row_count; i++) {
        found += strstr(rows[i], "lst_01.c") != NULL;
    }
    CHECK(found == 0);
    free_rows();

    /* Buffers which change while the list of all buffers is made: the
     * work reads them again and the list is whole in the end. */
    run("delete_buffer 1");
    run("edge::drop \"lst_00.c\"");
    run("edge::drop \"lst_02.c\"");
    open_files(6, 2000);
    press_shift_ctrl_g();
    editor_idle_run(&editor, IDLE_BUDGET_MS);
    CHECK(run("edge::touch_all") == 6);
    editor_idle_run(&editor, IDLE_BUDGET_MS);
    CHECK(run("edge::touch_all") == 6);
    pump_timed();
    fetch_rows();
    CHECK(row_count == 12000);
    free_rows();

    /* No room for the buffer of the list, and no idle task for it. */
    run("edge::drop \"Routines\"");
    run("edge::drop \"All routines\"");
    CHECK(run("edge::fill_buffers") > 100);
    press_ctrl_g();
    CHECK(said("There is no room for the list of the routines."));
    run("edge::drop_buffers");
    CHECK(run("edge::hog_tasks") == 8);
    press_ctrl_g();
    CHECK(said("There are too many idle tasks."));
    CHECK(run("edge::free_tasks") == 0);
    stop();

    /* A buffer with no language at all has no list of entries. */
    start();
    run("insert \"int f(void)\\n{\\n}\\n\"");
    run("set_language \"c\"");
    CHECK(run("probe::n") == 1);
    snprintf(dirs[0], sizeof dirs[0], "%s", top);
    editor_set_dirs(&editor, dirs, 1);
    run("probe::language");
    CHECK_TEXT(result_text, "");
    run("insert \"int f(void)\\n{\\n}\\n\"");
    CHECK(run("probe::n") == 0);
    stop();
}


/* END-NEW */


int
main(void)
{
    char here[PATH_MAX];
    const char *times = getenv("LMSB_ROUTINE_TIMES");

    CHECK(getcwd(here, sizeof here) != NULL);
    CHECK(helper_make_root(top, sizeof top, "routall") == 0);
    helper_path(top, "project", project, sizeof project);
    helper_path(top, "state", state_dir, sizeof state_dir);
    CHECK(mkdir(project, 0700) == 0);
    CHECK(chdir(project) == 0);
    if (times != NULL && strcmp(times, "true") == 0) {
        test_times();
    }
    /* BEGIN-NEW */
    {
        const char *knob = getenv("LMSB_TEST_ONLY");

        if (knob != NULL) {
            test_all_lists(3, 1000);
        } else {
            test_all_lists(30, 3000);
            test_limit();
            test_stop_and_big();
            test_cb_macros();
            test_edges();
        }
    }
    /* END-NEW */
    CHECK(chdir(here) == 0);
    helper_remove_tree(top);
    if (failures != 0) {
        printf("test_routines_all: %d checks FAILED\n", failures);

        return 1;
    }
    printf("test_routines_all: all checks passed\n");

    return 0;
}
