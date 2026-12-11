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
 * Helpers for the tests of the less common paths of the macros (item C212):
 * start an editor with the macros loaded and a text in the buffer, run a
 * command and compare its value or the text of the buffer.  The including
 * file includes check.h, conv.h, editor.h and macro.h first.
 */

#ifndef EDGE_HELPERS_H
#define EDGE_HELPERS_H

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

/* Start an editor with the macros and the text; a language may be NULL. */
static inline void
edge_start(struct editor *editor, const char *language, const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    char command[96];

    CHECK(editor_init(editor, 80, 24) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    CHECK(editor_startup(editor, message, sizeof message) == 0);
    CHECK(buffer_load_bytes(editor->buffer, text, strlen(text)) == 0);
    if (language != NULL) {
        snprintf(command, sizeof command, "set_language %s", language);
        CHECK(editor_command(editor, command) == 0);
    }
}


/* Load a module of macros from a string. */
static inline void
edge_load(struct editor *editor, const char *name, const char *source)
{
    struct macro_error error;

    CHECK(macro_load_string(editor->engine, name, source, strlen(source),
                            &error) == 0);
}


/* The text of the buffer; the caller frees it. */
static inline char *
edge_contents(const struct editor *editor)
{
    size_t length = 0;
    char *text = buffer_to_bytes(editor->buffer, &length);
    char *copy = realloc(text, length + 1);

    if (copy == NULL) {
        return text;
    }
    copy[length] = '\0';

    return copy;
}


static inline int
edge_text_is(const struct editor *editor, const char *expected,
             const char *where)
{
    char *got = edge_contents(editor);
    int same = got != NULL && strcmp(got, expected) == 0;

    if (same == 0) {
        printf("FAILED %s\n  got:\n%s  expected:\n%s", where,
               got != NULL ? got : "(null)\n", expected);
        failures++;
    }
    free(got);

    return same;
}


/* Run a command and return its value as text; the caller frees it. */
static inline char *
edge_run(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    char text[2000];

    memset(&result, 0, sizeof result);
    if (macro_execute(editor->engine, command, &result, &error) != 0) {
        macro_error_format(&error, text, sizeof text);
    } else if (RESULT_IS_NUMBER(result)) {
        snprintf(text, sizeof text, "%ld", conv_long(result.i));
    } else if (result.type == MACRO_STRING) {
        snprintf(text, sizeof text, "%s", result.s);
    } else {
        snprintf(text, sizeof text, "void");
    }
    macro_value_clear(&result);

    return strdup(text);
}


static inline int
edge_run_is(struct editor *editor, const char *command, const char *expected)
{
    char *got = edge_run(editor, command);
    int same = strcmp(got, expected) == 0;

    if (same == 0) {
        printf("FAILED %s: got \"%s\", wanted \"%s\"\n", command, got,
               expected);
        failures++;
    }
    free(got);

    return same;
}

#endif
