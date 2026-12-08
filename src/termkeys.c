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
 * The bytes which a terminal sends for the keys of the editor, and for a
 * paste.  See term.h and docs/TERMINAL-DESIGN.txt.
 */

#define _POSIX_C_SOURCE 200809L

#include "term.h"

#include "keynames.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ESC "\033"

struct key_row {
    const char *name;
    char final;
    int number;         /* For a key of the form CSI number ~, else zero. */
    int application;    /* The key has the form SS3 final in that mode. */
};

/* The keys with a code of their own.  A zero number means CSI final (or SS3
 * final), a number means CSI number ~. */
static const struct key_row keys[] = {
    { "Up", 'A', 0, 1 },
    { "Down", 'B', 0, 1 },
    { "Right", 'C', 0, 1 },
    { "Left", 'D', 0, 1 },
    { "Home", 'H', 0, 1 },
    { "End", 'F', 0, 1 },
    { "Center", 'E', 0, 1 },
    { "Ins", '~', 2, 0 },
    { "Del", '~', 3, 0 },
    { "PgUp", '~', 5, 0 },
    { "PgDn", '~', 6, 0 },
    { "F1", 'P', 0, 2 },
    { "F2", 'Q', 0, 2 },
    { "F3", 'R', 0, 2 },
    { "F4", 'S', 0, 2 },
    { "F5", '~', 15, 0 },
    { "F6", '~', 17, 0 },
    { "F7", '~', 18, 0 },
    { "F8", '~', 19, 0 },
    { "F9", '~', 20, 0 },
    { "F10", '~', 21, 0 },
    { "F11", '~', 23, 0 },
    { "F12", '~', 24, 0 }
};

/* The names which stand for one character. */
struct char_name {
    const char *name;
    char ch;
};

static const struct char_name char_names[] = {
    { "space", ' ' }, { "minus", '-' }, { "equal", '=' }, { "comma", ',' },
    { "period", '.' }, { "slash", '/' }, { "backslash", '\\' },
    { "semicolon", ';' }, { "apostrophe", '\'' }, { "grave", '`' },
    { "bracketleft", '[' }, { "bracketright", ']' }, { "plus", '+' },
    { "star", '*' }
};


static size_t
put(char *out, size_t size, size_t length, const char *text)
{
    size_t n = strlen(text);

    if (length + n > size) {
        return length;
    }
    memcpy(out + length, text, n);

    return length + n;
}


/* The modifier code of xterm: 1 plus shift (1), alt (2) and ctrl (4). */
static int
modifier_code(int mods)
{
    return 1 + ((mods & MOD_SHIFT) != 0 ? 1 : 0) +
        ((mods & MOD_ALT) != 0 ? 2 : 0) + ((mods & MOD_CTRL) != 0 ? 4 : 0);
}


/* Take the modifier prefixes off a name; they are added to "mods". */
static const char *
strip_prefixes(const char *name, int *mods)
{
    for (;;) {
        if (strncmp(name, "Shift-", 6) == 0 && name[6] != '\0') {
            *mods |= MOD_SHIFT;
            name += 6;
        } else if (strncmp(name, "Ctrl-", 5) == 0 && name[5] != '\0') {
            *mods |= MOD_CTRL;
            name += 5;
        } else if (strncmp(name, "Alt-", 4) == 0 && name[4] != '\0') {
            *mods |= MOD_ALT;
            name += 4;
        } else {
            return name;
        }
    }
}


/* The control character of a key, or -1 for a key which has none. */
static int
control_code(char ch)
{
    if (ch >= 'a' && ch <= 'z') {
        return ch - 'a' + 1;
    }
    if (ch >= 'A' && ch <= 'Z') {
        return ch - 'A' + 1;
    }
    switch (ch) {
    case ' ':
    case '2':
    case '@':
        return 0;
    case '[':
    case '3':
        return 0x1b;
    case '\\':
    case '4':
        return 0x1c;
    case ']':
    case '5':
        return 0x1d;
    case '^':
    case '6':
        return 0x1e;
    case '-':
    case '7':
    case '_':
        return 0x1f;
    case '8':
        return 0x7f;
    default:
        return -1;
    }
}


