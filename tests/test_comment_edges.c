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
 * Test of the less common paths of the macros which comment lines out
 * (macros/lang_comment.cb, item C212): a range given backwards or past the
 * end, the mark of a fixed form
 * comment line, a language with no comment marks, and a buffer with no
 * language at all.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "macro.h"
#include "edge_helpers.h"

#include <stdio.h>

static struct editor ed;


/* One command on a text of a language; the text after it. */
static void
case_is(const char *language, const char *text, const char *command,
        const char *result, const char *after)
{
    char where[200];

    edge_start(&ed, language, text);
    edge_run_is(&ed, command, result);
    snprintf(where, sizeof where, "%s: %s", language, command);
    edge_text_is(&ed, after, where);
    editor_free(&ed);
}


static void
test_ranges(void)
{
    /* The range is given backwards, or goes past the end. */
    case_is("c", "a\nb\n", "lang_comment::block 2 1", "4",
            "/*\na\nb\n*/\n");
    case_is("c", "/*\na\n*/\n", "lang_comment::unblock 3 1", "2", "a\n");
    case_is("python", "# a\n# b\n", "lang_comment::unblock 1 99", "2",
            "a\nb\n");

    /* A language which has no marks to take away. */
    case_is("text", "x\n", "lang_comment::unblock 1 1", "0", "x\n");

    /* Comment lines of the fixed forms are not touched by unblock. */
    case_is("cobol", "000100 MOVE A\n      * note\n      / page\n",
            "lang_comment::unblock 1 3", "0",
            "000100 MOVE A\n      * note\n      / page\n");
    case_is("fortran", "C note\n      X = 1\n!note\n",
            "lang_comment::unblock 1 3", "0",
            "C note\n      X = 1\n!note\n");
}


static void
test_no_language(void)
{
    char dirs[EDITOR_DIRS][PATH_MAX];

    /* No data of languages: the buffer has no language at all. */
    edge_start(&ed, "c", "a\nb\n");
    edge_run_is(&ed, "lang_comment::block 1 2", "4");
    edge_run_is(&ed, "lang_comment::unblock 1 4", "2");
    snprintf(dirs[0], PATH_MAX, "%s", "/nonexistent");
    editor_set_dirs(&ed, dirs, 1);
    edge_run_is(&ed, "lang_comment::block 1 2", "0");
    edge_run_is(&ed, "lang_comment::unblock 1 2", "0");
    edge_text_is(&ed, "a\nb\n", "no language");
    editor_free(&ed);
}


int
main(void)
{
    test_ranges();
    test_no_language();
    if (failures != 0) {
        printf("test_comment_edges: %d failures\n", failures);

        return 1;
    }
    printf("test_comment_edges: all checks passed\n");

    return 0;
}
