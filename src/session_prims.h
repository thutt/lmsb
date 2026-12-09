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
 * What the editor does around its commands to keep the state of the session:
 * the scrap and the prompt histories go to the state when it is saved and come
 * back at the start, and the list of the recent files.  The ring of the scrap,
 * the lock notes and the symbol list are macros (macros/session_ring.cb,
 * macros/session_lock.cb and macros/routines.cb).  The data formats are in
 * docs/STATE-FORMAT.txt.
 */

#ifndef SESSION_PRIMS_H
#define SESSION_PRIMS_H

#include "macro.h"
#include "macro_edit.h"
#include "macro_config.h"

#include <limits.h>
#include <stddef.h>

/* The names of the configuration keys and their defaults. */
#define SESSION_RECENT_KEY "files::recent"
#define SESSION_RECENT_DEFAULT 50
#define SESSION_RECENT_HISTORY "recent"
#define SESSION_BACKUP_POLICY_KEY "backup::policy"
#define SESSION_BACKUP_KEEP_KEY "backup::keep"


/* After a command: the editor starts the first time (the state comes back). */
void
session_prims_after_command(struct macro_editor *editor);


/* Before the state is written: the prompt histories and the scrap go into the
 * state. */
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


/* The editor ends: forget what was kept for it. */
void
session_prims_free(struct macro_editor *editor);


/* The policy of the backup from its configuration name ("none", "once",
 * "every", "numbered"; anything else, and no name, is "once") when the key
 * "backup" is on; "none" when it is off.  Returns a FILE_BACKUP_ number. */
int
session_backup_policy(int enabled, const char *name);

#endif
