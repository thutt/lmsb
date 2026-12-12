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
 * The mouse of lmsb, the part which needs no editor (the design is in
 * editor/mouse-design.txt).  Three things live here.
 *
 * Clicks.  mouse_click_count numbers the presses of a button: a press of the
 * same button in the same cell within a time of the one before counts one
 * more, up to three; the press after a triple click starts again at one.  The
 * module never reads a clock: the caller gives the time of each press in
 * milliseconds and the window of time (the setting mouse::double_click_ms).
 *
 * Names.  A mouse action is a key for the key tables.  mouse_key_name writes
 * its name: Mouse-1, Double-1, Triple-1, Drag-1 (and the same for the buttons
 * 2 and 3) and Wheel-up, Wheel-down, Wheel-left and Wheel-right, with the
 * modifiers in front in the order of keynames.h: Shift-Ctrl-Alt-Drag-1.
 *
 * The state machine.  mouse_step takes the events of the front end one by
 * one and says what happened: a press (single, double or triple), a drag
 * (the pointer entered another cell while a button is held), the release, or
 * a wheel notch.  A second button pressed while one is held is ignored.  The
 * drag belongs to the button which was pressed and takes the modifiers of the
 * press.  The module also keeps what the last event was, for the macros.
 */

#ifndef MOUSE_H
#define MOUSE_H

#include "frontend.h"

#include <stddef.h>

#define MOUSE_CLICK_MAX 3
#define MOUSE_NAME 48
#define MOUSE_DOUBLE_DEFAULT_MS 400

/* The commands which handle a press, a drag and a release when no key is
 * assigned to them (mouse_default). */
#define MOUSE_DEFAULT_PRESS 0
#define MOUSE_DEFAULT_DRAG 1
#define MOUSE_DEFAULT_RELEASE 2
#define MOUSE_DEFAULT_KINDS 3
#define MOUSE_COMMAND 128

/* The most bytes of a selection which is given to other programs (no INCR). */
#define MOUSE_SELECTION_MAX 256000ul

/* The place which a mouse event hit, for inq_mouse_text. */
enum mouse_area {
    MOUSE_AREA_NONE,
    MOUSE_AREA_TEXT,
    MOUSE_AREA_TITLE,
    MOUSE_AREA_BORDER,
    MOUSE_AREA_BAR,
    MOUSE_AREA_STATUS
};

enum mouse_kind {
    MOUSE_KIND_PRESS,
    MOUSE_KIND_DOUBLE,
    MOUSE_KIND_TRIPLE,
    MOUSE_KIND_DRAG,
    MOUSE_KIND_WHEEL
};

enum mouse_step_kind {
    MOUSE_STEP_NONE,
    MOUSE_STEP_PRESS,
    MOUSE_STEP_DRAG,
    MOUSE_STEP_RELEASE,
    MOUSE_STEP_WHEEL
};

struct mouse_clicks {
    unsigned long time;
    int button;
    int column;
    int row;
    int count;
};

struct mouse_step {
    enum mouse_step_kind kind;
    int button;
    int mods;
    int clicks;
    int column;
    int row;
    char name[MOUSE_NAME];      /* The key name; "" for a release. */
};

/* The functions of the selection owned by the front end. */
#define MOUSE_PRIMARY 0
#define MOUSE_CLIPBOARD 1

/*
 * The selections.  "own" makes the program the owner of a selection with
 * these bytes; "fetch" asks the owner for the bytes (from malloc, to be
 * freed) and returns zero on success.  Tests give their own.
 */
struct mouse_hooks {
    void *context;
    void (*own)(void *context, int which, const char *bytes, size_t length);
    int (*fetch)(void *context, int which, char **bytes, size_t *length);
};

struct window;

struct mouse {
    int down;                   /* The button held, or zero. */
    int dragging;
    int press_column;           /* The cell of the press. */
    int press_row;
    int press_mods;
    int press_clicks;
    int drag_column;            /* The last cell reported as a drag. */
    int drag_row;

    /* What the last event was, for the macros (inq_mouse). */
    int seen;
    int column;
    int row;
    int button;
    int clicks;
    int mods;
    enum mouse_area area;

    /* The text place of the press, for the marks which the mouse makes. */
    size_t press_line;
    size_t press_text_column;
    size_t word_first;          /* The columns of the word of a double click. */
    size_t word_last;
    int made;                   /* The mark is one which the mouse made. */
    struct window *edge;        /* The edge which is being dragged. */

    struct mouse_hooks hooks;
    int enabled;
    char defaults[MOUSE_DEFAULT_KINDS][MOUSE_COMMAND];

    /* The scrap as it was when the clipboard was last given out. */
    char *clip;
    size_t clip_length;
    int clip_kind;
    int clip_valid;
};


void
mouse_init(struct mouse *mouse);


void
mouse_free(struct mouse *mouse);


/*
 * Count a press (see the top).  Returns the number of the click, 1 to
 * MOUSE_CLICK_MAX.  Times are milliseconds and may wrap at 2^32.
 */
int
mouse_click_count(struct mouse_clicks *clicks, int button, int column,
                  int row, unsigned long time, unsigned long window_ms);


/* Write the key name of a mouse action; "" if the button is not valid for
 * the kind (the buttons are 1 to 3, and 4 to 7 for the wheel). */
void
mouse_key_name(char *name, size_t size, enum mouse_kind kind, int button,
               int mods);


/*
 * The number of lines which one notch of the wheel scrolls in lists, menus
 * and dialogs (the setting mouse::wheel_lines, 3 at first, 1 to 20).  The
 * window of the editor takes the setting through scrollbar.h.
 */
void
mouse_set_wheel_lines(int lines);


int
mouse_wheel_lines(void);


/*
 * Whether the wheel scrolls in lists, menus and dialogs: it does not while
 * the setting mouse::enable is false (main.c sets it with the other mouse
 * settings; true at first).
 */
void
mouse_set_wheel_enabled(int enabled);


int
mouse_wheel_enabled(void);


/* Feed an event to the state machine.  Returns nonzero if the step is
 * something to act on (anything but MOUSE_STEP_NONE). */
int
mouse_step(struct mouse *mouse, const struct mouse_event *event,
           struct mouse_step *step);

#endif
