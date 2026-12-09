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
 * Unit test of the build (src/build.c), of the primitives of macro_build.c
 * and of the modules macros/compile.cb, macros/errors.cb and
 * macros/errors_keys.cb, through the real editor and the real start-up file.
 * The tools are scripts and shell lines which the test makes: known output
 * and exit statuses, output which comes in pieces (the child waits for the
 * test through a fifo), a build which never ends, a partial line at the end,
 * UTF-8 and bytes which are not UTF-8, and the real macro compiler lmsbcb.  The
 * table of commands and the files in it are made by the test in its own
 * directory.  No display is needed, nothing waits a fixed time and nothing
 * depends on the clock; a watchdog alarm ends the program if a job hangs.
 */

#define _POSIX_C_SOURCE 200809L

#include "build.h"
#include "buildkeys.h"
#include "check.h"
#include "editor.h"
#include "keynames.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

#define WATCHDOG_SECONDS 300

static struct editor editor;
static char program_dir[PATH_MAX];
static char project[PATH_MAX * 2];
static int quiet;

/* The script for the questions and the prompt of the editor. */
static char answers[16];
static size_t answer_count;
static size_t answer_next;
static char asked[16][200];
static size_t asked_count;
static const char *prompt_answer;
static char prompted[200];


static int
fake_ask(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(choices);
    if (asked_count < 16) {
        snprintf(asked[asked_count], sizeof asked[0], "%s", question);
        asked_count++;
    }
    if (answer_next < answer_count) {
        char answer = answers[answer_next];

        answer_next++;

        return answer;
    }

    return 0;
}


static int
fake_prompt(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(initial);
    snprintf(prompted, sizeof prompted, "%s", prompt);
    if (prompt_answer == NULL) {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_answer);

    return 0;
}


static void
script(const char *keys)
{
    answer_count = strlen(keys);
    memcpy(answers, keys, answer_count);
    answer_next = 0;
    asked_count = 0;
}


/* Write "directory/name" into a buffer, cut if it does not fit. */
static void
join_path(char *to, size_t size, const char *directory, const char *name)
{
    size_t length = strlen(directory);
    size_t room = strlen(name) + 2;

    if (length + room > size) {
        length = size > room ? size - room : 0;
    }
    memcpy(to, directory, length);
    to[length] = '/';
    to[length + 1] = '\0';
    strncat(to, name, size - length - 2);
}


/* The editor with the real start-up file.  The directories are the test's
 * own (with its table of commands), the real macros, and the two defaults of
 * the program. */
static void
start_editor(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];

    CHECK(editor_init(&editor, 80, 10) == 0);
    tmp_path(dirs[0], PATH_MAX, "", "m");
    snprintf(dirs[1], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    join_path(dirs[2], PATH_MAX, program_dir, "macros");
    join_path(dirs[3], PATH_MAX, program_dir, "../share/lmsb/macros");
    editor_set_dirs(&editor, dirs, 4);
    editor_set_hooks(&editor, NULL, fake_ask, fake_prompt);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(editor.builtin_keys == 0);
    script("");
    prompt_answer = NULL;
    prompted[0] = '\0';
}


static void
stop_editor(void)
{
    editor_free(&editor);
}


/* Run the text as the body of "int t()" in the module t, which also has
 * variables a, b, c, d (ints), s, u (strings) and l (a list); returns the
 * int which the macro returns, or -999999 on an error of the macro. */
