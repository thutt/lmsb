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
 * The primitives of the package "session": the ring of the scrap (the last N
 * scraps), the symbol list by rules, and what the editor does around its
 * commands to keep them (the ring follows the scrap, the scrap, the prompt
 * histories and the ring go to the state when it is saved and come back at
 * the start, the file lock notes).  The list, the arguments and what each
 * returns are in docs/MACRO-PRIMITIVES.txt; the data formats are in
 * docs/STATE-FORMAT.txt.
 *
 * The state of this module is one ring and one list cache for the process,
 * tied to the editor which it last served: a new editor starts afresh.
 */

#ifndef SESSION_PRIMS_H
#define SESSION_PRIMS_H

#include "macro.h"
#include "macro_edit.h"
#include "macro_config.h"

#include <limits.h>
#include <stddef.h>

/* The names of the configuration keys and their defaults. */
#define SESSION_RING_KEY "scrap::ring"
#define SESSION_RING_DEFAULT 10
#define SESSION_RING_BYTES_KEY "scrap::ring_bytes"
#define SESSION_RING_BYTES_DEFAULT 65536
#define SESSION_RECENT_KEY "files::recent"
#define SESSION_RECENT_DEFAULT 50
#define SESSION_RECENT_HISTORY "recent"
#define SESSION_BACKUP_POLICY_KEY "backup::policy"
#define SESSION_BACKUP_KEEP_KEY "backup::keep"


/* Register the primitives.  Returns nonzero on an error. */
int
session_prims_register(struct macro_engine *engine);


/* The directories of the macro path (copied), where lang/NAME.routines are
 * looked for. */
void
session_prims_set_dirs(char dirs[][PATH_MAX], size_t count);


/* After a command: the editor starts the first time (the state comes back),
 * and the ring takes the scrap if it changed. */
void
session_prims_after_command(struct macro_editor *editor);


/* Before the state is written: the prompt histories, the scrap and the ring
 * go into the state and the ring file. */
void
session_prims_state_save(struct macro_editor *editor,
                         struct session_env *env);


/* A file was used (opened or saved): it enters the list of recent files. */
void
session_prims_file_used(const char *path);


/* While the session is restored (restoring is not zero), a file which the
 * list of recent files has already keeps its place in it: the files of the
 * session are opened in an order of their own, which must not change the
 * order in which they were opened before. */
void
session_prims_restoring(int restoring);


/* A file was opened by name: take its lock note.  When another lmsb has the
 * file, session_prims_lock_note gets a sentence which says so. */
void
session_prims_lock_file(const char *path);


/* The sentence which the last session_prims_lock_file made (empty when the
 * file was free); the caller shows it as a message. */
const char *
session_prims_lock_note(void);


/* A file was left: give up its lock note. */
void
session_prims_unlock_file(const char *path);


/* The editor ends: give up every lock note, free the ring and the cache. */
void
session_prims_free(struct macro_editor *editor);


/* The policy of the backup from its configuration name ("none", "once",
 * "every", "numbered"; anything else, and no name, is "once") when the key
 * "backup" is on; "none" when it is off.  Returns a FILE_BACKUP_ number. */
int
session_backup_policy(int enabled, const char *name);

#endif
