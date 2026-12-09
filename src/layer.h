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
 * Layers: a rectangle of character cells with contents of its own, which is
 * composed over the screen.  Menus, dialogs and the prompt draw into layers;
 * the front end draws the composition.  Nothing here knows the window
 * system: a layer is a struct screen (screen.h) of its own with a place, so
 * that screen_text, screen_fill and the other functions of the screen draw
 * into it.
 *
 * A stack of layers holds the layers which are open; the top one is modal and
 * gets every key and mouse event.  The stack does not own the layers: the
 * object which made a layer (a menu, a dialog) frees it.  The interface that
 * main.c uses is small:
 *
 *   layer_stack_compose (stack, screen)   draw all layers over the screen;
 *   layer_stack_event (stack, event)      give a key, mouse or close event to
 *                                         the top layer;
 *   layer_host_run (host, layer)          open a layer and wait until it is
 *                                         finished (a macro waits for a
 *                                         dialog this way).
 *
 * The whole design is in docs/DIALOG-DESIGN.txt.
 */

#ifndef LAYER_H
#define LAYER_H

#include "colors.h"
#include "screen.h"

#include <stddef.h>
#include <stdint.h>

#define LAYER_STACK_MAX 16

/*
 * The colours of menus, dialogs and the prompt: palette numbers of the roles
 * of the color scheme (colors.h), so that a scheme changes them.  The text of
 * a dialog and of a menu has the roles dialog and menu, a chosen item the
 * role selected, the hot key letters the role hotkey, items which cannot be
 * chosen the role disabled, the input fields and lists the role text, an
 * error of a dialog the role error and the prompt row the role message.
 */
#define LAYER_TEXT_FG COLOR_FG(ROLE_DIALOG)
#define LAYER_TEXT_BG COLOR_BG(ROLE_DIALOG)
#define LAYER_MENU_FG COLOR_FG(ROLE_MENU)
#define LAYER_MENU_BG COLOR_BG(ROLE_MENU)
#define LAYER_SELECT_FG COLOR_FG(ROLE_SELECTED)
#define LAYER_SELECT_BG COLOR_BG(ROLE_SELECTED)
#define LAYER_DISABLED_FG COLOR_FG(ROLE_DISABLED)
#define LAYER_HOT_FG COLOR_FG(ROLE_HOTKEY)
#define LAYER_FIELD_FG COLOR_FG(ROLE_TEXT)
#define LAYER_FIELD_BG COLOR_BG(ROLE_TEXT)
#define LAYER_FOCUS_FG COLOR_FG(ROLE_SELECTED)
#define LAYER_FOCUS_BG COLOR_BG(ROLE_SELECTED)
#define LAYER_ERROR_FG COLOR_FG(ROLE_ERROR)
#define LAYER_PROMPT_FG COLOR_FG(ROLE_MESSAGE)
#define LAYER_PROMPT_BG COLOR_BG(ROLE_MESSAGE)

/* A cell with this character lets the screen below show through. */
#define LAYER_TRANSPARENT 0x7fffffffu

enum layer_event_type {
    LAYER_EVENT_KEY,
    LAYER_EVENT_MOUSE,
    LAYER_EVENT_CLOSE
};

enum layer_mouse_action {
    LAYER_PRESS,
    LAYER_RELEASE,
    LAYER_MOVE,         /* The pointer moved with a button held. */
    LAYER_HOVER         /* The pointer came to another cell, no button held;
                         * only a layer with "hover" set hears of it. */
};

/*
 * An event for a layer.  A key is its name (keynames.h) and the text it
 * makes (UTF-8); the modifiers are the MOD_ bits of keynames.h.  A mouse
 * event has the button (1 left, 2 middle, 3 right, 4 wheel up, 5 wheel down,
 * 0 for a move with no button) and the place on the SCREEN, in cells.
 */
struct layer_event {
    enum layer_event_type type;
    char name[48];
    char text[16];
    int mods;
    enum layer_mouse_action action;
    int button;
    int column;
    int row;
    int clicks;             /* A press: 1 single, 2 double click. */
};

struct layer;
struct layer_stack;

/*
 * What a layer does.  "key" and "mouse" are called for the top layer of a
 * stack; a mouse event is given even when it lies outside the layer.  "close"
 * is called for the event that asks the program to close; with none, the
 * layer is finished.  "release" frees what "data" holds; it is called by
 * layer_free.  Any of them may be NULL.
 */
struct layer_ops {
    void (*key)(struct layer *layer, const struct layer_event *event);
    void (*mouse)(struct layer *layer, const struct layer_event *event);
    void (*close)(struct layer *layer);
    void (*release)(struct layer *layer);
};

struct layer {
    struct screen *surface;
    int x;
    int y;
    const struct layer_ops *ops;
    void *data;
    struct layer_stack *stack;
    int finished;
    int hover;      /* Nonzero: the layer hears of the pointer hovering. */
};

