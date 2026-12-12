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
 * The mouse in the text: the commands which the default mouse actions run and
 * which the macro primitives of macro_mouse.c call, and the handler which
 * main.c gives every mouse event.  Nothing here reads a clock or a display;
 * the selections of the front end are reached through the hooks of
 * struct mouse.
 *
 * Marks.  A press of button 1 removes the mark which the mouse made (a mark
 * of the keyboard stays) and moves the cursor.  A drag makes a non-inclusive
 * mark from the place of the press to the pointer, a column mark when Ctrl or
 * Alt was down at the press.  A double click marks the word (a run of letters,
 * digits and underscores, of blanks, or of one other character) as an
 * inclusive mark and a drag after it extends by words; a triple click marks
 * the line and a drag extends by lines.  Shift with a click extends the mark,
 * or starts one at the cursor.  A drag beyond the text of the window scrolls
 * by the number of rows it is beyond, but only when the pointer moves (there
 * is no timer); beyond the sides it only holds the mark at the edge column.
 *
 * Selections.  The mark which the mouse made becomes the PRIMARY selection
 * when the button is released (and at once for a double or triple click).
 * The middle button pastes it at the pointer as characters, as one step of
 * undo, and leaves the scrap alone.  The text of the scrap is offered as the
 * CLIPBOARD after every command (mouse_sync_clipboard); when another program
 * takes the clipboard from lmsb (mouse_clipboard_taken), or owns it when a
 * key whose command is paste is pressed (mouse_before_key), its text becomes
 * the scrap, so that paste takes it.
 *
 * Keys.  Every press, double click, triple click, drag and wheel notch is a
 * key of the name mouse_key_name gives; a command assigned to it with
 * assign_to_key runs in place of the default, with the details of the event
 * available to the primitives of macro_mouse.c.  The default of a press, of
 * a drag and of a release is a command which the macros register with
 * mouse_default (macros/mouse.cb does); C only runs it.
 */

#ifndef MOUSE_TEXT_H
#define MOUSE_TEXT_H

#include "editor.h"
#include "mouse.h"

struct mouse_place {
    struct window *window;
    enum mouse_area area;
    size_t line;                /* From zero; only for MOUSE_AREA_TEXT. */
    size_t column;
};

/* What lies under a cell. */
void
mouse_locate(struct macro_editor *me, int column, int row,
             struct mouse_place *place);


/* Press of button 1: the drag of an edge, or the current window and the
 * cursor.  A mark which the mouse made is removed.  Returns nonzero if the
 * press was on an edge, a window or a cell of text. */
int
mouse_do_goto(struct macro_editor *me, int column, int row);



/* Mark the word under the cursor.  Returns zero, or nonzero if the cursor is
 * beyond the end of the line. */


/* A drag: the pointer is at a cell.  "kind" is the kind of mark to start (the
 * numbers of marks.h; zero takes the one of the press). */
void
mouse_do_drag(struct macro_editor *me, int column, int row, int kind);


/* Paste a selection (MOUSE_PRIMARY or MOUSE_CLIPBOARD) at the cursor.
 * Returns zero, or nonzero if there was none. */
int
mouse_do_paste(struct macro_editor *me, int which);


/* Make the mark the PRIMARY selection. */
void
mouse_do_publish(struct macro_editor *me);


/* The window whose title row is at the cell and which a press there takes (a
 * handle for dragging its buffer to another window), or zero. */
int
mouse_do_title(struct macro_editor *me, int column, int row);


/* A double click on an edge between windows: split a window there.  Returns
 * zero if the cell is not on an edge (or is the handle of a title), 1 if the
 * window was split, and 2 if it would have been too small. */
int
mouse_do_edge_split(struct macro_editor *me, int column, int row);


/* A title row was pressed: no edge is dragged, and the window with the number
 * becomes current. */
void
mouse_do_grab(struct macro_editor *me, int id);


/* Whether an edge is being dragged (the press was on it).  With "move" not
 * zero the edge also goes to the cell. */
int
mouse_do_edge(struct macro_editor *me, int move, int column, int row);


/* Put the cursor at the cell without removing the mark which the mouse made
 * and without dragging an edge.  Returns nonzero if a window was hit. */
int
mouse_do_place(struct macro_editor *me, int column, int row);


/* The button was released at a cell: no edge is dragged any more, and when
 * "id" is not zero the buffer of the window with that number is dropped
 * there.  Returns nonzero if a window would have been too small. */
int
mouse_do_drop(struct macro_editor *me, int id, int column, int row);


/* The handler of an event.  Returns nonzero if it was used. */
int
mouse_handle(struct editor *editor, const struct mouse_event *event);


/* A wheel notch which a key assignment takes; used before the scroll code. */
int
mouse_wheel_override(struct editor *editor, const struct mouse_event *event);


/* Whether the event is a wheel event which is dropped because the mouse is
 * off (mouse::enable false): the wheel does not scroll then. */
int
mouse_wheel_off(const struct editor *editor, const struct mouse_event *event);


/* Offer the scrap as the clipboard if it changed. */
void
mouse_sync_clipboard(struct editor *editor);


/* A key is about to be handled.  If its command is paste and another program
 * owns the clipboard (the window system only tells an owner when it loses
 * the clipboard, so a clipboard which lmsb never owned is looked at here),
 * the text of the clipboard becomes the scrap. */
void
mouse_before_key(struct editor *editor, const char *name);


/* Another program took the clipboard: its text becomes the scrap. */
void
mouse_clipboard_taken(struct editor *editor);

/* Put the cursor at the cell of a press, in its window, and keep the edge under
 * the cell for a drag.  Returns 1 if the cell is in a window, else 0. */
int
place_cursor(struct macro_editor *me, int column, int row);

/* Remember the place of the cursor as the place of a press. */
void
note_press(struct macro_editor *me);

/* The text place (from zero) of a cell of the current window while a
 * drag goes on, scrolling the window when the pointer is beyond its top
 * or bottom edge. */
void
drag_place(struct macro_editor *me, int column, int row, size_t *line,
           size_t *text_column);

#endif
