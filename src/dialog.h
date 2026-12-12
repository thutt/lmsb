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
 * Dialog boxes: a window of controls over the screen, described by data.  The
 * controls are static text, edit fields (a string, a file name, an integer,
 * text which is not blank, or one of a list of choices), check boxes, radio
 * buttons, push buttons, list boxes with a scroll bar, color and int fields,
 * and the controls of the types which macros define by name (see
 * dialog_type_define, which draw, get keys and take clicks).  Tab and
 * Shift-Tab move from one control to the next, Space toggles, Enter presses the
 * default button, Esc cancels, Alt with the hot key of a label goes to the
 * control, and the mouse works on every control.  The dialog is drawn in a
 * layer (layer.h); it needs no display.
 *
 * The format of the description is written in docs/DIALOG-DESIGN.txt.  A
 * short example:
 *
 *     dialog 40 6 "Find"
 *     text 0 0 "&Pattern:"
 *     edit pattern 10 0 28 string ""
 *     check case 0 2 "&Match case"
 *     button ok 8 4 "OK" default
 *     button cancel 20 4 "Cancel" cancel
 *
 * After the dialog ran, dialog_button says which button ended it and the
 * values of the fields are read with dialog_get_text and dialog_get_int.
 */

#ifndef DIALOG_H
#define DIALOG_H

#include "layer.h"

#include <stddef.h>
#include <stdint.h>

#define DIALOG_NAME 32
#define DIALOG_LABEL 128
#define DIALOG_CONTROLS 128
#define DIALOG_INT_DIGITS 18

struct dialog;


/*
 * Read the description.  Returns zero and a dialog (free it with
 * dialog_free), or nonzero with "error" set to "line N: what is wrong".
 */
int
dialog_parse(const char *text, struct dialog **dialog, char *error,
             size_t size);


void
dialog_free(struct dialog *dialog);


/*
 * Make the layer of the dialog for a screen of the given size, in the middle
 * of it, and clear the result of an earlier run.  The layer belongs to the
 * dialog; push it on a stack or give it to layer_host_run.  The focus is on
 * the first control which can have it.  Returns NULL if memory is short.
 */
struct layer *
dialog_open(struct dialog *dialog, int columns, int rows);


/* Whether a button was pressed, or the dialog was cancelled. */
int
dialog_done(const struct dialog *dialog);


/* Nonzero if the dialog ended with a button which is not a cancel button. */
int
dialog_accepted(const struct dialog *dialog);


/* The name of the button which ended the dialog: the cancel button for Esc
 * (the empty string if there is none). */
const char *
dialog_button(const struct dialog *dialog);


/*
 * The value of a control as text.  An edit field and a list field give their
 * text, a check box "1" or "0", a group of radio buttons the value of the
 * button which is on, a list box the item which is selected (empty if none).
 * Returns nonzero if there is no such control or it has no value.
 */
int
dialog_get_text(const struct dialog *dialog, const char *name, char *text,
                size_t size);


/*
 * The value as a number: an integer field its number (zero if empty), a check
 * box 0 or 1, a list box, a list field and a group of radio buttons the
 * number of the item or button which is selected, counting from 1 (a list
 * box with no selection gives 0).  Returns nonzero if there is no such
 * control or it has no value.
 */
int
dialog_get_int(const struct dialog *dialog, const char *name, int64_t *value);


/* Set the value as text (the same cases as dialog_get_text; a list field, a
 * list box and a radio group need a text which is one of their items).
 * Returns nonzero if that is not possible. */
int
dialog_set_text(struct dialog *dialog, const char *name, const char *text);


/* Set the value as a number (the same cases as dialog_get_int).  Returns
 * nonzero if that is not possible. */
int
dialog_set_int(struct dialog *dialog, const char *name, int64_t value);


/* Replace the items of a list box or a list field.  The first is selected
 * (a list field keeps its text if it is among them).  Returns nonzero if the
 * control has no items or memory is short. */
int
dialog_set_items(struct dialog *dialog, const char *name,
                 char *const *items, size_t count);


/*
 * The name of the control which has the focus (after a run, the one which
 * had it when the dialog ended: a click on a defined control does not move
 * it), or
 * the empty string if the dialog has no controls.  Returns zero.
 */
int
dialog_focus_name(const struct dialog *dialog, char *text, size_t size);


/*
 * Put the focus on the control of that name in the next run of the dialog
 * (at once if it is open).  Returns nonzero if there is no such control or
 * it cannot have the focus (a text, or a defined control with no focus
 * command).
 */
int
dialog_set_focus(struct dialog *dialog, const char *name);


/*
 * The control types which macros define by name.  A control of a defined
 * type (the description keyword "control") has no look and no behaviour of
 * its own: the commands which its type names draw it, and they get its keys,
 * clicks and hovers.  The engine keeps its rectangle, its focus and one int
 * state for it.
 */

