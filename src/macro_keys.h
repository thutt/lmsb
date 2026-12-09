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
 * The keys of the editor: the key table and the key maps (keytable.h), the
 * keystroke macros (keystroke.h) and the primitives of the macro language
 * which use them (assign_to_key, keyboard_push, remember, playback,
 * read_char, load_key_table and the others; the list is in
 * docs/MACRO-PRIMITIVES.txt, the design in docs/KEY-DESIGN.txt).
 *
 * One struct macro_keys belongs to the editor; the primitives find it through
 * the pointer "keys" of struct macro_editor.  The editor calls three
 * functions from the handling of a key: macro_keys_note (every key, for
 * recording), macro_keys_resolve (which command the key has) and
 * macro_keys_next_pushed (a key which a macro pushed back).
 */

#ifndef MACRO_KEYS_H
#define MACRO_KEYS_H

#include "keystroke.h"
#include "keytable.h"
#include "macro.h"

#include <limits.h>
#include <stddef.h>

#define MK_COMMAND KT_COMMAND
#define MK_MODULE 64

/* Gives a key to the editor as if it was pressed; zero if it worked. */
typedef int (*mk_deliver)(void *context, const struct ks_key *key);

/* Waits for a key and stores it; returns zero when there is none. */
typedef int (*mk_reader)(void *context, struct ks_key *key);

/* The time in seconds, from any starting point. */
typedef long (*mk_clock)(void *context);

/* The most that key_times takes. */
#define KEY_TIMES_MAX 1000000

struct macro_keys {
    struct keytable table;
    struct keystroke ks;
    struct macro_engine *engine;
    char user_path[PATH_MAX];       /* The key file of the user, or "". */
    char *user_text;                /* Its text as it was read or written. */
    size_t user_length;
    mk_deliver deliver;
    void *deliver_context;
    mk_reader reader;
    void *reader_context;
    mk_clock clock;
    void *clock_context;
    long last_key_time;
    long idle_default;
    long ctrl_state;
    char current[MK_COMMAND];       /* The command which runs now. */
    unsigned depth;                 /* Pushed back keys being handled. */
    unsigned long times;            /* How often the key runs (key_times). */
};

enum mk_resolve {
    MK_RUN,             /* The key has a command (given back). */
    MK_PENDING,         /* The key begins a sequence; the next one decides. */
    MK_UNASSIGNED,      /* The key has no command. */
    MK_BAD_SEQUENCE     /* The key ends a sequence which is not assigned. */
};


/* Make the state for an engine (not owned).  Returns nonzero if memory is
 * short. */
int
macro_keys_init(struct macro_keys *keys, struct macro_engine *engine);


void
macro_keys_free(struct macro_keys *keys);


/* Register the primitives.  The engine's own assign_to_key is replaced by
 * the one which uses the key maps, so call this after macro_lib_register.
 * Returns nonzero on failure. */
int
macro_keys_register(struct macro_engine *engine);


/* The file of the user's key assignments (a whole path, or "" for none). */
void
macro_keys_set_user_path(struct macro_keys *keys, const char *path);


/* The hooks: how a key is given to the editor (for playback and for pushed
 * back keys), how a key is read (read_char), and the time. */
void
macro_keys_set_deliver(struct macro_keys *keys, mk_deliver deliver,
                       void *context);


void
macro_keys_set_reader(struct macro_keys *keys, mk_reader reader,
                      void *context);


void
macro_keys_set_clock(struct macro_keys *keys, mk_clock clock, void *context);


/*
 * Note a key which the person pressed (or a pushed back key): record it if
 * recording, and keep the time for inq_idle_time.
 */
void
macro_keys_note(struct macro_keys *keys, const char *name, const char *text,
                int mods);


/*
 * Find the command of a key by its name (as keynames.h writes it) through the
 * key maps, with the sequences.  On MK_RUN the command and the module which
 * gave it ("" for none) are written to the buffers.
 */
enum mk_resolve
macro_keys_resolve(struct macro_keys *keys, const char *name, char *command,
                   size_t command_size, char *module, size_t module_size);


/* The next pushed back key; zero if there is none. */
int
macro_keys_next_pushed(struct macro_keys *keys, struct ks_key *key);


/* Say which command runs (for inq_command). */
void
macro_keys_set_current(struct macro_keys *keys, const char *command);


/*
 * Read a key table file (found like a macro file, in the macro path) into
 * the global map.  Returns the number of problems, or -1 if the file was not
 * found.  "report" gets the sentences.
 */
int
macro_keys_load_table(struct macro_keys *keys, const char *name,
                      struct kt_report *report);


/* Read the user's key file, if there is one, after the system table. */
int
macro_keys_load_user(struct macro_keys *keys, struct kt_report *report);


/* Assign a key for the user, now and in the user's key file; or take it away
 * (command NULL).  Returns zero, or nonzero with a sentence. */
int
macro_keys_user_set(struct macro_keys *keys, const char *seq,
                    const char *command, char *message, size_t size);


/* Forget the user's own line for the key (it goes back to the system's). */
int
macro_keys_user_reset(struct macro_keys *keys, const char *seq, char *message,
                      size_t size);

#endif
