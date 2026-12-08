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
 * The control server: another program (an IDE) can read and change lmsb while
 * it runs, through a Unix domain socket.  The protocol is in
 * docs/IDE-PROTOCOL.txt (one JSON object per line, in each direction).
 *
 * The server never blocks the editor.  ide_poll is called from the idle loop
 * of main.c (through editor_poll); it accepts clients, reads what has come
 * in, runs the complete lines it finds and writes what fits.  Every socket is
 * non-blocking.  A client which sends half a line only fills its own input
 * buffer, a client which does not read only fills its own output queue, and
 * when either grows beyond its limit the client is cut off.  There are limits
 * on the size of a line, on the queue, and on the number of clients.
 *
 * Security.  There is no authentication beyond the mode of the socket: it is
 * made with mode 0600 (and in a directory of the user), so only the user's own
 * programs can connect.  Whoever can connect can run any command, which means
 * that anyone who can connect can do what the user can do in the editor.
 *
 * Change notification.  A client which subscribes (to one buffer, or to all
 * of them) gets every insert and delete of the buffer, as the buffer reports
 * them, in order, each with the number of the buffer and a version number
 * which counts the changes of that buffer since the server first saw it.
 *
 * Buffers.  The server follows the table of buffers (bufferlist.h): it keeps
 * one record for every buffer it has seen, with the version and an observer
 * of the buffer.  The table is compared with the records whenever a request
 * has run and in every poll (ide_sync), so a buffer which was made or removed
 * is noticed within one poll.
 */

#ifndef IDE_H
#define IDE_H

#include "buffer.h"

#include <limits.h>
#include <stddef.h>

#define IDE_CLIENTS 8
#define IDE_LINE_MAX 4194304
#define IDE_OUT_MAX 16777216
#define IDE_TEXT_MAX 8388608
#define IDE_POLL_MS 20

struct editor;
struct ide_buffer;

#define IDE_SUBSCRIPTIONS 256

struct ide_client {
    int fd;                     /* -1 for a free slot. */
    char *in;
    size_t in_length;
    size_t in_capacity;
    char *out;
    size_t out_length;
    size_t out_capacity;
    size_t out_sent;
    int subscribed_all;         /* Hears every buffer. */
    int *subscribed;            /* The numbers of the buffers it hears. */
    size_t subscribed_count;
    int dead;
};

struct ide {
    struct editor *editor;
    struct ide_buffer **tracked;/* One record for each buffer seen. */
    size_t tracked_count;
    size_t tracked_capacity;
    int listen_fd;              /* -1 when the server is not running. */
    char path[PATH_MAX];
    struct ide_client client[IDE_CLIENTS];
    int handling;               /* Inside a request. */
    int stop_requested;         /* ide_stop was called inside a request. */
};


/* Prepare a server which is not running. */
void
ide_init(struct ide *ide, struct editor *editor);


/* The path of the socket for this process: the value of LMSB_SOCKET, or
 * $XDG_RUNTIME_DIR/lmsb-PID.sock, or $TMPDIR (or /tmp)/lmsb-UID-PID.sock.
 * Returns nonzero if it does not fit. */
int
ide_default_path(char *path, size_t size);


/*
 * Start the server on the socket at "path" (an empty path means
 * ide_default_path).  A socket which an earlier run left (nothing listens on
 * it) is replaced; one which is in use is an error.  Returns nonzero, with a
 * sentence in "message", on a failure or when the server runs already.
 */
int
ide_start(struct ide *ide, const char *path, char *message, size_t size);


/* Stop the server: disconnect the clients and remove the socket.  Safe when it
 * is not running, and when called from a request. */
void
ide_stop(struct ide *ide);


/* Whether the server runs. */
int
ide_running(const struct ide *ide);


/* The clients which are connected. */
size_t
ide_clients(const struct ide *ide);


/* Compare the table of buffers with the records: start to follow a buffer
 * which is new (telling the clients which hear all buffers) and forget one
 * which is gone (telling the clients which heard it).  Cheap when nothing
 * changed.  Safe when the server does not run. */
void
ide_sync(struct ide *ide);


/* Accept, read, answer and write, without waiting. */
void
ide_poll(struct ide *ide);


/* The time to wait for an event of the main loop: IDE_POLL_MS while the
 * server runs and -1 (for ever) when it does not. */
int
ide_wait_ms(const struct ide *ide);


/* Connect to a socket (also when the path is longer than the address of a
 * socket allows).  Returns the descriptor, or -1.  For programs in C and for
 * the tests. */
int
ide_connect(const char *path);

#endif
