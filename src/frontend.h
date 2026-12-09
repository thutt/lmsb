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
 * The interface between the editor core and the front end.  The front end
 * is a window of the X Window System.  The core owns the contents of the
 * screen (a grid of cells, see screen.h) and asks the front end to draw
 * them.  The front end reports keys, the mouse, and changes of size.
  */

#ifndef FRONTEND_H
#define FRONTEND_H

#include "keynames.h"
#include "screen.h"

enum event_type {
    EVENT_KEY,
    EVENT_MOUSE,
    EVENT_RESIZE,
    EVENT_CLOSE,
    EVENT_SELECTION_LOST    /* Another program took the clipboard. */
};

enum mouse_action {
    MOUSE_PRESS,
    MOUSE_RELEASE,
    MOUSE_MOVE,         /* The pointer moved with a button held. */
    MOUSE_HOVER         /* The pointer came to another cell, no button held. */
};

/* Mouse buttons: 1 left, 2 middle, 3 right, 4 wheel up, 5 wheel down. */
struct key_event {
    unsigned int keycode;
    int pressed;
    int mods;
    int keypad;
    int numlock;
    char name[48];
    char text[16];
};

struct mouse_event {
    enum mouse_action action;
    int button;
    int column;
    int row;
    int mods;
    int clicks;                     /* 1 single, 2 double click, and so on. */
};

struct event {
    enum event_type type;
    struct key_event key;
    struct mouse_event mouse;
};

struct frontend;

/* A list of font family names, from fe_font_families. */
struct font_list {
    char **names;
    int count;
};


/*
 * Open the window with a screen of the given size.  The font is the first
 * family of the list which is installed, at the given size in points.
 * Returns NULL, after a message on the standard error, if that fails.
 */
struct frontend *
fe_open(int columns, int rows, const char *const *families, double size);


void
fe_close(struct frontend *fe);


/* Ring the bell of the display. */
void
fe_bell(struct frontend *fe);


/* The screen which the core writes into. */
struct screen *
fe_screen(struct frontend *fe);


/* Draw what has changed since the last call. */
void
fe_refresh(struct frontend *fe);


/*
 * Wait up to the given number of milliseconds (minus one waits for ever) for
 * an event.  Returns nonzero if one was stored.
 */
int
fe_wait_event(struct frontend *fe, struct event *event, int timeout_ms);


/*
 * Use another font, at the size in points, and draw the whole screen again
 * with it.  The window keeps its size in pixels, so the number of columns
 * and rows of the screen may change; the core must look at the screen again.
 * Returns zero on success, and nonzero (and nothing changes) if the font
 * cannot be opened.
 */
int
fe_set_font(struct frontend *fe, const char *family, double size);


/*
 * Use a color table and the roles of the cells (screen_colors in screen.h)
 * and draw the whole screen again.  The front end keeps the pointers.
 */
void
fe_set_colors(struct frontend *fe, const struct screen_colors *colors);


/* The most descriptors which fe_set_wait_fds takes. */
#define FE_WAIT_MAX 32

/*
 * Descriptors (of pseudo terminals) which fe_wait_event waits for as well as
 * the display: when one of them has data and the display has none,
 * fe_wait_event returns zero at once, so that the caller reads them.  The
 * list is replaced by every call; none (count zero) is the default.
 */
void
fe_set_wait_fds(struct frontend *fe, const int *fds, size_t count);


const char *
fe_font_family(const struct frontend *fe);


double
fe_font_size(const struct frontend *fe);


/*
 * List the installed font families, sorted.  Only fonts of fixed pitch are
 * listed unless "all" is nonzero.  Free the list with fe_free_font_list.
 */
int
fe_font_families(struct font_list *list, int all);


void
fe_free_font_list(struct font_list *list);

/*
 * The selections of the X Window System (worklist C12).  "which" is 0 for
 * PRIMARY and 1 for CLIPBOARD (mouse.h).  fe_selection_own makes the window
 * the owner of the selection, offering a copy of the bytes (UTF8_STRING,
 * STRING, TEXT and TARGETS; no INCR, so at most MOUSE_SELECTION_MAX bytes,
 * more is not offered).  fe_selection_fetch asks the owner for the text; the
 * result is zero and the bytes (from malloc) in *bytes, or nonzero if there is
 * no owner, the owner does not answer in half a second, or the text is too
 * large (INCR).  When the window itself owns the selection the answer is its
 * own bytes.  The event EVENT_SELECTION_LOST is given when the clipboard
 * goes to another program (mouse.button holds 1).
 */
void
fe_selection_own(struct frontend *fe, int which, const char *bytes,
                 size_t length);


int
fe_selection_fetch(struct frontend *fe, int which, char **bytes,
                   size_t *length);


/* The time in milliseconds within which a second press is a double click
 * (400 at first; the setting mouse::double_click_ms). */
void
fe_set_double_click_ms(struct frontend *fe, unsigned long milliseconds);

#endif
