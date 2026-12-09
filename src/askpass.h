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
 * The questions of ssh (item C167).  ssh is run with SSH_ASKPASS_REQUIRE=force
 * and with the small program lmsb-askpass (src/askpass_main.c) as its
 * SSH_ASKPASS.  That program connects to a unix socket of the editor, which
 * this module serves, and sends the question; the editor shows it and gives
 * the answer back, and the program prints it for ssh.  Nothing is stored.
 *
 * The private directory.  The module makes a directory with the mode 0700
 * (mkdtemp) and keeps in it the socket of the questions (named "a") and the
 * sockets of the shared connections of ssh (named "m-" and a hash).  The name
 * of a unix socket is limited to 107 bytes, and ssh adds 17 bytes to the name
 * of its socket while it makes it, so the directory is made in a short place:
 * XDG_RUNTIME_DIR, TMPDIR or /tmp, the first one whose name has at most 40
 * bytes.
 *
 * The protocol.  The program sends the tag of the job (which job of the
 * editor asked), a line with the value of SSH_ASKPASS_PROMPT ("confirm",
 * "none" or empty) and the text of the question, then shuts down the sending
 * side.  The module answers with the letter A and the bytes of the answer, or
 * the letter C for a cancel, and closes the connection.
 *
 * The question reaches the editor through the hook "ask", which is called
 * from askpass_poll.  The hook may answer at once or later, with
 * askpass_answer: the editor stays usable while a question is open.
 */

#ifndef ASKPASS_H
#define ASKPASS_H

#include <limits.h>
#include <stddef.h>

#define ASKPASS_CLIENTS 8
#define ASKPASS_TAG 48
#define ASKPASS_TEXT 4096
#define ASKPASS_CANCELLED 16

/* The questions of macros (ask_user) have ids from here up; the ones of the
 * programs which ssh runs are numbered from one. */
#define ASKPASS_MACRO_ID 16777216

/* How a question is shown and answered. */
enum askpass_kind {
    ASKPASS_SECRET,     /* A password or a passphrase: not echoed. */
    ASKPASS_YESNO,      /* A host key question: the answer is yes or no. */
    ASKPASS_INFO        /* A text for the person; the answer is empty. */
};

struct askpass_question {
    int id;                         /* The id to give to askpass_answer. */
    char tag[ASKPASS_TAG];          /* The job which asks. */
    enum askpass_kind kind;
    char prompt[ASKPASS_TEXT];
};

typedef void (*askpass_ask_fn)(void *context,
                               const struct askpass_question *question);

struct askpass_client {
    int fd;                         /* Minus one for a free slot. */
    int id;
    int asked;                      /* The hook has the question. */
    enum askpass_kind kind;
    char tag[ASKPASS_TAG];
    char data[ASKPASS_TEXT + ASKPASS_TAG + 32];
    size_t length;
};

struct askpass {
    char directory[PATH_MAX];       /* Empty when not started. */
    char socket[PATH_MAX];
    int listen_fd;
    struct askpass_client client[ASKPASS_CLIENTS];
    int next_id;
    askpass_ask_fn ask;
    void *context;
    char cancelled[ASKPASS_CANCELLED][ASKPASS_TAG];
    size_t cancelled_next;
    unsigned long questions;        /* How many questions came. */
};


/*
 * Make the private directory and start to listen.  "base" is the place for
 * the directory (NULL chooses as the text above says).  Returns zero, or
 * nonzero with a sentence in "message".
 */
int
askpass_start(struct askpass *ap, const char *base, askpass_ask_fn ask,
              void *context, char *message, size_t size);


/* Close everything and remove the directory and what is in it. */
void
askpass_stop(struct askpass *ap);


/* Accept the programs which ask, read their questions and call the hook for
 * each one which is complete.  Never blocks. */
void
askpass_poll(struct askpass *ap);


/*
 * Answer a question.  A NULL answer is a cancel.  An answer "no" to a
 * question of the kind ASKPASS_YESNO counts as a cancel too (the job ends
 * with the message that the person refused).
 */
void
askpass_answer(struct askpass *ap, int id, const char *answer);


/* Whether the person cancelled a question of the job with this tag. */
int
askpass_was_cancelled(const struct askpass *ap, const char *tag);


/* The private directory ("" when not started). */
const char *
askpass_directory(const struct askpass *ap);


/* The path of the socket of the questions ("" when not started). */
const char *
askpass_socket(const struct askpass *ap);


/* Set up a unix socket address for a path of at most 107 bytes and call
 * bind or connect (not zero) on the descriptor.  For this module and the
 * program lmsb-askpass.  Returns what bind or connect returned. */
int
askpass_unix_call(int fd, const char *path, int connect_it);

#endif
