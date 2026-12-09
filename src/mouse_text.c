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

/* The mouse in the text.  See mouse_text.h. */

#define _POSIX_C_SOURCE 200809L

#include "mouse_text.h"

#include "marks.h"
#include "macro_dir.h"
#include "scrap.h"
#include "conv.h"
#include "windraw.h"

#include <stdlib.h>
#include <string.h>

enum char_class {
    CLASS_BLANK,
    CLASS_WORD,
    CLASS_OTHER
};


static struct mouse *
mouse_of(struct macro_editor *me)
{
    return me->mouse;
}


static enum char_class
class_of(unsigned char byte)
{
    if (byte == ' ' || byte == '\t') {
        return CLASS_BLANK;
    }
    if ((byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') ||
        (byte >= 'A' && byte <= 'Z') || byte == '_' || byte >= 0x80) {
        return CLASS_WORD;
    }

    return CLASS_OTHER;
}


static size_t
to_size(int value)
{
    return value > 0 ? conv_size(value) : 0;
}


void
mouse_locate(struct macro_editor *me, int column, int row,
             struct mouse_place *place)
{
    struct windows *windows = me->windows;
    struct window *window;
    struct view *view;
    int x;
    int y;
    int width;
    int height;

    memset(place, 0, sizeof *place);
    place->area = MOUSE_AREA_NONE;
    if (windows == NULL) {
        return;
    }
    if (row >= windows->rows) {
        place->area = MOUSE_AREA_STATUS;

        return;
    }
    window = windows_window_at(windows, column, row);
    if (window == NULL) {
        return;
    }
    place->window = window;
    windows_text_rect(windows, window, &x, &y, &width, &height);
    if (column >= x && column < x + width && row >= y && row < y + height) {
        view = windows_view(windows, window);
        place->area = MOUSE_AREA_TEXT;
        place->line = view->top + to_size(row - y);
        place->column = view->left + to_size(column - x);
    } else if (row < y) {
        place->area = MOUSE_AREA_TITLE;
    } else if (windows_has_scrollbar(windows, window) != 0 &&
               column == x + width) {
        place->area = MOUSE_AREA_BAR;
    } else {
        place->area = MOUSE_AREA_BORDER;
    }
}


/* Put the cursor at the cell and make its window current. */
static int
place_cursor(struct macro_editor *me, int column, int row)
{
    struct mouse *mouse = mouse_of(me);

    if (me->windows == NULL) {
        return 0;
    }

    return windows_mouse_press(me->windows, column, row, &mouse->edge);
}


static void
note_press(struct macro_editor *me)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;

    mouse->press_line = view->line;
    mouse->press_text_column = view->column;
}


int
mouse_do_goto(struct macro_editor *me, int column, int row)
{
    struct mouse *mouse = mouse_of(me);
    int result;

    if (mouse->made != 0) {
        marks_raise(&me->marks->marks);
        mouse->made = 0;
    }
    result = place_cursor(me, column, row);
    note_press(me);

    return result;
}


void
mouse_do_extend(struct macro_editor *me, int column, int row)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;

    if (marks_kind(&me->marks->marks) == MARK_NONE) {
        marks_drop(&me->marks->marks, MARK_NONINCLUSIVE, view->line,
                   view->column);
        mouse->made = 1;
    }
    place_cursor(me, column, row);
    mouse->edge = NULL;
}


/* The columns of the word (or run of blanks, or run of one other
 * character) at a place.  Returns nonzero if the place is beyond the text. */
static int
word_at(struct macro_editor *me, size_t line, size_t column, size_t *first,
        size_t *last)
{
    const struct buffer *buffer = me->marks->buffer;
    struct column_info info;
    const char *text;
    size_t length;
    size_t low;
    size_t high;
    enum char_class class;

    text = buffer_line_text(buffer, line, &length);
    if (text == NULL) {
        return 1;
    }
    buffer_find_column(buffer, line, column, &info);
    if (info.beyond != 0 || info.offset >= length) {
        return 1;
    }
    class = class_of(conv_uchar(text[info.offset]));
    low = info.offset;
    while (low > 0 && class_of(conv_uchar(text[low - 1])) == class &&
           (class != CLASS_OTHER || text[low - 1] == text[info.offset])) {
        low--;
    }
    high = info.offset;
    while (high + 1 < length &&
           class_of(conv_uchar(text[high + 1])) == class &&
           (class != CLASS_OTHER || text[high + 1] == text[info.offset])) {
        high++;
    }
    while (high > low && (text[high] & 0xc0) == 0x80) {
        high--;
    }
    *first = buffer_column_of_offset(buffer, line, low);
    *last = buffer_column_of_offset(buffer, line, high);

    return 0;
}


