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
 * Bulk text: many lines of the buffer or of a file in one call of a
 * primitive (buffer_line_count, buffer_get_lines, buffer_set_lines,
 * buffer_append_hex, buffer_mark_saved, buffer_write_file,
 * buffer_read_file, read_file_lines and write_file_lines).  See
 * docs/MACRO-REDESIGN.txt section 8.4.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "buffer.h"
#include "bufferlist.h"
#include "config.h"
#include "conv.h"
#include "cursor.h"
#include "macro_edit.h"
#include "macro_vm.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The most bytes of a file which read_file_lines takes. */
#define BULK_FILE_MAX 268435456


static struct view *
view_of(struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);

    return editor->view;
}


static int
prim_buffer_line_count(struct macro_call *call)
{
    return macro_return_int(call,
                            conv_i64(buffer_line_count(view_of(call)->buffer)));
}


/* buffer_get_lines (first, count, lines): the lines from the line "first"
 * (from one), at most "count", without their ends. */
static int
prim_buffer_get_lines(struct macro_call *call)
{
    struct buffer *buffer = view_of(call)->buffer;
    int64_t first = macro_arg_int(call, 0);
    int64_t count = macro_arg_int(call, 1);
    size_t total = buffer_line_count(buffer);
    struct macro_value list;
    size_t line;
    size_t last;
    int rc = 0;

    if (first < 1 || count < 0) {
        return macro_fail(call, "buffer_get_lines: first is from 1, count "
                          "from 0");
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    line = conv_size(first) - 1;
    last = line + conv_size(count);
    if (last > total || last < line) {
        last = total;
    }
    for (; line < last && rc == 0; line++) {
        struct macro_value item;
        size_t length = 0;
        const char *text = buffer_line_text(buffer, line, &length);

        memset(&item, 0, sizeof item);
        if (text == NULL || list.list->count >= call->engine->limits.max_list ||
            core_text_value(&item, text, length) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
        macro_value_clear(&item);
    }
    if (rc != 0) {
        macro_value_clear(&list);

        return macro_fail(call, "buffer_get_lines: out of memory or list too "
                          "long");
    }
    rc = macro_out_value(call, 2, &list);
    macro_value_clear(&list);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(last > conv_size(first) - 1 ?
                                           last - (conv_size(first) - 1) : 0));
}


/* The text of an item of a list: a string, or the digits of an int. */
static int
add_item(struct macro_value *text, const struct macro_value *item)
{
    char digits[32];

    if (item->type == MACRO_INT) {
        snprintf(digits, sizeof digits, "%" PRId64, item->i);

        return macro_string_append(text, digits, strlen(digits));
    }
    if (item->type == MACRO_BOOL) {
        return macro_string_append(text, item->i != 0 ? "true" : "false",
                                   item->i != 0 ? 4 : 5);
    }

    return macro_string_append(text, item->s, strlen(item->s));
}


/* The bytes of a line end. */
static const char *
end_bytes(enum line_end end)
{
    switch (end) {
    case LINE_END_CRLF:
        return "\r\n";

    case LINE_END_CR:
        return "\r";

    case LINE_END_NONE:
    case LINE_END_LF:
    default:
        return "\n";
    }
}


/* buffer_set_lines (first, count, lines): replace "count" lines from the
 * line "first" by the lines of the list; with count 0 the lines are
 * inserted, with an empty list they are deleted.  The lines written end as
 * the line at the place did (the first line replaced, or the line before
 * which they go; the line before it, or the default end of the buffer, when
 * that line has no end), and when the lines replaced include a last line
 * without an end, the last line written has none either.
 * Returns the number of lines which were written. */
static int
prim_buffer_set_lines(struct macro_call *call)
{
    struct view *view = view_of(call);
    struct buffer *buffer = view->buffer;
    const struct macro_list *list = macro_arg_list(call, 2);
    int64_t first = macro_arg_int(call, 0);
    int64_t count = macro_arg_int(call, 1);
    size_t total = buffer_line_count(buffer);
    size_t line;
    size_t remove;
    size_t cursor_line = view->line;
    size_t cursor_column = view->column;
    struct macro_value text;
    enum line_end end = LINE_END_NONE;
    const char *end_text;
    int open_end = 0;
    size_t i;
    int rc = 0;

    if (first < 1 || count < 0) {
        return macro_fail(call, "buffer_set_lines: first is from 1, count "
                          "from 0");
    }
    line = conv_size(first) - 1;
    if (line > total) {
        return macro_fail(call, "buffer_set_lines: line %" PRId64 " is past "
                          "the end of the buffer", first);
    }
    remove = conv_size(count);
    if (remove > total - line) {
        remove = total - line;
    }
    if (total > 0) {
        end = buffer_line_end(buffer, line < total ? line : total - 1);
        if (end == LINE_END_NONE && line > 0) {
            end = buffer_line_end(buffer, line - 1);
        }
    }
    if (end == LINE_END_NONE) {
        end = buffer_default_end(buffer);
    }
    open_end = remove > 0 && line + remove == total &&
        buffer_line_end(buffer, total - 1) == LINE_END_NONE;
    end_text = end_bytes(end);
    memset(&text, 0, sizeof text);
    if (macro_value_set_string(&text, "") != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < list->count && rc == 0; i++) {
        rc = add_item(&text, &list->items[i]) != 0;
        if (rc == 0 && (open_end == 0 || i + 1 < list->count)) {
            rc = macro_string_append(&text, end_text, strlen(end_text)) != 0;
        }
    }
    if (rc != 0) {
        macro_value_clear(&text);

        return macro_fail(call, "out of memory");
    }
    if (remove > 0 && buffer_delete_lines(buffer, line, remove) != 0) {
        macro_value_clear(&text);
        view_validate(view);

        return macro_return_int(call, 0);
    }
    if (list->count > 0 &&
        (open_end != 0 ?
         buffer_insert(buffer, line, 0, text.s, strlen(text.s)) :
         buffer_insert_lines(buffer, line, text.s, strlen(text.s))) != 0) {
        macro_value_clear(&text);
        view_validate(view);

        return macro_return_int(call, 0);
    }
    macro_value_clear(&text);
    view_validate(view);
    view_goto(view, cursor_line, cursor_column);

    return macro_return_int(call, conv_i64(list->count));
}


/* read_file_lines (path, lines): the lines of a file, without their ends.
 * Returns the number of lines, or -1 with the reason in inq_core_error. */
static int
prim_read_file_lines(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *path = macro_arg_string(call, 0);
    struct macro_value list;
    struct stat info;
    char *data;
    size_t length;
    size_t start = 0;
    size_t i;
    FILE *stream;
    int rc = 0;

    if (core == NULL) {
        return 1;
    }
    stream = fopen(path, "rb");
    if (stream == NULL || fstat(fileno(stream), &info) != 0 ||
        !S_ISREG(info.st_mode) || info.st_size > BULK_FILE_MAX) {
        macro_core_set_error(core, "Cannot read %s: %s.", path,
                             stream == NULL ? strerror(errno) :
                             "not a regular file or too large");
        if (stream != NULL) {
            fclose(stream);
        }

        return macro_return_int(call, -1);
    }
    data = malloc(conv_size(info.st_size) + 1);
    if (data == NULL) {
        fclose(stream);

        return macro_fail(call, "out of memory");
    }
    length = fread(data, 1, conv_size(info.st_size), stream);
    fclose(stream);
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        free(data);

        return macro_fail(call, "out of memory");
    }
    for (i = 0; i <= length && rc == 0; i++) {
        if (i == length ? start < length : data[i] == '\n') {
            struct macro_value item;

            memset(&item, 0, sizeof item);
            if (list.list->count >= call->engine->limits.max_list ||
                core_text_value(&item, data + start, i - start) != 0 ||
                macro_list_append(list.list, &item) != 0) {
                rc = 1;
            }
            macro_value_clear(&item);
            start = i + 1;
        }
    }
    free(data);
    if (rc != 0) {
        macro_value_clear(&list);
        macro_core_set_error(core, "The file has too many lines.");

        return macro_return_int(call, -1);
    }
    rc = macro_out_value(call, 1, &list);
    i = list.list->count;
    macro_value_clear(&list);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(i));
}


