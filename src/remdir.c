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


#define _XOPEN_SOURCE 700

#include "remdir.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static struct net *current;


int
remdir_present(const char *path)
{
    return remote_is_name(path) != 0 || access(path, F_OK) == 0;
}


void
remdir_set_net(struct net *net)
{
    current = net;
}


int
remdir_ready(void)
{
    return current != NULL;
}


size_t
remdir_prefix(const char *name)
{
    const char *colon;

    if (remote_is_name(name) == 0) {
        return 0;
    }
    colon = strchr(name + 5, ':');
    if (colon == NULL) {
        return 0;
    }

    return conv_size(colon - name) + 1;
}


int
remdir_expand(const char *name, char *out, size_t size, char *message,
              size_t message_size)
{
    if (current == NULL) {
        snprintf(message, message_size, "%s: remote directories are not "
                 "available.", name);

        return 1;
    }

    return remote_expand(current, name, out, size, message, message_size);
}


/* Split a remote name; returns nonzero with a sentence if it is not good. */
static int
split(const char *name, char *host, size_t host_size, char *path,
      size_t path_size, char *message, size_t size)
{
    if (current == NULL) {
        snprintf(message, size, "%s: remote directories are not available.",
                 name);

        return 1;
    }

    return remote_parse(name, host, host_size, path, path_size, message,
                        size);
}


static const char *
change_script(const char *kind)
{
    if (strcmp(kind, "rename") == 0) {
        return "if [ -e \"$t\" ] || [ -L \"$t\" ]; then\n"
               "  echo \"The target exists\" >&2; exit 3; fi\n"
               "mv -- \"$f\" \"$t\"\n";
    }
    if (strcmp(kind, "delete") == 0) {
        return "if [ -d \"$f\" ] && [ ! -L \"$f\" ]; then rmdir -- \"$f\";\n"
               "else rm -f -- \"$f\"; fi\n";
    }
    if (strcmp(kind, "delete-tree") == 0) {
        return "rm -rf -- \"$f\"\n";
    }
    if (strcmp(kind, "mkdir") == 0) {
        return "mkdir -p -- \"$f\"\n";
    }
    if (strcmp(kind, "chmod") == 0) {
        return "chmod \"$t\" -- \"$f\"\n";
    }
    if (strcmp(kind, "copy") == 0) {
        return "if [ -e \"$t\" ] || [ -L \"$t\" ]; then\n"
               "  echo \"The target exists\" >&2; exit 3; fi\n"
               "cp -pR -- \"$f\" \"$t\"\n";
    }

    return NULL;
}


int
remdir_change(const char *kind, const char *from, const char *to,
              char *message, size_t size)
{
    char host[HOST_MAX];
    char other[HOST_MAX];
    char path[PATH_MAX];
    char second[PATH_MAX];
    char quoted[PATH_MAX * 4 + 8];
    char *output = NULL;
    char *script;
    const char *tail = change_script(kind);
    size_t length = 0;
    size_t room;
    int status = 0;

    message[0] = '\0';
    if (tail == NULL) {
        snprintf(message, size, "%s: not a change.", kind);

        return 1;
    }
    if (split(from, host, sizeof host, path, sizeof path, message, size) !=
        0) {
        return 1;
    }
    second[0] = '\0';
    if (to != NULL && strcmp(kind, "chmod") == 0) {
        snprintf(second, sizeof second, "%s", to);
    } else if (to != NULL) {
        if (remote_parse(to, other, sizeof other, second, sizeof second,
                         message, size) != 0) {
            return 1;
        }
        if (strcmp(host, other) != 0) {
            snprintf(message, size, "The files are on two different "
                     "computers (%s and %s).", host, other);

            return 1;
        }
    }
    if (net_quote(path, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "%s: the path is too long.", from);

        return 1;
    }
    room = strlen(remote_tilde_function()) + strlen(tail) + strlen(quoted) +
        sizeof second * 4 + 256;
    script = malloc(room);
    if (script == NULL) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    snprintf(script, room, "%sf=%s\n"
             "lmsb_tilde \"${f}\" || { echo \"${lmsb_e}\" >&2; exit 3; }\n"
             "f=${lmsb_r}\n", remote_tilde_function(), quoted);
    if (second[0] != '\0') {
        char more[PATH_MAX * 4 + 8];

        if (strcmp(kind, "chmod") == 0) {
            snprintf(more, sizeof more, "%s", second);
        } else if (net_quote(second, more, sizeof more) != 0) {
            free(script);
            snprintf(message, size, "%s: the path is too long.", to);

            return 1;
        }
        length = strlen(script);
        snprintf(script + length, room - length, "t=%s\n", more);
        if (strcmp(kind, "chmod") != 0) {
            length = strlen(script);
            snprintf(script + length, room - length,
                     "lmsb_tilde \"${t}\" || "
                     "{ echo \"${lmsb_e}\" >&2; exit 3; }\n"
                     "t=${lmsb_r}\n");
        }
    }
    length = strlen(script);
    snprintf(script + length, room - length, "%s", tail);
    if (remote_exec(current, host, script, &output, &length, &status,
                    message, size) != 0) {
        free(script);

        return 1;
    }
    free(script);
    free(output);
    if (status != 0) {
        char text[PATH_MAX + 512];

        snprintf(text, sizeof text, "%s: %s", from, message[0] != '\0' ?
                 message : "the change failed");
        snprintf(message, size, "%s", text);

        return 1;
    }

    return 0;
}
