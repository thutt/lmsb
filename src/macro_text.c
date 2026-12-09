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
 * Two small primitives which a macro cannot make for itself: the width of
 * a text in screen columns (string_columns) and the failure of the running
 * macro with a message (raise_error).  They are used by the module wp (word
 * processing, macros/wp.cb), and any other module may use them.  The text
 * of the manual is in docs/MACRO-REFERENCE.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_text.h"

#include "buffer.h"
#include "conv.h"
#include "cursor.h"
#include "macro_edit.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>


/*
 * string_columns (text, column): the number of screen columns which the text
 * takes when it starts at the column (from one) of the current buffer.  The
 * rule is the one of the buffer: a character of East Asian width takes two
 * columns, a combining mark none, a tab goes to the next tab stop of the
 * buffer and every other character takes one; a byte which is not valid
 * UTF-8 takes one.
 */
static int
prim_string_columns(struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);
    const struct buffer *buffer = editor->view->buffer;
    const char *text = macro_arg_string(call, 0);
    int64_t start = macro_arg_int(call, 1);
    size_t length = strlen(text);
    size_t column;
    size_t offset = 0;

    if (start < 1) {
        return macro_fail(call, "string_columns: the column is from 1");
    }
    column = conv_size(start) - 1;
    while (offset < length) {
        if (text[offset] == '\t') {
            column = buffer_next_tab_stop(buffer, column);
            offset++;
        } else {
            column += buffer_char_columns(text, length, offset);
            offset += buffer_char_length(text, length, offset);
        }
    }

    return macro_return_int(call, conv_i64(column - (conv_size(start) - 1)));
}


/*
 * raise_error (format, ...): ends the running macro with an error whose text
 * is the formatted message, as an error of a primitive does.
 */
static int
prim_raise_error(struct macro_call *call)
{
    char *text = NULL;
    int rc;

    if (macro_format(call, 0, &text) != 0) {
        return 1;
    }
    rc = macro_fail(call, "%s", text);
    free(text);

    return rc;
}


static const struct macro_primitive primitives[] = {
    { "string_columns", "si", prim_string_columns },
    { "raise_error", "s*", prim_raise_error }
};


int
macro_text_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
