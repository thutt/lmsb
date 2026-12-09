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
 * lmsb-askpass: the SSH_ASKPASS program of lmsb.  ssh runs it with the text
 * of a question as its only argument; it sends the question to the editor
 * over the unix socket named by LMSB_ASKPASS_SOCKET and prints the answer on
 * its standard output.  The exit status is zero for an answer and one for a
 * cancel (and for a "no" to a question of ssh which asks to confirm), two
 * when it cannot reach the editor.  It stores nothing.  See askpass.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "askpass.h"
#include "conv.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>


/* Write all the bytes; returns nonzero on an error. */
static int
send_all(int fd, const char *bytes, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t n = send(fd, bytes + done, length - done, MSG_NOSIGNAL);

        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return 1;
        }
        done += conv_size(n);
    }

    return 0;
}


int
main(int argc, char **argv)
{
    const char *socket_path = getenv("LMSB_ASKPASS_SOCKET");
    const char *tag = getenv("LMSB_ASKPASS_TAG");
    const char *mode = getenv("SSH_ASKPASS_PROMPT");
    const char *prompt = argc > 1 ? argv[1] : "";
    static char answer[ASKPASS_TEXT + 2];
    size_t used = 0;
    int fd;

    if (socket_path == NULL || socket_path[0] == '\0') {
        fprintf(stderr, "lmsb-askpass: LMSB_ASKPASS_SOCKET is not set.\n");

        return 2;
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || askpass_unix_call(fd, socket_path, 1) != 0) {
        fprintf(stderr, "lmsb-askpass: cannot reach %s: %s\n", socket_path,
                strerror(errno));

        return 2;
    }
    if (send_all(fd, tag != NULL ? tag : "", strlen(tag != NULL ? tag : "")) !=
        0 || send_all(fd, "\n", 1) != 0 ||
        send_all(fd, mode != NULL ? mode : "",
                 strlen(mode != NULL ? mode : "")) != 0 ||
        send_all(fd, "\n", 1) != 0 || send_all(fd, prompt, strlen(prompt)) !=
        0 || shutdown(fd, SHUT_WR) != 0) {
        fprintf(stderr, "lmsb-askpass: cannot send the question.\n");

        return 2;
    }
    for (;;) {
        ssize_t n = read(fd, answer + used, sizeof answer - 1 - used);

        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        used += conv_size(n);
        if (used >= sizeof answer - 1) {
            break;
        }
    }
    close(fd);
    if (used == 0 || answer[0] != 'A') {
        return 1;
    }
    answer[used] = '\0';
    fputs(answer + 1, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    if (mode != NULL && strcmp(mode, "confirm") == 0 &&
        strcmp(answer + 1, "yes") != 0) {
        return 1;
    }

    return 0;
}
