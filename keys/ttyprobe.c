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
 * ttyprobe runs inside a terminal and reports the bytes which each key sends
 * to a program.  It is the terminal counterpart of keyprobe.  Usage:
 *
 *     ttyprobe [-o FILE] [-t SECONDS] [MODE ...]
 *
 * Each key press is written, as hexadecimal bytes and in readable form, on
 * a line of FILE (default: the standard output).  Bytes which arrive less than
 * 40 milliseconds apart are one key.  The program ends after SECONDS (default
 * is no limit), on SIGTERM, or, when FILE is not used, when it receives
 * the byte 0x04 (Ctrl-D) alone.
 *
 * Each MODE switches on a way for the terminal to describe keys, and is
 * undone when the program ends:
 *
 *     keypad    application keypad mode (DECKPAM), so that the keypad keys
 *               differ from the other keys.
 *     cursor    application cursor keys (DECCKM).
 *     modify    xterm modifyOtherKeys level 2.
 *     kitty     the kitty keyboard protocol, with all flags.
 *     bracket   bracketed paste is not a key mode and is not offered.
 *
 * The first lines start with "#" and say which modes were asked for.
  */

#define _POSIX_C_SOURCE 200809L

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define BURST_SIZE 64

static volatile sig_atomic_t stop_requested = 0;


static void
handle_signal(int signal_number)
{
    (void) signal_number;
    stop_requested = 1;
}


static void
send_text(const char *text)
{
    size_t length = strlen(text);
    ssize_t done = write(STDOUT_FILENO, text, length);

    (void) done;
}


static int
has_mode(int count, char **names, const char *wanted)
{
    int i;

    for (i = 0; i < count; i++) {
        if (strcmp(names[i], wanted) == 0) {
            return 1;
        }
    }

    return 0;
}


/* Write one report line.  The bytes are given in hexadecimal first, then in
 * a form which can be read. */
static void
report(FILE *out, const unsigned char *bytes, size_t length)
{
    size_t i;

    fprintf(out, "bytes=");
    for (i = 0; i < length; i++) {
        fprintf(out, "%02x", bytes[i]);
    }
    fprintf(out, " text=");
    for (i = 0; i < length; i++) {
        if (bytes[i] == 0x1b) {
            fprintf(out, "ESC ");
        } else if (bytes[i] < 0x20) {
            fprintf(out, "^%c ", bytes[i] + '@');
        } else if (bytes[i] == 0x7f) {
            fprintf(out, "DEL ");
        } else if (bytes[i] == ' ') {
            fprintf(out, "SPACE ");
        } else if (bytes[i] > 0x7e) {
            fprintf(out, "8bit ");
        } else {
            fprintf(out, "%c ", bytes[i]);
        }
    }
    fprintf(out, "\n");
    fflush(out);
}


int
main(int argc, char **argv)
{
    struct termios saved;
    struct termios raw;
    FILE *out = stdout;
    time_t deadline = 0;
    int first = 1;
    int keypad;
    int cursor;
    int modify;
    int kitty;
    struct pollfd wait_for;

    while (first + 1 < argc && argv[first][0] == '-') {
        if (strcmp(argv[first], "-o") == 0) {
            out = fopen(argv[first + 1], "w");
            if (out == NULL) {
                fprintf(stderr, "ttyprobe: cannot write %s\n",
                        argv[first + 1]);
                return 1;
            }
        } else if (strcmp(argv[first], "-t") == 0) {
            deadline = time(NULL) + atoi(argv[first + 1]);
        } else {
            fprintf(stderr, "usage: ttyprobe [-o FILE] [-t SECONDS] "
                    "[keypad] [cursor] [modify] [kitty]\n");
            return 2;
        }
        first += 2;
    }
    keypad = has_mode(argc - first, argv + first, "keypad");
    cursor = has_mode(argc - first, argv + first, "cursor");
    modify = has_mode(argc - first, argv + first, "modify");
    kitty = has_mode(argc - first, argv + first, "kitty");

    if (tcgetattr(STDIN_FILENO, &saved) != 0) {
        fprintf(stderr, "ttyprobe: the input is not a terminal\n");
        return 1;
    }
    raw = saved;
    raw.c_iflag &= ~(tcflag_t) (IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR |
                                IGNCR | ICRNL | IXON);
    raw.c_oflag &= ~(tcflag_t) OPOST;
    raw.c_lflag &= ~(tcflag_t) (ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= ~(tcflag_t) (CSIZE | PARENB);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    signal(SIGTERM, handle_signal);
    signal(SIGINT, handle_signal);

    fprintf(out, "# modes: keypad=%d cursor=%d modify=%d kitty=%d\n", keypad,
            cursor, modify, kitty);
    fprintf(out, "# TERM=%s\n", getenv("TERM") != NULL ? getenv("TERM") : "");
    fflush(out);

    if (keypad != 0) {
        send_text("\033=");
    }
    if (cursor != 0) {
        send_text("\033[?1h");
    }
    if (modify != 0) {
        send_text("\033[>4;2m");
    }
    if (kitty != 0) {
        send_text("\033[>31u");
    }
    send_text("ready\r\n");
    fprintf(out, "# ready\n");
    fflush(out);

    wait_for.fd = STDIN_FILENO;
    wait_for.events = POLLIN;
    while (stop_requested == 0 && (deadline == 0 || time(NULL) < deadline)) {
        unsigned char bytes[BURST_SIZE];
        size_t length = 0;

        if (poll(&wait_for, 1, 200) <= 0) {
            continue;
        }
        do {
            ssize_t got = read(STDIN_FILENO, bytes + length,
                               sizeof bytes - length);

            if (got <= 0) {
                stop_requested = 1;
                break;
            }
            length += (size_t) got;
        } while (length < sizeof bytes && poll(&wait_for, 1, 40) > 0);

        if (length == 1 && bytes[0] == 0x04 && out == stdout) {
            break;
        }
        if (length > 0) {
            report(out, bytes, length);
        }
    }

    if (kitty != 0) {
        send_text("\033[<u");
    }
    if (modify != 0) {
        send_text("\033[>4;0m");
    }
    if (cursor != 0) {
        send_text("\033[?1l");
    }
    if (keypad != 0) {
        send_text("\033>");
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    fprintf(out, "# end\n");
    fclose(out);

    return 0;
}
