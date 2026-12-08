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
 * The key table as data, and the key maps.  The design is in
 * docs/KEY-DESIGN.txt.  Nothing here knows of X, of the screen or of the
 * macro engine, so that every rule is tested alone.
 *
 * A key map is a set of assignments from a key sequence to a command.  A
 * sequence is one or more key names in angle brackets, as the manual writes
 * them: "<Alt-w>", "<Alt-k><x>".  The names are those of keynames.h; a name
 * is made canonical (the modifiers in the order Shift, Ctrl, Alt) when it is
 * read, so that "<Alt-Ctrl-x>" and "<Ctrl-Alt-x>" are the same key.
 *
 * Maps.  There is one global map (id KT_GLOBAL), any number of others made
 * by keytable_new_map, a stack of maps and one local map.  A lookup goes
 * through the stack from the top, then the local map, then the global map;
 * the first assignment found wins.
 *
 * Sequences.  The keys of a sequence are given one at a time.  The keys so
 * far are the pending sequence.  If an assignment has exactly the pending
 * sequence, the command runs.  Otherwise, if the pending sequence is the
 * beginning of a longer assignment, the key is kept and the next key
 * decides.  Otherwise the sequence is not assigned.  There is no timeout.
 *
 * The table file is a plain text file of lines (see keytable_load):
 *
 *     # A comment.
 *     <Alt-w>        write_buffer
 *     <Alt-k><x>     mark 1
 *     unassign <Alt-w>
 *     map NAME       (the lines which follow go to the map NAME)
 *     map global     (and back to the global map)
 */

#ifndef KEYTABLE_H
#define KEYTABLE_H

#include <stddef.h>
#include <stdint.h>

#define KT_GLOBAL 1
#define KT_SEQ 96           /* The size of a canonical sequence, with NUL. */
#define KT_MAX_KEYS 4       /* The most keys in one sequence. */
#define KT_STACK 16
#define KT_NAME 32
#define KT_COMMAND 400      /* The size of a command, with NUL. */
#define KT_ERROR_TEXT 160

struct kt_binding {
    char seq[KT_SEQ];
    char *command;          /* The command, with its arguments. */
    char *module;           /* The module which gave it, or "". */
    unsigned long load;     /* The number of the load which made it. */
};

struct kt_map {
    int id;
    char name[KT_NAME];
    struct kt_binding *items;
    size_t count;
    size_t capacity;
};

struct keytable {
    struct kt_map *maps;
    size_t map_count;
    size_t map_capacity;
    int next_id;
    int stack[KT_STACK];
    size_t depth;
    int local;
    char pending[KT_SEQ];
    unsigned long load;     /* The number of the last load. */
};

/* What a lookup of the pending sequence found. */
enum kt_found {
    KT_NONE,        /* Nothing is assigned, and nothing begins like it. */
    KT_PREFIX,      /* It begins longer assignments; the next key decides. */
    KT_EXACT        /* An assignment has exactly this sequence. */
};


/* Make a table with the global map only.  Returns nonzero if memory is
 * short. */
int
keytable_init(struct keytable *table);


void
keytable_free(struct keytable *table);


/*
 * Names.  Read one key name (without the brackets), and write its canonical
 * form to "out".  Returns zero, or nonzero with a sentence in "error".
 */
int
kt_canonical_name(const char *name, size_t length, char *out, size_t size,
                  char *error, size_t error_size);


/*
 * Read a sequence of names in angle brackets, as the manual writes it, and
 * write its canonical form.  "used" is how many bytes were read (the text
 * continues after them).  Returns zero, or nonzero with a sentence.
 */
int
kt_canonical_sequence(const char *text, char *out, size_t size, size_t *used,
                      char *error, size_t error_size);


/* The number of keys in a canonical sequence. */
size_t
kt_sequence_length(const char *seq);


/*
 * The integer of a key name given in angle brackets (a single key), and the
 * name of an integer.  The integer is the character (a Unicode code point)
 * or 0x200000 plus the place of a named key in the list, plus the modifiers:
 * Shift 0x1000000, Ctrl 0x2000000, Alt 0x4000000.  An invalid name gives 0,
 * an invalid integer gives an empty name.
 */
int64_t
kt_key_to_int(const char *text);