int
mouse_do_word(struct macro_editor *me)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;
    size_t first;
    size_t last;
    size_t line = view->line;

    if (word_at(me, line, view->column, &first, &last) != 0) {
        return 1;
    }
    marks_drop(&me->marks->marks, MARK_INCLUSIVE, line, first);
    view_goto(view, line, last);
    mouse->word_first = first;
    mouse->word_last = last;
    mouse->made = 1;
    mouse_do_publish(me);

    return 0;
}


void
mouse_do_line(struct macro_editor *me)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;

    marks_drop(&me->marks->marks, MARK_LINE, view->line, view->column);
    mouse->made = 1;
    mouse_do_publish(me);
}


/* The text place of a cell of the current window while dragging, scrolling
 * when the pointer is beyond the top or the bottom. */
static void
drag_place(struct macro_editor *me, int column, int row, size_t *line,
           size_t *text_column)
{
    struct windows *windows = me->windows;
    struct view *view = me->marks->view;
    int x;
    int y;
    int width;
    int height;
    int beyond;

    windows_text_rect(windows, windows->current, &x, &y, &width, &height);
    if (row < y) {
        beyond = y - row;
        view_scroll_up(view, to_size(beyond));
        row = y;
    } else if (row >= y + height) {
        beyond = row - (y + height) + 1;
        view_scroll_down(view, to_size(beyond));
        row = y + height - 1;
    }
    if (column < x) {
        column = x;
    } else if (column >= x + width) {
        column = x + width - 1;
    }
    *line = view->top + to_size(row - y);
    *text_column = view->left + to_size(column - x);
}


void
mouse_do_drag(struct macro_editor *me, int column, int row, int kind)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;
    size_t line;
    size_t text_column;

    if (me->windows == NULL || me->windows->current == NULL) {
        return;
    }
    drag_place(me, column, row, &line, &text_column);
    if (mouse->press_clicks == 2 && mouse->made != 0) {
        size_t first;
        size_t last;
        int beyond = word_at(me, line, text_column, &first, &last);

        if (beyond != 0) {
            first = text_column;
            last = text_column;
        }
        if (line > mouse->press_line ||
            (line == mouse->press_line && last >= mouse->word_first)) {
            marks_drop(&me->marks->marks, MARK_INCLUSIVE,
                       mouse->press_line, mouse->word_first);
            view_goto(view, line, last);
        } else {
            marks_drop(&me->marks->marks, MARK_INCLUSIVE,
                       mouse->press_line, mouse->word_last);
            view_goto(view, line, first);
        }

        return;
    }
    if (marks_kind(&me->marks->marks) == MARK_NONE ||
        (mouse->made == 0 && mouse->press_clicks == 1)) {
        if (kind == 0) {
            kind = (mouse->press_mods & (MOD_CTRL | MOD_ALT)) != 0 ?
                MARK_COLUMN : MARK_NONINCLUSIVE;
        }
        marks_drop(&me->marks->marks, marks_kind_of(kind),
                   mouse->press_line, mouse->press_text_column);
        mouse->made = 1;
    }
    view_goto(view, line, text_column);
}


void
mouse_do_publish(struct macro_editor *me)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;
    struct mark_block block;
    char *bytes;
    size_t length;
    size_t width;

    if (mouse->hooks.own == NULL ||
        marks_block(&me->marks->marks, view->line, view->column, &block) != 0 ||
        block.empty != 0) {
        return;
    }
    if (scrap_extract(me->marks->buffer, &block, &bytes, &length, &width) !=
        0) {
        return;
    }
    if (length > 0) {
        mouse->hooks.own(mouse->hooks.context, MOUSE_PRIMARY, bytes, length);
    }
    free(bytes);
}


int
mouse_do_paste(struct macro_editor *me, int which)
{
    struct mouse *mouse = mouse_of(me);
    struct view *view = me->marks->view;
    struct scrap scrap;
    char *bytes = NULL;
    size_t length = 0;
    size_t line = view->line;
    size_t column = view->column;
    int result = 1;

    if (mouse->hooks.fetch == NULL ||
        mouse->hooks.fetch(mouse->hooks.context, which, &bytes, &length) !=
        0) {
        return 1;
    }
    if (length > 0) {
        scrap_init(&scrap);
        if (scrap_set(&scrap, SCRAP_CHAR, bytes, length, 0, 0) == SCRAP_OK &&
            scrap_paste(&scrap, me->marks->buffer, &line, &column) == 0) {
            view_goto(view, line, column);
            result = 0;
        }
        scrap_free(&scrap);
    }
    free(bytes);

    return result;
}


