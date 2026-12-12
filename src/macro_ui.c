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

#define _POSIX_C_SOURCE 200809L

#include "macro_ui.h"

#include "macro_config.h"
#include "cursor.h"
#include "macro_edit.h"
#include "macro_lang.h"
#include "macro_vm.h"
#include "conv.h"
#include "unused.h"

#include <stdlib.h>
#include <string.h>


/* The user interface hooks of the editor, or NULL. */
static const struct macro_ui *
ui_of(const struct macro_call *call)
{
    const struct macro_editor *editor = macro_call_user(call);

    return editor != NULL ? editor->ui : NULL;
}


/* A list of strings being made, with the first failure. */
struct name_list {
    struct macro_value list;
    size_t count;
    int failed;
};


static void
name_list_add(void *context, const char *name)
{
    struct name_list *names = context;
    struct macro_value item;

    memset(&item, 0, sizeof item);
    if (names->failed != 0) {
        return;
    }
    if (macro_value_set_string(&item, name) != 0 ||
        macro_list_append(names->list.list, &item) != 0) {
        names->failed = 1;
    }
    names->count++;
    macro_value_clear(&item);
}


static int
name_list_start(struct name_list *names)
{
    memset(names, 0, sizeof *names);

    return macro_value_set_list(&names->list);
}


/* Give the list to the out argument "n" and return its count. */
static int
name_list_finish(struct macro_call *call, size_t n, struct name_list *names)
{
    int rc;

    if (names->failed != 0) {
        macro_value_clear(&names->list);

        return macro_fail(call, "Out of memory.");
    }
    rc = macro_out_value(call, n, &names->list);
    macro_value_clear(&names->list);
    if (rc != 0) {
        return rc;
    }

    return macro_return_int(call, conv_i64(names->count));
}


