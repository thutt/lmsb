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
 * Unit test of the names of keys.
  */

#include "check.h"
#include "keynames.h"

#include <X11/keysym.h>

static void
expect(unsigned long base, int mods, int numlock, const char *text,
       const char *wanted)
{
    char name[48];

    key_name(base, mods, numlock, text, name, sizeof name);
    CHECK_TEXT(name, wanted);
}


int
main(void)
{
    /* The cursor and edit keys, with and without modifiers. */
    expect(XK_Left, 0, 0, "", "Left");
    expect(XK_Prior, MOD_CTRL, 0, "", "Ctrl-PgUp");
    expect(XK_Next, MOD_SHIFT | MOD_CTRL | MOD_ALT, 0, "",
           "Shift-Ctrl-Alt-PgDn");
    expect(XK_Insert, 0, 0, "", "Ins");
    expect(XK_Delete, MOD_ALT, 0, "", "Alt-Del");
    expect(XK_BackSpace, MOD_CTRL, 0, "\x08", "Ctrl-Backspace");
    expect(XK_Tab, MOD_SHIFT, 0, "", "Shift-Tab");
    expect(XK_Return, MOD_CTRL, 0, "\r", "Ctrl-Enter");
    expect(XK_F10, MOD_ALT, 0, "", "Alt-F10");
    expect(XK_F1, 0, 0, "", "F1");

    /* Letters and digits are lower case in a name, and a character which is
     * typed with no Ctrl and no Alt names itself. */
    expect(XK_a, MOD_ALT, 0, "a", "Alt-a");
    expect(XK_b, MOD_CTRL, 0, "\x02", "Ctrl-b");
    expect(XK_0, MOD_ALT, 0, "0", "Alt-0");
    expect(XK_a, 0, 0, "a", "a");
    expect(XK_a, MOD_SHIFT, 0, "A", "A");
    expect(XK_minus, MOD_ALT, 0, "-", "Alt-minus");
    expect(XK_minus, MOD_CTRL, 0, "\x1f", "Ctrl-minus");
    expect(XK_space, 0, 0, " ", "space");

    /* The keypad is a set of keys of its own. */
    expect(XK_KP_Home, 0, 0, "", "Keypad-Home");
    expect(XK_KP_Up, MOD_CTRL, 0, "", "Ctrl-Keypad-Up");
    expect(XK_KP_Home, 0, 1, "7", "Keypad-7");
    expect(XK_KP_Begin, 0, 0, "", "Keypad-Center");
    expect(XK_KP_Begin, 0, 1, "5", "Keypad-5");
    expect(XK_KP_Delete, 0, 1, ".", "Keypad-period");
    expect(XK_KP_Add, 0, 0, "+", "Keypad-plus");
    expect(XK_KP_Subtract, MOD_ALT, 1, "-", "Alt-Keypad-minus");
    expect(XK_KP_Multiply, 0, 0, "*", "Keypad-star");
    expect(XK_KP_Enter, 0, 0, "\r", "Keypad-Enter");

    CHECK(key_is_keypad(XK_KP_Home));
    CHECK(key_is_keypad(XK_KP_9));
    CHECK(!key_is_keypad(XK_Home));
    CHECK(!key_is_keypad(XK_a));

    if (failures != 0) {
        printf("%d checks failed\n", failures);
    }

    return failures != 0;
}