/* ---- The handler ---- */

/* The command which a key name is assigned to, or "" for none. */
static int
assigned(struct editor *editor, const char *name, char *command, size_t size)
{
    char module[MK_MODULE];
    int saved_local;
    int buffer_map;
    int found;

    command[0] = '\0';
    if (editor->builtin_keys != 0) {
        return 0;
    }

    /* The key map of the current buffer, if it has one, is the local map, as
     * it is for a key of the keyboard; so a mouse key of that map (the
     * buffer list of Alt-b has one) runs its command. */
    saved_local = editor->keys.table.local;
    buffer_map = macro_dir_buffer_map(&editor->macros);
    if (buffer_map != 0) {
        editor->keys.table.local = buffer_map;
    }
    found = macro_keys_resolve(&editor->keys, name, command, size, module,
                               sizeof module) == MK_RUN;
    editor->keys.table.local = saved_local;

    return found;
}


/* Whether a press of a title row takes the window (to drag its buffer to
 * another window).  A title row which is not an edge is all a handle; the
 * title row of a window below another is the edge between them, so only the
 * name of the buffer is the handle there and the rest of the row is the edge
 * (a drag of it resizes, a double click splits).  The border column of a
 * side by side split is always the edge. */
static int
title_handle(struct windows *windows, const struct window *window,
             const struct window *edge, int column)
{
    char title[PATH_MAX + 64];
    int used;

    if (edge == NULL) {
        return 1;
    }
    if (edge->split != WINDOW_STACKED) {
        return 0;
    }
    windraw_title(windows, window, title, sizeof title);
    used = conv_uint_to_int(strlen(title));

    return column - window->x < used;
}


/* A double click on an edge splits a window at the cell, the way the
 * original did: on the edge between side by side windows it splits the
 * window at the left into an upper and a lower one at that row, and on the
 * edge between stacked windows it splits the window below into a left and a
 * right one at that column.  When the cell leaves less than a minimum window
 * to one side (the cell of the title row always does), the halves are equal.
 */
static void
split_at_edge(struct editor *editor, const struct window *edge, int column,
              int row)
{
    struct windows *windows = &editor->windows;
    struct window *window = windows_window_at(windows, column, row);
    struct window *added;
    int first;
    int whole;
    int at;

    if (window == NULL || window->term != 0) {
        return;
    }
    if (edge->split == WINDOW_SIDE_BY_SIDE) {
        first = row - window->y;
        whole = window->height;
        at = WINDOW_MIN_HEIGHT;
    } else {
        first = column - window->x + 1;
        whole = window->width;
        at = WINDOW_MIN_WIDTH;
    }
    windows_focus(windows, window);
    added = windows_split(windows, window, edge->split == WINDOW_SIDE_BY_SIDE ?
                          WINDOW_STACKED : WINDOW_SIDE_BY_SIDE);
    if (added == NULL) {
        editor_message(editor, 0, "Window would be too small.");

        return;
    }
    if (first >= at && whole - first >= at) {
        windows_edge_set(windows, window->parent, first);
    }
}


/* A title row was dragged and the button released at a cell: another window
 * shows the buffer of the first (on its text), or is split to make room for
 * it (on its title row, the new window is below it; on its border column,
 * the new window is at the right).  The first window keeps its buffer. */
static void
title_drop(struct editor *editor, int id, int column, int row)
{
    struct windows *windows = &editor->windows;
    struct window *source = windows_find(windows, id);
    struct mouse_place place;
    struct window *target;
    struct bufent *entry;

    if (source == NULL || windows->zoomed != NULL) {
        return;
    }
    mouse_locate(&editor->macros, column, row, &place);
    target = place.window;
    if (target == NULL || target == source || target->term != 0 ||
        source->term != 0) {
        return;
    }
    entry = source->entry;
    windows_focus(windows, target);
    if (place.area == MOUSE_AREA_TEXT) {
        windows_attach(windows, target, entry);

        return;
    }
    if (place.area == MOUSE_AREA_TITLE || place.area == MOUSE_AREA_BORDER ||
        place.area == MOUSE_AREA_BAR) {
        struct window *added = windows_split(windows, target,
            place.area == MOUSE_AREA_TITLE ? WINDOW_STACKED :
            WINDOW_SIDE_BY_SIDE);

        if (added == NULL) {
            editor_message(editor, 0, "Window would be too small.");

            return;
        }
        windows_attach(windows, added, entry);
        windows_focus(windows, added);
    }
}


