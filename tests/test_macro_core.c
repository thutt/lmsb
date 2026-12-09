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
 * The tests of the macro core redesign (docs/MACRO-REDESIGN.txt).  The tests
 * themselves are macros: the files tests/macros/core_*.cb, each of which has
 * a macro "run" that gives an empty string when every check holds, else the
 * name of the check which failed.  This program loads the modules into an
 * engine, runs them, and times the macros "bench_*" of the module of the
 * engine, with limits which hold on a loaded machine (a build which is not
 * optimized gets limits twenty times larger).
 */

#define _POSIX_C_SOURCE 200809L

#include "buildtype.h"
#include "check.h"
#include "buffer.h"
#include "conv.h"
#include "cursor.h"
#include "macro.h"
#include "macro_core.h"
#include "files.h"
#include "macro_edit.h"
#include "macro_files.h"
#include "macro_system.h"
#include "remote.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MACRO_DIRECTORY LMSB_MACROS_SOURCE "/../tests/macros/"


static long long
now_ns(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000000000LL + now.tv_nsec;
}


/* Load the file tests/macros/NAME.cb as the module NAME. */
static int
load_module(struct macro_engine *engine, const char *name)
{
    char path[512];
    char file[96];
    char *text;
    long size;
    size_t got;
    FILE *stream;
    struct macro_error error;
    int rc;

    snprintf(path, sizeof path, "%s%s.cb", MACRO_DIRECTORY, name);
    snprintf(file, sizeof file, "%s.cb", name);
    stream = fopen(path, "rb");
    if (stream == NULL) {
        printf("FAILED: cannot open %s\n", path);
        failures++;

        return 1;
    }
    fseek(stream, 0, SEEK_END);
    size = ftell(stream);
    fseek(stream, 0, SEEK_SET);
    text = malloc(conv_size(size) + 1);
    if (text == NULL) {
        fclose(stream);

        return 1;
    }
    got = fread(text, 1, conv_size(size), stream);
    fclose(stream);
    rc = macro_load_string(engine, file, text, got, &error);
    free(text);
    if (rc != 0) {
        char message[400];

        macro_error_format(&error, message, sizeof message);
        printf("FAILED: loading %s: %s\n", name, message);
        failures++;
    }

    return rc;
}


/* Run the command and check that it gives the empty string. */
static void
run_module_command(struct macro_engine *engine, const char *command)
{
    struct macro_value result;
    struct macro_error error;

    memset(&result, 0, sizeof result);
    if (macro_execute(engine, command, &result, &error) != 0) {
        char message[400];

        macro_error_format(&error, message, sizeof message);
        printf("FAILED: %s: %s\n", command, message);
        failures++;
    } else if (result.type != MACRO_STRING || result.s[0] != '\0') {
        printf("FAILED: %s: %s\n", command,
               result.type == MACRO_STRING ? result.s : "no string");
        failures++;
    }
    macro_value_clear(&result);
}


/* Run NAME::run and check that it gives the empty string. */
static void
run_module(struct macro_engine *engine, const char *name)
{
    char command[128];

    snprintf(command, sizeof command, "%s::run", name);
    run_module_command(engine, command);
}


/*
 * Run a macro with the int argument "n" and return the nanoseconds for
 * each unit (the run time divided by n), or -1 after a failure.  The result
 * of the macro must be "want" unless want is negative.
 */
static long long
timed(struct macro_engine *engine, const char *name, int64_t n, int64_t want)
{
    struct macro_value arg;
    struct macro_value result;
    struct macro_error error;
    long long start;
    long long used;

    memset(&arg, 0, sizeof arg);
    memset(&result, 0, sizeof result);
    macro_value_set_int(&arg, n);
    start = now_ns();
    if (macro_call(engine, name, &arg, 1, &result, &error) != 0) {
        char message[400];

        macro_error_format(&error, message, sizeof message);
        printf("FAILED: %s: %s\n", name, message);
        failures++;

        return -1;
    }
    used = now_ns() - start;
    if (want >= 0 && (result.type != MACRO_INT || result.i != want)) {
        printf("FAILED: %s: wrong result\n", name);
        failures++;
    }
    macro_value_clear(&result);

    return used / (n > 0 ? n : 1);
}


/* A limit in nanoseconds for each unit, with the slack for this build. */
static long long
limit(long long ns)
{
    return lmsb_release != 0 ? ns : ns * 20;
}


