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
 * Keystroke macros: the keys which a person pressed, recorded, played back
 * and kept in a file, and the queue of keys which a macro pushed back.  The
 * design is in docs/KEY-DESIGN.txt.  Nothing here knows of the editor: the
 * keys are given to a function which the caller supplies.
 *
 * A recorded key is its name, the text which it makes and its modifiers,
 * which is all that the editor needs to handle it again.
 */

#ifndef KEYSTROKE_H
#define KEYSTROKE_H

#include <stddef.h>
#include <stdint.h>

#define KS_NAME 48
#define KS_TEXT 16
#define KS_MAX_KEYS 100000
#define KS_MAX_DEPTH 4

struct ks_key {
    char name[KS_NAME];
    char text[KS_TEXT];
    int mods;
};

enum ks_state {
    KS_IDLE,
    KS_RECORDING,
    KS_PLAYING
};

struct keystroke {
    struct ks_key *keys;        /* The recorded keys. */
    size_t count;
    size_t capacity;
    enum ks_state state;
    size_t depth;               /* How many playbacks are running. */
    struct ks_key *queue;       /* The pushed back keys; the next is last. */
    size_t queue_count;
    size_t queue_capacity;
};

/* Gives one key to the editor.  Returns zero if the key worked, nonzero if it
 * failed (the playback then stops). */
typedef int (*ks_deliver)(void *context, const struct ks_key *key);


void
keystroke_init(struct keystroke *ks);


void
keystroke_free(struct keystroke *ks);


/*
 * Start recording (the old recording is thrown away), or stop.  Stopping
 * takes away the last key, which is the key that stopped the recording.
 * Returns the new state; when recording cannot start, KS_IDLE.
 */
enum ks_state
keystroke_toggle(struct keystroke *ks);


/* Record a key if recording.  Returns nonzero if memory or the limit is
 * exhausted (recording stops). */
int
keystroke_record(struct keystroke *ks, const struct ks_key *key);


/*
 * Play the recording back "times" times through "deliver".  Returns zero
 * when every key worked, one when a key failed (the playback stopped there),
 * two if there is nothing recorded, three if recording or playing is going on
 * too deeply to play (a playback may start a playback, to a depth of
 * KS_MAX_DEPTH), and four if "times" is below one.
 */
int
keystroke_play(struct keystroke *ks, int64_t times, ks_deliver deliver,
               void *context);


/* Write the recording to a file as plain text, and read it back.  Return
 * zero on success; otherwise a sentence is written to "message". */
int
keystroke_save(const struct keystroke *ks, const char *path, char *message,
               size_t size);


int
keystroke_load(struct keystroke *ks, const char *path, char *message,
               size_t size);


/* Put a key at the front of the queue of pushed back keys. */
int
keystroke_push_back(struct keystroke *ks, const struct ks_key *key);


/* Take the next pushed back key.  Returns zero if there is none. */
int
keystroke_pop_back(struct keystroke *ks, struct ks_key *key);


/* The next pushed back key without taking it, or NULL. */
const struct ks_key *
keystroke_peek_back(const struct keystroke *ks);


/* Throw the pushed back keys away. */
void
keystroke_flush(struct keystroke *ks);


/* Make a key from a canonical name in angle brackets ("<Alt-x>"): the name
 * without brackets, the text which the key makes (the character for a key of
 * one character, otherwise nothing), the modifiers.  Returns nonzero if the
 * name is bad. */
int
keystroke_key_from_name(const char *bracketed, struct ks_key *key);

#endif
