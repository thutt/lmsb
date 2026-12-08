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

#include "keynames.h"
#include "conv.h"
#include "unused.h"

#include <X11/keysym.h>
#include <stdio.h>
#include <string.h>

struct entry {
    unsigned long sym;
    const char *name;
};

static const struct entry named_keys[] = {
    {XK_Left, "Left"}, {XK_Right, "Right"}, {XK_Up, "Up"},
    {XK_Down, "Down"}, {XK_Home, "Home"}, {XK_End, "End"},
    {XK_Prior, "PgUp"}, {XK_Next, "PgDn"}, {XK_Insert, "Ins"},
    {XK_Delete, "Del"}, {XK_BackSpace, "Backspace"}, {XK_Tab, "Tab"},
    {XK_ISO_Left_Tab, "Tab"}, {XK_Return, "Enter"}, {XK_Escape, "Esc"},
    {XK_space, "space"}, {XK_Pause, "Pause"}, {XK_Print, "PrtSc"},
    {XK_Menu, "Menu"}, {XK_Scroll_Lock, "ScrollLock"},
    {XK_minus, "minus"}, {XK_equal, "equal"}, {XK_comma, "comma"},
    {XK_period, "period"}, {XK_slash, "slash"},
    {XK_backslash, "backslash"}, {XK_semicolon, "semicolon"},
    {XK_apostrophe, "apostrophe"}, {XK_grave, "grave"},
    {XK_bracketleft, "bracketleft"}, {XK_bracketright, "bracketright"}
};

/* The keypad keys which have a cursor or edit meaning when NumLock is off. */
static const struct entry keypad_cursor[] = {
    {XK_KP_Home, "Home"}, {XK_KP_Up, "Up"}, {XK_KP_Prior, "PgUp"},
    {XK_KP_Left, "Left"}, {XK_KP_Begin, "Center"}, {XK_KP_Right, "Right"},
    {XK_KP_End, "End"}, {XK_KP_Down, "Down"}, {XK_KP_Next, "PgDn"},
    {XK_KP_Insert, "Ins"}, {XK_KP_Delete, "Del"}
};

/*
 * The meaning of the keypad keys with NumLock on.  The table is keyed by the
 * keysym which the keycode has with NumLock off, which is what the front end
 * passes as the base of the key.
 */
static const struct entry keypad_number[] = {
    {XK_KP_Insert, "0"}, {XK_KP_End, "1"}, {XK_KP_Down, "2"},
    {XK_KP_Next, "3"}, {XK_KP_Left, "4"}, {XK_KP_Begin, "5"},
    {XK_KP_Right, "6"}, {XK_KP_Home, "7"}, {XK_KP_Up, "8"},
    {XK_KP_Prior, "9"}, {XK_KP_Delete, "period"}
};

/* The keypad keys which do not depend on NumLock. */
static const struct entry keypad_fixed[] = {
    {XK_KP_Enter, "Enter"}, {XK_KP_Add, "plus"}, {XK_KP_Subtract, "minus"},
    {XK_KP_Multiply, "star"}, {XK_KP_Divide, "slash"},
    {XK_KP_Equal, "equal"}
};

#define COUNT(table) (sizeof (table) / sizeof (table)[0])


static const char *
lookup(const struct entry *table, size_t count, unsigned long sym)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (table[i].sym == sym) {
            return table[i].name;
        }
    }

    return NULL;
}


int
key_is_keypad(unsigned long base)
{
    return base >= XK_KP_Space && base <= XK_KP_9;
}


/* The name of the key itself, without modifiers.  Returns NULL if unknown. */
static const char *
base_name(unsigned long base, int numlock, char *buffer, size_t size)
{
    const char *found;

    if (key_is_keypad(base)) {
        found = lookup(keypad_fixed, COUNT(keypad_fixed), base);
        if (found == NULL) {
            if (numlock != 0) {
                found = lookup(keypad_number, COUNT(keypad_number), base);
            } else {
                found = lookup(keypad_cursor, COUNT(keypad_cursor), base);
            }
        }
        if (found == NULL) {
            return NULL;
        }
        snprintf(buffer, size, "Keypad-%s", found);

        return buffer;
    }
    if (base >= XK_F1 && base <= XK_F12) {
        snprintf(buffer, size, "F%lu", base - XK_F1 + 1);

        return buffer;
    }
    if ((base >= XK_a && base <= XK_z) || (base >= XK_0 && base <= XK_9)) {
        snprintf(buffer, size, "%c", conv_uint_to_int(base));

        return buffer;
    }

    return lookup(named_keys, COUNT(named_keys), base);
}


void
key_name(unsigned long base, int mods, int numlock, const char *text,
         char *name, size_t size)
{
    char buffer[32];
    const char *plain;
    int length;

    /* A printable character, typed without Ctrl or Alt, is its own name. */
    if ((mods & (MOD_CTRL | MOD_ALT)) == 0 && text[0] != '\0' &&
        (text[0] & 0xff) > ' ' && (text[0] & 0xff) != 0x7f &&
        !key_is_keypad(base)) {
        snprintf(name, size, "%s", text);

        return;
    }

    plain = base_name(base, numlock, buffer, sizeof buffer);
    if (plain == NULL) {
        snprintf(name, size, "key-0x%lx", base);

        return;
    }
    length = snprintf(name, size, "%s%s%s%s",
                      (mods & MOD_SHIFT) != 0 ? "Shift-" : "",
                      (mods & MOD_CTRL) != 0 ? "Ctrl-" : "",
                      (mods & MOD_ALT) != 0 ? "Alt-" : "", plain);
    LMSB_UNUSED(length);
}