/* Check one benchmark and print its line for the table of the report. */
static void
speed(const char *label, const char *unit, long long per_unit,
      long long limit_ns)
{
    printf("SPEED %-28s %10lld %s (limit %lld)\n", label, per_unit, unit,
           limit_ns);
    if (per_unit < 0 || per_unit > limit_ns) {
        printf("FAILED: %s is too slow\n", label);
        failures++;
    }
}


/* The count of a benchmark; LMSB_BENCH_DIVISOR makes it smaller, to measure a
 * program which is much slower (the table of the report of the redesign). */
static int64_t
count(int64_t n)
{
    const char *text = getenv("LMSB_BENCH_DIVISOR");
    long divisor = text != NULL ? atol(text) : 1;

    return divisor > 1 ? n / divisor : n;
}


/* An engine with the library, the editor primitives on a buffer and a view,
 * and the core. */
struct env {
    struct buffer *buffer;
    struct view view;
    struct file file;
    struct net_buffers hooks;
    struct macro_editor editor;
    struct macro_engine *engine;
    struct macro_core core;
};


/* The table of buffers of the tests: one buffer with the number 1. */
static int
hook_owner(void *context, const struct file *file)
{
    struct env *env = context;

    return file == &env->file ? 1 : 0;
}


static int
hook_lookup(void *context, int id, struct buffer **buffer, struct file **file)
{
    struct env *env = context;

    if (id != 1) {
        return 1;
    }
    *buffer = env->buffer;
    *file = &env->file;

    return 0;
}


static int
hook_create(void *context, const char *name)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(name);

    return 0;
}


static void
hook_show(void *context, int id)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(id);
}


static void
hook_loaded(void *context, int id)
{
    struct env *env = context;

    LMSB_UNUSED(id);
    view_validate(&env->view);
    view_goto(&env->view, 0, 0);
}


static int
env_start(struct env *env, const char *text)
{
    memset(env, 0, sizeof *env);
    env->buffer = buffer_new();
    CHECK(env->buffer != NULL);
    CHECK(buffer_load_bytes(env->buffer, text, strlen(text)) == 0);
    view_init(&env->view, env->buffer, 80, 24);
    file_init(&env->file, env->buffer);
    macro_editor_init(&env->editor, &env->view);
    env->editor.file = &env->file;
    env->hooks.owner = hook_owner;
    env->hooks.lookup = hook_lookup;
    env->hooks.create = hook_create;
    env->hooks.show = hook_show;
    env->hooks.loaded = hook_loaded;
    env->hooks.restore = NULL;
    env->hooks.context = env;
    env->engine = macro_engine_new();
    CHECK(env->engine != NULL);
    CHECK(macro_lib_register(env->engine) == 0);
    CHECK(macro_edit_register(env->engine, &env->editor) == 0);
    CHECK(macro_core_init(&env->core, env->engine) == 0);
    CHECK(macro_core_register(env->engine) == 0);
    CHECK(macro_general_register(env->engine) == 0);
    CHECK(macro_files_register(env->engine) == 0);
    CHECK(macro_system_register(env->engine) == 0);
    env->editor.core = &env->core;
    macro_filehandler_attach(&env->core, &env->hooks);

    return 0;
}


static void
env_stop(struct env *env)
{
    macro_core_free(&env->core);
    macro_engine_free(env->engine);
    macro_system_release(&env->editor);
    file_release(&env->file);
    buffer_free(env->buffer);
}


/* Call NAME::start, deliver the events until NAME::done gives 1 (at most
 * "seconds"), then call NAME::check, which gives "" when all is well. */
static void
run_steps(struct env *env, const char *name, const char *phase, int seconds)
{
    char command[128];
    char stem[96];
    struct macro_value result;
    struct macro_error error;
    long long end = now_ns() + conv_ll(seconds) * 1000000000LL;
    int finished = 0;

    snprintf(stem, sizeof stem, "%s::%s%s", name, phase,
             phase[0] != '\0' ? "_" : "");
    snprintf(command, sizeof command, "%sstart", stem);
    memset(&result, 0, sizeof result);
    if (macro_execute(env->engine, command, &result, &error) != 0 ||
        result.type != MACRO_STRING || result.s[0] != '\0') {
        char message[400];

        macro_error_format(&error, message, sizeof message);
        printf("FAILED: %s: %s\n", command,
               result.type == MACRO_STRING ? result.s : message);
        failures++;
        macro_value_clear(&result);

        return;
    }
    macro_value_clear(&result);
    while (finished == 0 && now_ns() < end) {
        macro_core_poll(&env->core);
        macro_core_deliver(&env->core, 20);
        snprintf(command, sizeof command, "%sdone", stem);
        if (macro_execute(env->engine, command, &result, &error) != 0) {
            char message[400];

            macro_error_format(&error, message, sizeof message);
            printf("FAILED: %s: %s\n", command, message);
            failures++;

            return;
        }
        finished = result.type == MACRO_INT && result.i != 0;
        macro_value_clear(&result);
        if (finished == 0) {
            struct timespec pause = { 0, 5000000 };

            nanosleep(&pause, NULL);
        }
    }
    if (finished == 0) {
        size_t m;

        printf("FAILED: %s did not finish in %d s\n", name, seconds);
        failures++;
        for (m = 0; m < macro_message_count(env->engine) && m < 5; m++) {
            int is_error = 0;

            printf("  message: %s\n", macro_message_text(env->engine, m,
                                                         &is_error));
        }
    }
    snprintf(command, sizeof command, "%scheck", stem);
    run_module_command(env->engine, command);
}


