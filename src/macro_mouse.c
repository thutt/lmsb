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

/* The primitives for the mouse.  See macro_mouse.h. */

#define _POSIX_C_SOURCE 200809L

#include "macro_mouse.h"

#include "macro_edit.h"
#include "mouse_text.h"
#include "marks.h"
#include "conv.h"
#include "windraw.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* A cell number of the language (from one) as an int, or -1. */
static int
cell_of(int64_t value)
{
    return value < 1 || value > INT_MAX ? -1 : conv_int(value) - 1;
}


/* inq_mouse (out column, out row, out button, out clicks, out mods): the
 * cell (from one) of the last mouse event, its button (4 to 7 for the wheel),
 * the number of the click, and the modifiers (1 Shift, 2 Ctrl, 4 Alt).  For
 * a drag the button is the one which is held.  Returns 1 if there was an
 * event. */
static int
prim_inq_mouse(struct macro_call *call)
{
    const struct mouse *mouse = editor_of(call)->mouse;

    if (macro_out_int(call, 0, mouse->column + 1) != 0 ||
        macro_out_int(call, 1, mouse->row + 1) != 0 ||
        macro_out_int(call, 2, mouse->button) != 0 ||
        macro_out_int(call, 3, mouse->clicks) != 0 ||
        macro_out_int(call, 4, mouse->mods) != 0) {
        return 1;
    }

    return macro_return_bool(call, mouse->seen != 0);
}


/* inq_mouse_state (out down, out dragging, out column, out row, out clicks,
 * out mods): the state of the click machine.  down is the button which is
 * held (1 to 3) or 0; dragging is 1 while a button is held and the pointer
 * has left the cell of the press; column and row (from one) are the cell
 * of the press, clicks its number (1 to 3) and mods its modifiers (1
 * Shift, 2 Ctrl, 4 Alt).  Returns 1 while a button is held, else 0; the
 * place, the number and the modifiers of the last press stay after the
 * release. */
static int
prim_inq_mouse_state(struct macro_call *call)
{
    const struct mouse *mouse = editor_of(call)->mouse;

    if (macro_out_int(call, 0, mouse->down) != 0 ||
        macro_out_int(call, 1,
                      mouse->down != 0 && mouse->dragging != 0) != 0 ||
        macro_out_int(call, 2, mouse->press_column + 1) != 0 ||
        macro_out_int(call, 3, mouse->press_row + 1) != 0 ||
        macro_out_int(call, 4, mouse->press_clicks) != 0 ||
        macro_out_int(call, 5, mouse->press_mods) != 0) {
        return 1;
    }

    return macro_return_int(call, mouse->down != 0);
}


/* inq_mouse_text (out line, out column): the text place of the last event
 * (zero when it was not on text).  Returns what the event hit: 0 nothing,
 * 1 text, 2 a title row, 3 a border, 4 a scroll bar, 5 the status row. */
static int
prim_inq_mouse_text(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct mouse_place place;
    int64_t line = 0;
    int64_t column = 0;

    mouse_locate(me, me->mouse->column, me->mouse->row, &place);
    if (place.area == MOUSE_AREA_TEXT) {
        line = conv_i64(place.line) + 1;
        column = conv_i64(place.column) + 1;
    }
    if (macro_out_int(call, 0, line) != 0 ||
        macro_out_int(call, 1, column) != 0) {
        return 1;
    }

    return macro_return_int(call, place.area);
}


/* The primitive inq_mouse_window () gives the number of the window under the
 * last event, or 0 when there is none or a zoom shows one window only. */
static int
prim_inq_mouse_window(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct mouse_place place;

    if (me->windows == NULL || me->windows->zoomed != NULL) {
        return macro_return_int(call, 0);
    }
    mouse_locate(me, me->mouse->column, me->mouse->row, &place);
    if (place.window == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, place.window->id);
}


/* mouse_raise_made (): remove the mark when the mouse made it, as a press
 * does before it puts the cursor.  Returns 1. */
static int
prim_mouse_raise_made(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);

    if (me->mouse->made != 0) {
        marks_raise(&me->marks->marks);
        me->mouse->made = 0;
    }

    return macro_return_int(call, 1);
}


/* mouse_clear_edge (): no edge is dragged any more, as after a press which
 * extends a mark.  Returns 1. */
static int
prim_mouse_clear_edge(struct macro_call *call)
{
    editor_of(call)->mouse->edge = NULL;

    return macro_return_int(call, 1);
}


/* mouse_press (): put the cursor at the cell of the last event, in its
 * window, which becomes current, as a press does; the edge under the cell
 * is kept for a drag.  Returns 1 if the event was on a window, else 0. */
