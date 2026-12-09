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
 * Keys as data: a key is its name, the text which it makes and its modifiers,
 * which is all that the editor needs to handle it again, and the queue of
 * keys which a macro pushed back.  The keystroke macros (recording, playback
 * and files) are the macro module keystroke, macros/keystroke.cb; the design
 * is in docs/KEY-DESIGN.txt.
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

struct keystroke {
    struct ks_key *queue;       /* The pushed back keys; the next is last. */
    size_t queue_count;
    size_t queue_capacity;
};

void
keystroke_init(struct keystroke *ks);


void
keystroke_free(struct keystroke *ks);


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
