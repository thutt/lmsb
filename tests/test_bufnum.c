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
 * Test of the primitives which reach buffers and windows by number
 * (src/macro_bufnum.c) and of event_post.  The macro module
 * tests/macros/bufnum.cb does the work in a whole editor: this program loads
 * it, runs "run", delivers the events which were queued and runs "check".
 */

#define _POSIX_C_SOURCE 200809L

#include "buildtype.h"
#include "check.h"
#include "editor.h"
#include "conv.h"
#include "macro.h"
#include "macro_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MACRO_DIRECTORY LMSB_MACROS_SOURCE "/../tests/macros/"

static struct editor editor;


/* Load the file tests/macros/NAME.cb as the module NAME. */
static int
load_module(const char *name)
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
    rc = macro_load_string(editor.engine, file, text, got, &error);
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
run_command(const char *command)
{
    struct macro_value result;
    struct macro_error error;

    memset(&result, 0, sizeof result);
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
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


int
main(void)
{
    CHECK(editor_init(&editor, 80, 10) == 0);
    if (load_module("bufnum") == 0) {
        run_command("bufnum::run");
        macro_core_deliver(&editor.core, 1000);
        run_command("bufnum::check");
    }
    editor_free(&editor);
    if (failures != 0) {
        printf("test_bufnum: %d checks failed\n", failures);

        return 1;
    }
    printf("test_bufnum: all checks passed\n");

    return 0;
}