struct layer_stack {
    struct layer *layers[LAYER_STACK_MAX];
    int count;
};

/*
 * The front end of a program which waits for layers.  "next_event" draws
 * what is needed, waits for the next event and stores it; it returns zero
 * when there will be no more (the layer is then cancelled).  "size" gives the
 * size of the screen in cells.
 */
struct layer_host {
    struct layer_stack *stack;
    int (*next_event)(void *context, struct layer_event *event);
    void (*size)(void *context, int *columns, int *rows);
    void *context;
};


/* The number of cells which the UTF-8 text takes: two for a character of
 * East Asian width, none for a combining mark, one for every other. */
int
layer_text_width(const char *text);


/* Whether the key name is the plain name or the name of the same key of the
 * keypad ("Left" and "Keypad-Left"). */
int
layer_key_is(const char *name, const char *plain);


/* A hot key is compared in lower case (the letters of ASCII only). */
uint32_t
layer_fold(uint32_t code);


/*
 * The palette which the numbers of the cells mean, so that the code which
 * draws a chosen item can tell whether the colors of the role selected show
 * it (a scheme may give the text the very color of the selection).  The
 * program sets it when the scheme changes; with none, only equal numbers are
 * taken to look alike.
 */
void
layer_set_palette(const struct rgb *palette);


/* The palette which layer_set_palette gave, or NULL when there is none. */
const struct rgb *
layer_palette(void);


/*
 * The color table of the scheme (256 colors, item C175), which the color
 * selector shows.  The program sets it when the scheme changes; with none the
 * selector shows the palette.
 */
void
layer_set_table(const struct rgb *table);


/* The table which layer_set_table gave, or NULL when there is none. */
const struct rgb *
layer_table(void);


/*
 * The colors of a chosen item of a list or a menu.  They are the colors
 * "selected" of the scheme, unless the background of those hardly differs
 * from the background of the other items (the contrast ratio is under 1.5):
 * then the item is drawn with the colors of the others turned round, so that
 * the chosen item can always be seen.
 */
void
layer_highlight(uint8_t selected_fg, uint8_t selected_bg, uint8_t plain_fg,
                uint8_t plain_bg, uint8_t *fg, uint8_t *bg);


/*
 * Read a label which has a hot key: "&" marks the hot key (the character
 * after it), and "&&" is an ampersand.  The label without the marks is
 * written to "label"; "hot_offset" is the number of the character of the hot
 * key in it (or minus one), and "hot" the key in lower case (or zero).
 * Returns nonzero if the label is empty or does not fit in "size" bytes.
 */
int
layer_parse_label(const char *text, char *label, size_t size, int *hot_offset,
                  uint32_t *hot);


/* Make a layer of blank cells (black on grey) at the place of the screen.
 * Returns NULL if the size is not at least one cell or memory is short. */
struct layer *
layer_new(int x, int y, int width, int height, const struct layer_ops *ops,
          void *data);


/* Free the layer: its "release" function runs first. */
void
layer_free(struct layer *layer);


void
layer_move(struct layer *layer, int x, int y);


/* Whether the place on the screen lies inside the layer. */
int
layer_contains(const struct layer *layer, int column, int row);


/* Make every cell see-through, so that the screen shows. */
void
layer_make_transparent(struct layer *layer);


void
layer_stack_init(struct layer_stack *stack);


/* Put a layer on top.  Returns nonzero if the stack is full or the layer is
 * on it already. */
int
layer_stack_push(struct layer_stack *stack, struct layer *layer);


/* Take the layer off the stack, wherever it is.  It is not freed. */
void
layer_stack_remove(struct layer_stack *stack, const struct layer *layer);


struct layer *
layer_stack_top(const struct layer_stack *stack);


/* Draw all layers, the lowest first, over the screen. */
void
layer_stack_compose(const struct layer_stack *stack, struct screen *screen);


/*
 * Give the event to the top layer, and then take every layer which is
 * finished off the stack.  Returns nonzero if a layer took the event, and
 * zero if the stack was empty: the caller then handles it.
 */
int
layer_stack_event(struct layer_stack *stack, const struct layer_event *event);


/* Take the finished layers off the stack. */
void
layer_stack_reap(struct layer_stack *stack);


/*
 * Put the layer on the stack of the host and give it the events until it is
 * finished, then take it off.  If the host has no more events, the layer is
 * finished (the object which made it reads that as a cancel).  Returns zero
 * if the layer ran, and nonzero if it could not be put on the stack.
 */
int
layer_host_run(const struct layer_host *host, struct layer *layer);


/* The size of the screen of the host. */
void
layer_host_size(const struct layer_host *host, int *columns, int *rows);

#endif
