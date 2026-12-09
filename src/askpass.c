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

/* The questions of ssh.  See askpass.h. */

#define _POSIX_C_SOURCE 200809L

#include "askpass.h"
#include "conv.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

/* The longest name of the base of the private directory.  A socket name has
 * 107 bytes at most; ssh adds 17 bytes to the name of the shared connection,
 * which is "/m-" and 40 digits of a hash, so the directory may have 47
 * bytes.  The directory is the base, the name "/lmsb-XXXXXX" (12 bytes) and
 * the socket of the questions "/a" must fit as well, so 32 bytes are left. */
#define BASE_MAX 32


int
askpass_unix_call(int fd, const char *path, int connect_it)
{
    union {
        struct sockaddr_un un;
        struct sockaddr sa;
    } address;

    memset(&address, 0, sizeof address);
    address.un.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof address.un.sun_path) {
        errno = ENAMETOOLONG;

        return -1;
    }
    memcpy(address.un.sun_path, path, strlen(path) + 1);
    if (connect_it != 0) {
        return connect(fd, &address.sa, sizeof address);
    }

    return bind(fd, &address.sa, sizeof address);
}


/* Whether a place can hold the private directory. */
static int
base_usable(const char *base)
{
    struct stat info;

    return base != NULL && base[0] == '/' && strlen(base) <= BASE_MAX &&
        stat(base, &info) == 0 && S_ISDIR(info.st_mode) != 0 &&
        access(base, W_OK | X_OK) == 0;
}


static void
client_clear(struct askpass_client *client)
{
    if (client->fd >= 0) {
        close(client->fd);
    }
    memset(client, 0, sizeof *client);
    client->fd = -1;
}


int
askpass_start(struct askpass *ap, const char *base, askpass_ask_fn ask,
              void *context, char *message, size_t size)
{
    const char *places[4];
    size_t i;
    int fd;
    int flags;

    memset(ap, 0, sizeof *ap);
    ap->listen_fd = -1;
    for (i = 0; i < ASKPASS_CLIENTS; i++) {
        ap->client[i].fd = -1;
    }
    ap->ask = ask;
    ap->context = context;
    places[0] = base;
    places[1] = base == NULL ? getenv("XDG_RUNTIME_DIR") : NULL;
    places[2] = base == NULL ? getenv("TMPDIR") : NULL;
    places[3] = base == NULL ? "/tmp" : NULL;
    for (i = 0; i < 4; i++) {
        if (base_usable(places[i]) != 0) {
            int n = snprintf(ap->directory, sizeof ap->directory,
                             "%s/lmsb-XXXXXX", places[i]);

            if (n > 0 && conv_size(n) < sizeof ap->directory &&
                mkdtemp(ap->directory) != NULL) {
                break;
            }
            ap->directory[0] = '\0';
        }
    }
    if (ap->directory[0] == '\0') {
        snprintf(message, size, "No place for the private directory of the "
                 "questions of ssh.");

        return 1;
    }
    if (chmod(ap->directory, 0700) != 0 ||
        snprintf(ap->socket, sizeof ap->socket, "%s/a", ap->directory) < 0) {
        snprintf(message, size, "%s: %s", ap->directory, strerror(errno));
        askpass_stop(ap);

        return 1;
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || askpass_unix_call(fd, ap->socket, 0) != 0 ||
        listen(fd, ASKPASS_CLIENTS) != 0) {
        snprintf(message, size, "%s: %s", ap->socket, strerror(errno));
        if (fd >= 0) {
            close(fd);
        }
        askpass_stop(ap);

        return 1;
    }
    flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) != 0) {
        snprintf(message, size, "%s: %s", ap->socket, strerror(errno));
        close(fd);
        askpass_stop(ap);

        return 1;
    }
    ap->listen_fd = fd;
    message[0] = '\0';

    return 0;
}


void
askpass_stop(struct askpass *ap)
{
    size_t i;

    for (i = 0; i < ASKPASS_CLIENTS; i++) {
        client_clear(&ap->client[i]);
    }
    if (ap->listen_fd >= 0) {
        close(ap->listen_fd);
        ap->listen_fd = -1;
    }
    if (ap->directory[0] != '\0') {
        DIR *directory = opendir(ap->directory);

        if (directory != NULL) {
            struct dirent *entry;

            while ((entry = readdir(directory)) != NULL) {
                char path[PATH_MAX * 2];

                if (strcmp(entry->d_name, ".") == 0 ||
                    strcmp(entry->d_name, "..") == 0) {
                    continue;
                }
                if (snprintf(path, sizeof path, "%s/%s", ap->directory,
                             entry->d_name) > 0) {
                    unlink(path);
                }
            }
            closedir(directory);
        }
        rmdir(ap->directory);
        ap->directory[0] = '\0';
    }
    ap->socket[0] = '\0';
}


