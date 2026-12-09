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
 * Test of the idle tasks (worklist item C181), with macros of their own and
 * not with the lists of routines: a task which runs in slices and ends by
 * itself, idle_cancel, the budget of a slice, a key between two slices, a
 * task of another buffer, a buffer which is closed, a command which fails or
 * does not return a number, the limit of eight tasks, the wait of the loop,
 * and the worked example of docs/MACRO-LANGUAGE-GUIDE.txt (a count of lines
 * in slices).  The slices are run by editor_idle_run, as the loop of the
 * editor does when no event waits.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct editor editor;
static char dirs[1][PATH_MAX];
static char result_text[8192];

static const char probe_source[] =
    "module idlep {\n"
    "    static int n;\n"
    "    static int limit;\n"
    "    static int last_buffer;\n"
    "    static int seen;\n"
    "    static list none;\n"
    "    int reset(int stop_at)\n"
    "    {\n"
    "        n = 0;\n"
    "        limit = stop_at;\n"
    "        return 1;\n"
    "    }\n"
    "    static int hidden(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        if (n >= 3) {\n"
    "            return 0;\n"
    "        }\n"
    "        return 1;\n"
    "    }\n"
    "    int start_hidden(void)\n"
    "    {\n"
    "        n = 0;\n"
    "        return idle_task(\"idlep::hidden\");\n"
    "    }\n"
    "    int count(void)\n"
    "    {\n"
    "        return n;\n"
    "    }\n"
    "    int step(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        if (n >= limit) {\n"
    "            return 0;\n"
    "        }\n"
    "        return 1;\n"
    "    }\n"
    "    static int hop_to;\n"
    "    int set_hop(int id)\n"
    "    {\n"
    "        hop_to = id;\n"
    "        return 1;\n"
    "    }\n"
    "    int hop(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        set_buffer(hop_to);\n"
    "        return 1;\n"
    "    }\n"
    "    int where(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        last_buffer = inq_buffer();\n"
    "        return 1;\n"
    "    }\n"
    "    int last(void)\n"
    "    {\n"
    "        return last_buffer;\n"
    "    }\n"
    "    int spin(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        seen = inq_idle_budget();\n"
    "        while (inq_idle_budget() > 0) {\n"
    "        }\n"
    "        return 1;\n"
    "    }\n"
    "    int budget_seen(void)\n"
    "    {\n"
    "        return seen;\n"
    "    }\n"
    "    int boom(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        return list_get(none, 5);\n"
    "    }\n"
    "    string text(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        return \"done\";\n"
    "    }\n"
    "    int mine(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        seen = inq_idle_task();\n"
    "        return 0;\n"
    "    }\n"
    "    int again_self(void)\n"
    "    {\n"
    "        n = n + 1;\n"
    "        if (n == 2) {\n"
    "            idle_cancel(inq_idle_task());\n"
    "        }\n"
    "        return 1;\n"
    "    }\n"
    "    int line(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "        inq_position(l, c);\n"
    "        return l;\n"
    "    }\n"
    "    int fill(int lines)\n"
    "    {\n"
    "        int i;\n"
    "        i = 1;\n"
    "        while (i <= lines) {\n"
    "            if (i % 7 == 0) {\n"
    "                insert(\"line %d x\\n\", i);\n"
    "            } else {\n"
    "                insert(\"line %d\\n\", i);\n"
    "            }\n"
    "            i = i + 1;\n"
    "        }\n"
    "        return 1;\n"
    "    }\n"
    "}\n";