static int
prim_mouse_press(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);

    return macro_return_bool(call, place_cursor(me, me->mouse->column,
                                                me->mouse->row) != 0);
}


/* mouse_note_press (): remember the place of the cursor as the place of
 * a press, for a drag which extends by words.  Returns 1. */
static int
prim_mouse_note_press(struct macro_call *call)
{
    note_press(editor_of(call));

    return macro_return_int(call, 1);
}


/* mouse_set_made (made): say whether the mark is one which the mouse
 * made.  Returns 1. */
static int
prim_mouse_set_made(struct macro_call *call)
{
    editor_of(call)->mouse->made = conv_int(macro_arg_int(call, 0)) != 0;

    return macro_return_int(call, 1);
}


/* mouse_paste (which): paste a selection (1 primary, 2 clipboard) at the
 * cursor, as characters, without changing the scrap.  Returns 1, or 0 if
 * there is none. */
static int
prim_mouse_paste(struct macro_call *call)
{
    int64_t which = macro_arg_int(call, 0);

    if (which < 1 || which > 2) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, mouse_do_paste(editor_of(call),
                                                 conv_int(which) - 1) == 0);
}


/* mouse_primary (): make the marked block the primary selection.  Returns
 * 1. */
static int
prim_mouse_primary(struct macro_call *call)
{
    mouse_do_publish(editor_of(call));

    return macro_return_int(call, 1);
}


/* mouse_cell (column, row): the area under a cell (from one), as
 * inq_mouse_text returns it.  Returns the area. */
static int
prim_mouse_cell(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct mouse_place place;
    int column = cell_of(macro_arg_int(call, 0));
    int row = cell_of(macro_arg_int(call, 1));

    if (column < 0 || row < 0) {
        return macro_return_int(call, 0);
    }
    mouse_locate(me, column, row, &place);

    return macro_return_int(call, place.area);
}


/* mouse_default (kind, command): the command which handles a mouse event when
 * no key is assigned to it: kind 1 a press (single, double or triple), 2 a
 * drag, 3 a release.  An empty command takes the default away.  Returns 1, or
 * 0 for a kind which is not 1 to 3 or a command which is too long. */
static int
prim_mouse_default(struct macro_call *call)
{
    struct mouse *mouse = editor_of(call)->mouse;
    int64_t kind = macro_arg_int(call, 0);
    const char *command = macro_arg_string(call, 1);

    if (kind < 1 || kind > MOUSE_DEFAULT_KINDS ||
        strlen(command) >= MOUSE_COMMAND) {
        return macro_return_int(call, 0);
    }
    snprintf(mouse->defaults[kind - 1], MOUSE_COMMAND, "%s", command);

    return macro_return_int(call, 1);
}


/* mouse_place (): the window under the last event becomes current and the
 * cursor goes there; a mark which the mouse made stays.  Returns 1 if the
 * event was on a window. */
static int
prim_mouse_place(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);

    return macro_return_int(call, mouse_do_place(me, me->mouse->column,
                                                 me->mouse->row) != 0);
}


/* mouse_made (): 1 if the mark is one which the mouse made. */
static int
prim_mouse_made(struct macro_call *call)
{
    return macro_return_int(call, editor_of(call)->mouse->made != 0);
}


/* mouse_title (): the number of the window whose title row is under the last
 * event, or 0.  The rule of the handle is for the macros to apply, with
 * mouse_edge_at and window_title_length.  Returns that number. */
static int
prim_mouse_title(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct mouse_place place;

    if (me->windows == NULL) {
        return macro_return_int(call, 0);
    }
    mouse_locate(me, me->mouse->column, me->mouse->row, &place);
    if (place.area != MOUSE_AREA_TITLE || place.window == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, place.window->id);
}


/* mouse_edge_at (): the kind of the edge under the last event: 0 for none, 1
 * for an edge between side by side windows (a vertical edge), 2 for an edge
 * between stacked windows (a horizontal edge).  Returns that kind. */
static int
prim_mouse_edge_at(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct window *edge;

    if (me->windows == NULL) {
        return macro_return_int(call, 0);
    }
    edge = windows_edge_at(me->windows, me->mouse->column, me->mouse->row);
    if (edge == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, edge->split == WINDOW_STACKED ? 2 : 1);
}


/* window_title_length (window): the number of bytes of the title row of a
 * window, or 0 for no such window.  Returns that number. */