/* The one character which a name stands for, or zero. */
static char
name_char(const char *name)
{
    size_t i;

    if (name[0] != '\0' && name[1] == '\0') {
        return name[0];
    }
    for (i = 0; i < sizeof char_names / sizeof char_names[0]; i++) {
        if (strcmp(name, char_names[i].name) == 0) {
            return char_names[i].ch;
        }
    }

    return '\0';
}


/* The bytes of a key of the table. */
static size_t
table_key(const struct key_row *row, int mods, int application, char *out,
          size_t size)
{
    char text[32];
    int code = modifier_code(mods);

    if (code == 1) {
        if (row->number != 0) {
            snprintf(text, sizeof text, ESC "[%d~", row->number);
        } else if (row->application == 2 ||
                   (row->application == 1 && application != 0)) {
            snprintf(text, sizeof text, ESC "O%c", row->final);
        } else {
            snprintf(text, sizeof text, ESC "[%c", row->final);
        }
    } else if (row->number != 0) {
        snprintf(text, sizeof text, ESC "[%d;%d~", row->number, code);
    } else {
        snprintf(text, sizeof text, ESC "[1;%d%c", code, row->final);
    }

    return put(out, size, 0, text);
}


size_t
term_key_bytes(const char *name, const char *text, int mods, int application,
               char *out, size_t size)
{
    const char *plain = strip_prefixes(name, &mods);
    size_t length = 0;
    size_t i;
    char ch;
    int control;

    if (strncmp(plain, "Keypad-", 7) == 0) {
        plain += 7;
    }
    for (i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (strcmp(plain, keys[i].name) == 0) {
            return table_key(&keys[i], mods, application, out, size);
        }
    }
    if (strcmp(plain, "Enter") == 0) {
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;

        return put(out, size, length, "\r");
    }
    if (strcmp(plain, "Esc") == 0) {
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;

        return put(out, size, length, ESC);
    }
    if (strcmp(plain, "Tab") == 0) {
        if ((mods & MOD_SHIFT) != 0) {
            return put(out, size, 0, ESC "[Z");
        }
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;

        return put(out, size, length, "\t");
    }
    if (strcmp(plain, "Backspace") == 0) {
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;

        return put(out, size, length, (mods & MOD_CTRL) != 0 ?
                   "\010" : "\177");
    }
    ch = name_char(plain);
    control = (mods & MOD_CTRL) != 0 && ch != '\0' ? control_code(ch) : -1;
    if (control >= 0) {
        char bytes[2];

        bytes[0] = conv_char(control);
        bytes[1] = '\0';
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;
        if (control == 0) {
            if (length + 1 > size) {
                return length;
            }
            out[length] = '\0';

            return length + 1;
        }

        return put(out, size, length, bytes);
    }
    if ((mods & MOD_CTRL) != 0) {
        return 0;
    }
    if (text[0] != '\0' && (text[0] & 0xff) >= 0x20 &&
        (text[0] & 0xff) != 0x7f) {
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;

        return put(out, size, length, text);
    }
    if (ch != '\0') {
        char bytes[2];

        bytes[0] = ch;
        bytes[1] = '\0';
        length = (mods & MOD_ALT) != 0 ? put(out, size, 0, ESC) : 0;

        return put(out, size, length, bytes);
    }

    return 0;
}


char *
term_paste_bytes(const char *text, size_t length, int bracketed,
                 size_t *out_length)
{
    char *out = malloc(length + 16);
    size_t used = 0;
    size_t i;

    if (out == NULL) {
        return NULL;
    }
    if (bracketed != 0) {
        memcpy(out, ESC "[200~", 6);
        used = 6;
    }
    for (i = 0; i < length; i++) {
        if (text[i] == '\033') {
            continue;
        }
        out[used] = text[i] == '\n' ? '\r' : text[i];
        used++;
    }
    if (bracketed != 0) {
        memcpy(out + used, ESC "[201~", 6);
        used += 6;
    }
    *out_length = used;

    return out;
}
