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
 * The sockets of the macros (primitive P15 of docs/ARCHITECTURE-MACROS.txt):
 * a macro listens on a Unix domain socket or connects to one, and the events
 * of the socket (a connection came, text came, the connection ended) are
 * given to its commands the way the events of a job are.  No call blocks:
 * every descriptor is non-blocking and the main loop reads and writes in
 * macro_sockets_poll.
 *
 * Limits: SOCK_MAX sockets in all (listeners and connections), at most
 * SOCK_OUT_MAX bytes of queued output for one connection, and a line of at
 * most the limit which the macro gives (a connection with the flag
 * SOCK_LINES).  Input is read only while the queue of events has room, so
 * nothing which arrives is lost: it waits in the buffer of the connection,
 * and when the buffer is full the peer waits in the kernel.
 *
 * Cleanup: macro_sockets_free (called when the core ends) closes every
 * descriptor, removes the files of the listening sockets and removes the
 * private directories which were made.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

/* The handlers of a socket, in the order of the list which the macro gives:
 * a connection was accepted, text came, the connection ended, a line was too
 * long. */
enum {
    SH_ACCEPT,
    SH_INPUT,
    SH_CLOSED,
    SH_LONG,
    SH_COUNT
};

enum sock_kind {
    SK_FREE,
    SK_LISTENER,
    SK_CONNECTION
};

struct core_socket {
    int id;
    int fd;
    enum sock_kind kind;
    int flags;
    int listener;               /* The listener which accepted it, or zero. */
    size_t max_connections;     /* For a listener. */
    char *handler[SH_COUNT];
    char *module;
    struct macro_value tag;
    int has_tag;
    char *path;                 /* The file of a listening socket. */
    char *directory;            /* The private directory to remove, or NULL. */
    char *in;                   /* Input which waits (lines). */
    size_t in_length;
    size_t in_capacity;
    size_t in_off;
    size_t in_scan;             /* Bytes after in_off known to have no LF. */
    size_t line_limit;
    int overflow;               /* A line was too long: input is dropped. */
    int peer_closed;            /* The peer closed; the end is not queued. */
    char *out;                  /* Output which waits. */
    size_t out_length;
    size_t out_off;
    size_t out_capacity;
    int closing;                /* Close when the output is written. */
    int failed;                 /* A write failed. */
    char reason[100];           /* Why it failed. */
};

struct core_sockets {
    struct core_socket socket[SOCK_MAX];
    int next;
};


static char *
copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }

    return copy;
}


static struct core_sockets *
sockets_of(struct macro_core *core)
{
    if (core->sockets == NULL) {
        core->sockets = calloc(1, sizeof *core->sockets);
        if (core->sockets != NULL) {
            size_t i;

            core->sockets->next = 1;
            for (i = 0; i < SOCK_MAX; i++) {
                core->sockets->socket[i].fd = -1;
            }
        }
    }

    return core->sockets;
}


static struct core_socket *
find_socket(struct macro_core *core, int64_t id)
{
    size_t i;

    if (core->sockets == NULL) {
        return NULL;
    }
    for (i = 0; i < SOCK_MAX; i++) {
        struct core_socket *sk = &core->sockets->socket[i];

        if (sk->kind != SK_FREE && sk->id == id) {
            return sk;
        }
    }

    return NULL;
}


/* Free what a socket holds and make the slot free.  The file of a listening
 * socket and its private directory are removed. */
static void
socket_release(struct core_socket *sk)
{
    size_t i;

    if (sk->fd >= 0) {
        close(sk->fd);
    }
    if (sk->path != NULL && sk->kind == SK_LISTENER) {
        unlink(sk->path);
    }
    if (sk->directory != NULL) {
        rmdir(sk->directory);
    }
    for (i = 0; i < SH_COUNT; i++) {
        free(sk->handler[i]);
    }
    free(sk->module);
    macro_value_clear(&sk->tag);
    free(sk->path);
    free(sk->directory);
    free(sk->in);
    free(sk->out);
    memset(sk, 0, sizeof *sk);
    sk->fd = -1;
}