/* The kinds of call which the engine makes to a command of a control type. */
enum dialog_call {
    DIALOG_CALL_DRAW,
    DIALOG_CALL_KEY,
    DIALOG_CALL_CLICK,
    DIALOG_CALL_HOVER,
    DIALOG_CALL_FOCUS
};

/* The roles in which a command paints the text of a control. */
enum dialog_role {
    DIALOG_ROLE_TEXT,
    DIALOG_ROLE_FOCUS,
    DIALOG_ROLE_HOT,
    DIALOG_ROLE_ERROR,
    DIALOG_ROLE_MARK
};

/*
 * The function which runs a command of a control type.  The dialog is the
 * one which calls, and the name is the name of the control.  For a click or a
 * hover, x and y are the place in the control.  For a key, key is the name of
 * the key and the result is nonzero if the command took the key.  For a focus
 * call, key is the name of the control which has the focus now and x is its
 * kind: 1 for a color field, 2 for an int field and 0 for any other control.
 * The result of the other calls is ignored.
 */
struct dialog_hooks {
    void *context;
    int (*call)(void *context, const struct dialog *dialog,
                const char *command, enum dialog_call kind,
                const char *name, int x, int y, const char *key);
};

/*
 * Set the function which runs the commands of the control types, or remove
 * it (NULL).  Without it the commands are not run, and a control draws
 * nothing.
 */
void
dialog_set_hooks(const struct dialog_hooks *hooks);

/*
 * Define a control type by name, or replace the commands of a type of that
 * name.  An empty command is none; a control whose type has an empty focus
 * command cannot take the focus.  Returns zero, or nonzero if the name is
 * not valid, a command is too long, or there is no room for another type.
 */
int
dialog_type_define(const char *name, const char *draw, const char *key,
                   const char *click, const char *hover, const char *focus);

/*
 * Paint text in a control of a defined type, at a place from the top left of
 * the control, in a role.  The text is cut at the right edge of the control.
 * Returns zero, or nonzero if there is no such control or the place is not
 * in it.  The cells are changed at once; a command paints them again each
 * time the dialog is drawn.
 */
/*
 * Paint text in a control of a defined type, at a place from the top left of
 * the control, in the colors of two entries of the color table (0 to 255),
 * with the rest of the row from the place filled in the background.  A
 * negative entry is the text color of the dialog.  The text is cut at the
 * right edge of the control.  Returns zero, or nonzero if there is no such
 * control or the place is not in it.
 */
int
dialog_paint_colors(const struct dialog *dialog, const char *name, int x,
                    int y, const char *text, int foreground, int background);

int
dialog_paint(const struct dialog *dialog, const char *name, int x, int y,
             const char *text, enum dialog_role role);

/*
 * The number of items of a control, which is zero when the control has none
 * or does not exist.
 */
size_t
dialog_item_count(const struct dialog *dialog, const char *name);

/*
 * The item of a control with the given index, or NULL when there is none.
 */
const char *
dialog_item_text(const struct dialog *dialog, const char *name, size_t index);

/*
 * The width and the height of a control in cells.  Returns zero, or nonzero
 * if there is no such control.
 */
int
dialog_control_size(const struct dialog *dialog, const char *name, int *width,
                    int *height);

/*
 * The int state of a control (zero when it is made).  Returns zero, or
 * nonzero if there is no such control.
 */
int
dialog_state_get(const struct dialog *dialog, const char *name,
                 int64_t *value);

/*
 * Set the int state of a control.  Returns zero, or nonzero if there is no
 * such control.
 */
int
dialog_state_set(struct dialog *dialog, const char *name, int64_t value);

/*
 * Draw the palette of the 256 colors in a control of a defined type: the
 * cells start at a place (left and top) counted from the top left of the
 * control, the cursor is at the number given (0 to 255), and the control is
 * the palette of the colors which the front end paints.  The control must hold
 * 32 by 16 cells from that place.  Returns zero, or nonzero if there is no such
 * control or the place does not fit.  Only while the dialog is drawn.
 */
int
dialog_palette(const struct dialog *dialog, const char *name, int cursor,
               int left, int top);

/*
 * The name of the field which a palette sets: the focused field if it takes a
 * color, else the field which had the focus last.  The name is empty if no
 * field takes a color.  Returns zero.
 */
int
dialog_target_name(const struct dialog *dialog, char *text, size_t size);

/*
 * The caption of a field: the text of the label to its left, without the hot
 * key mark and the colon.  Returns zero, or nonzero if there is no such field.
 */
int
dialog_caption_of(const struct dialog *dialog, const char *name, char *text,
                  size_t size);

/*
 * The number of a color or int field, or minus one for a field which holds no
 * number from 0 to 255 or a control which is no field.  Returns zero, or
 * nonzero if there is no such control.
 */
int
dialog_color_of(const struct dialog *dialog, const char *name, int64_t *value);

/*
 * The kind of a control which may be a field of a palette: 1 for a color field,
 * 2 for an int field and 0 for any other control.  Returns minus one if there
 * is no such control.
 */
int
dialog_field_kind(const struct dialog *dialog, const char *name);

#endif
