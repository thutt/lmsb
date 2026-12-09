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
#include "conv.h"
#include "macro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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


/* Run NAME::run and check that it gives the empty string. */
static void
run_module(struct macro_engine *engine, const char *name)
{
    char command[128];
    struct macro_value result;
    struct macro_error error;

    snprintf(command, sizeof command, "%s::run", name);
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
    test_engine();
    if (failures != 0) {
        printf("test_macro_core: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_core: all checks passed\n");

    return 0;
}
