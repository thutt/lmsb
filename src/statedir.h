/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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
 * The state directory of lmsb: a per-user directory (~/.lms-b, or the one
 * which LMSB_STATE_DIR names) which keeps what a person wants back, for any
 * number of files, projects and runs at once.  The layout and the formats are
 * in docs/STATE-FORMAT.txt:
 *
 *   files/XX/HASH      One small record for each file ever edited.
 *   projects/HASH.txt  One session (the open files) for each project.
 *   history.txt        The histories by name and the search settings.
 *   scrap.txt          The scrap.
 *   prune.txt          Where the pruning stopped.
 *
 * Nothing here knows the buffers, the windows or the macro engine.  The
 * session functions move the parts of a struct session_state (src/state.h)
 * to and from the files; the record functions deal with one file.  Every
 * write is atomic (config_write_atomic, which goes through the file layer),
 * the files have mode 0600 and the directories 0700.
 */

#ifndef STATEDIR_H
#define STATEDIR_H

#include "state.h"

#include <limits.h>
#include <stddef.h>

#define STATEDIR_BUCKETS 256
#define STATEDIR_SLOTS 8
#define STATEDIR_PRUNE_LOOK 200
#define STATEDIR_PRUNE_BUCKETS 16
#define STATEDIR_EXTRA 1024
#define STATEDIR_HISTORY_LINES 200
#define STATEDIR_PRUNE_DAYS 365

enum statedir_status {
    STATEDIR_OK,        /* Read, or written. */
    STATEDIR_MISSING,   /* There is no such file: the data is empty. */
    STATEDIR_ERROR      /* The message says why. */
};

struct statedir_mark {
    int number;
    unsigned long line;
    unsigned long column;
};

/* The record of one file.  Lines and columns count from one. */
struct statedir_record {
    char path[PATH_MAX];
    unsigned long line;
    unsigned long column;
    unsigned long top_line;
    unsigned long top_column;
    long long used;                 /* Seconds since 1970 of the last use. */
    int has_stat;                   /* The size and the time are known. */
    long long size;                 /* The size of the file at that moment. */
    long long modified;             /* Its modification time in seconds. */
    struct statedir_mark marks[STATE_MAX_MARKS];
    size_t mark_count;
    char extra[STATEDIR_EXTRA];     /* Lines which are not known. */
};

struct statedir;

typedef void (*statedir_report)(void *context, const char *text);

struct statedir {
    char root[PATH_MAX];
    char note[PATH_MAX + 128];      /* Says where and why, when it is odd. */
    unsigned long long (*hash)(const char *text);
    size_t history_lines;           /* The lines of each history. */
    unsigned long reads;            /* The files read, for the tests. */
    int lock_try;                   /* A test: never wait for the lock. */
    statedir_report report;         /* Gets each problem of a file read. */
    void *report_context;
};


/* The 64 bit FNV-1a hash of the text. */
unsigned long long
statedir_hash(const char *text);


/* An empty descriptor with the real hash and no root. */
void
statedir_init(struct statedir *sd);


/*
 * Decide the root: "override" (LMSB_STATE_DIR; NULL or empty for none), else
 * "home"/.lms-b, else, when HOME is not set, "fallback" (the directory of the
 * configuration; NULL for none) with "/state" added, and the note says so.
 * Nothing is made.  Returns nonzero if there is no place or it does not fit.
 */
int
statedir_locate(struct statedir *sd, const char *override, const char *home,
                const char *fallback);


/* Make the root with the directories below (mode 0700). */
int
statedir_make(const struct statedir *sd, char *message, size_t size);


/* The whole name of a path which the files use as the key: the real path
 * of an existing file, else the real path of its directory with the name. */
void
statedir_canonical(const char *path, char *out, size_t size);


/* Start a record for a path, at the first line, with nothing else. */
void
statedir_record_init(struct statedir_record *record, const char *path);


/* Fill the size and the time of the file as it is on the disk. */
void
statedir_record_stat(struct statedir_record *record);


/* Whether the file on the disk is not the one the record saw (or has gone). */
int
statedir_record_changed(const struct statedir_record *record);


/* The record of a file; MISSING if there is none. */
enum statedir_status
statedir_record_get(struct statedir *sd, const char *path,
                    struct statedir_record *record, char *message,
                    size_t size);


/* Write the record (the path of the record is made canonical). */
enum statedir_status
statedir_record_put(struct statedir *sd, struct statedir_record *record,
                    char *message, size_t size);


/* The text of a record, in a block from malloc, and its reading. */
char *
statedir_record_text(const struct statedir_record *record, size_t *length);


/* Reads the text; "first" gets the first bad line (zero if none).  Returns
 * nonzero if the text holds no good path. */
int
statedir_record_parse(struct statedir_record *record, const char *text,
                      size_t length, int *first);


/*
 * Remove the records not used for "days" days (zero: none), looking at no
 * more than "look" records and at no more than STATEDIR_PRUNE_BUCKETS
 * directories, from where the last call stopped.  *examined and *removed get
 * the counts (either may be NULL).
 */
enum statedir_status
statedir_prune(struct statedir *sd, long long now, long days, size_t look,
               size_t *examined, size_t *removed, char *message, size_t size);


/* The path of the session file of a project (the first free slot, or the one
 * of the project). */
int
statedir_session_path(struct statedir *sd, const char *project, char *path,
                      size_t size);


/* Read the session of the project (the open files, the sections of others)
 * into an empty state. */
enum statedir_status
statedir_session_load(struct statedir *sd, const char *project,
                      struct session_state *state, char *message,
                      size_t size);


enum statedir_status
statedir_session_save(struct statedir *sd, struct session_state *state,
                      long long now, char *message, size_t size);


/* Read the histories, the search settings and the scrap. */
enum statedir_status
statedir_global_load(struct statedir *sd, struct session_state *state,
                     char *message, size_t size);


/* Merge the histories and the search settings with the file under a lock,
 * and write the scrap. */
enum statedir_status
statedir_global_save(struct statedir *sd, const struct session_state *state,
                     long long now, char *message, size_t size);


/* The path of the old session file of a project: PROJECT/.b/session. */
int
statedir_old_path(const char *project, char *path, size_t size);

#endif
