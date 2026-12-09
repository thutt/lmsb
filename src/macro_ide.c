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

/* The primitives of the control server and the network.  See macro_ide.h. */

#define _POSIX_C_SOURCE 200809L

#include "macro_ide.h"

#include "ide.h"
#include "mail.h"
#include "macro_edit.h"
#include "remote.h"
#include "url.h"
#include "conv.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/*
 * The primitive ide_start (path, actual) starts the control server on the
 * socket at the path (an empty path chooses LMSB_SOCKET or the default) and
 * puts the path in use into the variable "actual".  Returns 1 if the server
 * runs now, and 0, with a message, if it could not start.
 */
static int
prim_ide_start(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char message[PATH_MAX + 256];

    if (ed->ide == NULL) {
        complain(call, "There is no control server.");

        return macro_return_int(call, 0);
    }
    if (ide_start(ed->ide, macro_arg_string(call, 0), message,
                  sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 1, ed->ide->path) != 0) {
        return 1;
    }
    macro_call_message(call, 0, message);

    return macro_return_int(call, 1);
}


/* The primitive ide_stop () stops the server.  Returns 1 if it ran. */
static int
prim_ide_stop(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int was_running;

    if (ed->ide == NULL) {
        return macro_return_int(call, 0);
    }
    was_running = ide_running(ed->ide);
    ide_stop(ed->ide);

    return macro_return_int(call, was_running);
}


/* The primitive ide_clients () gives the number of clients (zero when the
 * server does not run). */
static int
prim_ide_clients(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (ed->ide == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(ide_clients(ed->ide)));
}


/* Whether the network is there; complains if not. */
static struct net *
net_of(struct macro_call *call)
{
    struct net *net = editor_of(call)->net;

    if (net == NULL) {
        complain(call, "There is no network support.");
    }

    return net;
}


/*
 * The primitive remote_open (name) reads the remote file /ssh:user@host:/path
 * into the buffer in the background.  Returns 1 if the job started, and 0,
 * with a message, if it did not.  The text appears when it arrives, and a
 * message says so.
 */
static int
prim_remote_open(struct macro_call *call)
{
    struct net *net = net_of(call);
    char message[NET_MESSAGE];

    if (net == NULL) {
        return macro_return_int(call, 0);
    }
    if (remote_open(net, macro_arg_string(call, 0), message,
                    sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    macro_call_message(call, 0, "Reading the remote file in the background.");

    return macro_return_int(call, 1);
}


/*
 * The primitive net_wait () waits until the jobs of the network have ended:
 * the reads and saves of remote files, URLs and mail.  The editor goes on
 * working while it waits (a question of ssh is answered in its dialog).
 * Returns 1.  A macro which opens a remote file and then moves to a line
 * calls it between the two.
 */
static int
prim_net_wait(struct macro_call *call)
{
    struct net *net = net_of(call);

    if (net != NULL) {
        net_finish(net);
    }

    return macro_return_int(call, 1);
}


/* The primitive url_read (url) reads an http or https address into the
 * buffer in the background.  Returns 1 if the job started, else 0. */
static int
prim_url_read(struct macro_call *call)
{
    struct net *net = net_of(call);
    char message[NET_MESSAGE];

    if (net == NULL) {
        return macro_return_int(call, 0);
    }
    if (url_read(net, macro_arg_string(call, 0), message,
                 sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    macro_call_message(call, 0, "Reading the address in the background.");

    return macro_return_int(call, 1);
}


/* The primitive mail_list (account, mailbox) lists a mailbox into the buffer
 * in the background.  Returns 1 if the job started, else 0. */
static int
prim_mail_list(struct macro_call *call)
{
    struct net *net = net_of(call);
    char message[NET_MESSAGE];
    char directory[PATH_MAX];

    if (net == NULL) {
        return macro_return_int(call, 0);
    }
    if (mail_config_directory(directory, sizeof directory) != 0) {
        complain(call, "The configuration directory is not known.");

        return macro_return_int(call, 0);
    }
    if (mail_list(net, directory, macro_arg_string(call, 0),
                  macro_arg_string(call, 1), message, sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    macro_call_message(call, 0, "Listing the mailbox in the background.");

    return macro_return_int(call, 1);
}


/* The primitive mail_fetch (account, mailbox, number) reads one message
 * (counted from 1) into the buffer in the background.  Returns 1 if the job
 * started, else 0. */
static int
prim_mail_fetch(struct macro_call *call)
{
    struct net *net = net_of(call);
    char message[NET_MESSAGE];
    char directory[PATH_MAX];

    if (net == NULL) {
        return macro_return_int(call, 0);
    }
    if (mail_config_directory(directory, sizeof directory) != 0) {
        complain(call, "The configuration directory is not known.");

        return macro_return_int(call, 0);
    }
    if (macro_arg_int(call, 2) < 1 || macro_arg_int(call, 2) > 1000000000) {
        complain(call, "The message number is from 1 to 1000000000.");

        return macro_return_int(call, 0);
    }
    if (mail_fetch(net, directory, macro_arg_string(call, 0),
                   macro_arg_string(call, 1), conv_long(macro_arg_int(call, 2)),
                   message, sizeof message) != 0) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    macro_call_message(call, 0, "Fetching the message in the background.");

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "ide_start", "sS", prim_ide_start },
    { "ide_stop", "", prim_ide_stop },
    { "ide_clients", "", prim_ide_clients },
    { "remote_open", "s", prim_remote_open },
    { "net_wait", "", prim_net_wait },
    { "url_read", "s", prim_url_read },
    { "mail_list", "ss", prim_mail_list },
    { "mail_fetch", "ssi", prim_mail_fetch }
};


int
macro_ide_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