static void
test_jobs(void)
{
    struct env env;

    env_start(&env, "");
    if (load_module(env.engine, "core_jobs") == 0) {
        run_steps(&env, "core_jobs", "", 20);
    }
    env_stop(&env);
}


/* The handler "echo:": reading, a new file, saving, the listings, and the
 * look at the file on the other end (the check of the file layer). */
static void
test_files(void)
{
    struct env env;
    char message[400];
    long long end;
    enum files_status status = FILES_OK;
    struct macro_value result;
    struct macro_error error;

    env_start(&env, "");
    if (load_module(env.engine, "core_files") != 0) {
        env_stop(&env);

        return;
    }
    run_steps(&env, "core_files", "open", 20);
    CHECK(env.file.path != NULL && strcmp(env.file.path, "echo:src.txt") == 0);
    CHECK(env.file.backend != NULL);
    CHECK(env.file.identity.exists != 0);
    CHECK(buffer_modified(env.buffer) == 0);
    run_steps(&env, "core_files", "new", 20);
    CHECK(env.file.identity.exists == 0);
    run_steps(&env, "core_files", "save", 20);
    CHECK(env.file.identity.exists != 0);
    memset(&result, 0, sizeof result);
    run_steps(&env, "core_files", "save2", 20);
    CHECK(buffer_modified(env.buffer) == 0);
    run_steps(&env, "core_files", "dir", 20);
    run_steps(&env, "core_files", "dir2", 20);

    /* The other end changes: the check of the file layer finds it, after
     * the identity has come in (the first call only asks). */
    CHECK(macro_execute(env.engine, "core_files::change_start", &result,
                        &error) == 0);
    macro_value_clear(&result);
    end = now_ns() + 20 * 1000000000LL;
    while (status != FILES_CHANGED && now_ns() < end) {
        struct timespec pause = { 0, 10000000 };

        status = file_check_disk(&env.file, message, sizeof message);
        macro_core_poll(&env.core);
        macro_core_deliver(&env.core, 20);
        nanosleep(&pause, NULL);
    }
    CHECK(status == FILES_CHANGED);
    run_steps(&env, "core_files", "named", 20);
    CHECK(env.file.path != NULL && strcmp(env.file.path, "echo:src.txt") == 0);
    run_steps(&env, "core_files", "readonly", 20);
    CHECK(env.file.path != NULL && strcmp(env.file.path, "echo:ro.txt") == 0);
    CHECK(buffer_read_only(env.buffer) != 0);
    CHECK(env.file.identity.writable == 0);

    /* A read which fails: a new buffer (a file with no name) keeps the name
     * and has no text; the file is taken as new. */
    free(env.file.path);
    env.file.path = NULL;
    run_steps(&env, "core_files", "failed", 20);
    CHECK(env.file.path != NULL && strcmp(env.file.path, "echo:bad.txt") == 0);
    CHECK(buffer_size(env.buffer) == 0);
    CHECK(env.file.identity.exists == 0);
    macro_core_free(&env.core);
    macro_engine_free(env.engine);
    macro_system_release(&env.editor);
    file_release(&env.file);
    buffer_free(env.buffer);
}


/* The scripted dialogs of the questions: "cancel" in the prompt is a cancel,
 * "wait" stays open, a secret gets "hunter2", a yesno "yes". */
static int
fake_ask(void *context, int id, enum ask_kind kind, const char *prompt)
{
    struct env *env = context;

    if (strstr(prompt, "wait") != NULL) {
        return 0;
    }
    if (strstr(prompt, "cancel") != NULL) {
        macro_core_answer(&env->core, id, NULL);
    } else if (kind == ASK_KIND_SECRET) {
        macro_core_answer(&env->core, id, "hunter2");
    } else if (kind == ASK_KIND_YESNO) {
        macro_core_answer(&env->core, id, "yes");
    } else {
        macro_core_answer(&env->core, id, "");
    }

    return 0;
}


