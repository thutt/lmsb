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
 * Remote files, and the background network jobs which mail shares.
 *
 * Everything which goes over a network runs as a subprocess of the job runner
 * of jobs.h: ssh for the remote files, curl for mail.  No library is
 * linked, nothing blocks the window, and a result is delivered when the
 * process ends (net_poll, called from the idle loop of main.c): a text which
 * was read is put into the buffer then, and a message tells what happened.
 * The design is in docs/NETWORK-DESIGN.txt.
 *
 * Remote names.  A name of the form /ssh:USER@HOST:/PATH (the user and the
 * at sign may be left out) is a file on another computer.  The file layer
 * (files.h) asks the hook of this module for every name, so that file_open,
 * file_save and file_set_path of such a name run ssh.  A read tells ssh to
 * run a small sh script on the other end which prints the size and the
 * modification time of the file and then its bytes; a save sends the bytes
 * on the standard input of ssh and the script writes them to a temporary
 * name next to the file, checks the identity (size and modification time)
 * first, keeps the first backup, and renames; the rules of files.h as far
 * as the other end allows.
 *
 * Buffers.  A text which arrives goes into a buffer of the table of buffers
 * (bufferlist.h), through the hooks of struct net_buffers: the text of a
 * remote file goes into the buffer which was current when its read started
 * (the caller made a buffer of its own for it: netbuf.h); the text of a
 * message goes into a new scratch buffer named by the message.  A buffer
 * which was closed meanwhile gets nothing and a message says so.  Without the
 * hooks (a program with one fixed buffer, the tests) every text goes into the
 * buffer given to net_init.
 */

#ifndef REMOTE_H
#define REMOTE_H

#include "askpass.h"
#include "buffer.h"
#include "files.h"
#include "jobs.h"

#include <limits.h>
#include <stddef.h>

/* The jobs which run at the same time; more wait in a queue. */
#define NET_OPS 8
#define HOST_MAX 256
#define NET_LABEL (PATH_MAX + HOST_MAX + 64)
#define NET_MESSAGE (PATH_MAX + 1024)
#define NET_HOSTS 32
#define NET_WATCH 64

/* The exit status of ssh when the connection failed. */
#define SSH_FAILED 255

/* The answers of the identity function of the back end (files.h). */
#define REMOTE_WATCH_READY 0
#define REMOTE_WATCH_PENDING 1
#define REMOTE_WATCH_SKIP 2

/* The bytes of error output of ssh which a job keeps (the last ones). */
#define NET_ERROR 1024

enum net_kind {
    NET_FREE,
    NET_REMOTE_OPEN,
    NET_REMOTE_SAVE,
    NET_REMOTE_WATCH,
    NET_REMOTE_EXEC,
    NET_MAIL_LIST,
    NET_MAIL_FETCH
};

/* Where the messages go (is_error is not zero for an error). */
typedef void (*net_message_fn)(void *context, int is_error, const char *text);

/* The text of the buffer was replaced by something which arrived. */
typedef void (*net_loaded_fn)(void *context);

/* One turn of the main loop of the editor (it reads events, draws and polls
 * the jobs).  A result of zero says that the editor is about to end. */
typedef int (*net_pump_fn)(void *context);

struct net;

/* How the jobs reach the table of buffers.  Numbers are the numbers of
 * bufferlist.h, from one; zero is never a buffer. */
struct net_buffers {
    /* The number of the buffer which owns a file (the file of the slot is the
     * current buffer's), or zero. */
    int (*owner)(void *context, const struct file *file);
    /* The buffer and file of a number; zero if there is such a buffer. */
    int (*lookup)(void *context, int id, struct buffer **buffer,
                  struct file **file);
    /* Make a scratch buffer with a name; returns its number or zero. */
    int (*create)(void *context, const char *name);
    /* Show a buffer in the current window. */
    void (*show)(void *context, int id);
    /* The text of a buffer was replaced by something which arrived. */
    void (*loaded)(void *context, int id);
    /* Put the cursor of every view of the buffer at a line and a column (a
     * file which was read again keeps the place of the person); may be NULL. */
    void (*restore)(void *context, int id, size_t line, size_t column);
    /* Where the cursor of the buffer is to be put after a read, or zero (the
     * start of the text).  "reload" is not zero when the buffer holds this
     * very file already.  May be NULL. */
    int (*view)(void *context, int id, int reload, size_t *line,
                size_t *column);
    void *context;
};

/* The state of a job which has not ended. */
enum net_op_state {
    OP_WAITING = 1,     /* In the queue. */
    OP_RUNNING,
    OP_DEAD             /* Could not start; the submit reports it. */
};

/* The state of the shared connection of a host. */
enum net_host_state {
    HOST_DOWN,          /* No connection is known. */
    HOST_CONNECTING,    /* One job makes it (and asks); the others wait. */
    HOST_UP
};