static int
prim_font_names(struct macro_call *call)
{
    const struct macro_ui *ui = ui_of(call);
    struct name_list names;

    if (name_list_start(&names) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    if (ui != NULL && ui->font_names != NULL) {
        ui->font_names(ui->context, name_list_add, &names);
    }

    return name_list_finish(call, 0, &names);
}


/* The size in points as a whole number, rounded; no conversion of types is
 * needed because the sizes are small. */
static int64_t
whole_points(double size)
{
    int64_t points = 0;

    while (points < 1000 && size > 0.5) {
        size -= 1.0;
        points++;
    }

    return points;
}


/* The number of points as a double, for a number which is at most 1000. */
static double
points_double(int64_t points)
{
    double size = 0.0;
    int64_t i;

    for (i = 0; i < points; i++) {
        size += 1.0;
    }

    return size;
}


static int
prim_inq_font(struct macro_call *call)
{
    const struct macro_ui *ui = ui_of(call);
    double size;

    if (ui == NULL || ui->font_family == NULL || ui->font_size == NULL) {
        return macro_return_bool(call, false);
    }
    size = ui->font_size(ui->context);
    if (macro_out_string(call, 0, ui->font_family(ui->context)) != 0 ||
        macro_out_int(call, 1, whole_points(size)) !=
        0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static int
prim_set_font(struct macro_call *call)
{
    const struct macro_ui *ui = ui_of(call);
    int64_t size = macro_arg_int(call, 1);

    if (ui == NULL || ui->set_font == NULL || size < 1 || size > 1000) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call,
                             ui->set_font(ui->context,
                                          macro_arg_string(call, 0),
                                          points_double(size)) == 0);
}


/* The names of the commands: the callback of macro_names. */
struct command_set {
    char **names;
    size_t count;
    size_t capacity;
    int failed;
};


static void
command_set_add(void *context, const char *name, int is_primitive)
{
    struct command_set *set = context;
    char *copy;

    LMSB_UNUSED(is_primitive);
    if (set->failed != 0) {
        return;
    }
    if (set->count == set->capacity) {
        size_t capacity = set->capacity == 0 ? 256 : set->capacity * 2;
        char **bigger = realloc(set->names, capacity * sizeof *bigger);

        if (bigger == NULL) {
            set->failed = 1;

            return;
        }
        set->names = bigger;
        set->capacity = capacity;
    }
    copy = malloc(strlen(name) + 1);
    if (copy == NULL) {
        set->failed = 1;

        return;
    }
    strcpy(copy, name);
    set->names[set->count] = copy;
    set->count++;
}


static int
compare_names(const void *a, const void *b)
{
    const char *const *left = a;
    const char *const *right = b;

    return strcmp(*left, *right);
}


int
macro_ui_call_names(const struct macro_call *call, char ***names,
                    size_t *count)
{
    struct command_set set;

    memset(&set, 0, sizeof set);
    macro_names(call->engine, command_set_add, &set);
    if (set.failed != 0) {
        macro_ui_free_names(set.names, set.count);
        *names = NULL;
        *count = 0;

        return 1;
    }
    if (set.count > 1) {
        qsort(set.names, set.count, sizeof *set.names, compare_names);
    }
    *names = set.names;
    *count = set.count;

    return 0;
}


void
macro_ui_free_names(char **names, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(names[i]);
    }
    free(names);
}


static int
prim_command_names(struct macro_call *call)
{
    struct name_list names;
    char **commands;
    size_t count;
    size_t i;

    if (macro_ui_call_names(call, &commands, &count) != 0 ||
        name_list_start(&names) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    for (i = 0; i < count; i++) {
        name_list_add(&names, commands[i]);
    }
    macro_ui_free_names(commands, count);

    return name_list_finish(call, 0, &names);
}


/* The commands which act on words. */

/* The byte offset of a place of the view in its line (the length of the text
 * when the place is beyond it). */
static size_t
offset_of(const struct view *view, size_t line, size_t column)
{
    struct column_info info;

    buffer_find_column(view->buffer, line, column, &info);

    return info.offset;
}


/*
 * Delete the text between the cursor and the place where a move by a word
 * would take it (the word rule is word_at of cursor.c, the one of Ctrl-Left
 * and Ctrl-Right), and leave the cursor at the start of what was deleted.
 * Returns 1 when text was deleted and 0 when the cursor did not move (the
 * start or the end of the buffer).
 */
static int
delete_by_word(struct macro_call *call, int backward)
{
    struct macro_editor *editor = macro_call_user(call);
    struct view *view = editor->view;
    size_t line = view->line;
    size_t column = view->column;
    size_t from_line;
    size_t from_offset;
    size_t to_line;
    size_t to_offset;

    if (line >= buffer_line_count(view->buffer)) {
        return macro_return_int(call, 0);
    }
    if (backward != 0) {
        view_word_left(view);
    } else {
        view_word_right(view);
    }
    from_line = line;
    from_offset = offset_of(view, line, column);
    to_line = view->line;
    to_offset = offset_of(view, to_line, view->column);
    if (backward != 0) {
        size_t swap_line = from_line;
        size_t swap_offset = from_offset;

        from_line = to_line;
        from_offset = to_offset;
        to_line = swap_line;
        to_offset = swap_offset;
    }
    if (from_line == to_line && from_offset == to_offset) {
        view_goto(view, line, column);

        return macro_return_int(call, 0);
    }
    if (buffer_delete(view->buffer, from_line, from_offset, to_line,
                      to_offset) != 0) {
        view_goto(view, line, column);

        return macro_fail(call, "%s failed", backward != 0 ?
                          "delete_previous_word" : "delete_next_word");
    }
    view_validate(view);
    if (backward != 0) {
        view_goto(view, from_line, buffer_column_of_offset(view->buffer,
                                                           from_line,
                                                           from_offset));
    } else {
        view_goto(view, line, column);
    }

    return macro_return_int(call, 1);
}


static int
prim_delete_next_word(struct macro_call *call)
{
    return delete_by_word(call, 0);
}


static int
prim_delete_previous_word(struct macro_call *call)
{
    return delete_by_word(call, 1);
}


void
macro_ui_file_opened(struct macro_editor *editor)
{
    macro_lang_file_opened(editor);
    if (editor->file != NULL) {
        macro_config_apply_file(editor->file);
    }
}


static const struct macro_primitive primitives[] = {
    { "font_names", "L", prim_font_names },
    { "inq_font", "SI", prim_inq_font },
    { "set_font", "si", prim_set_font },
    { "command_names", "L", prim_command_names },
    { "delete_next_word", "", prim_delete_next_word },
    { "delete_previous_word", "", prim_delete_previous_word }
};


int
macro_ui_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