static void
fake_cancel(void *context, int id)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(id);
}


/* No message of the engine may hold the secret. */
static void
check_no_secret(struct env *env)
{
    size_t i;

    for (i = 0; i < macro_message_count(env->engine); i++) {
        int is_error = 0;

        CHECK(strstr(macro_message_text(env->engine, i, &is_error),
                     "hunter2") == NULL);
    }
}


static void
test_secrets(void)
{
    struct env env;
    struct core_asker asker;
    const char *helper = getenv("LMSB_ASKPASS_HELPER");

    env_start(&env, "");
    asker.ask = fake_ask;
    asker.cancel = fake_cancel;
    asker.context = &env;
    macro_core_set_asker(&env.core, &asker);
    macro_core_set_helper(&env.core, helper != NULL ? helper : "");
    CHECK(helper != NULL);
    if (load_module(env.engine, "core_secrets") == 0) {
        run_steps(&env, "core_secrets", "", 20);
    }
    check_no_secret(&env);
    env_stop(&env);
}


static void
test_strings(void)
{
    struct env env;

    env_start(&env, "one\ntwo\nthree\n");
    if (load_module(env.engine, "core_strings") == 0) {
        run_module(env.engine, "core_strings");
    }
    env_stop(&env);
}


static void
test_engine(void)
{
    struct macro_engine *engine = macro_engine_new();
    struct macro_limits limits;
    long long loop;

    CHECK(engine != NULL);
    macro_limits_default(&limits);
    limits.max_steps = 4000000000UL;
    limits.max_string = 67108864;
    limits.max_list = 1048576;
    macro_set_limits(engine, &limits);
    CHECK(macro_lib_register(engine) == 0);
    if (load_module(engine, "core_engine") != 0) {
        macro_engine_free(engine);

        return;
    }
    run_module(engine, "core_engine");

    /* 10000 appends: at most 20 ms in all, which is 2000 ns each. */
    speed("list_append x 10000", "ns each",
          timed(engine, "core_engine::bench_append", 10000, 10000),
          limit(2000));
    speed("list += x 10000", "ns each",
          timed(engine, "core_engine::bench_plus_append", 10000, 10000),
          limit(2000));
    CHECK(timed(engine, "core_engine::bench_prepare", 10000, 10000) >= 0);
    loop = timed(engine, "core_engine::bench_loop", count(100000), -1);
    if (loop < 0) {
        loop = 0;
    }
    /* A get or a set on a list of 10000 items: at most 2 us, with the loop
     * which holds it taken away. */
    speed("list_get on 10000 items", "ns each",
          timed(engine, "core_engine::bench_get", count(100000), -1) - loop,
          limit(2000));
    speed("list_set on 10000 items", "ns each",
          timed(engine, "core_engine::bench_set", count(100000), 10000) - loop,
          limit(2000));
    speed("pass a list of 10000 items", "ns each",
          timed(engine, "core_engine::bench_pass", count(100000), -1) -
          loop, limit(2000));
    /* 100000 bytes appended to a string: at most 20 ms in all. */
    speed("string += x, 100000 bytes", "ns each",
          timed(engine, "core_engine::bench_string", 100000, 100000),
          limit(500));
    /* A listing of 50000 lines parsed into a completion list: at most 20
     * slices of 50 ms. */
    speed("listing of 50000 lines", "ms in all",
          timed(engine, "core_engine::bench_listing", count(50000), -1) * 50000 /
          1000000, limit(1000));
    macro_engine_free(engine);
}


int
main(void)
{
    char template[256];
    const char *base = getenv("TMPDIR");

    snprintf(template, sizeof template, "%s/bmcoreXXXXXX",
             base != NULL && base[0] != '\0' ? base : "/tmp");
    if (mkdtemp(template) == NULL || chdir(template) != 0) {
        printf("FAILED: cannot make the directory of the test\n");

        return 1;
    }
    test_engine();
    test_strings();
    test_jobs();
    test_files();
    test_secrets();
    if (chdir("/") == 0) {
        char command[300];

        snprintf(command, sizeof command, "rm -rf %s", template);
        if (system(command) != 0) {
            printf("FAILED: cannot remove %s\n", template);
            failures++;
        }
    }
    if (failures != 0) {
        printf("test_macro_core: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_core: all checks passed\n");

    return 0;
}