static int64_t
run(const char *body)
{
    char *source = malloc(strlen(body) + 300);
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999999;

    CHECK(source != NULL);
    if (source == NULL) {
        return value;
    }
    sprintf(source, "module t { int a; int b; int c; int d; string s; "
            "string u; list l; int t() { %s } }", body);
    memset(&result, 0, sizeof result);
    macro_message_clear(editor.engine);
    if (macro_load_string(editor.engine, "t.cb", source, strlen(source),
                          &error) != 0 ||
        macro_call(editor.engine, "t::t", NULL, 0, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        if (quiet == 0) {
            printf("  run failed: %s\n", text);
        }
    } else if (result.type == MACRO_INT) {
        value = result.i;
    }
    macro_value_clear(&result);
    free(source);

    return value;
}


static int64_t
run_quiet(const char *body)
{
    int64_t value;

    quiet = 1;
    value = run(body);
    quiet = 0;

    return value;
}


static int64_t
var_int(const char *name)
{
    char full[40];
    const struct macro_value *value;

    snprintf(full, sizeof full, "t::%s", name);
    value = macro_variable(editor.engine, full);

    return value != NULL ? value->i : -777777;
}


static const char *
var_string(const char *name)
{
    char full[40];
    const struct macro_value *value;

    snprintf(full, sizeof full, "t::%s", name);
    value = macro_variable(editor.engine, full);

    return value != NULL && value->s != NULL ? value->s : "<none>";
}


static size_t
list_count(void)
{
    const struct macro_value *value = macro_variable(editor.engine, "t::l");

    return value != NULL && value->list != NULL ? value->list->count : 0;
}


static const char *
list_line(size_t index)
{
    const struct macro_value *value = macro_variable(editor.engine, "t::l");

    if (value == NULL || value->list == NULL || index >= value->list->count) {
        return "<none>";
    }

    return value->list->items[index].s != NULL ?
        value->list->items[index].s : "<none>";
}


/* Escape a text for a string of the macro language. */
static void
macro_quote(const char *text, char *out, size_t size)
{
    size_t used = 0;

    for (; *text != '\0' && used + 3 < size; text++) {
        if (*text == '"' || *text == '\\') {
            out[used] = '\\';
            used++;
        }
        out[used] = *text;
        used++;
    }
    out[used] = '\0';
}


/* Run compile with the command and the flags in a macro, and return what
 * it returns. */
static int64_t
compile_cmd(const char *command, int flags)
{
    char quoted[PATH_MAX * 2];
    char body[PATH_MAX * 2 + 100];

    macro_quote(command, quoted, sizeof quoted);
    snprintf(body, sizeof body, "return compile(\"%s\", %d);", quoted, flags);

    return run(body);
}


static void
pump(void)
{
    jobs_poll(&editor.build.jobs, -1);
}


static void
wait_build(void)
{
    while (editor.build.state == BUILD_RUNNING) {
        pump();
    }
}


/* Open a file of the project in the editor. */
static void
open_file(const char *name)
{
    char body[PATH_MAX * 2 + 100];
    char path[PATH_MAX * 2];

    join_path(path, sizeof path, project, name);
    snprintf(body, sizeof body, "return edit_file(\"%s\");", path);
    CHECK(run(body) == 1);
}


static int
message_is(const char *text, int is_error)
{
    if (strcmp(editor.message, text) != 0 ||
        editor.message_is_error != is_error) {
        printf("FAILED: message \"%s\" (%d), wanted \"%s\" (%d)\n",
               editor.message, editor.message_is_error, text, is_error);

        return 0;
    }

    return 1;
}


/* The last message of the engine: the text and the kind. */
static int
engine_message_is(const char *text, int is_error)
{
    size_t count = macro_message_count(editor.engine);
    int kind = 0;
    const char *got;

    if (count == 0) {
        printf("FAILED: no message, wanted \"%s\"\n", text);

        return 0;
    }
    got = macro_message_text(editor.engine, count - 1, &kind);
    if (strcmp(got, text) != 0 || kind != is_error) {
        printf("FAILED: engine message \"%s\" (%d), wanted \"%s\" (%d)\n", got,
               kind, text, is_error);

        return 0;
    }

    return 1;
}


static int
engine_message_has(const char *part)
{
    size_t count = macro_message_count(editor.engine);
    int kind = 0;

    return count != 0 &&
        strstr(macro_message_text(editor.engine, count - 1, &kind), part) !=
        NULL;
}


/* The path of a file of the project. */
static void
project_path(char *path, size_t size, const char *name)
{
    join_path(path, size, project, name);
}


/* The line and column of the cursor, from one. */
static void
cursor_is(int64_t line, int64_t column)
{
    CHECK(run("inq_position(a, b); return 1;") == 1);
    CHECK(var_int("a") == line);
    CHECK(var_int("b") == column);
}


static int
file_name_is(const char *name)
{
    char path[PATH_MAX * 2];

    project_path(path, sizeof path, name);

    return editor.file.path != NULL && strcmp(editor.file.path, path) == 0;
}


/* Whether a process exists and is not a zombie. */
static int
alive(pid_t pid)
{
    char path[64];
    char text[512];
    FILE *stream;
    char *state;

    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    stream = fopen(path, "r");
    if (stream == NULL) {
        return 0;
    }
    text[0] = '\0';
    if (fgets(text, sizeof text, stream) == NULL) {
        text[0] = '\0';
    }
    fclose(stream);
    state = strrchr(text, ')');

    return state != NULL && state[1] == ' ' && state[2] != 'Z';
}


/* The files of the tests. */

static void
make_files(void)
{
    char path[PATH_MAX * 2];

    tmp_mkdir("m");
    tmp_mkdir("m/tools");
    tmp_mkdir("proj");
    tmp_mkdir("proj/sub");
    tmp_mkdir("proj/sub/deep");
    snprintf(project, sizeof project, "%s/proj", root);
    tmp_write("m/tools", "compile.txt",
              "# The table of the test.\n"
              "xx always sh %f\n"
              "yy file marker.txt sh ./run-yy.sh %f\n"
              "nn program no-such-program-anywhere echo never\n"
              "nn always echo fallback %b %d\n"
              "ws always echo %f %F\n"
              "pp program sh echo has-sh %b\n"
              "cb always %p/lmsbcb %F\n", 0);
    tmp_write("proj", "a.c", "one\ntwo\nthree three\nfour\n", 0);
    tmp_write("proj", "b.c", "bee\nbee two\nbee three\n", 0);
    tmp_write("proj", "main.xx",
              "echo 'a.c:3:5: error: from main'\n"
              "exit 1\n", 0);
    tmp_write("proj", "x.xx",
              "echo 'a.c:3:5: error: from x'\n"
              "echo 'a.c:4:1: warning: careful'\n", 0);
    tmp_write("proj", "gcc-like.sh",
              "echo 'a.c:3:5: error: boom'\n"
              "echo 'a.c:4:1: warning: careful'\n"
              "exit 2\n", 0);
    tmp_write("proj", "two-files.sh",
              "echo 'a.c:3:5: error: boom in a'\n"
              "echo 'b.c:2:4: warning: just a warning'\n"
              "echo 'a.c:1:1: note: a note'\n"
              "exit 1\n", 0);
    tmp_write("proj", "same-file.sh",
              "echo 'a.c:3:5: error: first in a'\n"
              "echo 'a.c:2:2: error: second in a'\n"
              "exit 1\n", 0);
    tmp_write("proj", "marker.txt", "marker\n", 0);
    tmp_write("proj", "run-yy.sh",
              "echo \"yy-ran $1\"\n"
              "echo 'a.c:1:1: error: yy'\n", 0);
    tmp_write("proj", "sub/deep/t.yy", "yy\n", 0);
    tmp_write("proj", "it's a file.ws", "ws\n", 0);
    tmp_write("proj", "README", "readme\n", 0);
    tmp_write("proj", "t.qq", "qq\n", 0);
    tmp_write("proj", "good.cb",
              "module good {\n    int f(void)\n    {\n        return 1;\n"
              "    }\n}\n", 0);
    tmp_write("proj", "bad.cb",
              "module bad {\n    int f(void)\n    {\n        x = 1;\n"
              "        return 1;\n    }\n}\n", 0);
    tmp_path(path, sizeof path, "proj", "nothing");
}


static void
test_foreground_compile(void)
{
    start_editor();
    open_file("main.xx");

    /* A build which fails: the status, the counts, the message. */
    CHECK(compile_cmd("sh gcc-like.sh", 0) == 3);
    CHECK(message_is("Build ended: exit status 2, 1 error, 1 warning.", 1));
    CHECK(run("a = compile_status(b, c, d); return a;") == 3);
    CHECK(var_int("a") == 3);
    CHECK(var_int("b") == 2);
    CHECK(var_int("c") == 1);
    CHECK(var_int("d") == 1);
    CHECK(run("return error_count(0);") == 2);
    CHECK(run("return error_count(1);") == 1);
    CHECK(run("return error_count(2);") == 1);
    CHECK(run("return error_count(3);") == 0);
    CHECK(run_quiet("return error_count(4);") == -999999);
    CHECK(run_quiet("return error_count(-1);") == -999999);
    CHECK(editor.build.state == BUILD_FAILED);

    /* No current error yet; first_error makes the first current. */
    CHECK(run("return error_current(s, a, b, c, u);") == 0);
    CHECK_TEXT(var_string("s"), "");
    CHECK(var_int("a") == 0);
    CHECK(var_int("b") == 0);
    CHECK(var_int("c") == 0);
    CHECK_TEXT(var_string("u"), "");
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    {
        char path[PATH_MAX * 2];

        project_path(path, sizeof path, "a.c");
        CHECK_TEXT(var_string("s"), path);
    }
    CHECK(var_int("a") == 3);
    CHECK(var_int("b") == 5);
    CHECK(var_int("c") == 1);
    CHECK_TEXT(var_string("u"), "boom");
    CHECK(run("return next_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 2);
    CHECK(var_int("a") == 4);
    CHECK(var_int("b") == 1);
    CHECK(var_int("c") == 2);
    CHECK_TEXT(var_string("u"), "careful");
    CHECK(run("return next_error();") == 0);
    CHECK(run("return error_current(s, a, b, c, u);") == 2);
    CHECK(run("return previous_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    CHECK(run("return previous_error();") == 0);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);

    /* A build which succeeds. */
    CHECK(compile_cmd("echo fine", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 0 errors, 0 warnings.", 0));
    CHECK(run("return compile_status(b, c, d);") == 2);
    CHECK(var_int("b") == 0);
    CHECK(run("return error_count(0);") == 0);

    /* The old errors are gone when a build starts. */
    CHECK(compile_cmd("sh gcc-like.sh", 0) == 3);
    CHECK(run("return error_count(0);") == 2);
    CHECK(compile_cmd("echo 'a.c:1:1: error: one'; echo 'a.c:2:1: error: "
                      "two'; exit 1", 0) == 3);
    CHECK(message_is("Build ended: exit status 1, 2 errors, 0 warnings.", 1));
    CHECK(run("return error_count(0);") == 2);
    CHECK(run("return error_current(s, a, b, c, u);") == 0);
    CHECK(run("return compile_output(l);") == 2);
    CHECK(list_count() == 2);
    CHECK_TEXT(list_line(0), "a.c:1:1: error: one");
    CHECK_TEXT(list_line(1), "a.c:2:1: error: two");

    /* A success with an error line and a failure with none. */
    CHECK(compile_cmd("echo 'a.c:1:1: error: but fine'", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 1 error, 0 warnings.", 0));
    CHECK(compile_cmd("exit 9", 0) == 3);
    CHECK(message_is("Build ended: exit status 9, 0 errors, 0 warnings.", 1));
    CHECK(run("return compile_status(b, c, d);") == 3);
    CHECK(var_int("b") == 9);
    stop_editor();
}


static void
test_status_before_any_build(void)
{
    start_editor();
    CHECK(run("return compile_status(a, b, c);") == 0);
    CHECK(var_int("a") == 0);
    CHECK(var_int("b") == 0);
    CHECK(var_int("c") == 0);
    CHECK(run("return compile_output(l);") == 0);
    CHECK(list_count() == 0);
    CHECK(run("return error_count(0);") == 0);
    CHECK(run("return next_error();") == 0);
    CHECK(run("return previous_error();") == 0);
    CHECK(run("return first_error();") == 0);
    CHECK(run("return stop_job(0);") == 0);
    CHECK(run("return stop_job(1);") == 0);
    CHECK(run("return error_clear();") == 1);
    CHECK(build_wait_ms(&editor.build) == -1);
    stop_editor();
}


static void
test_background_and_incremental(void)
{
    char fifo[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    int fd;

    start_editor();
    open_file("main.xx");
    tmp_path(fifo, sizeof fifo, "", "fifo-build");
    CHECK(mkfifo(fifo, 0600) == 0);
    snprintf(command, sizeof command,
             "echo 'a.c:3:5: error: early'; read x < '%s'; "
             "echo 'a.c:4:1: error: late'", fifo);
    CHECK(compile_cmd(command, 1) == 1);
    CHECK(editor.build.state == BUILD_RUNNING);
    CHECK(build_wait_ms(&editor.build) == 50);
    CHECK(run("return compile_status(a, b, c);") == 1);

    /* A second build is refused while one runs. */
    CHECK(compile_cmd("echo other", 1) == 0);
    CHECK(engine_message_is("A build is running; stop it first.", 1));
    CHECK(compile_cmd("echo other", 0) == 0);
    CHECK(run("return error_parse(l, \"\");") == 0);
    CHECK(engine_message_is("A build is running; stop it first.", 1));

    /* The rules of the parser are not read again while a job uses them. */
    {
        char message[BUILD_MESSAGE];
        size_t rules = editor.build.parser.rule_count;
        size_t table = editor.build.rule_count;

        CHECK(rules > 0);
        CHECK(build_load(&editor.build, message, sizeof message) == 0);
        CHECK(editor.build.parser.rule_count == rules);
        CHECK(editor.build.rule_count == table);
    }

    /* The errors are read while the job runs. */
    while (editor.build.errors.count < 1) {
        pump();
    }
    CHECK(editor.build.state == BUILD_RUNNING);
    CHECK(run("return error_count(0);") == 1);
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    CHECK_TEXT(var_string("u"), "early");
    CHECK(run("return next_error();") == 0);
    CHECK(run("return compile_status(a, b, c);") == 1);
    CHECK(var_int("a") == 0);
    CHECK(var_int("b") == 1);

    /* Release the job; the build ends and the message is given. */
    fd = open(fifo, O_WRONLY);
    CHECK(fd >= 0);
    CHECK(write(fd, "go\n", 3) == 3);
    close(fd);
    wait_build();
    CHECK(message_is("Build ended: exit status 0, 2 errors, 0 warnings.", 0));
    CHECK(run("return error_count(0);") == 2);
    CHECK(run("return next_error();") == 1);
    CHECK(build_wait_ms(&editor.build) == -1);
    CHECK(editor.build.job == 0);
    CHECK(jobs_active(&editor.build.jobs) == 0);
    unlink(fifo);
    stop_editor();
}


static void
test_stop(void)
{
    pid_t pid;

    start_editor();
    open_file("main.xx");
    CHECK(compile_cmd("echo 'a.c:1:1: error: x'; sleep 100000 & wait", 1) ==
          1);
    while (editor.build.errors.count < 1) {
        pump();
    }
    pid = jobs_pid(&editor.build.jobs, editor.build.job);
    CHECK(pid > 1);
    CHECK(alive(pid) != 0);
    CHECK(run("return stop_job(0);") == 1);
    wait_build();
    CHECK(editor.build.state == BUILD_STOPPED);
    CHECK(message_is("Build stopped: signal 15, 1 error, 0 warnings.", 1));
    CHECK(run("return compile_status(a, b, c);") == 4);
    CHECK(var_int("a") == 15);
    CHECK(var_int("b") == 1);
    CHECK(alive(pid) == 0);
    CHECK(run("return stop_job(0);") == 0);
    CHECK(run("return stop_job(1);") == 0);

    /* Stopped with force. */
    CHECK(compile_cmd("trap '' TERM; echo ready; "
                      "while :; do sleep 100000 & wait $!; done", 1) == 1);
    pid = jobs_pid(&editor.build.jobs, editor.build.job);
    while (editor.build.output.count < 1) {
        pump();
    }
    CHECK(run("return stop_job(1);") == 1);
    wait_build();
    CHECK(message_is("Build stopped: signal 9, 0 errors, 0 warnings.", 1));
    CHECK(run("return compile_status(a, b, c);") == 4);
    CHECK(var_int("a") == 9);
    CHECK(alive(pid) == 0);

    /* A signal which nobody asked for is the same state. */
    CHECK(compile_cmd("kill -9 $$", 0) == 4);
    CHECK(message_is("Build stopped: signal 9, 0 errors, 0 warnings.", 1));
    CHECK(run("return compile_status(a, b, c);") == 4);
    stop_editor();
}


/* The keys of a foreground build, from a script: an event comes when the
 * number of draws (the ticks of the idle function) has reached its time. */
struct scripted {
    struct event event;
    size_t after;
};

static struct scripted keyscript[8];
static size_t script_count;
static size_t script_next;
static size_t script_ticks;
static int script_saw_progress;
static struct buildkeys script_keys;


static int
script_read(void *context, struct event *event)
{
    LMSB_UNUSED(context);
    if (script_next < script_count &&
        script_ticks >= keyscript[script_next].after) {
        *event = keyscript[script_next].event;
        script_next++;

        return 1;
    }

    return 0;
}


static void
script_draw(void *context)
{
    LMSB_UNUSED(context);
    script_ticks++;
    if (strncmp(editor.message, "Building: ", 10) == 0) {
        script_saw_progress = 1;
    }
}


static void
script_key(size_t after, const char *name, int pressed)
{
    struct scripted *item = &keyscript[script_count];

    memset(item, 0, sizeof *item);
    item->after = after;
    item->event.type = EVENT_KEY;
    item->event.key.pressed = pressed;
    snprintf(item->event.key.name, sizeof item->event.key.name, "%s", name);
    snprintf(item->event.key.text, sizeof item->event.key.text, "%s",
             strlen(name) == 1 ? name : "");
    script_count++;
}


static void
script_start(void)
{
    script_count = 0;
    script_next = 0;
    script_ticks = 0;
    script_saw_progress = 0;
    buildkeys_init(&script_keys, script_read, script_draw, NULL);
    build_set_idle(&editor.build, buildkeys_idle, &script_keys);
}


static void
test_interrupt(void)
{
    struct event event;

    /* Esc stops a foreground build by its process id; the keys typed before
     * it are kept, in order; the window was drawn while it ran. */
    start_editor();
    open_file("main.xx");
    script_start();
    script_key(2, "a", 1);
    script_key(3, "b", 1);
    script_key(3, "b", 0);
    script_key(6, "Esc", 1);
    CHECK(compile_cmd("echo started; sleep 100000 & wait", 0) == 4);
    CHECK(editor.build.state == BUILD_STOPPED);
    CHECK(message_is("Build stopped.", 1));
    CHECK(script_ticks >= 6);
    CHECK(script_saw_progress != 0);
    CHECK(script_next == 4);
    CHECK(script_keys.count == 2);
    CHECK(buildkeys_take(&script_keys, &event) == 1);
    CHECK(strcmp(event.key.name, "a") == 0);
    CHECK(buildkeys_take(&script_keys, &event) == 1);
    CHECK(strcmp(event.key.name, "b") == 0);
    CHECK(buildkeys_take(&script_keys, &event) == 0);
    CHECK(run("return compile_status(a, b, c);") == 4);
    CHECK(var_int("a") == 15);

    /* A job which ignores the first request is killed by the second. */
    script_start();
    script_key(3, "Esc", 1);
    script_key(8, "Esc", 1);
    CHECK(compile_cmd("trap '' TERM; echo ready; "
                      "while :; do sleep 100000 & wait $!; done", 0) == 4);
    CHECK(message_is("Build stopped.", 1));
    CHECK(run("return compile_status(a, b, c);") == 4);
    CHECK(var_int("a") == 9);
    CHECK(script_ticks >= 8);

    /* Ctrl-Break (Ctrl-Pause) stops too. */
    script_start();
    script_key(2, "Ctrl-Pause", 1);
    CHECK(compile_cmd("sleep 100000", 0) == 4);
    CHECK(message_is("Build stopped.", 1));

    /* The release of Esc, Alt-Esc and a mouse event do not stop it; the
     * mouse event is kept; a build which ends by itself is not stopped. */
    script_start();
    script_key(1, "Esc", 0);
    script_key(1, "Alt-Esc", 1);
    memset(&keyscript[script_count], 0, sizeof keyscript[0]);
    keyscript[script_count].event.type = EVENT_MOUSE;
    script_count++;
    CHECK(compile_cmd("sleep 1; echo fine", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 0 errors, 0 warnings.", 0));
    CHECK(script_keys.count == 2);
    CHECK(buildkeys_take(&script_keys, &event) == 1);
    CHECK(strcmp(event.key.name, "Alt-Esc") == 0);
    CHECK(buildkeys_take(&script_keys, &event) == 1);
    CHECK(event.type == EVENT_MOUSE);

    /* A queue which is full drops the newest events and counts them. */
    {
        size_t i;

        buildkeys_init(&script_keys, script_read, script_draw, NULL);
        script_count = 0;
        script_next = 0;
        for (i = 0; i < BUILDKEYS_MAX + 5; i++) {
            script_count = 0;
            script_key(0, "x", 1);
            script_next = 0;
            CHECK(buildkeys_idle(&script_keys) == 0);
        }
        CHECK(script_keys.count == BUILDKEYS_MAX);
        CHECK(script_keys.dropped == 5);
    }

    /* Without the idle function nothing changes: the build is waited for. */
    build_set_idle(&editor.build, NULL, NULL);
    CHECK(compile_cmd("echo plain", 0) == 2);
    stop_editor();
}


static void
test_warnings_only(void)
{
    start_editor();
    open_file("main.xx");

    /* Foreground: the list keeps the warning only; every one is counted. */
    CHECK(compile_cmd("sh gcc-like.sh", 2) == 3);
    CHECK(run("return error_count(0);") == 1);
    CHECK(run("return error_count(2);") == 1);
    CHECK(run("return error_count(1);") == 0);
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    CHECK_TEXT(var_string("u"), "careful");
    CHECK(run("return compile_status(a, b, c);") == 3);
    CHECK(var_int("b") == 1);
    CHECK(var_int("c") == 1);
    CHECK(message_is("Build ended: exit status 2, 1 error, 1 warning.", 1));

    /* Background and warnings only together. */
    CHECK(compile_cmd("sh gcc-like.sh", 3) == 1);
    wait_build();
    CHECK(run("return error_count(0);") == 1);
    CHECK(run("return error_count(2);") == 1);

    /* The modes are 0 to 3. */
    quiet = 1;
    CHECK(compile_cmd("echo x", 4) == -999999);
    quiet = 0;
    quiet = 1;
    CHECK(compile_cmd("echo x", -1) == -999999);
    quiet = 0;
    quiet = 1;
    CHECK(compile_cmd("echo x", 1000) == -999999);
    quiet = 0;
    CHECK(compile_cmd("echo x", 0) == 2);
    stop_editor();
}


static void
test_output_and_bytes(void)
{
    start_editor();
    open_file("main.xx");

    /* A line which has no line end is a line when the job ends, and it is
     * read as an error. */
    CHECK(compile_cmd("printf 'a.c:1:1: error: partial'", 0) == 2);
    CHECK(run("return error_count(1);") == 1);
    CHECK(run("return compile_output(l);") == 1);
    CHECK_TEXT(list_line(0), "a.c:1:1: error: partial");

    /* UTF-8 and bytes which are not UTF-8 pass through. */
    CHECK(compile_cmd("printf 'caf\\303\\251.c:2:3: error: \\303\\251 \\377 "
                      "end\\n'", 0) == 2);
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    {
        char path[PATH_MAX * 2];

        join_path(path, sizeof path, project, "caf\303\251.c");
        CHECK_TEXT(var_string("s"), path);
    }
    CHECK_TEXT(var_string("u"), "\303\251 \377 end");
    CHECK(var_int("a") == 2);
    CHECK(var_int("b") == 3);
    CHECK(run("return compile_output(l);") == 1);
    CHECK_TEXT(list_line(0), "caf\303\251.c:2:3: error: \303\251 \377 end");

    /* No output at all, and a line of any length. */
    CHECK(compile_cmd("exit 0", 0) == 2);
    CHECK(run("return compile_output(l);") == 0);
    CHECK(list_count() == 0);
    CHECK(compile_cmd("head -c 20000 /dev/zero | tr '\\000' z; echo", 0) == 2);
    CHECK(run("return compile_output(l);") == 1);
    CHECK(list_count() == 1);
    CHECK(strlen(list_line(0)) == 8192);

    /* The limit of the output. */
    editor.build.limit = 100;
    CHECK(compile_cmd("head -c 5000 /dev/zero | tr '\\000' a", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 0 errors, 0 warnings.  The "
                     "output was cut.", 0));
    CHECK(run("return compile_output(l);") == 1);
    CHECK(strlen(list_line(0)) == 100);
    CHECK(compile_cmd("head -c 100 /dev/zero | tr '\\000' a", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 0 errors, 0 warnings.", 0));
    editor.build.limit = 0;
    CHECK(compile_cmd("seq 1 5000", 0) == 2);
    CHECK(run("return compile_output(l);") == 5000);
    CHECK_TEXT(list_line(4999), "5000");
    stop_editor();
}


static void
test_table_commands(void)
{
    start_editor();

    /* The command of the table, in the directory of the file. */
    open_file("x.xx");
    CHECK(compile_cmd("", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 1 error, 1 warning.", 0));
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    CHECK_TEXT(var_string("u"), "from x");
    {
        char path[PATH_MAX * 2];

        project_path(path, sizeof path, "a.c");
        CHECK_TEXT(var_string("s"), path);
    }

    /* A file above the file: the command runs where it is found, and the
     * name of the file is relative to that directory. */
    open_file("sub/deep/t.yy");
    CHECK(compile_cmd("", 0) == 2);
    CHECK(run("return compile_output(l);") == 2);
    CHECK_TEXT(list_line(0), "yy-ran sub/deep/t.yy");
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    {
        char path[PATH_MAX * 2];

        project_path(path, sizeof path, "a.c");
        CHECK_TEXT(var_string("s"), path);
    }

    /* The first line whose condition holds: no such program, so the second
     * line, with the name without extension and the directory. */
    open_file("t.qq");
    CHECK(compile_cmd("", 0) == 0);
    CHECK(engine_message_is("There is no build command for the extension "
                            "qq.", 1));
    open_file("README");
    CHECK(compile_cmd("", 0) == 0);
    CHECK(engine_message_is("There is no build command for files without "
                            "one.", 1));
    CHECK(editor.build.job == 0);

    /* A name with a quote and blanks reaches the command as one word. */
    open_file("it's a file.ws");
    CHECK(compile_cmd("", 0) == 2);
    CHECK(run("return compile_output(l);") == 1);
    {
        char expected[PATH_MAX * 3];

        snprintf(expected, sizeof expected, "it's a file.ws %s/it's a file.ws",
                 project);
        CHECK_TEXT(list_line(0), expected);
    }
    stop_editor();
}


static void
test_table_commands_more(void)
{
    char path[PATH_MAX * 2];
    char expected[PATH_MAX * 3];

    start_editor();

    /* A rule for the type which has no file: the working directory. */
    CHECK(compile_cmd("", 0) == 0);
    CHECK(engine_message_is("There is no build command for files without "
                            "one.", 1));

    /* The program condition and the words %b and %d. */
    tmp_write("proj", "stem.name.pp", "pp\n", 0);
    open_file("stem.name.pp");
    CHECK(compile_cmd("", 0) == 2);
    CHECK(run("return compile_output(l);") == 1);
    CHECK_TEXT(list_line(0), "has-sh stem.name");
    tmp_write("proj", "also.nn", "nn\n", 0);
    open_file("also.nn");
    CHECK(compile_cmd("", 0) == 2);
    snprintf(expected, sizeof expected, "fallback also %s", project);
    CHECK(run("return compile_output(l);") == 1);
    CHECK_TEXT(list_line(0), expected);

    /* An override of the command for an extension, and taking it back. */
    open_file("x.xx");
    CHECK(run("return compile_command(\"xx\", \"echo overridden %b\");") == 1);
    CHECK(compile_cmd("", 0) == 2);
    CHECK(run("return compile_output(l);") == 1);
    CHECK_TEXT(list_line(0), "overridden x");
    CHECK(run("return compile_command(\"xx\", \"echo changed\");") == 1);
    CHECK(compile_cmd("", 0) == 2);
    CHECK(run("return compile_output(l);") == 1);
    CHECK_TEXT(list_line(0), "changed");
    CHECK(editor.build.override_count == 1);
    CHECK(run("return compile_command(\"xx\", \"\");") == 1);
    CHECK(editor.build.override_count == 0);
    CHECK(compile_cmd("", 0) == 2);
    CHECK(run("return error_count(0);") == 2);
    CHECK(run("return compile_command(\"xx\", \"\");") == 1);

    /* Too long an extension, too long a command, too many overrides. */
    CHECK(run("return compile_command(\"abcdefghijklmnopq\", \"echo\");") ==
          0);
    CHECK(engine_message_has("cannot be kept"));
    {
        char body[PATH_MAX];
        int i;

        for (i = 0; i < BUILD_OVERRIDES; i++) {
            snprintf(body, sizeof body,
                     "return compile_command(\"e%d\", \"echo\");", i);
            CHECK(run(body) == 1);
        }
        CHECK(run("return compile_command(\"extra\", \"echo\");") == 0);
        CHECK(run("return compile_command(\"e3\", \"echo again\");") == 1);
        CHECK(editor.build.override_count == BUILD_OVERRIDES);
        CHECK(run("return compile_command(\"e3\", \"\");") == 1);
        CHECK(editor.build.override_count == BUILD_OVERRIDES - 1);
    }

    /* The macro compiler of lmsb, on a good file and a bad one. */
    open_file("good.cb");
    CHECK(compile_cmd("", 0) == 2);
    CHECK(message_is("Build ended: exit status 0, 0 errors, 0 warnings.", 0));
    open_file("bad.cb");
    CHECK(compile_cmd("", 0) == 3);
    CHECK(message_is("Build ended: exit status 1, 1 error, 0 warnings.", 1));
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    project_path(path, sizeof path, "bad.cb");
    CHECK_TEXT(var_string("s"), path);
    CHECK(var_int("a") == 4);
    CHECK(var_int("b") == 9);
    CHECK_TEXT(var_string("u"), "'x' is not declared in module 'bad'");
    stop_editor();
}


static void
test_start_failure(void)
{
    char body[PATH_MAX * 2 + 100];

    start_editor();
    snprintf(body, sizeof body, "return edit_file(\"%s/nodir/q.xx\");", root);
    CHECK(run(body) == 1);
    CHECK(compile_cmd("echo hi", 0) == 0);
    CHECK(engine_message_has("Cannot change to the directory"));
    CHECK(run("return compile_status(a, b, c);") == 0);
    CHECK(editor.build.state == BUILD_NONE);
    CHECK(editor.build.job == 0);
    CHECK(jobs_active(&editor.build.jobs) == 0);
    stop_editor();
}


static void
test_run_command(void)
{
    start_editor();
    CHECK(run("return run_command(\"echo a; echo b >&2; exit 3\", l);") == 3);
    CHECK(list_count() == 2);
    CHECK_TEXT(list_line(0), "a");
    CHECK_TEXT(list_line(1), "b");
    CHECK(run("return run_command(\"exit 0\", l);") == 0);
    CHECK(list_count() == 0);
    CHECK(run("return run_command(\"kill -9 $$\", l);") == 256 + 9);
    CHECK(run("return run_command(\"nonexistent-command-of-the-test\", l);") ==
          127);
    CHECK(list_count() == 1);
    CHECK(strstr(list_line(0), "nonexistent-command-of-the-test") != NULL);
    CHECK(run("return run_command(\"seq 1 10000\", l);") == 0);
    CHECK(list_count() == 10000);
    CHECK_TEXT(list_line(9999), "10000");
    CHECK(run("return run_command(\"printf 'x\\\\ny'\", l);") == 0);
    CHECK(list_count() == 2);
    CHECK_TEXT(list_line(1), "y");
    CHECK(run("return run_command(\"printf '\\\\303\\\\251 \\\\377"
              "\\\\n'\", l);") == 0);
    CHECK(list_count() == 1);
    CHECK_TEXT(list_line(0), "\303\251 \377");

    /* It does not touch the build or the errors. */
    CHECK(run("return compile_status(a, b, c);") == 0);
    CHECK(run("return error_count(0);") == 0);
    stop_editor();
}


/* dos, inq_environment and inq_cmd_line (item C62). */
static void
test_shell_and_environment(void)
{
    static char first[] = "-R";
    static char second[] = "a file";
    static char *arguments[] = { first, second, NULL };
    const char *home = getenv("HOME");

    start_editor();
    CHECK(run("s = inq_environment(\"HOME\"); return 1;") == 1);
    CHECK_TEXT(var_string("s"), home != NULL ? home : "");
    CHECK(run("return inq_environment(\"LMSB_NOT_SET_BY_THE_TEST\") == "
              "\"\";") == 1);

    macro_message_clear(editor.engine);
    CHECK(run("return dos(\"echo a\");") == 0);
    CHECK(macro_message_count(editor.engine) == 1);
    CHECK_TEXT(macro_message_text(editor.engine, 0, NULL), "a");
    CHECK(run("return dos(\"exit 7\");") == 7);

    CHECK(run("return inq_cmd_line() == \"\";") == 1);
    editor.macros.program_args = arguments;
    editor.macros.program_arg_count = 2;
    CHECK(run("s = inq_cmd_line(); return 1;") == 1);
    CHECK_TEXT(var_string("s"), "-R a file");
    stop_editor();
}


/* The keys which the hook of process gives, one for each event: the typed
 * text, or NULL for the key which runs exit. */
static const char *const process_keys[] = { "x", "<F2>", "y", NULL };
static size_t process_next;


static int
scripted_process(void *context)
{
    const char *key;

    LMSB_UNUSED(context);
    if (process_next >= sizeof process_keys / sizeof process_keys[0]) {
        return 0;
    }
    key = process_keys[process_next];
    process_next++;
    if (key == NULL) {
        editor_command(&editor, "exit y");
    } else if (strcmp(key, "<F2>") == 0) {
        /* A command which fails. */
        editor_command(&editor, "delete_char \"no\"");
    } else {
        editor_key(&editor, key, key, 0);
    }

    return 1;
}


/* process (item C62): keys run until exit, which then does not leave the
 * editor; a failing command does not stop the macro which called. */
static void
test_process(void)
{
    start_editor();
    CHECK(run("return process();") == 0);
    editor.macros.process = scripted_process;
    process_next = 0;
    CHECK(run("insert(\"[\"); a = process(); insert(\"]\"); return a;") == 1);
    CHECK(process_next == 4);
    CHECK(editor.quit == 0 && editor.macros.quit == 0);
    CHECK(editor.macros.process_depth == 0);
    CHECK(run("top_of_buffer(); return read(4) == \"[xy]\";") == 1);

    /* With no more events it ends with 0. */
    CHECK(run("return process();") == 0);

    /* Outside of process exit takes no argument. */
    CHECK(run_quiet("return exit(\"y\");") == -999999);
    CHECK(editor.macros.quit == 0);
    stop_editor();
}


static void
test_error_parse_and_clear(void)
{
    start_editor();
    CHECK(run("l = [\"a.c:3:4: error: first\", \"junk\", 7, "
              "\"b.c:5:6: warning: second\"]; "
              "return error_parse(l, \"/base/dir\");") == 2);
    CHECK(run("return error_count(0);") == 2);
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    CHECK_TEXT(var_string("s"), "/base/dir/a.c");
    CHECK(var_int("a") == 3);
    CHECK(var_int("b") == 4);
    CHECK(var_int("c") == 1);
    CHECK_TEXT(var_string("u"), "first");
    CHECK(run("return next_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 2);
    CHECK_TEXT(var_string("s"), "/base/dir/b.c");
    CHECK(var_int("c") == 2);

    /* Without a directory the names stay as they are. */
    CHECK(run("l = [\"rel/x.c:1:1: error: e\"]; "
              "return error_parse(l, \"\");") == 1);
    CHECK(run("return first_error();") == 1);
    CHECK(run("return error_current(s, a, b, c, u);") == 1);
    CHECK_TEXT(var_string("s"), "rel/x.c");

    /* The output of run_command is read the same way. */
    CHECK(run("run_command(\"echo 'z.c:9:9: error: from a command'\", l); "
              "return error_parse(l, \"/w\");") == 1);
    CHECK(run("first_error(); error_current(s, a, b, c, u); return a;") == 9);
    CHECK_TEXT(var_string("s"), "/w/z.c");
    CHECK(var_int("b") == 9);

    /* An empty list, and clearing. */
    CHECK(run("l = []; return error_parse(l, \"\");") == 0);
    CHECK(run("return error_count(0);") == 0);
    CHECK(run("l = [\"q.c:1:1: error: e\"]; error_parse(l, \"\"); "
              "first_error(); return error_clear();") == 1);
    CHECK(run("return error_count(0);") == 0);
    CHECK(run("return error_current(s, a, b, c, u);") == 0);
    CHECK(run("return next_error();") == 0);
    stop_editor();
}


static void
test_keys_and_go_to_error(void)
{
    char path[PATH_MAX * 2];

    start_editor();
    open_file("main.xx");

    /* The keys of the start-up file. */
    CHECK_TEXT(macro_key_command(editor.engine, "<Ctrl-n>"),
               "errors::go_next");
    CHECK_TEXT(macro_key_command(editor.engine, "<Ctrl-p>"),
               "errors::go_previous");
    CHECK_TEXT(macro_key_command(editor.engine, "<Alt-F10>"),
               "compile::build_key");

    /* No errors yet. */
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(message_is("There are no errors.", 1));
    CHECK(editor_key(&editor, "Ctrl-p", "", MOD_CTRL) == 0);
    CHECK(message_is("There are no errors.", 1));
    CHECK(file_name_is("main.xx"));

    CHECK(compile_cmd("sh two-files.sh", 0) == 3);
    CHECK(file_name_is("main.xx"));

    /* The first error: the file is opened, the cursor is on the place. */
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(3, 5);
    CHECK(message_is("boom in a", 1));

    /* A warning in another file: switches to it; shown as a message. */
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(file_name_is("b.c"));
    cursor_is(2, 4);
    CHECK(message_is("just a warning", 0));

    /* A note in the first file again. */
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(1, 1);
    CHECK(message_is("a note", 0));

    /* The end of the list: nothing moves. */
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(message_is("There are no more errors.", 1));
    CHECK(file_name_is("a.c"));
    cursor_is(1, 1);

    /* Back. */
    CHECK(editor_key(&editor, "Ctrl-p", "", MOD_CTRL) == 0);
    CHECK(file_name_is("b.c"));
    cursor_is(2, 4);
    CHECK(message_is("just a warning", 0));
    CHECK(editor_key(&editor, "Ctrl-p", "", MOD_CTRL) == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(3, 5);
    CHECK(message_is("boom in a", 1));
    CHECK(editor_key(&editor, "Ctrl-p", "", MOD_CTRL) == 0);
    CHECK(message_is("There is no previous error.", 1));
    cursor_is(3, 5);
    CHECK(file_name_is("a.c"));

    /* A line which the tool did not give leaves the cursor where it is; a
     * column which it did not give is column 1. */
    {
        char body[PATH_MAX * 2 + 200];

        snprintf(body, sizeof body, "return error_parse([\"a.c:0:0: error: "
                 "no place\"], \"%s\");", project);
        CHECK(run(body) == 1);
        CHECK(editor_command(&editor, "errors::go_first") == 0);
        CHECK(message_is("no place", 1));
        CHECK(file_name_is("a.c"));
        cursor_is(3, 5);
        snprintf(body, sizeof body, "return error_parse([\"a.c:2:0: error: "
                 "no column\"], \"%s\");", project);
        CHECK(run(body) == 1);
        CHECK(editor_command(&editor, "errors::go_first") == 0);
        cursor_is(2, 1);
    }
    CHECK(compile_cmd("sh two-files.sh", 0) == 3);

    /* The macros of the module. */
    CHECK(editor_command(&editor, "errors::go_first") == 0);
    CHECK(message_is("boom in a", 1));
    CHECK(editor_command(&editor, "errors::show") == 0);
    CHECK(message_is("boom in a", 1));
    CHECK(editor_command(&editor, "errors::go_current") == 0);
    CHECK(message_is("boom in a", 1));
    CHECK(run("return errors::refresh();") == 1);
    CHECK(editor_command(&editor, "errors::go_next") == 0);
    CHECK(file_name_is("b.c"));
    CHECK(run("return errors::kind;") == 2);
    CHECK(run("return errors::line;") == 2);
    CHECK(run("return errors::column;") == 4);
    project_path(path, sizeof path, "b.c");
    {
        const struct macro_value *file = macro_variable(editor.engine,
                                                        "errors::file");

        CHECK(file != NULL && file->s != NULL && strcmp(file->s, path) == 0);
    }
    stop_editor();
}


static void
test_go_to_error_edits(void)
{
    start_editor();
    open_file("main.xx");
    CHECK(compile_cmd("sh same-file.sh", 0) == 3);
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(3, 5);

    /* The next error is in the file which is open: no question and no
     * read, so a change which is not written stays. */
    CHECK(run("move_abs(1, 1); insert(\"X\"); return inq_modified();") == 1);
    script("");
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(asked_count == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(2, 2);
    CHECK(message_is("second in a", 1));
    CHECK(run("return inq_modified();") == 1);
    CHECK(editor_key(&editor, "Ctrl-p", "", MOD_CTRL) == 0);
    cursor_is(3, 5);
    CHECK(asked_count == 0);

    /* Another file with changes in this one: the editor asks.  Esc stays. */
    CHECK(compile_cmd("sh two-files.sh", 0) == 3);
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(file_name_is("a.c"));
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(asked_count == 1);
    CHECK(strstr(asked[0], "Write changes?") != NULL);
    CHECK(file_name_is("a.c"));
    CHECK(run("return inq_modified();") == 1);

    /* The failed move left the current error on the one which could not be
     * opened; go_current tries it again, and "n" drops the changes. */
    script("n");
    CHECK(editor_command(&editor, "errors::go_current") == 0);
    CHECK(asked_count == 1);
    CHECK(file_name_is("b.c"));
    cursor_is(2, 4);
    CHECK(message_is("just a warning", 0));
    CHECK(run("return inq_modified();") == 0);

    /* A name which cannot be opened (a directory): the message of
     * edit_file, and no move. */
    {
        char body[PATH_MAX * 2 + 100];

        snprintf(body, sizeof body, "return error_parse([\"%s:1:1: error: "
                 "a directory\"], \"\");", project);
        CHECK(run(body) == 1);
    }
    CHECK(editor_command(&editor, "errors::go_first") == 0);
    CHECK(file_name_is("b.c"));
    CHECK(message_is(editor.message, 1));
    CHECK(strstr(editor.message, "directory") != NULL ||
          strstr(editor.message, "Is a") != NULL);
    stop_editor();
}


static void
test_compile_keys(void)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    char text[400];
    size_t got;

    start_editor();

    /* Alt-F10 builds the file of the buffer in the background. */
    open_file("x.xx");
    CHECK(editor_key(&editor, "Alt-F10", "", MOD_ALT) == 0);
    CHECK(message_is("Build started.", 0));
    CHECK(editor.build.state == BUILD_RUNNING || editor.build.state ==
          BUILD_SUCCEEDED || editor.build.state == BUILD_FAILED);
    wait_build();
    CHECK(message_is("Build ended: exit status 0, 1 error, 1 warning.", 0));
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(3, 5);
    CHECK(message_is("from x", 1));

    /* A file with changes is written first, because the tool reads it. */
    open_file("x.xx");
    CHECK(run("move_abs(1, 1); insert(\"echo 'a.c:2:2: error: changed'; \");"
              "return inq_modified();") == 1);
    CHECK(editor_key(&editor, "Alt-F10", "", MOD_ALT) == 0);
    wait_build();
    CHECK(run("return inq_modified();") == 0);
    project_path(path, sizeof path, "x.xx");
    stream = fopen(path, "rb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        text[got] = '\0';
        fclose(stream);
        CHECK(strstr(text, "echo 'a.c:2:2: error: changed'; echo 'a.c:3:5:") ==
              text);
    }
    CHECK(run("return error_count(1);") == 2);
    CHECK(editor_key(&editor, "Ctrl-n", "", MOD_CTRL) == 0);
    cursor_is(2, 2);
    CHECK(message_is("changed", 1));

    /* A file which cannot be written (the directory is not writable): the
     * build does not start. */
    open_file("x.xx");
    CHECK(run("move_abs(1, 1); insert(\"#\"); return inq_modified();") == 1);
    if (geteuid() != 0) {
        chmod(project, 0555);
        CHECK(editor_key(&editor, "Alt-F10", "", MOD_ALT) == 0);
        chmod(project, 0755);
        CHECK(editor.message_is_error == 1);
        CHECK(editor.build.state != BUILD_RUNNING);
        CHECK(run("return inq_modified();") == 1);
    }
    stop_editor();
}


static void
test_compile_macros(void)
{
    char fifo[PATH_MAX * 2];
    char command[PATH_MAX * 3];

    start_editor();
    open_file("main.xx");

    /* The status and stop macros before any build. */
    CHECK(editor_command(&editor, "compile::status") == 0);
    CHECK(message_is("There has been no build.", 0));
    CHECK(editor_command(&editor, "compile::stop") == 0);
    CHECK(message_is("No build is running.", 1));

    /* The macro compile::build_now waits, and goes to the first error. */
    CHECK(editor_command(&editor, "compile::build_now") == 0);
    CHECK(file_name_is("a.c"));
    cursor_is(3, 5);
    CHECK(message_is("from main", 1));
    CHECK(editor_command(&editor, "compile::status") == 0);
    CHECK(message_is("Last build: status 1, 1 errors, 0 warnings.", 0));
    open_file("README");
    CHECK(editor_command(&editor, "compile::build_now") == 0);
    CHECK(engine_message_has("no build command"));
    open_file("main.xx");

    /* The prompt: an answer is a command; Esc cancels. */
    prompt_answer = "echo 'a.c:2:2: error: asked'; exit 1";
    CHECK(editor_command(&editor, "compile::build_ask") == 0);
    CHECK(strcmp(prompted, "Build command: ") == 0);
    CHECK(message_is("Build started.", 0));
    wait_build();
    CHECK(message_is("Build ended: exit status 1, 1 error, 0 warnings.", 1));
    CHECK(run("first_error(); error_current(s, a, b, c, u); return b;") == 2);
    CHECK_TEXT(var_string("u"), "asked");
    prompt_answer = NULL;
    CHECK(editor_command(&editor, "compile::build_ask") == 0);
    CHECK(message_is("Cancelled.", 1));
    prompt_answer = "";
    CHECK(editor_command(&editor, "compile::build_ask") == 0);
    wait_build();
    CHECK(message_is("Build ended: exit status 1, 1 error, 0 warnings.", 1));
    prompt_answer = NULL;

    /* Status and stop while a build runs. */
    tmp_path(fifo, sizeof fifo, "", "fifo-macro");
    CHECK(mkfifo(fifo, 0600) == 0);
    snprintf(command, sizeof command,
             "echo 'a.c:3:5: warning: early'; read x < '%s'", fifo);
    CHECK(compile_cmd(command, 1) == 1);
    while (editor.build.errors.count < 1) {
        pump();
    }
    CHECK(editor_command(&editor, "compile::status") == 0);
    CHECK(message_is("A build is running: 0 errors, 1 warnings so far.", 0));
    CHECK(editor_command(&editor, "compile::stop") == 0);
    CHECK(message_is("Stopping the build.", 0));
    wait_build();
    CHECK(editor.build.state == BUILD_STOPPED);
    CHECK(editor_command(&editor, "compile::status") == 0);
    CHECK(message_is("Last build: status 15, 0 errors, 1 warnings.", 0));
    unlink(fifo);
    stop_editor();
}


static void
test_editor_free_ends_the_build(void)
{
    pid_t pid;

    start_editor();
    open_file("main.xx");
    CHECK(compile_cmd("echo started; sleep 100000 & wait", 1) == 1);
    while (editor.build.output.count < 1) {
        pump();
    }
    pid = jobs_pid(&editor.build.jobs, editor.build.job);
    CHECK(pid > 1);
    CHECK(alive(pid) != 0);
    stop_editor();
    CHECK(alive(pid) == 0);
}


/* Direct tests of the table of commands and the plan. */

static void
set_one_dir(struct build *build, const char *directory)
{
    char dirs[1][PATH_MAX];

    snprintf(dirs[0], PATH_MAX, "%s", directory);
    build_set_dirs(build, dirs, 1);
}


/* A directory of the test with tools/compile.txt of the given text. */
static void
make_tools(const char *name, const char *table)
{
    char sub[PATH_MAX];

    tmp_mkdir(name);
    snprintf(sub, sizeof sub, "%s/tools", name);
    tmp_mkdir(sub);
    if (table != NULL) {
        tmp_write(sub, "compile.txt", table, 0);
    }
}


static void
check_table_error(const char *name, const char *table, const char *wanted)
{
    struct build build;
    char dir[PATH_MAX];
    char message[BUILD_MESSAGE];

    make_tools(name, table);
    tmp_path(dir, sizeof dir, "", name);
    build_init(&build, NULL, NULL);
    set_one_dir(&build, dir);
    CHECK(build_load(&build, message, sizeof message) != 0);
    if (strstr(message, wanted) == NULL || strstr(message, "compile.txt:") ==
        NULL) {
        printf("FAILED: table \"%s\": message \"%s\", wanted \"%s\"\n", table,
               message, wanted);
        failures++;
    }
    build_free(&build);
}


static void
test_table_errors(void)
{
    struct build build;
    char dir[PATH_MAX];
    char message[BUILD_MESSAGE];
    char big[BUILD_RULES * 20 + 100];
    char longline[2000];
    size_t used = 0;
    size_t i;

    check_table_error("t1", "xx\n", "compile.txt:1: a line has an extension, "
                      "a condition and a command.");
    check_table_error("t2", "# x\n\nxx maybe sh\n",
                      "compile.txt:3: the condition is always, file NAME or "
                      "program NAME.");
    check_table_error("t3", "xx file\n",
                      "compile.txt:1: the condition needs a name");
    check_table_error("t4", "xx program\n",
                      "compile.txt:1: the condition needs a name");
    check_table_error("t5", "xx always\n",
                      "compile.txt:1: the command is missing or too long.");
    check_table_error("t6", "xxxxxxxxxxxxxxxxxxxxxxxx always sh\n",
                      "compile.txt:1: the extension is too long.");
    check_table_error("t7", "aa always sh\nbb file\n",
                      "compile.txt:2: the condition needs a name");
    memset(longline, 'c', sizeof longline);
    memcpy(longline, "xx always ", 10);
    longline[1110] = '\0';
    strcat(longline, "\n");
    check_table_error("t8", longline,
                      "compile.txt:1: the command is missing or too long.");
    memset(longline, 'c', sizeof longline);
    memcpy(longline, "xx always ", 10);
    longline[1800] = '\0';
    check_table_error("t9", longline, "compile.txt:1: the line is too long.");
    big[0] = '\0';
    for (i = 0; i < BUILD_RULES + 1; i++) {
        used += conv_size(snprintf(big + used, sizeof big - used,
                                   "x%zu always sh\n", i));
    }
    check_table_error("t10", big, "compile.txt:65: there are too many lines.");

    /* The line at the limit is good. */
    make_tools("t11", NULL);
    big[0] = '\0';
    used = 0;
    for (i = 0; i < BUILD_RULES; i++) {
        used += conv_size(snprintf(big + used, sizeof big - used,
                                   "x%zu always sh\n", i));
    }
    tmp_write("t11/tools", "compile.txt", big, 0);
    tmp_path(dir, sizeof dir, "", "t11");
    build_init(&build, NULL, NULL);
    set_one_dir(&build, dir);
    CHECK(build_load(&build, message, sizeof message) == 0);
    CHECK(build.rule_count == BUILD_RULES);
    CHECK_TEXT(message, "");
    build_free(&build);

    /* No table in any directory. */
    tmp_mkdir("t12");
    tmp_path(dir, sizeof dir, "", "t12");
    build_init(&build, NULL, NULL);
    set_one_dir(&build, dir);
    CHECK(build_load(&build, message, sizeof message) != 0);
    CHECK_TEXT(message, "The table of build commands (tools/compile.txt) was "
               "not found in the macro directories.");
    {
        struct build_plan plan;

        CHECK(build_plan_for(&build, "/x/y.c", &plan, message,
                             sizeof message) != 0);
        CHECK_TEXT(message, "There is no build command for the extension c.");
    }
    build_free(&build);

    /* No directory at all. */
    build_init(&build, NULL, NULL);
    CHECK(build_load(&build, message, sizeof message) != 0);
    build_free(&build);
}


/* The rules of a remote file are told to the macros, which test their
 * conditions on the other computer; the answer chooses the rule. */
static void
test_remote_rules(void)
{
    struct build build;
    struct build_plan plan;
    char dirs[3][PATH_MAX];
    char message[BUILD_MESSAGE];
    char text[PATH_MAX * 2];

    make_tools("r1", "xx file Makefile make -C %d\n"
               "xx program nothing-like-this echo one\n"
               "xx always echo %f\n");
    tmp_path(dirs[0], PATH_MAX, "", "r1");
    build_init(&build, NULL, NULL);
    build_set_dirs(&build, dirs, 1);
    CHECK(build_load(&build, message, sizeof message) == 0);
    CHECK(build_remote_rules(&build, "/x/y.xx", text, sizeof text, message,
                             sizeof message) != 0);
    CHECK(build_remote_rules(&build, "/ssh:h:/a/b/y.xx", text, sizeof text,
                             message, sizeof message) == 0);
    CHECK_TEXT(text, "/a/b\n0\tfile\tMakefile\n1\tprogram\t"
               "nothing-like-this\n2\talways\t\n");
    CHECK(build_remote_rules(&build, "/ssh:h:/a/b/y.zz", text, sizeof text,
                             message, sizeof message) == 0);
    CHECK_TEXT(text, "/a/b\n");

    /* No plan before the answer, then the rule which was told. */
    CHECK(build_plan_for(&build, "/ssh:h:/a/b/y.xx", &plan, message,
                         sizeof message) != 0);
    CHECK(strstr(message, "have not been tested on h") != NULL);
    build_remote_answer(&build, "/ssh:h:/a/b/y.xx", 2, "/a");
    CHECK(build_plan_for(&build, "/ssh:h:/a/b/y.xx", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.directory, "/a");
    CHECK_TEXT(plan.host, "h");
    CHECK(strstr(plan.command, "echo ") == plan.command);
    build_remote_answer(&build, "/ssh:h:/a/b/y.xx", -1, "");
    CHECK(build_plan_for(&build, "/ssh:h:/a/b/y.xx", &plan, message,
                         sizeof message) != 0);
    CHECK(strstr(message, "There is no build command") != NULL);
    CHECK(build_plan_for(&build, "/ssh:h:/other/y.xx", &plan, message,
                         sizeof message) != 0);
    CHECK(strstr(message, "have not been tested") != NULL);
    build_free(&build);
}


static void
test_format_errors_and_precedence(void)
{
    struct build build;
    char dirs[3][PATH_MAX];
    char message[BUILD_MESSAGE];
    struct build_plan plan;

    /* A format file with a mistake is reported, the rest is used. */
    make_tools("f1", "xx always echo one\n");
    tmp_write("f1/tools", "bad.fmt", "regex ^x\n", 0);
    tmp_write("f1/tools", "good.fmt",
              "rule only\n action leave\n regex ^left (.*)$\n dir 1\n", 0);
    tmp_write("f1/tools", "ignored.txt", "this is not a format file\n", 0);
    tmp_write("f1/tools", ".fmt", "rule\n", 0);
    tmp_path(dirs[0], PATH_MAX, "", "f1");
    build_init(&build, NULL, NULL);
    build_set_dirs(&build, dirs, 1);
    CHECK(build_load(&build, message, sizeof message) != 0);
    CHECK(strstr(message, "bad.fmt:1: a line of a rule comes before any "
                 "rule.") != NULL);
    CHECK(build.rule_count == 1);
    CHECK(build.parser.rule_count == 1);
    CHECK_TEXT(build.parser.rule[0].name, "only");
    build_free(&build);

    /* The first directory which has the table wins; the first which has a
     * format file of a name wins; all other names are used. */
    make_tools("p1", "xx always echo first\n");
    make_tools("p2", "xx always echo second\nyy always echo yy\n");
    tmp_write("p1/tools", "a.fmt",
              "rule from-p1\n action leave\n regex ^1\n dir 0\n", 0);
    tmp_write("p2/tools", "a.fmt",
              "rule from-p2\n action leave\n regex ^2\n dir 0\n", 0);
    tmp_write("p2/tools", "b.fmt",
              "rule from-b\n action leave\n regex ^3\n dir 0\n", 0);
    tmp_write("p1/tools", "c.fmt",
              "rule from-c\n action leave\n regex ^4\n dir 0\n", 0);
    tmp_path(dirs[0], PATH_MAX, "", "p1");
    tmp_path(dirs[1], PATH_MAX, "", "p2");
    build_init(&build, NULL, NULL);
    build_set_dirs(&build, dirs, 2);
    CHECK(build_load(&build, message, sizeof message) == 0);
    CHECK(build.rule_count == 1);
    CHECK(build.parser.rule_count == 3);
    CHECK_TEXT(build.parser.rule[0].name, "from-p1");
    CHECK_TEXT(build.parser.rule[1].name, "from-b");
    CHECK_TEXT(build.parser.rule[2].name, "from-c");
    CHECK(build_plan_for(&build, "/q/t.xx", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "echo first");
    CHECK(build_plan_for(&build, "/q/t.yy", &plan, message,
                         sizeof message) != 0);

    /* Loading again replaces what was read. */
    tmp_write("p1/tools", "compile.txt", "zz always echo zz\n", 0);
    CHECK(build_load(&build, message, sizeof message) == 0);
    CHECK(build.rule_count == 1);
    CHECK(build.parser.rule_count == 3);
    CHECK(build_plan_for(&build, "/q/t.zz", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "echo zz");
    build_free(&build);
}


static void
test_plan_words(void)
{
    struct build build;
    struct build_plan plan;
    char dirs[4][PATH_MAX];
    char message[BUILD_MESSAGE];
    char big[2000];
    size_t i;

    make_tools("w1",
               "x1 always echo %f|%F|%b|%d|%p|%%\n"
               "x2 always echo %z\n"
               "x3 always echo %\n"
               "x4 always echo\\ %f %q\n"
               "x5 always %d%d%d%d%d%d%d%d%d%d%d%d%d%d%d%d%d%d%d%d\n"
               "x6 always echo end%\n"
               "x7 always echo %p\n");
    tmp_path(dirs[0], PATH_MAX, "", "w1");
    snprintf(dirs[1], PATH_MAX, "/usr/share/one");
    snprintf(dirs[2], PATH_MAX, "/prog/dir/macros");
    snprintf(dirs[3], PATH_MAX, "/prog/dir/../share");
    build_init(&build, NULL, NULL);
    build_set_dirs(&build, dirs, 4);
    CHECK(build_load(&build, message, sizeof message) == 0);

    CHECK(build_plan_for(&build, "/a/b/c/stem.name.x1", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "echo 'stem.name.x1'|"
               "'/a/b/c/stem.name.x1'|'stem.name'|'/a/b/c'|'/prog/dir'|%");
    CHECK_TEXT(plan.directory, "/a/b/c");

    /* The name is made plain. */
    CHECK(build_plan_for(&build, "/a/b/../c/./d//e.x1", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "echo 'e.x1'|'/a/c/d/e.x1'|'e'|'/a/c/d'|"
               "'/prog/dir'|%");

    /* A file in the root. */
    CHECK(build_plan_for(&build, "/r.x1", &plan, message, sizeof message) ==
          0);
    CHECK_TEXT(plan.command, "echo '/r.x1'|'/r.x1'|'r'|'/'|'/prog/dir'|%");
    CHECK_TEXT(plan.directory, "/");

    /* A quote in a name is made safe. */
    CHECK(build_plan_for(&build, "/a/it's.x1", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "echo 'it'\\''s.x1'|'/a/it'\\''s.x1'|"
               "'it'\\''s'|'/a'|'/prog/dir'|%");

    /* Words which are not known, and a file which is needed. */
    CHECK(build_plan_for(&build, "/a/b.x2", &plan, message,
                         sizeof message) != 0);
    CHECK_TEXT(message, "The command has an unknown word %z.");
    CHECK(build_plan_for(&build, "/a/b.x3", &plan, message,
                         sizeof message) != 0);
    CHECK_TEXT(message, "The command has an unknown word % .");
    CHECK(build_plan_for(&build, "/a/b.x6", &plan, message,
                         sizeof message) != 0);
    CHECK_TEXT(message, "The command has an unknown word % .");
    CHECK(build_plan_for(&build, "/a/b.x4", &plan, message,
                         sizeof message) != 0);
    CHECK_TEXT(message, "The command has an unknown word %q.");
    CHECK(build_plan_for(&build, "/a/b/c/dddd/eeee/ffff/gggg/hhhh/iiii.x5",
                         &plan, message, sizeof message) == 0);
    CHECK(strlen(plan.command) > 100);

    /* A command which is too long once the words are in it. */
    for (i = 0; i < 400; i++) {
        memcpy(big + i * 5, "%d%d ", 5);
    }
    big[2000 - 1] = '\0';
    big[1000] = '\0';
    {
        char table[2100];
        char long_dir[PATH_MAX];

        snprintf(table, sizeof table, "x8 always %s\n", big);
        tmp_write("w1/tools", "compile.txt", table, 0);
        CHECK(build_load(&build, message, sizeof message) == 0);
        memset(long_dir, 'd', sizeof long_dir);
        long_dir[0] = '/';
        long_dir[PATH_MAX - 100] = '\0';
        strcat(long_dir, "/f.x8");
        CHECK(build_plan_for(&build, long_dir, &plan, message,
                             sizeof message) != 0);
        CHECK_TEXT(message, "The command is too long.");
    }

    /* A line with no extension is a mistake, with its number. */
    tmp_write("w1/tools", "compile.txt",
              "x1 always echo %f\n"
              " always echo nothing\n", 0);
    CHECK(build_load(&build, message, sizeof message) != 0);
    CHECK(strstr(message, "compile.txt:2:") != NULL);

    /* With fewer than two directories the program directory is dot. */
    tmp_write("w1/tools", "compile.txt", "x7 always echo %p\n", 0);
    build_set_dirs(&build, dirs, 1);
    CHECK(build_load(&build, message, sizeof message) == 0);
    CHECK(build_plan_for(&build, "/a/b.x7", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "echo '.'");
    build_free(&build);
}


static void
test_plan_conditions(void)
{
    struct build build;
    struct build_plan plan;
    char dirs[1][PATH_MAX];
    char message[BUILD_MESSAGE];
    char path[PATH_MAX * 2];
    char bin[PATH_MAX];
    char old_path[PATH_MAX * 2];
    char long_path[PATH_MAX * 4];
    const char *saved;
    char old_dir[PATH_MAX];

    make_tools("c1",
               "e1 file marker sh first\n"
               "e1 program sh sh second\n"
               "e1 always sh third\n"
               "e2 program no-such-program-of-the-test sh x\n"
               "e3 program /bin/sh sh absolute\n"
               "e3 always sh never\n"
               "e4 program /nonexistent/x sh x\n"
               "e5 program mytool sh mytool\n"
               "e5 always sh no-tool\n"
               "e6 program mydir sh dir\n"
               "e6 always sh no-dir\n"
               "e7 program plain-file sh file\n"
               "e7 always sh not-executable\n"
               "E8 always sh upper\n"
               "e9 file sub/marker sh nested\n"
               "e10 program / sh slash\n"
               "e10 always sh no-slash\n");
    tmp_path(dirs[0], PATH_MAX, "", "c1");
    build_init(&build, NULL, NULL);
    build_set_dirs(&build, dirs, 1);
    CHECK(build_load(&build, message, sizeof message) == 0);

    /* The file is looked for in the directory and above it. */
    tmp_mkdir("tree");
    tmp_mkdir("tree/a");
    tmp_mkdir("tree/a/b");
    tmp_mkdir("tree/a/b/c");
    tmp_write("tree/a", "marker", "m", 0);
    tmp_path(path, sizeof path, "tree/a/b/c", "f.e1");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh first");
    tmp_path(path, sizeof path, "tree/a", "f.e1");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh first");
    tmp_path(path, sizeof path, "tree/a/b", "f.e1");
    tmp_path(bin, sizeof bin, "tree/a", "");
    bin[strlen(bin) - 1] = '\0';
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.directory, bin);
    tmp_path(path, sizeof path, "", "f.e1");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh second");
    CHECK_TEXT(plan.directory, root);

    /* A file in a directory below the one of the file. */
    tmp_mkdir("tree/a/sub");
    tmp_write("tree/a/sub", "marker", "m", 0);
    tmp_path(path, sizeof path, "tree/a", "f.e9");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh nested");
    tmp_path(path, sizeof path, "tree", "f.e9");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) != 0);

    /* Programs. */
    tmp_path(path, sizeof path, "tree", "f.e2");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) != 0);
    CHECK_TEXT(message, "There is no build command for the extension e2.");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) != 0);
    tmp_path(path, sizeof path, "tree", "f.e3");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh absolute");
    tmp_path(path, sizeof path, "tree", "f.e4");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) != 0);

    tmp_mkdir("bin");
    tmp_write("bin", "mytool", "#!/bin/sh\n", 1);
    tmp_mkdir("bin/mydir");
    tmp_write("bin", "plain-file", "x\n", 0);
    tmp_path(bin, sizeof bin, "", "bin");
    saved = getenv("PATH");
    snprintf(old_path, sizeof old_path, "%s", saved != NULL ? saved : "");
    snprintf(long_path, sizeof long_path, "::%s::/nonexistent-dir:%s", bin,
             old_path);
    setenv("PATH", long_path, 1);
    tmp_path(path, sizeof path, "tree", "f.e5");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh mytool");
    tmp_path(path, sizeof path, "tree", "f.e6");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh no-dir");
    tmp_path(path, sizeof path, "tree", "f.e7");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh not-executable");
    setenv("PATH", old_path, 1);
    tmp_path(path, sizeof path, "tree", "f.e5");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh no-tool");

    /* A directory is not a program, also by its path. */
    tmp_path(path, sizeof path, "tree", "f.e10");
    CHECK(build_plan_for(&build, path, &plan, message, sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh no-slash");

    /* The extension is the text after the last dot, and case matters. */
    CHECK(build_plan_for(&build, "/a/b.c.e3", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh absolute");
    CHECK(build_plan_for(&build, "/a/e3", &plan, message, sizeof message) !=
          0);
    CHECK_TEXT(message, "There is no build command for files without one.");
    CHECK(build_plan_for(&build, "/a/b.e8", &plan, message,
                         sizeof message) != 0);
    CHECK(build_plan_for(&build, "/a/b.E8", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh upper");
    CHECK(build_plan_for(&build, "/a.dir/e3", &plan, message,
                         sizeof message) != 0);

    /* A relative name, and no name. */
    CHECK(getcwd(old_dir, sizeof old_dir) != NULL);
    tmp_path(path, sizeof path, "tree/a", "");
    CHECK(chdir(path) == 0);
    CHECK(build_plan_for(&build, "b/c/f.e1", &plan, message,
                         sizeof message) == 0);
    CHECK_TEXT(plan.command, "sh first");
    tmp_path(bin, sizeof bin, "tree/a", "");
    bin[strlen(bin) - 1] = '\0';
    CHECK_TEXT(plan.directory, bin);
    CHECK(build_plan_for(&build, NULL, &plan, message, sizeof message) != 0);
    CHECK_TEXT(message, "There is no build command for files without one.");
    CHECK(build_plan_for(&build, "", &plan, message, sizeof message) != 0);
    CHECK(chdir(old_dir) == 0);
    build_free(&build);
}


static void
test_directory_of_file(void)
{
    char directory[PATH_MAX];
    char expected[PATH_MAX * 2];
    char old_dir[PATH_MAX];

    CHECK(build_file_directory("/a/b/c.x", directory, sizeof directory) == 0);
    CHECK_TEXT(directory, "/a/b");
    CHECK(build_file_directory("/a//b/./../b/c.x", directory,
                               sizeof directory) == 0);
    CHECK_TEXT(directory, "/a/b");
    CHECK(build_file_directory("/c.x", directory, sizeof directory) == 0);
    CHECK_TEXT(directory, "/");
    CHECK(getcwd(old_dir, sizeof old_dir) != NULL);
    CHECK(build_file_directory(NULL, directory, sizeof directory) == 0);
    CHECK_TEXT(directory, old_dir);
    CHECK(build_file_directory("", directory, sizeof directory) == 0);
    CHECK_TEXT(directory, old_dir);
    CHECK(build_file_directory("rel.x", directory, sizeof directory) == 0);
    CHECK_TEXT(directory, old_dir);
    snprintf(expected, sizeof expected, "%s/sub", old_dir);
    CHECK(build_file_directory("sub/rel.x", directory, sizeof directory) == 0);
    CHECK_TEXT(directory, expected);
}


/* Make the directory bin hold executables of these names, and make it the
 * only directory of PATH. */
static void
set_programs(const char *names)
{
    char bin[PATH_MAX];
    char name[64];
    size_t at = 0;

    tmp_remove_tree_contents("bin");
    tmp_mkdir("bin");
    while (names[at] != '\0') {
        size_t length = strcspn(names + at, " ");

        memcpy(name, names + at, length);
        name[length] = '\0';
        tmp_write("bin", name, "#!/bin/sh\n", 1);
        at += length;
        while (names[at] == ' ') {
            at++;
        }
    }
    tmp_path(bin, sizeof bin, "", "bin");
    setenv("PATH", bin, 1);
}


/* Check the command and the directory of the build for a file of the tree. */
static void
check_plan(struct build *build, const char *name, const char *command,
           const char *directory)
{
    struct build_plan plan;
    char path[PATH_MAX * 2];
    char message[BUILD_MESSAGE];
    char dir[PATH_MAX * 2];
    int rc;

    tmp_path(path, sizeof path, "rt", name);
    rc = build_plan_for(build, path, &plan, message, sizeof message);
    if (command == NULL) {
        CHECK(rc != 0);
        if (rc == 0) {
            printf("  %s: got \"%s\"\n", name, plan.command);
        }

        return;
    }
    CHECK(rc == 0);
    if (rc != 0) {
        printf("  %s: %s\n", name, message);

        return;
    }
    if (strcmp(plan.command, command) != 0) {
        printf("FAILED: %s: command \"%s\", wanted \"%s\"\n", name,
               plan.command, command);
        failures++;
    }
    tmp_path(dir, sizeof dir, "rt", directory);
    if (dir[strlen(dir) - 1] == '/') {
        dir[strlen(dir) - 1] = '\0';
    }
    if (strcmp(plan.directory, dir) != 0) {
        printf("FAILED: %s: directory \"%s\", wanted \"%s\"\n", name,
               plan.directory, dir);
        failures++;
    }
}


/* The table of the project (macros/tools/compile.txt) with programs which
 * are there or not. */
static void
test_real_table(void)
{
    struct build build;
    char dirs[3][PATH_MAX];
    char message[BUILD_MESSAGE];
    char whole[PATH_MAX * 2];
    char expected[PATH_MAX * 5];
    const char *saved = getenv("PATH");
    char old_path[PATH_MAX * 4];

    snprintf(old_path, sizeof old_path, "%s", saved != NULL ? saved : "");
    tmp_mkdir("rt");
    tmp_mkdir("rt/mk");
    tmp_mkdir("rt/mk/sub");
    tmp_write("rt/mk", "Makefile", "all:\n", 0);
    tmp_mkdir("rt/mk2");
    tmp_write("rt/mk2", "makefile", "all:\n", 0);
    tmp_mkdir("rt/mk3");
    tmp_write("rt/mk3", "GNUmakefile", "all:\n", 0);
    tmp_mkdir("rt/cargo");
    tmp_mkdir("rt/cargo/src");
    tmp_write("rt/cargo", "Cargo.toml", "[package]\n", 0);
    tmp_mkdir("rt/gomod");
    tmp_mkdir("rt/gomod/pkg");
    tmp_write("rt/gomod", "go.mod", "module x\n", 0);
    tmp_mkdir("rt/plain");

    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    join_path(dirs[1], PATH_MAX, program_dir, "macros");
    join_path(dirs[2], PATH_MAX, program_dir, "../share/lmsb/macros");
    build_init(&build, NULL, NULL);
    build_set_dirs(&build, dirs, 3);
    CHECK(build_load(&build, message, sizeof message) == 0);

    set_programs("gcc cc g++ python3 python go");
    check_plan(&build, "plain/a.c",
               "gcc -Wall -Wextra -fsyntax-only 'a.c'", "plain");
    check_plan(&build, "plain/a.h",
               "gcc -Wall -Wextra -fsyntax-only -x c 'a.h'", "plain");
    check_plan(&build, "plain/a.cc",
               "g++ -Wall -Wextra -fsyntax-only 'a.cc'", "plain");
    check_plan(&build, "plain/a.cpp",
               "g++ -Wall -Wextra -fsyntax-only 'a.cpp'", "plain");
    check_plan(&build, "plain/a.cxx",
               "g++ -Wall -Wextra -fsyntax-only 'a.cxx'", "plain");
    check_plan(&build, "plain/a.py", "python3 -m py_compile 'a.py'", "plain");
    check_plan(&build, "plain/a.go", "go build -o /dev/null 'a.go'", "plain");
    check_plan(&build, "plain/a.rs", NULL, NULL);
    check_plan(&build, "plain/a.unknown", NULL, NULL);
    check_plan(&build, "gomod/pkg/m.go", "go build ./...", "gomod");
    check_plan(&build, "cargo/src/m.rs", "cargo build", "cargo");
    check_plan(&build, "mk/sub/a.c", "make", "mk");
    check_plan(&build, "mk/sub/a.h", "make", "mk");
    check_plan(&build, "mk/sub/a.cc", "make", "mk");
    check_plan(&build, "mk/sub/a.cpp", "make", "mk");
    check_plan(&build, "mk/sub/a.cxx", "make", "mk");
    check_plan(&build, "mk2/a.c", "make", "mk2");
    check_plan(&build, "mk3/a.c", "make", "mk3");
    check_plan(&build, "mk2/a.h", "make", "mk2");
    check_plan(&build, "mk3/a.h", "make", "mk3");

    /* The macro compiler of lmsb, by the directory of the program. */
    tmp_path(whole, sizeof whole, "rt/plain", "a.cb");
    snprintf(expected, sizeof expected, "'%s'/lmsbcb '%s'", program_dir, whole);
    check_plan(&build, "plain/a.cb", expected, "plain");

    /* Only cc. */
    set_programs("cc");
    check_plan(&build, "plain/a.c", "cc -Wall -Wextra -fsyntax-only 'a.c'",
               "plain");
    check_plan(&build, "plain/a.h",
               "cc -Wall -Wextra -fsyntax-only -x c 'a.h'", "plain");
    check_plan(&build, "plain/a.cc", NULL, NULL);
    check_plan(&build, "plain/a.py", NULL, NULL);
    check_plan(&build, "plain/a.go", NULL, NULL);
    check_plan(&build, "gomod/pkg/m.go", "go build ./...", "gomod");

    /* Only python, and nothing. */
    set_programs("python");
    check_plan(&build, "plain/a.py", "python -m py_compile 'a.py'", "plain");
    set_programs("");
    check_plan(&build, "plain/a.c", NULL, NULL);
    check_plan(&build, "plain/a.py", NULL, NULL);
    check_plan(&build, "plain/a.cb", expected, "plain");
    check_plan(&build, "mk/sub/a.c", "make", "mk");

    setenv("PATH", old_path, 1);
    build_free(&build);
}


int
main(void)
{
    char path[PATH_MAX];
    ssize_t length;
    char *slash;

    alarm(WATCHDOG_SECONDS);

    /* The program directory is the one above the one of this test, where
     * the makefile puts lmsbcb. */
    length = readlink("/proc/self/exe", path, sizeof path - 1);
    if (length <= 0) {
        printf("FAILED: cannot find this program\n");

        return 1;
    }
    path[length] = '\0';
    slash = strrchr(path, '/');
    if (slash != NULL) {
        *slash = '\0';
    }
    slash = strrchr(path, '/');
    if (slash != NULL) {
        *slash = '\0';
    }
    snprintf(program_dir, sizeof program_dir, "%s", path);

    if (tmp_make_root("bbuild") != 0) {
        return 1;
    }
    make_files();

    test_status_before_any_build();
    test_foreground_compile();
    test_background_and_incremental();
    test_stop();
    test_interrupt();
    test_warnings_only();
    test_output_and_bytes();
    test_table_commands();
    test_table_commands_more();
    test_remote_rules();
    test_start_failure();
    test_run_command();
    test_shell_and_environment();
    test_process();
    test_error_parse_and_clear();
    test_keys_and_go_to_error();
    test_go_to_error_edits();
    test_compile_keys();
    test_compile_macros();
    test_editor_free_ends_the_build();
    test_table_errors();
    test_format_errors_and_precedence();
    test_plan_words();
    test_plan_conditions();
    test_real_table();
    test_directory_of_file();

    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_macro_build: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_build: all checks passed\n");

    return 0;
}