/* Take the three parts of a request apart and tell the hook. */
static void
client_complete(struct askpass *ap, struct askpass_client *client)
{
    struct askpass_question question;
    char *tag_end = memchr(client->data, '\n', client->length);
    char *mode_end;
    char *prompt;
    size_t length;

    if (tag_end == NULL) {
        askpass_answer(ap, client->id, NULL);

        return;
    }
    *tag_end = '\0';
    mode_end = memchr(tag_end + 1, '\n',
                      client->length - conv_size(tag_end + 1 - client->data));
    if (mode_end == NULL) {
        askpass_answer(ap, client->id, NULL);

        return;
    }
    *mode_end = '\0';
    prompt = mode_end + 1;
    length = client->length - conv_size(prompt - client->data);
    memset(&question, 0, sizeof question);
    question.id = client->id;
    snprintf(question.tag, sizeof question.tag, "%.40s", client->data);
    snprintf(client->tag, sizeof client->tag, "%s", question.tag);
    if (length >= sizeof question.prompt) {
        length = sizeof question.prompt - 1;
    }
    memcpy(question.prompt, prompt, length);
    question.prompt[length] = '\0';
    if (strcmp(tag_end + 1, "none") == 0) {
        question.kind = ASKPASS_INFO;
    } else if (strcmp(tag_end + 1, "confirm") == 0 ||
               strstr(question.prompt, "(yes/no") != NULL) {
        question.kind = ASKPASS_YESNO;
    } else {
        question.kind = ASKPASS_SECRET;
    }
    client->kind = question.kind;
    client->asked = 1;
    ap->questions++;
    if (ap->ask != NULL) {
        ap->ask(ap->context, &question);
    } else {
        askpass_answer(ap, client->id, NULL);
    }
}


/* Read what a program has sent.  Returns nonzero when the slot is free. */
static void
client_read(struct askpass *ap, struct askpass_client *client)
{
    for (;;) {
        char bytes[512];
        ssize_t n = read(client->fd, bytes, sizeof bytes);

        if (n > 0) {
            size_t room = sizeof client->data - client->length;
            size_t take = conv_size(n);

            if (take > room) {
                take = room;
            }
            memcpy(client->data + client->length, bytes, take);
            client->length += take;
            continue;
        }
        if (n == 0) {
            client_complete(ap, client);

            return;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EAGAIN) {
            client_clear(client);
        }

        return;
    }
}


void
askpass_poll(struct askpass *ap)
{
    size_t i;

    if (ap->listen_fd < 0) {
        return;
    }
    for (;;) {
        int fd = accept(ap->listen_fd, NULL, NULL);
        struct askpass_client *slot = NULL;
        int flags;

        if (fd < 0) {
            break;
        }
        for (i = 0; i < ASKPASS_CLIENTS; i++) {
            if (ap->client[i].fd < 0) {
                slot = &ap->client[i];
                break;
            }
        }
        flags = fcntl(fd, F_GETFL);
        if (slot == NULL || flags < 0 ||
            fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0 ||
            fcntl(fd, F_SETFD, FD_CLOEXEC) != 0) {
            close(fd);
            continue;
        }
        memset(slot, 0, sizeof *slot);
        slot->fd = fd;
        ap->next_id++;
        slot->id = ap->next_id;
    }
    for (i = 0; i < ASKPASS_CLIENTS; i++) {
        struct askpass_client *client = &ap->client[i];

        if (client->fd >= 0 && client->asked == 0) {
            client_read(ap, client);
        }
    }
}


static void
remember_cancel(struct askpass *ap, const char *tag)
{
    snprintf(ap->cancelled[ap->cancelled_next], ASKPASS_TAG, "%s", tag);
    ap->cancelled_next = (ap->cancelled_next + 1) % ASKPASS_CANCELLED;
}


void
askpass_answer(struct askpass *ap, int id, const char *answer)
{
    size_t i;

    for (i = 0; i < ASKPASS_CLIENTS; i++) {
        struct askpass_client *client = &ap->client[i];
        int cancel;
        size_t done = 0;
        size_t length;
        char head = 'A';

        if (client->fd < 0 || client->id != id) {
            continue;
        }
        cancel = answer == NULL ||
            (client->kind == ASKPASS_YESNO && strcmp(answer, "no") == 0);
        if (cancel != 0) {
            char tag[ASKPASS_TAG];

            memcpy(tag, client->tag, sizeof tag);
            remember_cancel(ap, tag);
        }
        if (answer == NULL) {
            head = 'C';
            answer = "";
        }
        length = strlen(answer);
        if (send(client->fd, &head, 1, MSG_NOSIGNAL) == 1) {
            while (done < length) {
                ssize_t n = send(client->fd, answer + done, length - done,
                                 MSG_NOSIGNAL);

                if (n < 0 && errno == EINTR) {
                    continue;
                }
                if (n <= 0) {
                    break;
                }
                done += conv_size(n);
            }
        }
        client_clear(client);

        return;
    }
}


int
askpass_was_cancelled(const struct askpass *ap, const char *tag)
{
    size_t i;

    for (i = 0; i < ASKPASS_CANCELLED; i++) {
        if (ap->cancelled[i][0] != '\0' &&
            strcmp(ap->cancelled[i], tag) == 0) {
            return 1;
        }
    }

    return 0;
}


const char *
askpass_directory(const struct askpass *ap)
{
    return ap->directory;
}


const char *
askpass_socket(const struct askpass *ap)
{
    return ap->socket;
}
