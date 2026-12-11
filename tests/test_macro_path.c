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
 * The test of the primitive path_expand (macro_path.c): the tilde and the
 * variables of a name are expanded as a prompt does before it uses the name.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "macro.h"
#include "macro_path.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* Run the text as the body of "string t()" and put its string in "out". */
static void
run_text(struct macro_engine *engine, const char *body, char *out, size_t size)
{
    char source[8192];
    struct macro_value result;
    struct macro_error error;

    snprintf(source, sizeof source, "module t { string t() { %s } }", body);
    memset(&result, 0, sizeof result);
    snprintf(out, size, "ERROR");
    if (macro_load_string(engine, "t.cb", source, strlen(source), &error) !=
        0 || macro_call(engine, "t::t", NULL, 0, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        printf("  run failed: %s\n", text);
    } else if (result.type == MACRO_STRING) {
        snprintf(out, size, "%s", result.s);
    }
    macro_value_clear(&result);
}


int
main(void)
{
    struct macro_engine *engine = macro_engine_new();
    char got[256];
    char long_text[1600];

    CHECK(engine != NULL);
    CHECK(macro_lib_register(engine) == 0);
    CHECK(macro_path_register(engine) == 0);
    CHECK(setenv("HOME", "/home/me", 1) == 0);
    CHECK(setenv("LMT_VAR", "/var/x", 1) == 0);
    unsetenv("LMT_UNSET");

    run_text(engine, "string e; int r; r = "
                     "bool_to_int(path_expand(\"~/src/a.c\", e));"
             "string s; sprintf(s, \"%d %s\", r, e); return s;", got,
             sizeof got);
    CHECK_TEXT(got, "1 /home/me/src/a.c");
    run_text(engine, "string e; int r; r = "
                     "bool_to_int(path_expand(\"$LMT_VAR/y\", e));"
             "string s; sprintf(s, \"%d %s\", r, e); return s;", got,
             sizeof got);
    CHECK_TEXT(got, "1 /var/x/y");
    run_text(engine, "string e; int r; r = "
                     "bool_to_int(path_expand(\"${LMT_VAR}y\", e));"
             "string s; sprintf(s, \"%d %s\", r, e); return s;", got,
             sizeof got);
    CHECK_TEXT(got, "1 /var/xy");

    /* A variable which is not set and a plain name stay as they are. */
    run_text(engine, "string e; int r; r = "
                     "bool_to_int(path_expand(\"$LMT_UNSET/z\", e));"
             "string s; sprintf(s, \"%d %s\", r, e); return s;", got,
             sizeof got);
    CHECK_TEXT(got, "1 $LMT_UNSET/z");
    run_text(engine, "string e; int r; r = "
                     "bool_to_int(path_expand(\"plain/name\", e));"
             "string s; sprintf(s, \"%d %s\", r, e); return s;", got,
             sizeof got);
    CHECK_TEXT(got, "1 plain/name");

    /* Without HOME a tilde stays. */
    unsetenv("HOME");
    run_text(engine, "string e; int r; r = bool_to_int(path_expand(\"~/x\", "
                     "e));"
             "string s; sprintf(s, \"%d %s\", r, e); return s;", got,
             sizeof got);
    CHECK_TEXT(got, "1 ~/x");

    /* A result which is too long gives 0 and leaves the variable. */
    {
        char body[6000];
        size_t i;

        memset(long_text, 0, sizeof long_text);
        for (i = 0; i < 1500; i++) {
            long_text[i] = 'a';
        }
        snprintf(body, sizeof body, "string e; int r; e = \"kept\";"
                 "r = bool_to_int(path_expand(\"%s%s%s\", e)); string s;"
                 "sprintf(s, \"%%d %%s\", r, e); return s;", long_text,
                 long_text, long_text);
        run_text(engine, body, got, sizeof got);
        CHECK_TEXT(got, "0 kept");
    }
    macro_engine_free(engine);
    if (failures != 0) {
        printf("test_macro_path: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_path: all checks passed\n");

    return 0;
}
