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
 * Mail: list a mailbox and fetch one message into the buffer through the
 * curl program, with IMAP or POP3.  Sending is not done.
 *
 * The account.  The server, the user and the password (or an OAuth token) are
 * in a file named mail-NAME in the configuration directory (the directory of
 * the configuration file of config.h), which must be a regular file owned by
 * the user with no permission for group or others (mode 0600).  Its lines are
 * "key = value"; a line which begins with # is a comment.  The keys are
 *
 *   protocol   imaps (the default), imap, pop3s or pop3
 *   host       the server
 *   port       the port, if it is not the usual one
 *   user       the name of the account
 *   password   the password
 *   token      an OAuth bearer token (instead of the password)
 *   tls        required (the default) or none: whether a protocol without
 *              the s must change to TLS.  none is only accepted for a host
 *              on this computer (localhost or 127.0.0.1), for the test
 *              server of the tests (tests/test_mailserver.c).
 *
 * The secrets never appear in a macro, in the state file, in a message or on
 * a command line: curl reads them from a private temporary file (mode 0600,
 * made before the job starts and removed when it ends) which "--config" names.
 * A protocol without the s in the end must be able to change to TLS (curl
 * is told to require it).
 *
 * Mailboxes.  For IMAP the mailbox is a name such as INBOX (an empty name
 * lists the mailboxes of the account); POP3 has one mailbox and the name is
 * ignored.  The list has one line for each message (IMAP: the answer of the
 * server to a FETCH of the flags and the envelope (date, subject, from);
 * POP3: the number and the size).  Messages are numbered from one.
 */

#ifndef MAIL_H
#define MAIL_H

#include "remote.h"

#include <stddef.h>

struct mail_account {
    char protocol[16];
    char host[256];
    char port[8];
    char user[256];
    char password[256];
    char token[2048];
    char tls[16];       /* "required" (the default) or "none". */
};


/* The directory of the configuration (the one which holds the file of
 * config.h) from the environment: LMSB_CONFIG and HOME.
 * Returns nonzero if none is known. */
int
mail_config_directory(char *directory, size_t size);


/* Read the account NAME from the directory.  Returns nonzero, with a sentence
 * in "message" (never holding a secret), if the name is not good, the file is
 * missing, its mode is not 0600 or it lacks the host or the user. */
int
mail_load_account(const char *directory, const char *name,
                  struct mail_account *account, char *message, size_t size);


/* The text of the curl configuration for the account, a mailbox and a
 * message number (zero for the list).  Returns nonzero if it does not fit or
 * the mailbox is not good. */
int
mail_curl_config(const struct mail_account *account, const char *mailbox,
                 long number, char *config, size_t size);


/* List a mailbox into the buffer (in the background).  The directory is that
 * of the accounts.  Returns zero when the job started, or nonzero with a
 * sentence in "message". */
int
mail_list(struct net *net, const char *directory, const char *name,
          const char *mailbox, char *message, size_t size);


/* Fetch message "number" (from one) into the buffer. */
int
mail_fetch(struct net *net, const char *directory, const char *name,
           const char *mailbox, long number, char *message, size_t size);

#endif
