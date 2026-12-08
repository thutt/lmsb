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
 * The session environment of the editor and the primitives of the macro
 * language which use it: the configuration (config_get, config_set,
 * config_save and others), the session state (state_save, state_restore and
 * the parts), the colors (color_set, color_get, color_scheme and others) and
 * the autosave (autosave_now and others).  The list, the arguments and what
 * each returns are in docs/MACRO-PRIMITIVES.txt.
 *
 * The environment (struct session_env) holds the configuration, the color
 * scheme, the state and the autosave of one editor.  The program makes one,
 * starts it (session_env_load_config, then session_env_start once the macro
 * directories are known) and attaches it with macro_config_attach; the
 * primitives, which editor_init registers, work on the attached one.  With
 * none attached a primitive says that there is none and returns zero, so the
 * editor stays usable.
 */

#ifndef MACRO_CONFIG_H
#define MACRO_CONFIG_H

#include "autosave.h"
#include "colors.h"
#include "config.h"
#include "files.h"
#include "macro.h"
#include "state.h"
#include "statedir.h"

#include <limits.h>
#include <stddef.h>

#define SESSION_NOTES 4096

struct view;

/* The places which decide where the files are; the program takes them from
 * the environment, a test gives its own.  Any may be NULL. */
struct session_places {
    const char *config_override;    /* LMSB_CONFIG. */
    const char *xdg_state;          /* XDG_STATE_HOME. */
    const char *home;               /* HOME. */
    const char *state_override;     /* LMSB_STATE_DIR. */
    const char *directory;          /* The working directory (a whole path). */
};

struct session_env {
    struct config config;
    struct color_scheme scheme;
    struct session_state state;
    struct statedir dir;            /* The state directory. */
    struct autosave autosave;
    char state_path[PATH_MAX];      /* The session file of the project. */
    char project[PATH_MAX];
    char recovery_default[PATH_MAX];
    char (*dirs)[PATH_MAX];         /* The macro directories (not owned). */
    size_t dir_count;
    unsigned long palette_serial;   /* Counts the changes of the colors. */
    char notes[SESSION_NOTES];      /* What the start found wrong. */
};


/* Make an empty environment with the default scheme and a real clock; the
 * clock of the autosave may be replaced (autosave_init) before the start. */
void
session_env_init(struct session_env *env);


void
session_env_free(struct session_env *env);


/*
 * First part of the start: find and read the configuration.  The notes get
 * a line for each problem of the file.  Returns zero (a missing file is not a
 * problem).
 */
int
session_env_load_config(struct session_env *env,
                        const struct session_places *places);


/*
 * Second part of the start, when the macro directories are known (they are
 * kept, and must stay valid): the color scheme named by the configuration, the
 * autosave settings, the project directory and the state file.  The state is
 * read; the notes get a line for each problem.
 */
void
session_env_start(struct session_env *env, const struct session_places *places,
                  char (*dirs)[PATH_MAX], size_t dir_count);


/*
 * Apply the settings of the configuration which belong to a file which was
 * just read into its buffer: the tab stops of its extension (the key
 * tabs::EXTENSION; one number is an interval, more are stop columns counted
 * from one).  A file with no setting keeps the tabs it has.
 */
void
session_env_apply_file(const struct session_env *env, struct file *file);


/*
 * The state of the files (docs/STATE-FORMAT.txt).  The path is the name of a
 * file; a relative name gets the working directory.  They do nothing when no
 * environment is attached or the state directory is not known.
 *
 * opened: a file was read into the view; its record, if any, puts the cursor
 * and the top line back (a place past the end is clamped by the view) and
 * brings the bookmarks of the file into the state.
 * left: the file is left (its buffer is deleted, or another file takes its
 * place); its record is written and it is dropped from the session.
 * saved: the file was written; its record is written.
 */
void
macro_config_file_opened(const char *path, struct view *view);


void
macro_config_file_left(const char *path, const struct view *view);


void
macro_config_file_saved(const char *path, const struct view *view);


/* Use this environment in the primitives (NULL for none). */
void
macro_config_attach(struct session_env *env);


/* The environment which the primitives use, or NULL. */
struct session_env *
macro_config_attached(void);


/* A whole number of the attached configuration, or the fallback when there
 * is none, the key is missing or its value is bad. */
long
macro_config_int(const char *key, long fallback);


/* A file was read into its buffer: apply the settings of the attached
 * environment (session_env_apply_file); nothing happens with none. */
void
macro_config_apply_file(struct file *file);


/* Register the primitives.  The user pointer of the engine must be a struct
 * macro_editor.  Returns nonzero on an error (a name already registered). */
int
macro_config_register(struct macro_engine *engine);

#endif
