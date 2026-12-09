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
 * The primitives of the package "session".  See session_prims.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "session_prims.h"

#include "bufferlist.h"
#include "files.h"
#include "idle.h"
#include "macro_dialog.h"
#include "macro_lang.h"
#include "macro_marks.h"
#include "prompt.h"
#include "scrap.h"
#include "state.h"
#include "statedir.h"
#include "conv.h"
#include "unused.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STATE_SCRAP_LIMIT 65536

/* The editor and the environment which the state was last read for. */
static int started;
static const struct macro_editor *served;
static const struct session_env *served_env;

static int restoring_session;


int
session_backup_policy(int enabled, const char *name)
{
    if (enabled == 0) {
        return FILE_BACKUP_NONE;
    }
    if (name == NULL) {
        return FILE_BACKUP_ONCE;
    }
    if (strcmp(name, "none") == 0) {
        return FILE_BACKUP_NONE;
    }
    if (strcmp(name, "every") == 0) {
        return FILE_BACKUP_EVERY;
    }
    if (strcmp(name, "numbered") == 0) {
        return FILE_BACKUP_NUMBERED;
    }

    return FILE_BACKUP_ONCE;
}


/* ---- The state ---- */

static const char *
scrap_word(enum scrap_kind kind)
{
    switch (kind) {
    case SCRAP_LINE:
        return "line";
    case SCRAP_COLUMN:
        return "column";
    case SCRAP_CHAR:
    case SCRAP_NONE:
    default:
        break;
    }

    return "stream";
}


static enum scrap_kind
scrap_kind_of(const char *word)
{
    if (strcmp(word, "line") == 0) {
        return SCRAP_LINE;
    }
    if (strcmp(word, "column") == 0) {
        return SCRAP_COLUMN;
    }

    return SCRAP_CHAR;
}


/* The width of the widest row of a column block, in bytes. */
static size_t
widest_row(const char *bytes, size_t length)
{
    size_t widest = 0;
    size_t row = 0;
    size_t i;

    for (i = 0; i < length; i++) {
        if (bytes[i] == '\n') {
            row = 0;
        } else {
            row++;
        }
        if (row > widest) {
            widest = row;
        }
    }

    return widest;
}


/* The first call for an editor and an environment: read the prompt histories
 * and the scrap of the state back.  The ring of the scrap is read by the
 * macro module session_ring, which makes its newest scrap the scrap. */
static void
start_for(struct macro_editor *editor)
{
    struct session_env *env = macro_config_attached();
    size_t i;
    size_t j;

    if (served == editor && served_env == env && started != 0) {
        return;
    }
    started = 1;
    served = editor;
    served_env = env;
    if (env == NULL || env->dir.root[0] == '\0') {
        return;
    }
    if (editor->dialogs != NULL) {
        for (i = 0; i < env->state.history_count; i++) {
            const struct state_history *list = &env->state.histories[i];

            if (strcmp(list->name, SESSION_RECENT_HISTORY) == 0) {
                continue;
            }
            for (j = 0; j < list->entries.count; j++) {
                history_add(&editor->dialogs->history, list->name,
                            list->entries.items[j]);
            }
        }
    }
    if (editor->marks != NULL && editor->marks->scrap.kind == SCRAP_NONE &&
        env->state.has_scrap != 0 && env->state.scrap_text != NULL) {
        enum scrap_kind kind = scrap_kind_of(env->state.scrap_type);

        scrap_set(&editor->marks->scrap, kind, env->state.scrap_text,
                  env->state.scrap_length,
                  widest_row(env->state.scrap_text,
                             env->state.scrap_length), 0);
    }
}


void
session_prims_after_command(struct macro_editor *editor)
{
    start_for(editor);
}


void
session_prims_state_save(struct macro_editor *editor,
                         struct session_env *env)
{
    char path[PATH_MAX + 64];
    size_t i;
    size_t j;

    start_for(editor);
    if (editor->dialogs != NULL) {
        const struct history *history = &editor->dialogs->history;

        for (i = 0; i < history_kind_count(history); i++) {
            const char *kind = history_kind_name(history, i);

            for (j = 0; j < history_count(history, kind); j++) {
                state_history_add(&env->state, kind,
                                  history_entry(history, kind, j));
            }
        }
    }
    if (editor->marks != NULL && editor->marks->scrap.kind != SCRAP_NONE &&
        editor->marks->scrap.length != 0) {
        const struct scrap *scrap = &editor->marks->scrap;
        size_t length = scrap->length;

        if (length > STATE_SCRAP_LIMIT) {
            length = STATE_SCRAP_LIMIT;
        }
        state_scrap_set(&env->state, scrap_word(scrap->kind), scrap->bytes,
                        length);
    } else if (env->state.has_scrap != 0 && env->dir.root[0] != '\0') {
        /* The scrap was emptied (the ring was cleared): forget it for the
         * next run too. */
        snprintf(path, sizeof path, "%s/scrap.txt", env->dir.root);
        state_scrap_clear(&env->state);
        unlink(path);
    }
}


/* ---- Recent files ---- */

void
session_prims_file_used(const char *path)
{
    struct session_env *env = macro_config_attached();
    char name[PATH_MAX];

    if (env == NULL || path == NULL || path[0] == '\0' ||
        macro_config_int(SESSION_RECENT_KEY, SESSION_RECENT_DEFAULT) == 0) {
        return;
    }
    statedir_canonical(path, name, sizeof name);
    if (restoring_session != 0) {
        const struct state_list *recent =
            state_history_get(&env->state, SESSION_RECENT_HISTORY);
        size_t i;

        for (i = 0; recent != NULL && i < recent->count; i++) {
            if (strcmp(recent->items[i], name) == 0) {
                return;
            }
        }
    }
    state_history_add(&env->state, SESSION_RECENT_HISTORY, name);
}


void
session_prims_restoring(int restoring)
{
    restoring_session = restoring;
}


void
session_prims_free(struct macro_editor *editor)
{
    LMSB_UNUSED(editor);
    started = 0;
    served = NULL;
    served_env = NULL;
}
