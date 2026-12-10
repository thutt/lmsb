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
 * The primitives for syntax highlighting.  See macro_highlight.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_highlight.h"

#include "bufferlist.h"
#include "colors.h"
#include "highlight.h"
#include "macro_edit.h"
#include "conv.h"

#include <stdint.h>


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* Whether the editor has the table of buffers and the highlighting. */
static int
available(const struct macro_editor *editor)
{
    return editor->highlight != NULL && editor->buffers != NULL;
}


/* highlight_set (on): switch highlighting of the current buffer on (nonzero)
 * or off (zero).  The result is the switch as it was. */
static int
prim_highlight_set(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    int before;

    if (available(editor) == 0) {
        return macro_return_bool(call, false);
    }
    before = highlight_get(editor->highlight, editor->buffers->active);
    highlight_set(editor->highlight, editor->buffers->active,
                  macro_arg_int(call, 0) != 0);

    return macro_return_bool(call, before != 0);
}


/* highlight_inq (): 1 if the current buffer is highlighted now: the switch
 * is on, it has a language other than text, and it is not above the size
 * limit.  Otherwise 0. */
static int
prim_highlight_inq(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);

    if (available(editor) == 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, highlight_active(
                                editor->highlight,
                                editor->buffers->active) != 0);
}


static const char *
role_text(unsigned char role)
{
    switch (role) {
    case LANG_COMMENT:
        return "comment";
    case LANG_STRING:
        return "string";
    case LANG_CHARACTER:
        return "character";
    case LANG_KEYWORD:
        return "keyword";
    case LANG_NUMBER:
        return "number";
    case LANG_PREPROCESSOR:
        return "preprocessor";
    default:
        return "";
    }
}


/* highlight_role (line, column): the name of the role of the character at a
 * place, "comment", "string", "character", "keyword", "number" or
 * "preprocessor", and "" for plain text, for a place which is not in the
 * text, and when the buffer is not highlighted. */
static int
prim_highlight_role(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    int64_t line = macro_arg_int(call, 0);
    int64_t column = macro_arg_int(call, 1);
    const unsigned char *roles;
    struct column_info info;
    const struct buffer *buffer;
    size_t row;
    size_t cell;
    size_t length;

    if (available(editor) == 0 || line < 1 || column < 1) {
        return macro_return_string(call, "");
    }
    buffer = editor->buffers->active->buffer;
    row = conv_size(line - 1);
    cell = conv_size(column - 1);
    length = highlight_line(editor->highlight, editor->buffers->active, row,
                            &roles);
    if (roles == NULL) {
        return macro_return_string(call, "");
    }
    buffer_find_column(buffer, row, cell, &info);
    if (info.offset >= length) {
        return macro_return_string(call, "");
    }

    return macro_return_string(call, role_text(roles[info.offset]));
}


/* highlight_set_limit (bytes): the size of text above which highlighting is
 * switched off for a buffer; zero for no limit.  The result is the limit as
 * it was. */
static int
prim_highlight_set_limit(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    int64_t bytes = macro_arg_int(call, 0);
    size_t before;

    if (editor->highlight == NULL) {
        return macro_return_int(call, 0);
    }
    before = editor->highlight->limit;
    highlight_set_limit(editor->highlight, conv_size(bytes));

    return macro_return_int(call, conv_i64(before));
}


/* highlight_inq_limit (): the size limit in bytes; zero for no limit. */
static int
prim_highlight_inq_limit(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);

    if (editor->highlight == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(editor->highlight->limit));
}


static const struct macro_primitive primitives[] = {
    { "highlight_set", "i", prim_highlight_set },
    { "highlight_inq", "", prim_highlight_inq },
    { "highlight_role", "ii", prim_highlight_role },
    { "highlight_set_limit", "i", prim_highlight_set_limit },
    { "highlight_inq_limit", "", prim_highlight_inq_limit }
};


int
macro_highlight_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
