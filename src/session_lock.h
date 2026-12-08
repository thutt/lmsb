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
 * The file lock note: advisory only.  When a file is opened, lmsb leaves a
 * small note in the state directory (locks/HASH) with its process number and
 * the path.  A second lmsb which opens the same file finds the note, sees that
 * the process of the note is alive and not itself, and says so; it opens the
 * file all the same.  A note of a process which is gone is stale and is
 * replaced without a word.  The note is removed when the file is left and at
 * the exit.  Nothing is locked in the sense of the system: two lmsb can both
 * write the file (the disk identity check of files.h still catches that).
 *
 * The functions take the process number so that a test can name another
 * process which is alive (its parent) and one which is not.
 */

#ifndef SESSION_LOCK_H
#define SESSION_LOCK_H

#include <stddef.h>
#include <sys/types.h>

enum slock_result {
    SLOCK_FREE,         /* No one else has it; the note is ours now. */
    SLOCK_HELD,         /* Another live process has it; see "other". */
    SLOCK_ERROR         /* The note could not be written; the message. */
};


/* Take the note of the file (its real path) in the state directory.  When
 * another live process holds it, "other" gets that process number and the
 * note is left alone. */
enum slock_result
slock_take(const char *state_dir, const char *path, pid_t self, pid_t *other,
           char *message, size_t size);


/* Remove our note of the file, if it is ours (the process number matches). */
void
slock_release(const char *state_dir, const char *path, pid_t self);


/* The name of the note file for a path. */
int
slock_note_path(const char *state_dir, const char *path, char *name,
                size_t size);

#endif