/* write_file_lines (path, lines): write the lines, each with a line feed, to
 * a temporary file in the directory of the path and rename it over the
 * path.  Returns 1 or 0 with the reason in inq_core_error. */
static int
prim_write_file_lines(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *path = macro_arg_string(call, 0);
    const struct macro_list *list = macro_arg_list(call, 1);
    char temp[4096];
    int fd;
    FILE *stream;
    size_t i;
    mode_t mask;
    int bad = 0;

    if (core == NULL) {
        return 1;
    }
    if (strlen(path) + 8 > sizeof temp) {
        macro_core_set_error(core, "The name %s is too long.", path);

        return macro_return_bool(call, false);
    }
    snprintf(temp, sizeof temp, "%s.XXXXXX", path);
    fd = mkstemp(temp);
    if (fd < 0) {
        macro_core_set_error(core, "Cannot write %s: %s.", path,
                             strerror(errno));

        return macro_return_bool(call, false);
    }
    mask = umask(0);
    umask(mask);
    fchmod(fd, 0666 & ~mask);
    stream = fdopen(fd, "wb");
    if (stream == NULL) {
        close(fd);
        unlink(temp);

        return macro_return_bool(call, false);
    }
    for (i = 0; i < list->count && bad == 0; i++) {
        char digits[32];
        const char *text = digits;

        if (list->items[i].type == MACRO_INT) {
            snprintf(digits, sizeof digits, "%" PRId64, list->items[i].i);
        } else if (list->items[i].type == MACRO_BOOL) {
            text = list->items[i].i != 0 ? "true" : "false";
        } else {
            text = list->items[i].s;
        }
        bad = fputs(text, stream) == EOF || fputc('\n', stream) == EOF;
    }
    if (bad == 0) {
        bad = fflush(stream) != 0 || fsync(fileno(stream)) != 0;
    }
    if (fclose(stream) != 0) {
        bad = 1;
    }
    if (bad == 0 && rename(temp, path) != 0) {
        bad = 1;
    }
    if (bad != 0) {
        macro_core_set_error(core, "Cannot write %s: %s.", path,
                             strerror(errno));
        unlink(temp);

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* The buffer of the number id (0 is the current buffer), or NULL with the
 * reason in inq_core_error. */
static struct buffer *
buffer_by_id(struct macro_call *call, struct macro_core *core, int64_t id)
{
    struct macro_editor *editor = macro_call_user(call);
    struct bufent *entry = NULL;

    if (id == 0) {
        return editor->view->buffer;
    }
    if (editor->buffers != NULL && id > 0 && id <= INT_MAX) {
        entry = bufferlist_find_id(editor->buffers, conv_int(id));
    }
    if (entry == NULL) {
        macro_core_set_error(core, "There is no buffer %" PRId64 ".", id);

        return NULL;
    }

    return entry->buffer;
}


/* buffer_append_hex (id, hex): append the bytes of the hexadecimal text to
 * the end of the buffer with the number id (0 means the current buffer), as
 * they are: a zero byte, a carriage return and a missing last line end are
 * kept.  The buffer need not be shown.  Returns 1, or 0 with the reason in
 * inq_core_error: the buffer is not there, it is read only, or the text is
 * not hexadecimal. */
static int
prim_buffer_append_hex(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct buffer *buffer;
    char *bytes = NULL;
    size_t length = 0;
    size_t line;
    size_t offset;
    int rc;

    if (core == NULL) {
        return 1;
    }
    buffer = buffer_by_id(call, core, macro_arg_int(call, 0));
    if (buffer == NULL) {
        return macro_return_bool(call, false);
    }
    rc = core_hex_decode(macro_arg_string(call, 1), &bytes, &length);
    if (rc == 2) {
        return macro_fail(call, "out of memory");
    }
    if (rc != 0) {
        macro_core_set_error(core, "The text is not hexadecimal.");

        return macro_return_bool(call, false);
    }
    if (buffer_read_only(buffer) != 0) {
        free(bytes);
        macro_core_set_error(core, "The buffer is read only.");

        return macro_return_bool(call, false);
    }
    buffer_end_position(buffer, &line, &offset);
    rc = length == 0 ? 0 : buffer_insert(buffer, line, offset, bytes, length);
    free(bytes);
    if (rc != 0) {
        macro_core_set_error(core, "Out of memory.");

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* buffer_mark_saved (id): the text which the buffer with the number id
 * (0 is the current buffer) holds now counts as unmodified, as after a
 * save or the read of a file.  Returns true, or false with the reason in
 * inq_core_error. */
static int
prim_buffer_mark_saved(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct buffer *buffer;

    if (core == NULL) {
        return 1;
    }
    buffer = buffer_by_id(call, core, macro_arg_int(call, 0));
    if (buffer == NULL) {
        return macro_return_bool(call, false);
    }
    buffer_mark_saved(buffer);

    return macro_return_bool(call, true);
}


/* buffer_write_file (id, path): write the bytes of the buffer with the number
 * id (0 is the current buffer) to the local file path, as they are (the line
 * ends and a missing last line end are kept).  The write is atomic (a
 * temporary file which is renamed) and the directories above the path are made
 * when they are missing.  The name of the buffer and its modified flag are not
 * touched: it is a copy, not a save.  Returns 1, or 0 with the reason in
 * inq_core_error. */
static int
prim_buffer_write_file(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct buffer *buffer;
    char message[PATH_MAX + 200];
    char *bytes;
    size_t length = 0;
    int rc;

    if (core == NULL) {
        return 1;
    }
    buffer = buffer_by_id(call, core, macro_arg_int(call, 0));
    if (buffer == NULL) {
        return macro_return_bool(call, false);
    }
    bytes = buffer_to_bytes(buffer, &length);
    if (bytes == NULL) {
        macro_core_set_error(core, "Out of memory.");

        return macro_return_bool(call, false);
    }
    rc = config_write_atomic(macro_arg_string(call, 1), bytes, length,
                             message, sizeof message);
    free(bytes);
    if (rc != 0) {
        macro_core_set_error(core, "%s", message);

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* buffer_read_file (id, path): replace the whole text of the buffer with the
 * number id (0 is the current buffer) by the bytes of the local file path, as
 * they are.  The undo history is cleared and the buffer is not modified
 * afterwards (set_modified changes that).  Returns 1, or 0 with the reason in
 * inq_core_error: the file cannot be read, the buffer is not there or it is
 * read only. */
static int
prim_buffer_read_file(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *path = macro_arg_string(call, 1);
    struct buffer *buffer;
    char *bytes = NULL;
    size_t length = 0;
    int rc;

    if (core == NULL) {
        return 1;
    }
    buffer = buffer_by_id(call, core, macro_arg_int(call, 0));
    if (buffer == NULL) {
        return macro_return_bool(call, false);
    }
    if (buffer_read_only(buffer) != 0) {
        macro_core_set_error(core, "The buffer is read only.");

        return macro_return_bool(call, false);
    }
    rc = config_read_file(path, &bytes, &length);
    if (rc != 0) {
        macro_core_set_error(core, "Cannot read %s.", path);

        return macro_return_bool(call, false);
    }
    rc = buffer_load_bytes(buffer, bytes, length);
    free(bytes);
    if (rc != 0) {
        macro_core_set_error(core, "Out of memory.");

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "buffer_line_count", "", prim_buffer_line_count },
    { "buffer_get_lines", "iiL", prim_buffer_get_lines },
    { "buffer_set_lines", "iil", prim_buffer_set_lines },
    { "buffer_append_hex", "is", prim_buffer_append_hex },
    { "buffer_mark_saved", "i", prim_buffer_mark_saved },
    { "buffer_write_file", "is", prim_buffer_write_file },
    { "buffer_read_file", "is", prim_buffer_read_file },
    { "read_file_lines", "sL", prim_read_file_lines },
    { "write_file_lines", "sl", prim_write_file_lines }
};


int
macro_bulk_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