void
kt_int_to_key(int64_t code, char *out, size_t size);


/*
 * The parts of a canonical key name: the modifiers (keynames.h MOD_*), and
 * the base, as the text which key_name made it from: "Left", "x".
 */
int
kt_name_mods(const char *name, const char **base);


/* The ids and names of the maps. */
int
keytable_new_map(struct keytable *table, const char *name);


/* The map of a name, or zero.  The name "global" is the global map. */
int
keytable_find_map(const struct keytable *table, const char *name);


/* A copy of a map; the new id, or zero if the map is unknown or memory is
 * short. */
int
keytable_copy_map(struct keytable *table, int map);


/* Take a map away (not the global one, and not one in use).  Returns zero if
 * it was taken away. */
int
keytable_delete_map(struct keytable *table, int map);


int
keytable_map_exists(const struct keytable *table, int map);


/* The id of the map which has the number "id" (a number from a macro), or
 * zero if there is none. */
int
keytable_check_id(const struct keytable *table, int64_t id);


/* The stack: push, pop (the id, or zero if it is empty), the top (the global
 * map if the stack is empty), and the local map (zero for none). */
int
keytable_push(struct keytable *table, int map);


int
keytable_pop(struct keytable *table);


int
keytable_top(const struct keytable *table);


int
keytable_use_local(struct keytable *table, int map);


/*
 * Assign a command to a canonical sequence in a map, replacing an earlier
 * assignment of the same sequence.  "module" is the module which gave it
 * ("" for none).  Returns zero, or nonzero if the map is unknown or memory is
 * short.
 */
int
keytable_assign(struct keytable *table, int map, const char *seq,
                const char *command, const char *module);


/* Take an assignment away.  Returns zero if there was one. */
int
keytable_unassign(struct keytable *table, int map, const char *seq);


/* The assignment of a sequence in one map only, or NULL. */
const struct kt_binding *
keytable_find(const struct keytable *table, int map, const char *seq);


/* The first assignment of a sequence in the stack, the local map and the
 * global map, in that order, or NULL.  "map" gets the map which has it. */
const struct kt_binding *
keytable_resolve(const struct keytable *table, const char *seq, int *map);


/*
 * Give one key (a canonical name in angle brackets) to the pending sequence
 * and look it up.  On KT_EXACT the pending sequence is cleared and "binding"
 * is the assignment; on KT_PREFIX it is kept; on KT_NONE it is cleared.
 * "had_pending" tells whether there were keys pending before this one.
 */
enum kt_found
keytable_key(struct keytable *table, const char *key,
             const struct kt_binding **binding, int *had_pending);


/* Forget the pending sequence. */
void
keytable_cancel(struct keytable *table);


/* The number of assignments in a map. */
size_t
keytable_count(const struct keytable *table, int map);


/* The assignment at a place (in the order of the table), or NULL. */
const struct kt_binding *
keytable_at(const struct keytable *table, int map, size_t index);


/*
 * A problem found while a table was read; kept as a sentence which has the
 * line number: "keys.txt:7: unknown command 'frob'".
 */
struct kt_report {
    int count;
    char first[KT_ERROR_TEXT * 2];
    char all[1024];
};

/* Tells whether a command (its first word) exists; nonzero if it does. */
typedef int (*kt_exists)(void *context, const char *name);


/*
 * Read the text of a table file into the table.  Bad lines are reported
 * (with "source" and the line number in the sentence) and skipped, and the
 * good lines still count.  Rules: a sequence assigned twice in one load is a
 * duplicate (the first stays); an assignment which would make a sequence
 * both complete and the beginning of a longer one is a conflict; a command
 * which "exists" does not know is unknown (a NULL "exists" accepts all); an
 * unassign of a sequence which has no assignment is reported.  An assignment
 * of an earlier load is replaced silently, so that the user's table can
 * change the system table.  Returns the number of lines reported.
 */
int
keytable_load(struct keytable *table, const char *source, const char *text,
              size_t length, kt_exists exists, void *context,
              struct kt_report *report);


/*
 * The text of one line which assigns, or removes, a key, for writing the
 * user's key file.  Returns the length.
 */
size_t
keytable_format(char *out, size_t size, const char *seq, const char *command);

#endif