static void
default_press(struct editor *editor, const struct mouse_step *step)
{
    struct macro_editor *me = &editor->macros;
    struct mouse *mouse = &editor->mouse;
    int shift = (step->mods & MOD_SHIFT) != 0;
    struct window *edge;
    struct window *window;
    int handle;

    if (step->button == 3) {
        editor_command(editor, "popup::open");

        return;
    }
    if (step->button == 2) {
        if (mouse->area == MOUSE_AREA_TEXT) {
            place_cursor(me, step->column, step->row);
            mouse->edge = NULL;
            if (mouse_do_paste(me, MOUSE_PRIMARY) != 0) {
                editor_message(editor, 0, "Nothing is selected.");
            }
        }

        return;
    }
    mouse->title_id = 0;
    if (mouse->area == MOUSE_AREA_STATUS) {
        if (step->clicks == 1) {
            editor_command(editor, "execute::prompt_key");
        }

        return;
    }
    edge = windows_edge_at(&editor->windows, step->column, step->row);
    window = windows_window_at(&editor->windows, step->column, step->row);
    handle = mouse->area == MOUSE_AREA_TITLE && window != NULL &&
        title_handle(&editor->windows, window, edge, step->column) != 0;
    if (step->clicks == 2 && edge != NULL && handle == 0) {
        split_at_edge(editor, edge, step->column, step->row);

        return;
    }
    if (step->clicks == 2 && mouse->area == MOUSE_AREA_TITLE) {
        windows_zoom(&editor->windows, editor->windows.zoomed == NULL);

        return;
    }
    if (shift != 0 && mouse->area == MOUSE_AREA_TEXT) {
        mouse_do_extend(me, step->column, step->row);

        return;
    }
    mouse_do_goto(me, step->column, step->row);
    if (handle != 0 && step->clicks == 1) {
        mouse->edge = NULL;
        windows_focus(&editor->windows, window);
        mouse->title_id = window->id;
    }
    if (mouse->area != MOUSE_AREA_TEXT || mouse->edge != NULL) {
        return;
    }
    if (step->clicks == 2) {
        mouse_do_word(me);
    } else if (step->clicks == 3) {
        mouse_do_line(me);
    }
}


int
mouse_handle(struct editor *editor, const struct mouse_event *event)
{
    struct mouse *mouse = &editor->mouse;
    struct macro_editor *me = &editor->macros;
    struct mouse_step step;
    struct mouse_place place;
    char command[MK_COMMAND];

    if (mouse->enabled == 0 ||
        mouse_step(mouse, event, &step) == 0) {
        return 0;
    }
    switch (step.kind) {
    case MOUSE_STEP_NONE:
        return 0;
    case MOUSE_STEP_WHEEL:
        mouse_locate(me, step.column, step.row, &place);
        mouse->area = place.area;
        if (assigned(editor, step.name, command, sizeof command) != 0) {
            editor_command(editor, command);

            return 1;
        }

        return 0;
    case MOUSE_STEP_PRESS:
        macro_marks_command(&editor->marks);
        mouse_locate(me, step.column, step.row, &place);
        mouse->area = place.area;
        if (assigned(editor, step.name, command, sizeof command) != 0) {
            editor_command(editor, command);
        } else {
            default_press(editor, &step);
        }

        return 1;
    case MOUSE_STEP_DRAG:
        if (assigned(editor, step.name, command, sizeof command) != 0) {
            editor_command(editor, command);
        } else if (step.button == 1 && mouse->edge != NULL) {
            windows_mouse_move(&editor->windows, mouse->edge, step.column,
                               step.row);
        } else if (step.button == 1 && mouse->area == MOUSE_AREA_TEXT) {
            mouse_do_drag(me, step.column, step.row, 0);
        }

        return 1;
    case MOUSE_STEP_RELEASE:
        mouse->edge = NULL;
        if (step.button == 1 && mouse->title_id != 0) {
            int id = mouse->title_id;

            mouse->title_id = 0;
            title_drop(editor, id, step.column, step.row);
        }
        if (step.button == 1 && mouse->made != 0) {
            mouse_do_publish(me);
        }

        return 1;
    default:
        break;
    }

    return 0;
}


