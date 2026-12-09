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


/* The names of files on other systems.  See remname.h. */

#define _POSIX_C_SOURCE 200809L

#include "remname.h"
#include "conv.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>


int
remote_is_name(const char *name)
{
    return strncmp(name, "/ssh:", 5) == 0 && strchr(name + 5, ':') != NULL;
}


/* Whether a host is made of the characters which are safe in an ssh
 * command: no dash first, no blank, no quote. */
static int
host_is_safe(const char *host)
{
    size_t i;

    if (host[0] == '\0' || host[0] == '-' || host[0] == '@') {
        return 0;
    }
    for (i = 0; host[i] != '\0'; i++) {
        unsigned char c = conv_uchar(host[i]);

        if (isalnum(c) == 0 && c != '.' && c != '_' && c != '-' &&
            c != '@' && c != '+') {
            return 0;
        }
    }

    return 1;
}


int
remote_parse(const char *name, char *host, size_t host_size, char *path,
             size_t path_size, char *message, size_t message_size)
{
    const char *colon;
    size_t length;

    if (remote_is_name(name) == 0) {
        snprintf(message, message_size, "%s: not a remote name (use "
                 "/ssh:user@host:/path).", name);

        return 1;
    }
    colon = strchr(name + 5, ':');
    if (colon == NULL) {
        snprintf(message, message_size, "%s: not a remote name (use "
                 "/ssh:user@host:/path).", name);

        return 1;
    }
    length = conv_size(colon - (name + 5));
    if (length >= host_size || length >= HOST_MAX) {
        snprintf(message, message_size, "%s: the host name is too long.",
                 name);

        return 1;
    }
    memcpy(host, name + 5, length);
    host[length] = '\0';
    if (host_is_safe(host) == 0) {
        snprintf(message, message_size, "%s: the host is not good (letters, "
                 "digits and . _ - @ + only, no dash first).", name);

        return 1;
    }
    if (colon[1] == '\0' || strlen(colon + 1) >= path_size) {
        snprintf(message, message_size, "%s: there is no path, or it is too "
                 "long.", name);

        return 1;
    }
    snprintf(path, path_size, "%s", colon + 1);

    return 0;
}


size_t
remote_prefix(const char *name)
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
remote_present(const char *path)
{
    return remote_is_name(path) != 0 || access(path, F_OK) == 0;
}
