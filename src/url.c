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

/* Reading URLs.  See url.h. */

#define _POSIX_C_SOURCE 200809L

#include "url.h"
#include "conv.h"

#include <stdio.h>
#include <string.h>

#define URL_MAX 4096
#define CONFIG_MAX (URL_MAX * 2 + 1024)


int
url_config_quote(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    if (size < 3) {
        return 1;
    }
    out[used] = '"';
    used++;
    for (i = 0; text[i] != '\0'; i++) {
        unsigned char c = conv_uchar(text[i]);

        if (c < 0x20 || c == 0x7f) {
            return 1;
        }
        if (used + (c == '"' || c == '\\' ? 2 : 1) + 2 > size) {
            return 1;
        }
        if (c == '"' || c == '\\') {
            out[used] = '\\';
            used++;
        }
        out[used] = text[i];
        used++;
    }
    out[used] = '"';
    used++;
    out[used] = '\0';

    return 0;
}


int
url_check(const char *url, char *message, size_t size)
{
    size_t i;

    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        snprintf(message, size, "Only http and https addresses are read.");

        return 1;
    }
    if (strlen(url) >= URL_MAX) {
        snprintf(message, size, "The address is too long.");

        return 1;
    }
    for (i = 0; url[i] != '\0'; i++) {
        unsigned char c = conv_uchar(url[i]);

        if (c <= 0x20 || c == 0x7f) {
            snprintf(message, size, "The address has a blank or a control "
                     "character; write it as %%20.");

            return 1;
        }
    }
    if (url[strlen("http://") + (url[4] == 's' ? 1 : 0)] == '\0') {
        snprintf(message, size, "The address has no host.");

        return 1;
    }

    return 0;
}


int
url_run_curl(struct net *net, enum net_kind kind, const char *label,
             const char *config, char *message, size_t size)
{
    char quoted[PATH_MAX * 2];
    char line[PATH_MAX * 3];
    struct net_op *op;

    if (net_have_program("curl") == 0) {
        snprintf(message, size, "The program curl is not installed (package "
                 "curl; see scripts/prereqs.list).");

        return 1;
    }
    op = net_op_new(net, kind, label);
    if (op == NULL) {
        snprintf(message, size, "Too many network jobs are running.");

        return 1;
    }
    if (net_make_private(config, strlen(config), op->secret_file,
                         sizeof op->secret_file) != 0) {
        net_op_drop(op);
        snprintf(message, size, "Cannot make the private file for curl.");

        return 1;
    }
    if (net_quote(op->secret_file, quoted, sizeof quoted) != 0) {
        net_op_drop(op);
        snprintf(message, size, "The temporary directory name is too long.");

        return 1;
    }
    snprintf(line, sizeof line, "exec curl --config %s", quoted);

    return net_op_run(op, line, message, size);
}


/* The address without a user name and password, for messages. */
static void
public_label(const char *url, char *label, size_t size)
{
    const char *authority = strstr(url, "://") + 3;
    size_t authority_length = strcspn(authority, "/?#");
    const char *at = NULL;
    size_t i;

    for (i = 0; i < authority_length; i++) {
        if (authority[i] == '@') {
            at = authority + i;
        }
    }
    if (at == NULL) {
        snprintf(label, size, "%s", url);
    } else {
        snprintf(label, size, "%.*s%s", conv_int(authority - url), url, at + 1);
    }
}


int
url_read(struct net *net, const char *url, char *message, size_t size)
{
    char quoted[URL_MAX * 2 + 8];
    char config[CONFIG_MAX];
    char label[URL_MAX];

    message[0] = '\0';
    if (url_check(url, message, size) != 0) {
        return 1;
    }
    if (url_config_quote(url, quoted, sizeof quoted) != 0) {
        snprintf(message, size, "The address cannot be used.");

        return 1;
    }
    snprintf(config, sizeof config,
             "url = %s\n"
             "silent\n"
             "show-error\n"
             "fail\n"
             "location\n"
             "max-redirs = 5\n"
             "proto = \"=http,https\"\n"
             "proto-redir = \"=http,https\"\n"
             "connect-timeout = 30\n"
             "max-time = 300\n", quoted);

    public_label(url, label, sizeof label);

    return url_run_curl(net, NET_URL, label, config, message, size);
}