static struct core_socket *
free_slot(struct core_sockets *sockets)
{
    size_t i;

    for (i = 0; i < SOCK_MAX; i++) {
        if (sockets->socket[i].kind == SK_FREE) {
            return &sockets->socket[i];
        }
    }

    return NULL;
}


/* Queue the event of a handler: the values, then the tag when there is
 * one. */
static void
socket_event(struct macro_core *core, const struct core_socket *sk,
             size_t which, const struct macro_value *args, size_t count)
{
    struct macro_value all[CORE_EVENT_ARGS];
    size_t i;

    if (sk->handler[which] == NULL || count + 1 > CORE_EVENT_ARGS) {
        return;
    }
    memset(all, 0, sizeof all);
    for (i = 0; i < count; i++) {
        if (macro_value_copy(&all[i], &args[i]) != 0) {
            count = i;
            goto done;
        }
    }
    if (sk->has_tag != 0) {
        if (macro_value_copy(&all[count], &sk->tag) != 0) {
            goto done;
        }
        count++;
    }
    macro_core_queue(core, sk->module, sk->handler[which], all,
                     count);
done:
    for (i = 0; i < CORE_EVENT_ARGS; i++) {
        macro_value_clear(&all[i]);
    }
}


static void
text_event(struct macro_core *core, const struct core_socket *sk,
           const char *data, size_t length)
{
    struct macro_value args[2];

    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], sk->id);
    if (core_text_value(&args[1], data, length) == 0) {
        socket_event(core, sk, SH_INPUT, args, 2);
    }
    macro_value_clear(&args[1]);
}


/* Queue the end of a connection and release it. */
static void
connection_end(struct macro_core *core, struct core_socket *sk,
               const char *reason)
{
    struct macro_value args[2];

    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], sk->id);
    if (macro_value_set_string(&args[1], reason) == 0) {
        socket_event(core, sk, SH_CLOSED, args, 2);
    }
    macro_value_clear(&args[1]);
    socket_release(sk);
}


static int
make_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL);

    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) != 0) {
        return 1;
    }

    return 0;
}


/* Call bind or connect with a path of any length: a path which does not fit
 * the address is used from its directory with the name alone. */
static int
unix_call(int fd, const char *path, int connect_it)
{
    union {
        struct sockaddr_un un;
        struct sockaddr sa;
    } address;
    const char *name = path;
    char directory[PATH_MAX];
    int home = -1;
    int result;
    int saved;

    memset(&address, 0, sizeof address);
    address.un.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof address.un.sun_path) {
        const char *slash = strrchr(path, '/');
        size_t length;

        if (slash == NULL || slash == path ||
            strlen(slash + 1) >= sizeof address.un.sun_path) {
            errno = ENAMETOOLONG;

            return -1;
        }
        length = conv_size(slash - path);
        if (length >= sizeof directory) {
            errno = ENAMETOOLONG;

            return -1;
        }
        memcpy(directory, path, length);
        directory[length] = '\0';
        name = slash + 1;
        home = open(".", O_RDONLY | O_DIRECTORY);
        if (home < 0 || chdir(directory) != 0) {
            saved = errno;
            if (home >= 0) {
                close(home);
            }
            errno = saved;

            return -1;
        }
    }
    memcpy(address.un.sun_path, name, strlen(name) + 1);
    if (connect_it != 0) {
        result = connect(fd, &address.sa, sizeof address);
    } else {
        result = bind(fd, &address.sa, sizeof address);
    }
    saved = errno;
    if (home >= 0) {
        if (fchdir(home) != 0 && result == 0) {
            result = -1;
            saved = errno;
        }
        close(home);
    }
    errno = saved;

    return result;
}


/* Connect to a socket; returns the descriptor or -1 (errno is set). */
static int
connect_path(const char *path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd < 0) {
        return -1;
    }
    if (unix_call(fd, path, 1) != 0) {
        int saved = errno;

        close(fd);
        errno = saved;

        return -1;
    }

    return fd;
}


/* Make the private directory for a socket: a new directory with mode 0700
 * in XDG_RUNTIME_DIR, or TMPDIR, or /tmp.  Returns nonzero on a failure. */
