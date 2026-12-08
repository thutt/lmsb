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
 * Brief names a key by its modifiers and its place on the keyboard: Alt-F10,
 * Ctrl-PgUp, Alt-minus, Keypad-Up, Keypad-minus.  This module makes such a
 * name from what the X server reports.
  */

#ifndef KEYNAMES_H
#define KEYNAMES_H

#include <stddef.h>

#define MOD_SHIFT 1
#define MOD_CTRL 2
#define MOD_ALT 4

/*
 * Write the name of a key.
 *
 *   base     the keysym which the keycode has with no modifier and with
 *            NumLock off, as XkbKeycodeToKeysym gives it for level zero.
 *            The keycode, not the character, says which key it is, so the
 *            keypad keys are never taken for the cursor and edit keys.
 *   mods     a combination of MOD_SHIFT, MOD_CTRL and MOD_ALT.
 *   numlock  nonzero when NumLock is on.
 *   text     the characters which the key produces now (UTF-8), or "".
 *
 * A key which makes a printable character, with no Ctrl and no Alt, is named
 * by the character itself.
 */
void
key_name(unsigned long base, int mods, int numlock, const char *text,
         char *name, size_t size);


/* Nonzero if the keysym belongs to a key of the keypad. */
int
key_is_keypad(unsigned long base);

#endif
