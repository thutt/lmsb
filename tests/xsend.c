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
 * A helper of scripts/xmove: send a window the events which a window manager
 * or a compositor sends it after a move, many times.  Usage:
 *
 *     xsend WINDOW-ID COUNT
 *
 * sends COUNT synthetic Expose events (each for the whole window, with the
 * count field zero) and COUNT synthetic ConfigureNotify events which carry
 * the size the window has now.  It is built by the script, not by the
 * makefile.
 */

#include <X11/Xlib.h>
#include <stdio.h>
#include <stdlib.h>


int
main(int argc, char **argv)
{
    Display *display;
    Window window;
    XWindowAttributes attributes;
    long count;
    long i;

    if (argc != 3) {
        fprintf(stderr, "Usage: xsend WINDOW-ID COUNT\n");

        return 2;
    }
    window = strtoul(argv[1], NULL, 0);
    count = strtol(argv[2], NULL, 10);
    display = XOpenDisplay(NULL);
    if (display == NULL) {
        fprintf(stderr, "xsend: cannot open the display\n");

        return 1;
    }
    if (XGetWindowAttributes(display, window, &attributes) == 0) {
        fprintf(stderr, "xsend: no such window\n");
        XCloseDisplay(display);

        return 1;
    }
    for (i = 0; i < count; i++) {
        XEvent event;

        event.xexpose.type = Expose;
        event.xexpose.display = display;
        event.xexpose.window = window;
        event.xexpose.x = 0;
        event.xexpose.y = 0;
        event.xexpose.width = attributes.width;
        event.xexpose.height = attributes.height;
        event.xexpose.count = 0;
        XSendEvent(display, window, False, ExposureMask, &event);

        event.xconfigure.type = ConfigureNotify;
        event.xconfigure.display = display;
        event.xconfigure.event = window;
        event.xconfigure.window = window;
        event.xconfigure.x = attributes.x;
        event.xconfigure.y = attributes.y;
        event.xconfigure.width = attributes.width;
        event.xconfigure.height = attributes.height;
        event.xconfigure.border_width = 0;
        event.xconfigure.above = None;
        event.xconfigure.override_redirect = False;
        XSendEvent(display, window, False, StructureNotifyMask, &event);
    }
    XSync(display, False);
    XCloseDisplay(display);

    return 0;
}
