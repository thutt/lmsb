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
 * Autosave: a buffer with changes which are not saved is written to a
 * recovery file, never to the file itself.  Nothing here knows of X or of the
 * macro engine, and nothing reads the clock but through the function which the
 * caller gives, so that a test controls the time.
 *
 * When.  A modified buffer is written when the person has not touched a key
 * for the idle time (default 30 seconds), and in any case when its changes are
 * older than the forced interval (default 300 seconds), even while the person
 * keeps typing.  A buffer is written again only if it changed since the last
 * write.
 *
 * Where.  The recovery file of a file is DIRECTORY/NAME.asv, where the
 * directory is chosen by the configuration (autosave::dir) and NAME is the
 * whole path of the file with every byte which is not a letter, a digit,
 * dot, dash or underscore written as %HH (so a slash is %2F); a name which
 * would be too long keeps its last part and ends with a hash of the whole.
 * The write is atomic (config_write_atomic).
 *
 * Life of a recovery file.  It is removed when the buffer is no longer
 * modified (after a normal save), and by autosave_discard_all at a normal exit.
 * At the next start, autosave_pending says whether a recovery file waits for a
 * path (it is ignored when it is older than the file, which a later save
 * has replaced), and autosave_recover puts its text into the buffer, marked as
 * modified.
 */

#ifndef AUTOSAVE_H
#define AUTOSAVE_H

#include "files.h"

#include <limits.h>
#include <stddef.h>

#define AUTOSAVE_FILES 16
#define AUTOSAVE_IDLE_MS 30000
#define AUTOSAVE_INTERVAL_MS 300000
#define AUTOSAVE_RETRY_MS 30000

struct config;

/* The time in milliseconds from any starting point, which never goes back. */
typedef long long (*autosave_clock)(void *context);

struct autosave_entry {
    const struct file *file;
    unsigned long saved_changes;    /* The change count of the last write. */
    int up_to_date;                 /* Nothing new since saved_changes. */
    long long dirty_since;          /* When a change was first seen, or -1. */
    long long retry_at;             /* After a failed write, or -1. */
    int has_recovery;
    char recovery[PATH_MAX];
};

struct autosave {
    autosave_clock clock;
    void *clock_context;
    int enabled;
    long long idle_ms;
    long long interval_ms;
    char directory[PATH_MAX];
    long long last_activity;
    struct autosave_entry entries[AUTOSAVE_FILES];
    size_t entry_count;
};


/* The real clock (CLOCK_MONOTONIC), for the "clock" of autosave_init. */
long long
autosave_system_clock(void *context);


/* The defaults, with no directory (nothing is written by autosave_poll until
 * one is set), and the last activity now.  The clock and its context are
 * kept; a NULL clock is the real one. */
void
autosave_init(struct autosave *autosave, autosave_clock clock, void *context);


/* The directory when the configuration names none: "state/lmsb/recovery" in the
 * XDG state directory ("xdg", the value of XDG_STATE_HOME) or
 * "home/.local/state/lmsb/recovery".  Returns nonzero if neither is set. */
int
autosave_default_directory(const char *xdg, const char *home, char *path,
                           size_t size);


/* Take the settings autosave, autosave::idle, autosave::interval (seconds) and
 * autosave::dir from the configuration; "fallback_directory" is used when the
 * configuration has no directory (it may be NULL). */
void
autosave_configure(struct autosave *autosave, const struct config *config,
                   const char *fallback_directory);


/* Note that the person did something now (a key, a click). */
void
autosave_activity(struct autosave *autosave);


/*
 * Look at the files and write the recovery files which are due.  Removes the
 * recovery file of a file which is not modified any more.  Returns the number
 * of files written, or -1 after a failure; "message" gets "Autosave
 * complete." when something was written and an error sentence for a failure,
 * and is empty otherwise.
 */
int
autosave_poll(struct autosave *autosave, struct file *const *files,
              size_t count, char *message, size_t size);


/* Write every modified file now, whatever the time and whether it changed
 * since the last write; the result is as for autosave_poll. */
int
autosave_now(struct autosave *autosave, struct file *const *files,
             size_t count, char *message, size_t size);


/* The milliseconds until the next write is due (zero if due now), or -1 when
 * nothing is waiting: the time for the wait of the event loop. */
long long
autosave_next_ms(struct autosave *autosave, struct file *const *files,
                 size_t count);


/* Remove the recovery file of a file, if there is one. */
void
autosave_discard(struct autosave *autosave, const struct file *file);


/* Remove every recovery file which this autosave made. */
void
autosave_discard_all(struct autosave *autosave);


/* The path of the recovery file of a path.  Returns nonzero if it does not
 * fit or no directory is set. */
int
autosave_recovery_path(const struct autosave *autosave, const char *path,
                       char *out, size_t size);


/* Whether a recovery file waits for the path (and is not older than the
 * file); its path goes to "out". */
int
autosave_pending(const struct autosave *autosave, const char *path, char *out,
                 size_t size);


/*
 * Put the text of the recovery file of the file's path into its buffer, which
 * then counts as modified, and remember the recovery file as the one of this
 * file.  Returns zero on success; otherwise a sentence goes to "message".
 */
int
autosave_recover(struct autosave *autosave, struct file *file, char *message,
                 size_t size);


/* Remove the recovery file of a path without recovering it (the person
 * said no).  Returns nonzero if there was none. */
int
autosave_drop_pending(const struct autosave *autosave, const char *path);

#endif