static int
private_path(char *directory, size_t dsize, char *path, size_t psize)
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    const char *temporary = getenv("TMPDIR");
    const char *base = "/tmp";
    int n;

    if (runtime != NULL && runtime[0] == '/') {
        base = runtime;
    } else if (temporary != NULL && temporary[0] == '/') {
        base = temporary;
    }
    n = snprintf(directory, dsize, "%s/lmsb-XXXXXX", base);
    if (n < 0 || conv_size(n) >= dsize || mkdtemp(directory) == NULL) {
        return 1;
    }
    n = snprintf(path, psize, "%s/s", directory);
    if (n < 0 || conv_size(n) >= psize) {
        rmdir(directory);

        return 1;
    }

    return 0;
}


/* Copy the handlers, the module and the tag into a new socket.  Returns the
 * reason of a failure, or NULL. */
static const char *
socket_setup(struct core_socket *sk,
             const struct macro_list *handlers, const char *module,
             const struct macro_value *tag, int flags, int64_t limit)
{
    size_t i;

    sk->fd = -1;
    sk->flags = flags;
    sk->line_limit = limit == 0 ? SOCK_LINE_DEFAULT : conv_size(limit);
    sk->module = module != NULL ? copy_text(module) : NULL;
    for (i = 0; i < handlers->count; i++) {
        if (handlers->items[i].type != MACRO_STRING) {
            return "the handlers must be strings";
        }
        if (handlers->items[i].s[0] != '\0') {
            sk->handler[i] = copy_text(handlers->items[i].s);
            if (sk->handler[i] == NULL) {
                return "out of memory";
            }
        }
    }
    if (tag->type == MACRO_INT || (tag->type == MACRO_STRING &&
                                   tag->s[0] != '\0')) {
        if (macro_value_copy(&sk->tag, tag) != 0) {
            return "out of memory";
        }
        sk->has_tag = 1;
    } else if (tag->type != MACRO_STRING) {
        return "the tag of a socket is an int or a string";
    }

    return NULL;
}


/* Common checks of the arguments of socket_listen and socket_connect. */
static const char *
check_arguments(const struct macro_list *handlers, int64_t flags,
                int64_t limit)
{
    if (handlers->count > SH_COUNT) {
        return "at most four handlers";
    }
    if (flags < 0 || flags > SOCK_LINES) {
        return "bad flags";
    }
    if (limit < 0 || limit > SOCK_LINE_DEFAULT) {
        return "the limit of a line is at most 4194304";
    }

    return NULL;
}


/* Bind the listening descriptor of a path, replacing a socket which an
 * earlier run left (nothing listens on it).  Returns the descriptor, or -1
 * with the reason in "reason". */
static int
listen_on(const char *path, char *reason, size_t size)
{
    mode_t old_mask;
    int result;
    int saved;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd < 0) {
        snprintf(reason, size, "socket: %s.", strerror(errno));

        return -1;
    }
    old_mask = umask(0177);
    result = unix_call(fd, path, 0);
    saved = errno;
    if (result != 0 && saved == EADDRINUSE) {
        int probe = connect_path(path);

        if (probe < 0 && errno == ECONNREFUSED) {
            unlink(path);
            result = unix_call(fd, path, 0);
            saved = errno;
        } else if (probe >= 0) {
            close(probe);
        }
    }
    umask(old_mask);
    if (result != 0) {
        close(fd);
        snprintf(reason, size, "%s: %s.", path, strerror(saved));

        return -1;
    }
    if (chmod(path, 0600) != 0 || listen(fd, SOCK_BACKLOG) != 0 ||
        make_nonblocking(fd) != 0) {
        snprintf(reason, size, "%s: cannot listen (%s).", path,
                 strerror(errno));
        close(fd);
        unlink(path);

        return -1;
    }

    return fd;
}


/* A slot for a new socket with its handlers, or NULL after setting the
 * error of the core (or failing the call, in which case "failed" is 1). */