/* One network job, from its start to the end of its process. */
struct net_op {
    struct net *net;
    struct net_op *next;
    enum net_kind kind;
    enum net_op_state state;
    int job;
    char tag[ASKPASS_TAG];          /* Tells the questions of ssh apart. */
    char host[HOST_MAX];            /* The ssh host, or empty. */
    char *line;                     /* The line for sh; from malloc. */
    char *(*make_line)(struct net_op *op, char *message, size_t size);
    int force;
    int connector;                  /* It makes the connection (may ask). */
    int submitting;
    unsigned long epoch;            /* Of the watch, at its start. */
    int restore;                    /* Keep the cursor after the read. */
    size_t restore_line;
    size_t restore_column;
    char *data;
    size_t length;
    size_t capacity;
    char error[NET_ERROR];          /* The last error output. */
    size_t error_length;
    char label[NET_LABEL];
    char secret_file[PATH_MAX];     /* A private file to remove at the end. */
    char data_file[PATH_MAX];       /* The text of a save, to remove too. */
    struct file *file;
    int target;                     /* The number of the buffer it serves. */
    unsigned long changes;          /* The change count at the start. */
    int check;                      /* A save checks the identity. */
    int memory_failed;
    int finished;                   /* An exec job ended (see remote_exec). */
    int detached;                   /* Nobody waits for an exec job. */
    int failed;                     /* An exec job could not run; see reason. */
    int status;                     /* The exit status of an exec job. */
    char reason[256];
};

struct net_host {
    char name[HOST_MAX];            /* USER@HOST or HOST; empty if free. */
    enum net_host_state state;
    long last;                      /* When a job of it last ended. */
    int used;                       /* A shared connection was started. */
};

/* The last answer about the identity of an open remote file. */
struct net_watch {
    int id;                         /* The buffer; zero for a free slot. */
    unsigned long epoch;            /* Changed by a read or a save. */
    int running;                    /* A job asks. */
    int have;                       /* "answer" is valid. */
    int fresh;                      /* Not yet given to the checker. */
    int missing;                    /* The file does not exist. */
    struct file_identity answer;
};

struct net {
    struct jobs jobs;
    struct net_op *ops;             /* Every job, in the order of the queue. */
    struct net_host host[NET_HOSTS];
    size_t host_next;
    struct net_watch watch[NET_WATCH];
    int watch_ready;
    struct askpass *askpass;        /* NULL: ssh never asks (BatchMode). */
    char helper[PATH_MAX];          /* The program lmsb-askpass. */
    unsigned long serial;
    int restore;                    /* The next read keeps the cursor. */
    size_t restore_line;
    size_t restore_column;
    /* Whether a macro handler serves a name (it then does the work, and the
     * name is not expanded here).  May be NULL. */
    int (*claimed)(void *context, const char *name);
    void *claimed_context;
    struct buffer *buffer;
    struct file *file;
    net_message_fn message;
    net_loaded_fn loaded;
    void *context;
    const struct net_buffers *buffers;  /* NULL, or &own. */
    struct net_buffers own;
    int hooked;
    net_pump_fn pump;               /* Runs the editor while a call waits. */
    void *pump_context;
};


/* Prepare the network jobs for the buffer and its file, and install the hook
 * of the file layer for remote names.  "message" and "loaded" may be NULL. */
void
net_init(struct net *net, struct buffer *buffer, struct file *file,
         net_message_fn message, net_loaded_fn loaded, void *context);


/* Let the jobs use the table of buffers (the hooks are copied); NULL goes back
 * to the one buffer of net_init. */
void
net_set_buffers(struct net *net, const struct net_buffers *buffers);


/*
 * Let ssh ask: it is run with SSH_ASKPASS_REQUIRE=force and "helper" (the
 * program lmsb-askpass, an absolute path) as SSH_ASKPASS, and with one shared
 * connection for each host (ControlMaster, the socket in the private
 * directory of "askpass").  Without this, or when the helper cannot be run,
 * ssh runs with BatchMode=yes and never asks.  The shared connections are
 * closed by net_free; "askpass" must live until then.
 */
void
net_set_askpass(struct net *net, struct askpass *askpass, const char *helper);


/* Give the calls which wait for the other end (remote_exec and what is built
 * on it) the loop of the editor, so that a question of ssh can be answered and
 * the window is drawn meanwhile.  Without it they poll the jobs themselves. */
void
net_set_pump(struct net *net, net_pump_fn pump, void *context);


/*
 * Run a script with sh on the other end and wait for it, through the shared
 * connection of the host (a question of ssh is asked as for any job).  The
 * text which the script writes to its standard output goes to "output" (from
 * malloc, ended by a zero byte; free it) and its status to "status".  Returns
 * zero when the script ran, whatever its status, and nonzero with a sentence
 * in "message" when it could not (no connection, the question was cancelled,
 * no memory).  "host" is USER@HOST or HOST.  The error output of the script
 * is kept apart; its last line is in "message" when "status" is not zero and
 * the output is empty.
 */