/* The worked example of the macro language guide. */
static const char example_source[] =
    "module countx {\n"
    "    static int next_line;\n"
    "    static int found;\n"
    "    static int task;\n"
    "    int start(void)\n"
    "    {\n"
    "        next_line = 1;\n"
    "        found = 0;\n"
    "        task = idle_task(\"countx::slice\", inq_buffer());\n"
    "        return task;\n"
    "    }\n"
    "    int slice(void)\n"
    "    {\n"
    "        int line;\n"
    "        int column;\n"
    "        string text;\n"
    "        save_position();\n"
    "        while (inq_idle_budget() > 0) {\n"
    "            move_abs(next_line, 1);\n"
    "            inq_position(line, column);\n"
    "            if (line != next_line) {\n"
    "                restore_position(1);\n"
    "                message(\"%d lines have an x.\", found);\n"
    "                return 0;\n"
    "            }\n"
    "            text = read(1000);\n"
    "            if (index(text, \" x\") > 0) {\n"
    "                found = found + 1;\n"
    "            }\n"
    "            next_line = next_line + 1;\n"
    "        }\n"
    "        restore_position(1);\n"
    "        return 1;\n"
    "    }\n"
    "    int result(void)\n"
    "    {\n"
    "        return found;\n"
    "    }\n"
    "}\n";


static void
start(void)
{
    struct macro_error error;
    static char text[EDITOR_MESSAGE];

    memset(&error, 0, sizeof error);

    CHECK(editor_init(&editor, 80, 24) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, text, sizeof text) == 0);
    CHECK(macro_load_string(editor.engine, "idlep.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    if (error.message[0] != '\0') {
        printf("load: %s\n", error.message);
    }
    CHECK(macro_load_string(editor.engine, "countx.cb", example_source,
                            strlen(example_source), &error) == 0);
}


static void
stop(void)
{
    editor_free(&editor);
}


/* Run a command; returns its int result or -999, and keeps a string. */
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
    } else if (result.type == MACRO_INT) {
        value = result.i;
    } else if (result.type == MACRO_STRING) {
        snprintf(result_text, sizeof result_text, "%s", result.s);
    }
    macro_value_clear(&result);

    return value;
}


/* Run slices until no task is left or "most" slices ran; returns how many. */
static int
pump(int most)
{
    int ran = 0;

    while (editor.idle.count != 0 && ran < most) {
        editor_idle_run(&editor, IDLE_BUDGET_MS);
        ran++;
    }

    return ran;
}


static long long
now_ms(void)
{
    return idle_now_ms();
}


static void
test_slices(void)
{
    int64_t id;

    start();
    CHECK(run("inq_idle_count") == 0);
    CHECK(run("inq_idle_budget") == 0);
    CHECK(run("inq_idle_task") == 0);
    CHECK(editor_wait_ms(&editor) != 0);

    /* A task which stops after five slices ends by itself. */
    run("idlep::reset 5");
    id = run("idle_task \"idlep::step\"");
    CHECK(id > 0);
    CHECK(run("inq_idle_count") == 1);
    CHECK(editor_wait_ms(&editor) == 0);
    CHECK(pump(100) == 5);
    CHECK(run("idlep::count") == 5);
    CHECK(run("inq_idle_count") == 0);
    CHECK(editor_wait_ms(&editor) != 0);
    CHECK(editor_idle_run(&editor, IDLE_BUDGET_MS) == 0);

    /* The command of a task may name a static macro of the module which
     * made the task. */
    CHECK(run("idlep::start_hidden") > 0);
    CHECK(pump(100) == 3);
    CHECK(run("idlep::count") == 3);
    CHECK(run("inq_idle_count") == 0);

    /* The numbers are not used again. */
    run("idlep::reset 1");
    CHECK(run("idle_task \"idlep::step\"") > id);
    pump(10);

    /* A task knows its number, outside of a task it is 0. */
    run("idlep::reset 0");
    id = run("idle_task \"idlep::mine\"");
    CHECK(editor.idle.count == 1);
    editor_idle_run(&editor, IDLE_BUDGET_MS);
    CHECK(run("idlep::count") == 1);
    CHECK(editor.idle.count == 0);
    CHECK(id > 0);
    CHECK(run("idlep::budget_seen") == id);

    /* The primitive of the budget: more than 0 and at most the slice. */
    run("idlep::reset 0");
    id = run("idle_task \"idlep::spin\"");
    {
        long long began = now_ms();
        long long ended;

        editor_idle_run(&editor, IDLE_BUDGET_MS);
        ended = now_ms();
        CHECK(run("idlep::budget_seen") > 0);
        CHECK(run("idlep::budget_seen") <= IDLE_BUDGET_MS);
        /* The macro engine stops a run of more than one million steps, which a
         * fast machine reaches in less than the slice, so the slice is not
         * required to last the whole budget; it must not last much longer. */
        CHECK(ended - began < IDLE_BUDGET_MS + 150);
    }
    stop();
}