static struct core_socket *
new_socket(struct macro_call *call, struct macro_core *core, size_t limit_arg,
           int *failed)
{
    struct core_sockets *sockets;
    struct core_socket *sk;
    const struct macro_list *list = macro_arg_list(call, 1);
    const char *reason;

    *failed = 0;
    reason = check_arguments(list, macro_arg_int(call, 2),
                             macro_arg_int(call, limit_arg));
    if (reason != NULL) {
        *failed = macro_fail(call, "%s: %s", "socket", reason);

        return NULL;
    }
    sockets = sockets_of(core);
    sk = sockets != NULL ? free_slot(sockets) : NULL;
    if (sk == NULL) {
        macro_core_set_error(core, "Too many sockets.");

        return NULL;
    }

    return sk;
}


/* The reason of a failed setup: set it and release the socket. */
static int
setup_failed(struct macro_call *call, struct macro_core *core,
             struct core_socket *sk, const char *reason)
{
    socket_release(sk);
    macro_core_set_error(core, "%s", reason);

    return macro_return_int(call, 0);
}


static int
prim_socket_listen(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;
    const char *path = macro_arg_string(call, 0);
    int64_t connections = macro_arg_int(call, 3);
    const char *reason;
    char reply[PATH_MAX + 100];
    char directory[PATH_MAX];
    char chosen[PATH_MAX];
    int failed;
    int fd;

    if (core == NULL) {
        return 1;
    }
    if (connections < 1 || connections >= SOCK_MAX) {
        return macro_fail(call, "socket_listen: from 1 to %d connections",
                          SOCK_MAX - 1);
    }
    sk = new_socket(call, core, 4, &failed);
    if (sk == NULL) {
        return failed != 0 ? 1 : macro_return_int(call, 0);
    }
    reason = socket_setup(sk, macro_arg_list(call, 1),
                          macro_core_module(call), macro_arg_value(call, 5),
                          conv_int(macro_arg_int(call, 2)),
                          macro_arg_int(call, 4));
    if (reason != NULL) {
        socket_release(sk);

        return macro_fail(call, "socket_listen: %s", reason);
    }
    if (path[0] == '\0') {
        if (private_path(directory, sizeof directory, chosen,
                         sizeof chosen) != 0) {
            return setup_failed(call, core, sk,
                                "Cannot make a private directory.");
        }
        sk->directory = copy_text(directory);
        if (sk->directory == NULL) {
            rmdir(directory);

            return setup_failed(call, core, sk, "Out of memory.");
        }
    } else if (path[0] != '/') {
        snprintf(reply, sizeof reply, "The socket path must be absolute: %s.",
                 path);

        return setup_failed(call, core, sk, reply);
    } else if (strlen(path) >= sizeof chosen) {
        return setup_failed(call, core, sk, "The socket path is too long.");
    } else {
        snprintf(chosen, sizeof chosen, "%s", path);
    }
    fd = listen_on(chosen, reply, sizeof reply);
    if (fd < 0) {
        return setup_failed(call, core, sk, reply);
    }
    sk->fd = fd;
    sk->path = copy_text(chosen);
    sk->kind = SK_LISTENER;
    if (sk->path == NULL) {
        return setup_failed(call, core, sk, "Out of memory.");
    }
    sk->max_connections = conv_size(connections);
    sk->id = core->sockets->next;
    core->sockets->next++;

    return macro_return_int(call, sk->id);
}


static int
prim_socket_connect(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;
    const char *path = macro_arg_string(call, 0);
    const char *reason;
    int failed;
    int fd;

    if (core == NULL) {
        return 1;
    }
    sk = new_socket(call, core, 3, &failed);
    if (sk == NULL) {
        return failed != 0 ? 1 : macro_return_int(call, 0);
    }
    reason = socket_setup(sk, macro_arg_list(call, 1),
                          macro_core_module(call), macro_arg_value(call, 4),
                          conv_int(macro_arg_int(call, 2)),
                          macro_arg_int(call, 3));
    if (reason != NULL) {
        socket_release(sk);

        return macro_fail(call, "socket_connect: %s", reason);
    }
    if (path[0] != '/') {
        return setup_failed(call, core, sk,
                            "The socket path must be absolute.");
    }
    fd = connect_path(path);
    if (fd < 0) {
        char reply[PATH_MAX + 100];

        snprintf(reply, sizeof reply, "%s: %s.", path, strerror(errno));

        return setup_failed(call, core, sk, reply);
    }
    sk->fd = fd;
    if (make_nonblocking(fd) != 0) {
        return setup_failed(call, core, sk, "Cannot use the socket.");
    }
    sk->kind = SK_CONNECTION;
    sk->id = core->sockets->next;
    core->sockets->next++;

    return macro_return_int(call, sk->id);
}


