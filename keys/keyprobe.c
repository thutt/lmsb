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
 * keyprobe opens a window and reports every key event which reaches it, one
 * line for each event, on the standard output and in the window.  Each line
 * says which key was pressed, the modifiers which were down, what the key
 * would mean at each shift level, and whether the key belongs to the keypad,
 * to the cursor and edit keys, or to neither.  A key that a window manager
 * or desktop keeps for itself never shows up.
 *
 * Usage:
 *
 *     keyprobe [-t SECONDS]
 *
 * With -t, the program ends after that many seconds.  It also ends when it
 * receives SIGINT or SIGTERM, or when its window is closed.
 *
 * Lines which start with "#" describe the keyboard and are not events.  The
 * other lines are made of words and name=value pairs:
 *
 *     down code=79 sym0=KP_Home sym1=KP_7 lookup=KP_Home state=0x0000
 *          mods=- cluster=keypad text=- sent=0
  */

#define _POSIX_C_SOURCE 200809L

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HISTORY_LINES 22
#define LINE_SIZE 256

static volatile sig_atomic_t stop_requested = 0;
static char history[HISTORY_LINES][LINE_SIZE];
static unsigned int history_count = 0;

/* The meaning of each of the eight modifier bits in the key state. */
static char bit_roles[8][48];


static void
handle_signal(int signal_number)
{
    (void) signal_number;
    stop_requested = 1;
}


/* Append text to buffer, which has room for size bytes.  Returns the new
 * length. */
static size_t
append(char *buffer, size_t size, size_t used, const char *text)
{
    size_t length = strlen(text);

    if (used + length + 1 > size) {
        length = size - used - 1;
    }
    memcpy(buffer + used, text, length);
    buffer[used + length] = '\0';

    return used + length;
}


static const char *
symbol_name(KeySym symbol)
{
    const char *name;

    if (symbol == NoSymbol) {
        return "none";
    }
    name = XKeysymToString(symbol);
    if (name == NULL) {
        return "unnamed";
    }

    return name;
}


/* Say what a modifier key does, or return NULL if it is not a modifier. */
static const char *
role_of(KeySym symbol)
{
    switch (symbol) {
    case XK_Alt_L:
    case XK_Alt_R:
        return "Alt";
    case XK_Meta_L:
    case XK_Meta_R:
        return "Meta";
    case XK_Super_L:
    case XK_Super_R:
        return "Super";
    case XK_Hyper_L:
    case XK_Hyper_R:
        return "Hyper";
    case XK_Num_Lock:
        return "NumLock";
    case XK_Scroll_Lock:
        return "ScrollLock";
    case XK_Mode_switch:
        return "ModeSwitch";
    case XK_ISO_Level3_Shift:
        return "AltGr";
    default:
        return NULL;
    }
}


static void
find_roles(Display *display)
{
    XModifierKeymap *map = XGetModifierMapping(display);
    int bit;
    int slot;

    for (bit = 3; bit < 8; bit++) {
        bit_roles[bit][0] = '\0';
        for (slot = 0; slot < map->max_keypermod; slot++) {
            KeyCode code = map->modifiermap[bit * map->max_keypermod + slot];
            const char *role;

            if (code == 0) {
                continue;
            }
            role = role_of(XkbKeycodeToKeysym(display, code, 0, 0));
            if (role != NULL && strstr(bit_roles[bit], role) == NULL) {
                size_t used = strlen(bit_roles[bit]);

                if (used > 0) {
                    used = append(bit_roles[bit], sizeof bit_roles[bit],
                                  used, "/");
                }
                append(bit_roles[bit], sizeof bit_roles[bit], used, role);
            }
        }
    }
    XFreeModifiermap(map);
}


static void
describe_modifiers(unsigned int state, char *buffer, size_t size)
{
    static const char *const fixed[3] = { "Shift", "CapsLock", "Control" };
    size_t used = 0;
    int bit;
    char text[128];

    buffer[0] = '\0';
    for (bit = 0; bit < 8; bit++) {
        if ((state & (1u << bit)) == 0) {
            continue;
        }
        if (used > 0) {
            used = append(buffer, size, used, "+");
        }
        if (bit < 3) {
            used = append(buffer, size, used, fixed[bit]);
        } else {
            snprintf(text, sizeof text, "Mod%d(", bit - 2);
            used = append(buffer, size, used, text);
            used = append(buffer, size, used,
                          bit_roles[bit][0] != '\0' ? bit_roles[bit] :
                          "?");
            used = append(buffer, size, used, ")");
        }
    }
    if (used == 0) {
        append(buffer, size, 0, "-");
    }
}


static const char *
cluster_of(KeySym symbol)
{
    const char *name = symbol_name(symbol);

    if (strncmp(name, "KP_", 3) == 0) {
        return "keypad";
    }
    switch (symbol) {
    case XK_Home:
    case XK_End:
    case XK_Prior:
    case XK_Next:
    case XK_Insert:
    case XK_Delete:
    case XK_Left:
    case XK_Right:
    case XK_Up:
    case XK_Down:
        return "edit";
    default:
        return "other";
    }
}


static void
record(Window window, Display *display, GC gc, const char *line)
{
    unsigned int i;
    int y = 16;

    puts(line);
    fflush(stdout);