int
mouse_wheel_override(struct editor *editor, const struct mouse_event *event)
{
    char name[MOUSE_NAME];
    char command[MK_COMMAND];

    if (editor->mouse.enabled == 0 || event->action != MOUSE_PRESS ||
        event->button < 4 || event->button > 7) {
        return 0;
    }
    mouse_key_name(name, sizeof name, MOUSE_KIND_WHEEL, event->button,
                   event->mods);
    if (assigned(editor, name, command, sizeof command) == 0) {
        return 0;
    }
    editor->mouse.seen = 1;
    editor->mouse.column = event->column;
    editor->mouse.row = event->row;
    editor->mouse.button = event->button;
    editor->mouse.mods = event->mods;
    editor->mouse.clicks = 1;
    editor_command(editor, command);

    return 1;
}


int
mouse_wheel_off(const struct editor *editor, const struct mouse_event *event)
{
    return editor->mouse.enabled == 0 && event->button >= 4 &&
        event->button <= 7;
}


/* ---- The clipboard ---- */

void
mouse_sync_clipboard(struct editor *editor)
{
    struct mouse *mouse = &editor->mouse;
    const struct scrap *scrap = &editor->marks.scrap;
    char *copy;

    if (mouse->hooks.own == NULL || scrap->kind == SCRAP_NONE ||
        scrap->length == 0 || scrap->length > MOUSE_SELECTION_MAX) {
        return;
    }
    if (mouse->clip_valid != 0 && mouse->clip_kind == conv_int(scrap->kind) &&
        mouse->clip_length == scrap->length &&
        memcmp(mouse->clip, scrap->bytes, scrap->length) == 0) {
        return;
    }
    copy = malloc(scrap->length);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, scrap->bytes, scrap->length);
    free(mouse->clip);
    mouse->clip = copy;
    mouse->clip_length = scrap->length;
    mouse->clip_kind = conv_int(scrap->kind);
    mouse->clip_valid = 1;
    mouse->hooks.own(mouse->hooks.context, MOUSE_CLIPBOARD, copy,
                     scrap->length);
}


void
mouse_before_key(struct editor *editor, const char *name)
{
    struct mouse *mouse = &editor->mouse;
    char command[MK_COMMAND];
    char pending[sizeof editor->keys.table.pending];
    char *bytes = NULL;
    size_t length = 0;
    int found;

    if (mouse->hooks.fetch == NULL || editor->builtin_keys != 0) {
        return;
    }

    /* The look at the key must not move the pending state of a key
     * sequence: editor_key does that when it handles the key. */
    memcpy(pending, editor->keys.table.pending, sizeof pending);
    found = assigned(editor, name, command, sizeof command);
    memcpy(editor->keys.table.pending, pending, sizeof pending);
    if (found == 0 || strncmp(command, "paste", 5) != 0 ||
        (command[5] != '\0' && command[5] != ' ')) {
        return;
    }
    if (mouse->hooks.fetch(mouse->hooks.context, MOUSE_CLIPBOARD, &bytes,
                           &length) != 0) {
        return;
    }
    if (length > 0 && (mouse->clip_valid == 0 ||
                       mouse->clip_length != length ||
                       memcmp(mouse->clip, bytes, length) != 0) &&
        scrap_set(&editor->marks.scrap, SCRAP_CHAR, bytes, length, 0, 0) ==
        SCRAP_OK) {
        free(mouse->clip);
        mouse->clip = bytes;
        mouse->clip_length = length;
        mouse->clip_kind = SCRAP_CHAR;
        mouse->clip_valid = 1;

        return;
    }
    free(bytes);
}


void
mouse_clipboard_taken(struct editor *editor)
{
    struct mouse *mouse = &editor->mouse;
    char *bytes = NULL;
    size_t length = 0;

    if (mouse->hooks.fetch == NULL ||
        mouse->hooks.fetch(mouse->hooks.context, MOUSE_CLIPBOARD, &bytes,
                           &length) != 0) {
        return;
    }
    if (length > 0 &&
        scrap_set(&editor->marks.scrap, SCRAP_CHAR, bytes, length, 0, 0) ==
        SCRAP_OK) {
        free(mouse->clip);
        mouse->clip = bytes;
        mouse->clip_length = length;
        mouse->clip_kind = SCRAP_CHAR;
        mouse->clip_valid = 1;

        return;
    }
    free(bytes);
}