/* Write the queued output as far as the socket takes it. */
static void
socket_flush(struct core_socket *sk)
{
    while (sk->out_off < sk->out_length && sk->failed == 0) {
        ssize_t put = send(sk->fd, sk->out + sk->out_off,
                           sk->out_length - sk->out_off,
                           MSG_NOSIGNAL);

        if (put > 0) {
            sk->out_off += conv_size(put);
        } else if (put < 0 && errno == EINTR) {
            continue;
        } else if (put < 0 && errno == EAGAIN) {
            return;
        } else {
            sk->failed = 1;
            snprintf(sk->reason, sizeof sk->reason, "%s",
                     put < 0 ? strerror(errno) : "Nothing was written.");
        }
    }
    if (sk->out_off >= sk->out_length) {
        sk->out_off = 0;
        sk->out_length = 0;
    }
}


static int
prim_socket_write(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;
    const char *text = macro_arg_string(call, 1);
    size_t length = strlen(text);

    if (core == NULL) {
        return 1;
    }
    sk = find_socket(core, macro_arg_int(call, 0));
    if (sk == NULL || sk->kind != SK_CONNECTION ||
        sk->closing != 0 || sk->failed != 0) {
        return macro_return_bool(call, false);
    }
    if (sk->out_length - sk->out_off + length > SOCK_OUT_MAX) {
        macro_core_set_error(core, "The output queue of the socket is full.");

        return macro_return_bool(call, false);
    }
    if (sk->out_length + length > sk->out_capacity) {
        size_t capacity = (sk->out_length + length) * 2;
        char *bigger = realloc(sk->out, capacity);

        if (bigger == NULL) {
            macro_core_set_error(core, "Out of memory.");

            return macro_return_bool(call, false);
        }
        sk->out = bigger;
        sk->out_capacity = capacity;
    }
    memcpy(sk->out + sk->out_length, text, length);
    sk->out_length += length;
    socket_flush(sk);

    return macro_return_bool(call, true);
}


static int
prim_socket_close(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;

    if (core == NULL) {
        return 1;
    }
    sk = find_socket(core, macro_arg_int(call, 0));
    if (sk == NULL) {
        return macro_return_bool(call, false);
    }
    if (sk->kind == SK_CONNECTION && macro_arg_int(call, 1) != 0) {
        socket_flush(sk);
        if (sk->out_length > sk->out_off && sk->failed == 0) {
            sk->closing = 1;

            return macro_return_bool(call, true);
        }
    }
    socket_release(sk);

    return macro_return_bool(call, true);
}


static int
prim_socket_state(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;
    int state = 0;

    if (core == NULL) {
        return 1;
    }
    sk = find_socket(core, macro_arg_int(call, 0));
    if (sk != NULL) {
        if (sk->kind == SK_LISTENER) {
            state = 1;
        } else {
            state = sk->closing != 0 ? 3 : 2;
        }
    }

    return macro_return_int(call, state);
}


static int
prim_socket_path(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;

    if (core == NULL) {
        return 1;
    }
    sk = find_socket(core, macro_arg_int(call, 0));

    return macro_return_string(call, sk != NULL &&
                               sk->kind == SK_LISTENER ?
                               sk->path : "");
}


static int
prim_socket_pending(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;

    if (core == NULL) {
        return 1;
    }
    sk = find_socket(core, macro_arg_int(call, 0));

    return macro_return_int(call, sk == NULL ? 0 :
                            conv_i64(sk->out_length - sk->out_off));
}