    if (history_count == HISTORY_LINES) {
        for (i = 1; i < HISTORY_LINES; i++) {
            memcpy(history[i - 1], history[i], LINE_SIZE);
        }
        history_count--;
    }
    snprintf(history[history_count], LINE_SIZE, "%s", line);
    history_count++;

    XClearWindow(display, window);
    for (i = 0; i < history_count; i++) {
        XDrawString(display, window, gc, 6, y, history[i],
                    (int) strlen(history[i]));
        y += 16;
    }
    XFlush(display);
}


static void
print_keymap(Display *display)
{
    int first;
    int last;
    int code;
    int level;

    XDisplayKeycodes(display, &first, &last);
    printf("# display %s\n", DisplayString(display));
    for (code = first; code <= last; code++) {
        KeySym base = XkbKeycodeToKeysym(display, (KeyCode) code, 0, 0);

        if (strcmp(cluster_of(base), "other") == 0) {
            continue;
        }
        printf("# keycode %d:", code);
        for (level = 0; level < 4; level++) {
            printf(" %s", symbol_name(XkbKeycodeToKeysym(
                       display, (KeyCode) code, 0, level)));
        }
        printf("  (%s)\n", cluster_of(base));
    }
    fflush(stdout);
}


static void
report_key(Display *display, Window window, GC gc, XKeyEvent *key, int down)
{
    KeyCode code = key->keycode & 0xffu;
    KeySym looked_up = NoSymbol;
    char bytes[16];
    char text[64];
    char modifiers[160];
    char line[LINE_SIZE];
    int count;
    int i;
    size_t used = 0;

    count = XLookupString(key, bytes, (int) sizeof bytes - 1, &looked_up,
                          NULL);
    text[0] = '\0';
    if (count <= 0) {
        append(text, sizeof text, 0, "-");
    }
    for (i = 0; i < count; i++) {
        char pair[8];

        snprintf(pair, sizeof pair, "%02x", bytes[i] & 0xff);
        used = append(text, sizeof text, used, pair);
    }
    describe_modifiers(key->state, modifiers, sizeof modifiers);

    snprintf(line, sizeof line,
             "%s code=%u sym0=%s sym1=%s lookup=%s state=0x%04x mods=%s "
             "cluster=%s text=%s sent=%d",
             down != 0 ? "down" : "up", key->keycode,
             symbol_name(XkbKeycodeToKeysym(display, code, 0, 0)),
             symbol_name(XkbKeycodeToKeysym(display, code, 0, 1)),
             symbol_name(looked_up), key->state, modifiers,
             cluster_of(XkbKeycodeToKeysym(display, code, 0, 0)), text,
             key->send_event != 0 ? 1 : 0);
    record(window, display, gc, line);
}


int
main(int argc, char **argv)
{
    Display *display;
    Window window;
    GC gc;
    XFontStruct *font;
    XClassHint hint;
    char name[] = "keyprobe";
    char class_name[] = "Keyprobe";
    Atom delete_atom;
    struct pollfd wait_for;
    time_t deadline = 0;
    int running = 1;
    Bool supported;

    if (argc == 3 && strcmp(argv[1], "-t") == 0) {
        deadline = time(NULL) + atoi(argv[2]);
    } else if (argc != 1) {
        fprintf(stderr, "usage: keyprobe [-t SECONDS]\n");
        return 2;
    }

    display = XOpenDisplay(NULL);
    if (display == NULL) {
        fprintf(stderr, "keyprobe: cannot open the display\n");
        return 1;
    }
    XkbSetDetectableAutoRepeat(display, True, &supported);
    find_roles(display);

    window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0,
                                 760, 380, 0, BlackPixel(display, 0),
                                 WhitePixel(display, 0));
    XStoreName(display, window, "keyprobe");
    hint.res_name = name;
    hint.res_class = class_name;
    XSetClassHint(display, window, &hint);
    delete_atom = XInternAtom(display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display, window, &delete_atom, 1);
    XSelectInput(display, window,
                 KeyPressMask | KeyReleaseMask | FocusChangeMask |
                 StructureNotifyMask);
    gc = XCreateGC(display, window, 0, NULL);
    XSetForeground(display, gc, BlackPixel(display, 0));
    font = XLoadQueryFont(display, "fixed");
    if (font != NULL) {
        XSetFont(display, gc, font->fid);
    }
    XMapWindow(display, window);

    printf("# keyprobe window %lu, detectable auto repeat %s\n", window,
           supported != False ? "yes" : "no");
    print_keymap(display);

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
    wait_for.fd = ConnectionNumber(display);
    wait_for.events = POLLIN;

    while (running != 0 && stop_requested == 0 &&
           (deadline == 0 || time(NULL) < deadline)) {
        while (XPending(display) > 0) {
            XEvent event;

            XNextEvent(display, &event);
            switch (event.type) {
            case KeyPress:
                report_key(display, window, gc, &event.xkey, 1);
                break;
            case KeyRelease:
                report_key(display, window, gc, &event.xkey, 0);
                break;
            case FocusIn:
                record(window, display, gc, "focus in");
                break;
            case FocusOut:
                record(window, display, gc, "focus out");
                break;
            case ClientMessage:
                if (event.xclient.data.l[0] == (long) delete_atom) {
                    running = 0;
                }
                break;
            default:
                break;
            }
        }
        poll(&wait_for, 1, 200);
    }

    XCloseDisplay(display);

    return 0;
}