static void
test_cancel(void)
{
    int64_t id;

    start();
    run("idlep::reset 1000");
    id = run("idle_task \"idlep::step\"");
    pump(3);
    CHECK(run("idlep::count") == 3);
    CHECK(editor.idle.count == 1);
    {
        char command[64];

        snprintf(command, sizeof command, "idle_cancel %d", conv_int(id));
        CHECK(run(command) == 1);
        CHECK(run(command) == 0);
    }
    CHECK(editor.idle.count == 0);
    CHECK(pump(10) == 0);
    CHECK(run("idlep::count") == 3);
    CHECK(run("idle_cancel 9999") == 0);

    /* A task may cancel itself. */
    run("idlep::reset 0");
    CHECK(run("idle_task \"idlep::again_self\"") > 0);
    CHECK(pump(10) == 2);
    CHECK(run("idlep::count") == 2);
    CHECK(editor.idle.count == 0);
    stop();
}


static void
test_key_between(void)
{
    start();
    run("idlep::reset 1000");
    CHECK(run("idle_task \"idlep::step\"") > 0);
    pump(2);
    CHECK(run("idlep::count") == 2);

    /* A key goes in between: the editor handles it and the task goes on. */
    CHECK(editor_key(&editor, "a", "a", 0) == 0);
    CHECK(run("idlep::count") == 2);
    pump(2);
    CHECK(run("idlep::count") == 4);
    CHECK(run("inq_modified") == 1);
    editor_key(&editor, "b", "b", 0);
    pump(1);
    CHECK(run("idlep::count") == 5);

    /* A macro which waits for events in process () gets no slice. */
    editor.macros.process_depth = 1;
    CHECK(editor_idle_run(&editor, IDLE_BUDGET_MS) == 0);
    CHECK(editor_wait_ms(&editor) != 0);
    editor.macros.process_depth = 0;
    CHECK(editor_wait_ms(&editor) == 0);
    CHECK(run("idlep::count") == 5);
    stop();
}


static void
test_buffers(void)
{
    int64_t first;
    int64_t other;
    char command[96];

    start();
    first = run("inq_buffer");
    other = run("create_buffer \"idle-other\" \"\" 1");
    CHECK(other > 0);
    CHECK(run("inq_buffer") == first);
    run("idlep::reset 0");
    snprintf(command, sizeof command, "idle_task \"idlep::where\" %d",
             conv_int(other));
    CHECK(run(command) > 0);
    pump(3);
    CHECK(run("idlep::count") == 3);
    CHECK(run("idlep::last") == other);
    CHECK(run("inq_buffer") == first);
    CHECK(editor.idle.count == 1);

    /* The buffer is closed: the task ends and does not run again. */
    snprintf(command, sizeof command, "delete_buffer %d", conv_int(other));
    CHECK(run(command) == 1);
    CHECK(pump(10) <= 1);
    CHECK(editor.idle.count == 0);
    CHECK(run("idlep::count") == 3);

    /* A macro which shows other buffers does not change the buffer which is
     * shown, nor the order of use of the buffers, after its slice. */
    other = run("create_buffer \"idle-hop\" \"\" 1");
    CHECK(other > 0);
    run("set_buffer 1");
    CHECK(run("inq_buffer") == first);
    CHECK(run("inq_buffer_at 1") == first);
    CHECK(run("inq_buffer_at 2") == other);
    snprintf(command, sizeof command, "idlep::set_hop %d", conv_int(other));
    run(command);
    run("idlep::reset 0");
    CHECK(run("idle_task \"idlep::hop\"") > 0);
    pump(4);
    CHECK(run("idlep::count") == 4);
    CHECK(run("inq_buffer") == first);
    CHECK(run("inq_buffer_at 1") == first);
    CHECK(run("inq_buffer_at 2") == other);
    while (editor.idle.count != 0) {
        int k;

        for (k = 0; k < IDLE_MAX; k++) {
            if (editor.idle.tasks[k].id != 0) {
                idle_cancel(&editor.idle, editor.idle.tasks[k].id);
            }
        }
    }

    /* A buffer which is no buffer gives no task which runs. */
    run("idlep::reset 0");
    CHECK(run("idle_task \"idlep::where\" 4242") > 0);
    pump(10);
    CHECK(run("idlep::count") == 0);
    CHECK(editor.idle.count == 0);
    stop();
}