static int
prim_window_title_length(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct window *window = NULL;
    char title[PATH_MAX + 64];

    if (me->windows != NULL) {
        window = windows_find(me->windows,
                              conv_int(macro_arg_int(call, 0)));
    }
    if (window == NULL) {
        return macro_return_int(call, 0);
    }
    windraw_title(me->windows, window, title, sizeof title);

    return macro_return_int(call, conv_uint_to_int(strlen(title)));
}


/* inq_window_minimum (out width, out height): the smallest size of a window,
 * in columns and rows.  Returns 1. */
static int
prim_inq_window_minimum(struct macro_call *call)
{
    if (macro_out_int(call, 0, WINDOW_MIN_WIDTH) != 0 ||
        macro_out_int(call, 1, WINDOW_MIN_HEIGHT) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* window_edge_set (window, cells): the edge of the window's parent split goes
 * to a position of cells from the start of that split (the way a drag moves
 * it).  Returns 1, or 0 for no such window. */
static int
prim_window_edge_set(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    struct window *window = NULL;
    int64_t cells = macro_arg_int(call, 1);

    if (me->windows != NULL) {
        window = windows_find(me->windows,
                              conv_int(macro_arg_int(call, 0)));
    }
    if (window == NULL || window->parent == NULL || cells < 0 ||
        cells > INT_MAX) {
        return macro_return_int(call, 0);
    }
    windows_edge_set(me->windows, window->parent, conv_int(cells));

    return macro_return_int(call, 1);
}


/* mouse_grab (window): a title row was pressed: no edge is dragged and the
 * window becomes current.  Returns 1. */
static int
prim_mouse_grab(struct macro_call *call)
{
    mouse_do_grab(editor_of(call), conv_int(macro_arg_int(call, 0)));

    return macro_return_int(call, 1);
}


/* mouse_edge (move): 1 if the press was on an edge between windows, which a
 * drag moves; with move not 0 the edge goes to the last event.  Else 0. */
static int
prim_mouse_edge(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);

    return macro_return_int(call, mouse_do_edge(me,
                                                macro_arg_int(call, 0) != 0,
                                                me->mouse->column,
                                                me->mouse->row));
}


/* mouse_drag_text (out line, out column): the text place (from one) of the
 * last event while a drag goes on, as the drag of the mouse finds it; the
 * window scrolls when the pointer is beyond its edge.  Returns 1, or 0 when
 * there is no window. */
static int
prim_mouse_drag_text(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    size_t line = 0;
    size_t text_column = 0;

    if (me->windows == NULL || me->windows->current == NULL) {
        return macro_return_bool(call, false);
    }
    drag_place(me, me->mouse->column, me->mouse->row, &line,
               &text_column);
    if (macro_out_int(call, 0, conv_i64(line + 1)) != 0 ||
        macro_out_int(call, 1, conv_i64(text_column + 1)) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static int
prim_mouse_view_at(struct macro_call *call)
{
    struct macro_editor *me = editor_of(call);
    int64_t line = macro_arg_int(call, 0);
    int64_t column = macro_arg_int(call, 1);

    if (me->windows == NULL || me->windows->current == NULL ||
        line < 1 || column < 1) {
        return macro_return_bool(call, false);
    }
    view_goto(me->marks->view, conv_size(line - 1), conv_size(column - 1));

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "inq_mouse", "IIIII", prim_inq_mouse },
    { "inq_mouse_state", "IIIIII", prim_inq_mouse_state },
    { "inq_mouse_text", "II", prim_inq_mouse_text },
    { "inq_mouse_window", "", prim_inq_mouse_window },
    { "mouse_raise_made", "", prim_mouse_raise_made },
    { "mouse_press", "", prim_mouse_press },
    { "mouse_note_press", "", prim_mouse_note_press },
    { "mouse_clear_edge", "", prim_mouse_clear_edge },
    { "mouse_drag_text", "II", prim_mouse_drag_text },
    { "mouse_view_at", "ii", prim_mouse_view_at },
    { "mouse_paste", "i", prim_mouse_paste },
    { "mouse_primary", "", prim_mouse_primary },
    { "mouse_cell", "ii", prim_mouse_cell },
    { "mouse_default", "is", prim_mouse_default },
    { "mouse_place", "", prim_mouse_place },
    { "mouse_made", "", prim_mouse_made },
    { "mouse_set_made", "i", prim_mouse_set_made },
    { "mouse_title", "", prim_mouse_title },
    { "mouse_edge_at", "", prim_mouse_edge_at },
    { "window_title_length", "i", prim_window_title_length },
    { "inq_window_minimum", "II", prim_inq_window_minimum },
    { "window_edge_set", "ii", prim_window_edge_set },
    { "mouse_grab", "i", prim_mouse_grab },
    { "mouse_edge", "i", prim_mouse_edge }
};


int
macro_mouse_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
