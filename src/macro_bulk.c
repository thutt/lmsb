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
 * read_file_lines and write_file_lines).  See docs/MACRO-REDESIGN.txt
 * section 8.4.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "buffer.h"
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

    return macro_string_append(text, item->s, strlen(item->s));
}


/* buffer_set_lines (first, count, lines): replace "count" lines from the
 * line "first" by the lines of the list; with count 0 the lines are
 * inserted, with an empty list they are deleted.  Returns the number of
 * lines which were written. */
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
    memset(&text, 0, sizeof text);
    if (macro_value_set_string(&text, "") != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < list->count && rc == 0; i++) {
        rc = add_item(&text, &list->items[i]) != 0 ||
            macro_string_append(&text, "\n", 1) != 0;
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
        buffer_insert_lines(buffer, line, text.s, strlen(text.s)) != 0) {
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

        return macro_return_int(call, 0);
    }
    snprintf(temp, sizeof temp, "%s.XXXXXX", path);
    fd = mkstemp(temp);
    if (fd < 0) {
        macro_core_set_error(core, "Cannot write %s: %s.", path,
                             strerror(errno));

        return macro_return_int(call, 0);
    }
    mask = umask(0);
    umask(mask);
    fchmod(fd, 0666 & ~mask);
    stream = fdopen(fd, "wb");
    if (stream == NULL) {
        close(fd);
        unlink(temp);

        return macro_return_int(call, 0);
    }
    for (i = 0; i < list->count && bad == 0; i++) {
        char digits[32];
        const char *text = digits;

        if (list->items[i].type == MACRO_INT) {
            snprintf(digits, sizeof digits, "%" PRId64, list->items[i].i);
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

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "buffer_line_count", "", prim_buffer_line_count },
    { "buffer_get_lines", "iiL", prim_buffer_get_lines },
    { "buffer_set_lines", "iil", prim_buffer_set_lines },
    { "read_file_lines", "sL", prim_read_file_lines },
    { "write_file_lines", "sl", prim_write_file_lines }
};


int
macro_bulk_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