static void
test_errors(void)
{
    int i;
    int64_t last = 0;

    start();

    /* An error ends the task and is the message. */
    run("idlep::reset 0");
    CHECK(run("idle_task \"idlep::boom\"") > 0);
    CHECK(pump(10) == 1);
    CHECK(run("idlep::count") == 1);
    CHECK(editor.idle.count == 0);
    CHECK(editor.message[0] != '\0');
    CHECK(editor.message_is_error != 0);

    /* So does a command which does not exist. */
    editor_message(&editor, 0, "");
    CHECK(run("idle_task \"nosuch::thing\"") > 0);
    CHECK(pump(10) == 1);
    CHECK(editor.idle.count == 0);
    CHECK(editor.message_is_error != 0);

    /* A command which returns no number is done after one slice. */
    run("idlep::reset 0");
    CHECK(run("idle_task \"idlep::text\"") > 0);
    CHECK(pump(10) == 1);
    CHECK(run("idlep::count") == 1);

    /* Eight tasks at most; an empty command is no task. */
    CHECK(run("idle_task \"\"") == 0);
    run("idlep::reset 100000");
    for (i = 0; i < IDLE_MAX; i++) {
        last = run("idle_task \"idlep::step\"");
        CHECK(last > 0);
    }
    CHECK(run("idle_task \"idlep::step\"") == 0);
    CHECK(run("inq_idle_count") == IDLE_MAX);

    /* The slices go round the tasks. */
    pump(IDLE_MAX * 2);
    CHECK(run("idlep::count") == IDLE_MAX * 2);
    for (i = 0; i < IDLE_MAX + 2; i++) {
        char command[64];

        snprintf(command, sizeof command, "idle_cancel %d",
                 conv_int(last - i));
        run(command);
    }
    CHECK(editor.idle.count == 0);
    stop();
}


/* The worked example of the guide: count the lines which have an x, in
 * slices, on a buffer of 20000 lines, while keys and other work go on. */
static void
test_example(void)
{
    int ran;

    start();
    CHECK(run("idlep::fill 20000") == 1);
    run("goto_line 5");
    CHECK(run("countx::start") > 0);
    ran = pump(100000);
    CHECK(ran >= 1);
    CHECK(editor.idle.count == 0);
    CHECK(run("countx::result") == 20000 / 7);
    CHECK(strstr(editor.message, "2857 lines have an x.") != NULL);

    /* The cursor of the person was put back by every slice. */
    CHECK(run("idlep::line") == 5);
    stop();
}


int
main(void)
{
    test_slices();
    test_cancel();
    test_key_between();
    test_buffers();
    test_errors();
    test_example();
    if (failures != 0) {
        printf("test_idle: %d checks FAILED\n", failures);

        return 1;
    }
    printf("test_idle: all checks passed\n");

    return 0;
}
