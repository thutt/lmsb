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
 * Pop-up menus: a title, entries with a hot key, separators, entries which
 * are disabled, and sub-menus.  A menu is described by text, one entry on
 * each line (see menu_parse), and is shown in a layer (layer.h): the keys
 * (cursor keys, Home, End, Page Up, Page Down, Enter, Esc, the hot key, Right
 * and Left for a sub-menu) and the mouse (a click on an entry, a click
 * outside which closes the menu, the wheel which scrolls) are handled when
 * the layer is the top of a stack.  The menu needs no display.
 *
 * The result of a menu is the number of the LINE of the chosen entry in the
 * text (counting from 1; separators and entries with sub-menus count), or
 * zero if the person gave up.
 */

#ifndef MENU_H
#define MENU_H

#include "layer.h"

#include <stddef.h>
#include <stdint.h>

#define MENU_LABEL 64
#define MENU_ITEMS_MAX 256

struct menu_item {
    char label[MENU_LABEL];
    uint32_t hot;           /* The hot key in lower case, or zero. */
    int hot_offset;         /* The character of the label, or minus one. */
    int separator;
    int disabled;
    int depth;
    int line;
    int has_children;
};

struct menu_def {
    struct menu_item *items;
    size_t count;
};

struct menu;

typedef void (*menu_done_function)(void *context, struct menu *menu);


/*
 * Read the text of a menu.  Every line is an entry.  Two blanks of
 * indentation for each level make a sub-menu of the entry above.  "-" is a
 * separator.  A "~" in front of the label disables the entry.  In the label
 * "&" marks the hot key (the character after it), and "&&" is an ampersand.
 * Returns zero, or nonzero with "error" set to "line N: what is wrong".
 */
int
menu_parse(const char *text, struct menu_def *def, char *error, size_t size);


/*
 * Make a menu of plain labels, one for each string, with no marks (a label
 * may hold "&" or start with "~"), no hot key, no separators and no
 * sub-menus.  The line of an entry is its place in the array, from 1.  A
 * label which is too long is cut, and at most MENU_ITEMS_MAX entries are
 * taken.  Returns nonzero if memory is short or there is no string.
 */
int
menu_def_from_strings(char *const *labels, size_t count,
                      struct menu_def *def);


void
menu_def_free(struct menu_def *def);


/*
 * Make a menu for the definition, which must stay as long as the menu.  The
 * screen has the given size.  The top left corner is at (x, y), moved inside
 * the screen if need be; a negative x or y puts the menu in the middle.  The
 * menu is not on a stack yet: push menu_layer (menu) on one.  Returns NULL if
 * memory is short or the definition has no entries.
 */
struct menu *
menu_new(const struct menu_def *def, const char *title, int columns, int rows,
         int x, int y);


/* Free the menu, with the sub-menus it has opened. */
void
menu_free(struct menu *menu);


struct layer *
menu_layer(const struct menu *menu);


/* Whether the person has chosen an entry or closed the menu. */
int
menu_done(const struct menu *menu);


/* The line of the entry which was chosen, or zero for none. */
int
menu_result(const struct menu *menu);


/* The line of the entry which is highlighted, or zero for none. */
int
menu_selected_line(const struct menu *menu);


/* The function is called once when the menu is done (also for a sub-menu). */
void
menu_set_done(struct menu *menu, menu_done_function function, void *context);


/* Move the menu so that its top left corner is at (x, y), inside the screen. */
void
menu_place(struct menu *menu, int x, int y);

#endif