int
remote_exec(struct net *net, const char *host, const char *script,
            char **output, size_t *length, int *status, char *message,
            size_t size);


/*
 * The line for sh which runs a command on the other end, in a directory of
 * it, with the connection which is up (this makes sure that it is; a question
 * may be asked).  The text which the command writes, its standard error
 * output included, comes out of the line as it would for a local command.
 * "line" is from malloc.  Returns zero, or nonzero with a sentence.
 */
int
remote_command_line(struct net *net, const char *host, const char *directory,
                    const char *command, char **line, char *message,
                    size_t size);


/*
 * The line for sh which runs a program (the shell of the other end when
 * "command" is empty) on a terminal of the other end, in the remote
 * directory "directory" (a name /ssh:HOST:/DIR), through the shared
 * connection.  For the terminals of term.h: ssh is told to make a terminal on
 * the other end.  "line" is from malloc.  Returns zero, or nonzero with a
 * sentence.
 */
int
remote_terminal_line(struct net *net, const char *directory,
                     const char *command, char **line, char *message,
                     size_t size);


/* Whether a watch answer arrived since the last call (clears the mark), so
 * that the check of the files can look at it at once. */
int
net_take_watch_ready(struct net *net);


/* The next read of a remote file puts the cursor back at the line and the
 * column (for a file which is read again after a change on the other end). */
void
net_restore_view(struct net *net, size_t line, size_t column);


/* End every job, close the shared connections, remove the private files and
 * the hook. */
void
net_free(struct net *net);


/* Read what the jobs wrote and deliver the results of the jobs which ended.
 * Never blocks. */
void
net_poll(struct net *net);


/* Wait until no job runs, with the loop of the editor running meanwhile when
 * net_set_pump gave one (else as net_wait). */
void
net_finish(struct net *net);


/* The time to wait for an event of the main loop: a few milliseconds while a
 * job runs, and -1 (for ever) when none does. */
int
net_wait_ms(const struct net *net);


/* Wait until no job runs (for tests). */
void
net_wait(struct net *net);


/* The number of jobs which have not ended, with those which wait. */
size_t
net_active(const struct net *net);


/* Whether the name is a remote name (it begins with /ssh: and has the form
 * above). */
int
remote_is_name(const char *name);


/*
 * Split a remote name into the host (USER@HOST or HOST) and the path on that
 * host.  Returns nonzero, with a sentence in "message", for a name which is
 * not good (no path, a host with a character which is not safe, a host which
 * begins with a dash).
 */
int
remote_parse(const char *name, char *host, size_t host_size, char *path,
             size_t path_size, char *message, size_t message_size);


/* The text of the shell function lmsb_tilde, for the scripts which take a
 * path (see remote_expand).  "lmsb_tilde PATH" sets lmsb_r to the expanded
 * path, or returns 1 with the reason in lmsb_e. */
const char *
remote_tilde_function(void);


/*
 * The remote name with a leading tilde of its path expanded on the other end
 * (the home directory of the login user of the connection for "~", of the
 * user NAME for "~NAME"; nothing else is expanded), into "out".  A name
 * which has no tilde is copied as it is, without any call.  The call waits
 * for the other end like remote_exec.  Returns nonzero, with a sentence in
 * "message", when the name cannot be expanded (an unknown user, no
 * connection).
 */
int
remote_expand(struct net *net, const char *name, char *out, size_t size,
              char *message, size_t message_size);


/* Read a remote file into the buffer in the background.  Returns zero when
 * the job started, nonzero with a sentence in "message" when it did not. */
int
remote_open(struct net *net, const char *name, char *message, size_t size);


/* The back end of the file layer for remote names. */
const struct file_backend *
remote_backend(void);


/* ---- For url.c and mail.c ---- */

/* Whether a program is in PATH. */
int
net_have_program(const char *name);


/* Quote a text for a shell with single quotes.  Returns nonzero if it does
 * not fit. */
int
net_quote(const char *text, char *out, size_t size);


/* Make a file with mode 0600 with the given bytes, in TMPDIR or /tmp; its
 * path goes to "path".  Returns nonzero on failure. */
int
net_make_private(const char *bytes, size_t length, char *path, size_t size);


/* Take a free slot for a job.  Returns NULL when all are used. */
struct net_op *
net_op_new(struct net *net, enum net_kind kind, const char *label);


/* Give a slot back without starting a job. */
void
net_op_drop(struct net_op *op);


/* Start the job of a slot with a line for sh.  Returns zero, or nonzero with
 * a sentence in "message" (the slot is then given back). */
int
net_op_run(struct net_op *op, const char *shell, char *message, size_t size);

#endif
