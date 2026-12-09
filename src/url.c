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

/* The curl helpers.  See url.h. */

#define _POSIX_C_SOURCE 200809L

#include "url.h"
#include "conv.h"

#include <stdio.h>
#include <string.h>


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