static int
prim_socket_listener(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_socket *sk;

    if (core == NULL) {
        return 1;
    }
    sk = find_socket(core, macro_arg_int(call, 0));

    return macro_return_int(call, sk == NULL ? 0 : sk->listener);
}


static int
prim_socket_list(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct macro_value list;
    size_t i;
    int rc = 0;

    if (core == NULL) {
        return 1;
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; core->sockets != NULL && i < SOCK_MAX; i++) {
        struct macro_value item;

        if (core->sockets->socket[i].kind == SK_FREE) {
            continue;
        }
        memset(&item, 0, sizeof item);
        macro_value_set_int(&item, core->sockets->socket[i].id);
        if (macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    }
    macro_value_clear(&list);

    return rc;
}


/* The primitives are in the table at the end of the file. */

/* Accept the connections which wait for a listener. */
static void
listener_poll(struct macro_core *core, struct core_socket *listener)
{
    struct core_sockets *sockets = core->sockets;

    while (macro_core_has_room(core) != 0) {
        struct core_socket *sk;
        size_t count = 0;
        size_t i;
        int fd = accept(listener->fd, NULL, NULL);

        if (fd < 0) {
            return;
        }
        for (i = 0; i < SOCK_MAX; i++) {
            if (sockets->socket[i].kind == SK_CONNECTION &&
                sockets->socket[i].listener == listener->id) {
                count++;
            }
        }
        sk = free_slot(sockets);
        if (sk == NULL || count >= listener->max_connections ||
            make_nonblocking(fd) != 0) {
            close(fd);
            continue;
        }
        sk->fd = fd;
        sk->flags = listener->flags;
        sk->line_limit = listener->line_limit;
        sk->listener = listener->id;
        sk->module = listener->module != NULL ?
            copy_text(listener->module) : NULL;
        for (i = 0; i < SH_COUNT; i++) {
            if (listener->handler[i] != NULL) {
                sk->handler[i] = copy_text(listener->handler[i]);
            }
        }
        if (listener->has_tag != 0 &&
            macro_value_copy(&sk->tag, &listener->tag) == 0) {
            sk->has_tag = 1;
        }
        sk->kind = SK_CONNECTION;
        sk->id = sockets->next;
        sockets->next++;
        {
            struct macro_value args[2];

            memset(args, 0, sizeof args);
            macro_value_set_int(&args[0], sk->id);
            macro_value_set_int(&args[1], listener->id);
            socket_event(core, sk, SH_ACCEPT, args, 2);
        }
    }
}


/* Give the lines which wait in the buffer, while the queue has room.
 * Returns 1 when complete lines are left. */
static int
lines_poll(struct macro_core *core, struct core_socket *sk)
{
    while (sk->overflow == 0) {
        const char *start = sk->in + sk->in_off;
        size_t available = sk->in_length - sk->in_off;
        const char *end = available <= sk->in_scan ? NULL :
            memchr(start + sk->in_scan, '\n', available - sk->in_scan);

        if (end == NULL) {
            sk->in_scan = available;
            if (available > sk->line_limit) {
                struct macro_value arg;

                memset(&arg, 0, sizeof arg);
                macro_value_set_int(&arg, sk->id);
                socket_event(core, sk, SH_LONG, &arg, 1);
                sk->overflow = 1;
                sk->in_length = 0;
                sk->in_off = 0;
                sk->in_scan = 0;
            }

            return 0;
        }
        if (conv_size(end - start) > sk->line_limit) {
            struct macro_value arg;

            memset(&arg, 0, sizeof arg);
            macro_value_set_int(&arg, sk->id);
            socket_event(core, sk, SH_LONG, &arg, 1);
            sk->overflow = 1;
            sk->in_length = 0;
            sk->in_off = 0;
            sk->in_scan = 0;

            return 0;
        }
        if (macro_core_has_room(core) == 0) {
            return 1;
        }
        text_event(core, sk, start, conv_size(end - start));
        sk->in_off += conv_size(end - start) + 1;
        sk->in_scan = 0;
    }

    return 0;
}


/* Read what the peer sent and give it as events.  Returns nonzero when the
 * connection ended (and was released). */
static int
connection_read(struct macro_core *core, struct core_socket *sk)
{
    char block[SOCK_CHUNK];
    int lines_left = 0;

    if (sk->peer_closed == 0 && macro_core_has_room(core) != 0 &&
        (sk->overflow != 0 || (sk->flags & SOCK_LINES) == 0 ||
         sk->in_length - sk->in_off <
         sk->line_limit + SOCK_CHUNK)) {
        ssize_t got = recv(sk->fd, block, sizeof block, 0);

        if (got == 0) {
            sk->peer_closed = 1;
        } else if (got < 0 && errno != EAGAIN &&
                   errno != EINTR) {
            connection_end(core, sk, strerror(errno));

            return 1;
        } else if (got > 0 && sk->overflow != 0) {
            got = 0;
        } else if (got > 0 && (sk->flags & SOCK_LINES) == 0) {
            text_event(core, sk, block, conv_size(got));
        } else if (got > 0) {
            size_t length = conv_size(got);

            if (sk->in_off == sk->in_length) {
                sk->in_off = 0;
                sk->in_length = 0;
                sk->in_scan = 0;
            } else if (sk->in_off > 0 &&
                       sk->in_length + length > sk->in_capacity) {
                memmove(sk->in, sk->in + sk->in_off,
                        sk->in_length - sk->in_off);
                sk->in_length -= sk->in_off;
                sk->in_off = 0;
            }
            if (sk->in_length + length > sk->in_capacity) {
                size_t capacity = (sk->in_length + length) * 2;
                char *bigger = realloc(sk->in, capacity);

                if (bigger == NULL) {
                    connection_end(core, sk, "Out of memory.");

                    return 1;
                }
                sk->in = bigger;
                sk->in_capacity = capacity;
            }
            memcpy(sk->in + sk->in_length, block, length);
            sk->in_length += length;
        }
    }
    if ((sk->flags & SOCK_LINES) != 0) {
        lines_left = lines_poll(core, sk);
    }
    if (sk->peer_closed != 0 && lines_left == 0) {
        connection_end(core, sk, "");

        return 1;
    }

    return 0;
}


void
macro_sockets_poll(struct macro_core *core)
{
    size_t i;

    if (core->sockets == NULL) {
        return;
    }
    for (i = 0; i < SOCK_MAX; i++) {
        struct core_socket *sk = &core->sockets->socket[i];

        if (sk->kind == SK_LISTENER) {
            listener_poll(core, sk);
        } else if (sk->kind == SK_CONNECTION) {
            socket_flush(sk);
            if (sk->failed != 0) {
                connection_end(core, sk, sk->reason);
            } else if (sk->closing != 0) {
                if (sk->out_length == sk->out_off) {
                    socket_release(sk);
                }
            } else {
                connection_read(core, sk);
            }
        }
    }
}


int
macro_sockets_wait_ms(const struct macro_core *core)
{
    size_t i;

    for (i = 0; core->sockets != NULL && i < SOCK_MAX; i++) {
        if (core->sockets->socket[i].kind != SK_FREE) {
            return SOCK_POLL_MS;
        }
    }

    return -1;
}


void
macro_sockets_free(struct macro_core *core)
{
    size_t i;

    for (i = 0; core->sockets != NULL && i < SOCK_MAX; i++) {
        socket_release(&core->sockets->socket[i]);
    }
    free(core->sockets);
    core->sockets = NULL;
}


static const struct macro_primitive primitives[] = {
    { "socket_listen", "sliiiv", prim_socket_listen },
    { "socket_connect", "sliiv", prim_socket_connect },
    { "socket_write", "is", prim_socket_write },
    { "socket_close", "ii", prim_socket_close },
    { "socket_state", "i", prim_socket_state },
    { "socket_path", "i", prim_socket_path },
    { "socket_pending", "i", prim_socket_pending },
    { "socket_listener", "i", prim_socket_listener },
    { "socket_list", "", prim_socket_list }
};


int
macro_sockets_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
