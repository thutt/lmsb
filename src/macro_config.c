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
 * The session environment and the primitives which use it.  See
 * macro_config.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_config.h"
#include "macro_ui.h"

#include "buffer.h"
#include "cursor.h"
#include "files.h"
#include "remname.h"
#include "macro_colors2.h"
#include "macro_edit.h"
#include "macro_windows.h"
#include "session_prims.h"
#include "conv.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define POSITION_LIMIT 2000000000
#define TAB_STOPS_MAX 32
#define RECORD_REFRESH 86400LL

/* The environment which the primitives work on. */
static struct session_env *attached;


/* ---- The environment ---- */

void
session_env_init(struct session_env *env)
{
    memset(env, 0, sizeof *env);
    config_init(&env->config);
    colors_default(&env->scheme);
    colors_activate(&env->scheme);
    state_init(&env->state);
    statedir_init(&env->dir);
    autosave_init(&env->autosave, NULL, NULL);
}


void
session_env_free(struct session_env *env)
{
    if (colors_active() == &env->scheme) {
        colors_activate(NULL);
    }
    config_free(&env->config);
    state_free(&env->state);
}


/* Add a line to the notes; what does not fit is dropped. */
static void
add_note(struct session_env *env, const char *format, ...)
    __attribute__((format(printf, 2, 3)));


static void
add_note(struct session_env *env, const char *format, ...)
{
    size_t used = strlen(env->notes);
    va_list arguments;

    if (used + 8 >= sizeof env->notes) {
        return;
    }
    snprintf(env->notes + used, sizeof env->notes - used - 1, "lmsb: ");
    used = strlen(env->notes);
    va_start(arguments, format);
    vsnprintf(env->notes + used, sizeof env->notes - used - 1, format,
              arguments);
    va_end(arguments);
    used = strlen(env->notes);
    env->notes[used] = '\n';
    env->notes[used + 1] = '\0';
}


int
session_env_load_config(struct session_env *env,
                        const struct session_places *places)
{
    char path[PATH_MAX];
    char message[PATH_MAX + 200];
    size_t i;

    if (config_default_path(places->config_override, places->home, path,
                            sizeof path) != 0) {
        return 0;
    }
    if (config_load(&env->config, path, message, sizeof message) ==
        CONFIG_ERROR) {
        add_note(env, "configuration: %s", message);

        return 0;
    }
    for (i = 0; i < config_problem_count(&env->config); i++) {
        const struct config_problem *problem = config_problem(&env->config, i);

        add_note(env, "configuration %s line %d: %s", path, problem->line,
                 problem->text);
    }
    return 0;
}


/* A whole path of a name: a relative name gets the working directory. */
static void
whole_name(const char *path, char *name, size_t size)
{
    char directory[PATH_MAX];

    if (path[0] == '/' || getcwd(directory, sizeof directory) == NULL) {
        snprintf(name, size, "%s", path);
    } else {
        snprintf(name, size, "%s/%s", directory, path);
    }
}


/* Make the record of a file from the state: the bookmarks of the file. */
static void
marks_into(const struct session_state *state, struct statedir_record *record)
{
    size_t i;

    record->mark_count = 0;
    for (i = 0; i < state->mark_count &&
             record->mark_count < STATE_MAX_MARKS; i++) {
        if (strcmp(state->marks[i].path, record->path) == 0) {
            struct statedir_mark *mark = &record->marks[record->mark_count];

            mark->number = state->marks[i].number;
            mark->line = state->marks[i].line;
            mark->column = state->marks[i].column;
            record->mark_count++;
        }
    }
}


/* Whether two records say the same about a file (the time of use apart). */
static int
record_same(const struct statedir_record *a, const struct statedir_record *b)
{
    size_t i;

    if (a->line != b->line || a->column != b->column ||
        a->top_line != b->top_line || a->top_column != b->top_column ||
        a->has_stat != b->has_stat || a->size != b->size ||
        a->modified != b->modified || a->mark_count != b->mark_count) {
        return 0;
    }
    for (i = 0; i < a->mark_count; i++) {
        if (a->marks[i].number != b->marks[i].number ||
            a->marks[i].line != b->marks[i].line ||
            a->marks[i].column != b->marks[i].column) {
            return 0;
        }
    }

    return 1;
}


/* Write the record of a file: where it was left, with its bookmarks.  A
 * record which says the same and was written less than a day ago is not
 * written again, so that the exit does not write a hundred files. */
static enum statedir_status
write_record(struct session_env *env, const char *path, unsigned long line,
             unsigned long column, unsigned long top_line,
             unsigned long top_column, char *message, size_t size)
{
    struct statedir_record record;
    struct statedir_record before;
    char canonical[PATH_MAX];
    enum statedir_status status;
    long long now = conv_ll(time(NULL));

    statedir_canonical(path, canonical, sizeof canonical);
    status = statedir_record_get(&env->dir, canonical, &record, message,
                                 size);
    if (status == STATEDIR_ERROR) {
        return STATEDIR_ERROR;
    }
    if (status != STATEDIR_OK || strcmp(record.path, canonical) != 0) {
        statedir_record_init(&record, canonical);
        status = STATEDIR_MISSING;
    }
    before = record;
    record.line = line;
    record.column = column;
    record.top_line = top_line;
    record.top_column = top_column;
    record.used = now;
    statedir_record_stat(&record);
    marks_into(&env->state, &record);
    if (status == STATEDIR_OK && record_same(&before, &record) != 0 &&
        now - before.used < RECORD_REFRESH) {
        return STATEDIR_OK;
    }

    return statedir_record_put(&env->dir, &record, message, size);
}


/* Write everything: the records of the files of the session and of the files
 * which have bookmarks, the session of the project, the histories and the
 * scrap.  The first failure is reported, the rest is still written. */
static enum statedir_status
write_state(struct session_env *env, char *message, size_t size)
{
    struct session_state *state = &env->state;
    enum statedir_status result = STATEDIR_OK;
    char text[PATH_MAX + 200];
    long long now = conv_ll(time(NULL));
    size_t i;
    size_t j;

    message[0] = '\0';
    if (env->dir.root[0] == '\0' || env->state_path[0] == '\0') {
        snprintf(message, size, "There is no state directory.");

        return STATEDIR_ERROR;
    }
    for (i = 0; i < state->file_count; i++) {
        const struct state_file *file = &state->files[i];

        if (write_record(env, file->path, file->line, file->column,
                         file->top_line, file->top_column, text,
                         sizeof text) != STATEDIR_OK &&
            result == STATEDIR_OK) {
            snprintf(message, size, "%s", text);
            result = STATEDIR_ERROR;
        }
    }
    for (i = 0; i < state->mark_count; i++) {
        const char *path = state->marks[i].path;
        int done = 0;

        for (j = 0; j < state->file_count && done == 0; j++) {
            done = strcmp(state->files[j].path, path) == 0;
        }
        for (j = 0; j < i && done == 0; j++) {
            done = strcmp(state->marks[j].path, path) == 0;
        }
        if (done == 0 &&
            write_record(env, path, 1, 1, 1, 1, text, sizeof text) !=
            STATEDIR_OK && result == STATEDIR_OK) {
            snprintf(message, size, "%s", text);
            result = STATEDIR_ERROR;
        }
    }
    if (statedir_session_save(&env->dir, state, now, text, sizeof text) !=
        STATEDIR_OK && result == STATEDIR_OK) {
        snprintf(message, size, "%s", text);
        result = STATEDIR_ERROR;
    }
    if (statedir_global_save(&env->dir, state, now, text, sizeof text) !=
        STATEDIR_OK && result == STATEDIR_OK) {
        snprintf(message, size, "%s", text);
        result = STATEDIR_ERROR;
    }

    return result;
}


static void
report_problem(void *context, const char *text)
{
    add_note(context, "%s", text);
}


/* Copy what an old PROJECT/.b/session holds into the state.  Returns nonzero
 * if there was such a file. */
static int
import_old(struct session_env *env, const char *old_path)
{
    struct session_state old;
    char message[PATH_MAX + 200];
    enum state_status status;
    size_t i;
    size_t j;

    state_init(&old);
    state_set_project(&old, env->project);
    status = state_load(&old, old_path, message, sizeof message);
    if (status != STATE_OK) {
        if (status != STATE_MISSING) {
            add_note(env, "state: %s", message);
        }
        state_free(&old);

        return 0;
    }
    for (i = old.file_count; i > 0; i--) {
        const struct state_file *file = &old.files[i - 1];

        state_file_note(&env->state, file->path, file->top_line,
                        file->top_column, file->line, file->column);
    }
    for (i = 0; i < old.mark_count; i++) {
        state_mark_set(&env->state, old.marks[i].number, old.marks[i].path,
                       old.marks[i].line, old.marks[i].column);
    }
    if (old.has_last != 0) {
        state_last_set(&env->state, old.last_path, old.last_line,
                       old.last_column);
    }
    if (old.has_search != 0 && env->state.has_search == 0) {
        state_search_set(&env->state, old.search_pattern,
                         old.search_replacement, old.search_regex,
                         old.search_case, old.search_block,
                         old.search_backward);
    }
    for (i = 0; i < old.history_count; i++) {
        for (j = 0; j < old.histories[i].entries.count; j++) {
            state_history_add(&env->state, old.histories[i].name,
                              old.histories[i].entries.items[j]);
        }
    }
    if (old.has_scrap != 0 && env->state.has_scrap == 0) {
        state_scrap_set(&env->state, old.scrap_type, old.scrap_text,
                        old.scrap_length);
    }
    for (i = 0; i < old.section_count; i++) {
        const struct state_section *section = &old.sections[i];
        const char **lines = malloc((section->lines.count + 1) *
                                    sizeof *lines);

        if (lines == NULL) {
            break;
        }
        for (j = 0; j < section->lines.count; j++) {
            lines[j] = section->lines.items[j];
        }
        state_section_set(&env->state, section->name, lines,
                          section->lines.count);
        free(lines);
    }
    state_free(&old);

    return 1;
}


/* Put the places and the bookmarks of the records into the state. */
static void
apply_records(struct session_env *env)
{
    char message[PATH_MAX + 200];
    size_t i;

    for (i = 0; i < env->state.file_count; i++) {
        struct state_file *file = &env->state.files[i];
        struct statedir_record record;
        size_t j;

        if (statedir_record_get(&env->dir, file->path, &record, message,
                                sizeof message) != STATEDIR_OK) {
            continue;
        }
        file->line = record.line;
        file->column = record.column;
        file->top_line = record.top_line;
        file->top_column = record.top_column;
        for (j = 0; j < record.mark_count; j++) {
            int number = record.marks[j].number;

            if (state_mark_get(&env->state, number) == NULL) {
                state_mark_set(&env->state, number, record.path,
                               record.marks[j].line, record.marks[j].column);
            }
        }
    }
}


/* Find the place, read the session, the histories and the scrap, migrate an
 * old session, and prune a few records. */
static void
start_state(struct session_env *env, const struct session_places *places)
{
    char message[PATH_MAX + 200];
    char fallback[PATH_MAX];
    char old_path[PATH_MAX];
    enum statedir_status status;
    char *slash;

    env->project[0] = '\0';
    env->state_path[0] = '\0';
    statedir_init(&env->dir);
    env->dir.report = report_problem;
    env->dir.report_context = env;
    env->dir.history_lines =
        conv_size(config_int(&env->config, "state::history_lines",
                            STATEDIR_HISTORY_LINES));
    env->state.history_limit = env->dir.history_lines;
    fallback[0] = '\0';
    if (config_default_path(places->config_override, places->home, fallback,
                            sizeof fallback) == 0) {
        slash = strrchr(fallback, '/');
        if (slash != NULL) {
            *slash = '\0';
        }
    }
    if (statedir_locate(&env->dir, places->state_override, places->home,
                        fallback) != 0) {
        add_note(env, "state: there is no place for the state: set HOME or "
                 "LMSB_STATE_DIR.");
        env->dir.root[0] = '\0';
    }
    if (env->dir.note[0] != '\0') {
        add_note(env, "%s", env->dir.note);
    }
    if (places->directory == NULL ||
        state_find_project(places->directory, env->project,
                           sizeof env->project) != 0) {
        env->project[0] = '\0';

        return;
    }
    state_set_project(&env->state, env->project);
    if (env->dir.root[0] == '\0') {
        return;
    }
    if (statedir_session_path(&env->dir, env->project, env->state_path,
                              sizeof env->state_path) != 0) {
        env->state_path[0] = '\0';

        return;
    }
    status = statedir_global_load(&env->dir, &env->state, message,
                                  sizeof message);
    if (status == STATEDIR_ERROR) {
        add_note(env, "state: %s", message);
    }
    status = statedir_session_load(&env->dir, env->project, &env->state,
                                   message, sizeof message);
    if (status == STATEDIR_ERROR) {
        add_note(env, "state: %s", message);
    } else if (status == STATEDIR_OK) {
        apply_records(env);
    } else if (statedir_old_path(env->project, old_path,
                                 sizeof old_path) == 0 &&
               import_old(env, old_path) != 0) {
        add_note(env, "state: the session was read from %s, which is left "
                 "alone; the state is kept in %s from now on.", old_path,
                 env->dir.root);
        if (write_state(env, message, sizeof message) != STATEDIR_OK) {
            add_note(env, "state: %s", message);
        }
    }
    statedir_prune(&env->dir, conv_ll(time(NULL)),
                   config_int(&env->config, "state::prune_days",
                              STATEDIR_PRUNE_DAYS), STATEDIR_PRUNE_LOOK, NULL,
                   NULL, message, sizeof message);
}


void
session_env_start(struct session_env *env, const struct session_places *places,
                  char (*dirs)[PATH_MAX], size_t dir_count)
{
    char message[PATH_MAX + 200];
    const char *scheme = config_string(&env->config, "colors::scheme",
                                       "default");

    env->dirs = dirs;
    env->dir_count = dir_count;
    if (colors_load(&env->scheme, dirs, dir_count, scheme, NULL, message,
                    sizeof message) != COLORS_OK) {
        add_note(env, "colors: %s", message);
    }
    env->palette_serial++;
    if (macro_colors2_apply(env, message, sizeof message) != 0) {
        add_note(env, "colors: %s", message);
    }

    if (autosave_default_directory(places->xdg_state, places->home,
                                   env->recovery_default,
                                   sizeof env->recovery_default) != 0) {
        env->recovery_default[0] = '\0';
    }
    autosave_configure(&env->autosave, &env->config,
                       env->recovery_default[0] != '\0' ?
                       env->recovery_default : NULL);

    start_state(env, places);
}


void
session_env_apply_file(const struct session_env *env, struct file *file)
{
    size_t stops[TAB_STOPS_MAX];
    const char *base;
    const char *dot;
    size_t count;
    size_t i;

    if (file->path == NULL || file->buffer == NULL) {
        return;
    }
    base = strrchr(file->path, '/');
    base = base != NULL ? base + 1 : file->path;
    dot = strrchr(base, '.');
    if (dot == NULL) {
        return;
    }
    count = config_tabs(&env->config, dot + 1, stops, TAB_STOPS_MAX);
    if (count == 1) {
        buffer_set_tab_interval(file->buffer, stops[0]);
    } else if (count > 1) {
        for (i = 0; i < count; i++) {
            stops[i]--;
        }
        buffer_set_tab_stops(file->buffer, stops, count);
    }
}


void
macro_config_attach(struct session_env *env)
{
    attached = env;
}


struct session_env *
macro_config_attached(void)
{
    return attached;
}


long
macro_config_int(const char *key, long fallback)
{
    return attached != NULL ? config_int(&attached->config, key, fallback) :
        fallback;
}


void
macro_config_apply_file(struct file *file)
{
    if (attached != NULL) {
        session_env_apply_file(attached, file);
    }
}


/* ---- Helpers of the primitives ---- */

static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/* The environment, or NULL after a message that there is none. */
static struct session_env *
need_env(struct macro_call *call)
{
    if (attached == NULL) {
        complain(call, "There is no configuration in this editor.");
    }

    return attached;
}


static unsigned long
position_of(int64_t number)
{
    if (number < 1) {
        return 1;
    }

    return number > POSITION_LIMIT ? POSITION_LIMIT : conv_ulong(number);
}


/* ---- Configuration ---- */

/* config_get (key, default, value): the value of the key goes to the variable
 * (the default when there is none, or when it is not good for a key which lmsb
 * knows).  Returns 1 if the key has a good value, else 0. */
static int
prim_config_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const char *value;
    const char *key = macro_arg_string(call, 0);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    value = config_get(&env->config, key);
    if (value == NULL || config_value_good(key, value) == 0) {
        if (macro_out_string(call, 2, macro_arg_string(call, 1)) != 0) {
            return 1;
        }

        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 2, value) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* config_set (key, value): set a key in memory (config_save writes the
 * file).  Returns 1 if set, 0 for a bad key or value (a message tells). */
static int
prim_config_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    char text[300];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    switch (config_set(&env->config, macro_arg_string(call, 0),
                       macro_arg_string(call, 1))) {
    case CONFIG_SET_OK:
        if (strcmp(macro_arg_string(call, 0), "backup::dir") == 0) {
            file_set_backup_dir(macro_arg_string(call, 1));
        }
        if (strcmp(macro_arg_string(call, 0), "backup::keep") == 0) {
            file_set_backup_keep(macro_config_int("backup::keep",
                                                  FILE_BACKUP_KEEP));
        }

        return macro_return_int(call, 1);
    case CONFIG_SET_BAD_KEY:
        snprintf(text, sizeof text, "'%s' is not a good configuration key.",
                 macro_arg_string(call, 0));
        break;
    case CONFIG_SET_BAD_VALUE:
        snprintf(text, sizeof text, "'%s' is not a good value for %s.",
                 macro_arg_string(call, 1), macro_arg_string(call, 0));
        break;
    case CONFIG_SET_MEMORY:
        snprintf(text, sizeof text, "Out of memory.");
        break;
    default:
        break;
    }
    complain(call, text);

    return macro_return_int(call, 0);
}


/* config_save (): write the configuration file.  Returns 1 or 0. */
static int
prim_config_save(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    char message[PATH_MAX + 200];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (config_save(&env->config, message, sizeof message) != CONFIG_OK) {
        complain(call, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* config_unknown (index, key): the key of the unknown entry with the number
 * (from zero) goes to the variable.  Returns 1 if there is one, else 0. */
static int
prim_config_unknown(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t index = macro_arg_int(call, 0);
    const char *key = NULL;

    if (env != NULL && index >= 0) {
        key = config_unknown_key(&env->config, conv_size(index));
    }
    if (key == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 1, key) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* config_path (path): the path of the configuration file (empty for none).
 * Returns 1 if there is one, else 0. */
static int
prim_config_path(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const char *path = env != NULL ? env->config.path : "";

    if (macro_out_string(call, 0, path) != 0) {
        return 1;
    }

    return macro_return_int(call, path[0] != '\0');
}


/* ---- State ---- */

/* state_path (path): the path of the state file (empty for none). */
static int
prim_state_path(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const char *path = env != NULL ? env->state_path : "";

    if (macro_out_string(call, 0, path) != 0) {
        return 1;
    }

    return macro_return_int(call, path[0] != '\0');
}


/* state_save (): note the file of the editor with its place, and write the
 * state: the records of the files, the session of the project, the histories
 * and the scrap.  Returns 1 or 0. */
static int
prim_state_save(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    struct macro_editor *ed = editor_of(call);
    char message[PATH_MAX + 200];
    char name[PATH_MAX * 2];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (env->state_path[0] == '\0') {
        complain(call, "There is no state file name.");

        return macro_return_int(call, 0);
    }
    macro_windows_state_save(ed, &env->state);
    name[0] = '\0';
    if (ed->file != NULL && ed->file->path != NULL) {
        whole_name(ed->file->path, name, sizeof name);
    }
    /* A file which was never written is not part of the session. */
    if (name[0] != '\0' && ed->view != NULL && remote_present(name) != 0) {
        if (state_file_note(&env->state, name, ed->view->top + 1,
                            ed->view->left + 1, ed->view->line + 1,
                            ed->view->column + 1) != 0 ||
            state_last_set(&env->state, name, ed->view->line + 1,
                           ed->view->column + 1) != 0) {
            complain(call, "Out of memory.");

            return macro_return_int(call, 0);
        }
    }
    session_prims_state_save(ed, env);
    if (write_state(env, message, sizeof message) != STATEDIR_OK) {
        complain(call, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* Put the view of the editor where the state says. */
static void
place_view(struct macro_editor *ed, const struct state_file *entry)
{
    view_validate(ed->view);
    ed->view->top = entry->top_line - 1;
    ed->view->left = entry->top_column - 1;
    view_goto(ed->view, entry->line - 1, entry->column - 1);
}


/* state_restore (): open the first file of the state which exists, at its
 * place.  A file which is gone is reported, and the next one is tried; none
 * makes an empty buffer.  A buffer with changes is never replaced.  Returns
 * 1 if a file was opened, else 0. */
static int
prim_state_restore(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    struct macro_editor *ed = editor_of(call);
    char message[PATH_MAX + 200];
    char missing[PATH_MAX];
    size_t i;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (ed->file == NULL || ed->view == NULL) {
        complain(call, "There is no file.");

        return macro_return_int(call, 0);
    }
    if (file_is_modified(ed->file) != 0) {
        complain(call, "The buffer has changes; the session is not "
                 "restored.");

        return macro_return_int(call, 0);
    }
    missing[0] = '\0';
    for (i = 0; i < env->state.file_count; i++) {
        const struct state_file *entry = &env->state.files[i];
        enum files_status status;

        if (remote_present(entry->path) == 0) {
            if (missing[0] == '\0') {
                snprintf(missing, sizeof missing, "%s", entry->path);
            }
            continue;
        }
        view_other_command(ed->view);
        session_prims_restoring(1);
        if (remote_is_name(entry->path) != 0) {
            macro_editor_restore_view(ed, entry->path,
                                      entry->line > 0 ? entry->line - 1 : 0,
                                      entry->column > 0 ? entry->column - 1 :
                                      0);
        }
        status = file_open(ed->file, entry->path, message, sizeof message);
        ed->restore = 0;
        if (status == FILES_ERROR) {
            session_prims_restoring(0);
            complain(call, message);
            continue;
        }
        macro_ui_file_opened(ed);
        place_view(ed, entry);
        macro_windows_state_restore(ed, &env->state);
        session_prims_restoring(0);
        snprintf(message, sizeof message, "Restored %s.%s%s", entry->path,
                 missing[0] != '\0' ? "  Missing: " : "", missing);
        macro_call_message(call, missing[0] != '\0', message);

        return macro_return_int(call, 1);
    }
    if (missing[0] != '\0') {
        snprintf(message, sizeof message, "The file %s of the session is "
                 "missing.", missing);
        complain(call, message);
    }

    return macro_return_int(call, 0);
}


/* state_history_add (name, text): add to the history of that name.  Returns
 * 1 if added (an empty text is not added and gives 1), else 0. */
static int
prim_state_history_add(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call,
                            state_history_add(&env->state,
                                              macro_arg_string(call, 0),
                                              macro_arg_string(call, 1)) ==
                            0);
}


/* state_history_count (name): the number of entries (zero if none). */
static int
prim_state_history_count(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const struct state_list *list = NULL;

    if (env != NULL) {
        list = state_history_get(&env->state, macro_arg_string(call, 0));
    }

    return macro_return_int(call, list != NULL ? conv_i64(list->count) : 0);
}


/* state_history_get (name, index, text): the entry with the number, the
 * newest being zero.  Returns 1 if there is one, else 0. */
static int
prim_state_history_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const struct state_list *list = NULL;
    int64_t index = macro_arg_int(call, 1);

    if (env != NULL) {
        list = state_history_get(&env->state, macro_arg_string(call, 0));
    }
    if (list == NULL || index < 0 || conv_u64(index) >= list->count) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 2,
                         list->items[list->count - 1 -
                                     conv_size(index)]) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* state_bookmark_set (number, path, line, column).  Returns 1 or 0. */
static int
prim_state_bookmark_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t number = macro_arg_int(call, 0);
    char name[PATH_MAX * 2];

    if (env == NULL || number < 0 || number >= STATE_MAX_MARKS) {
        return macro_return_int(call, 0);
    }
    whole_name(macro_arg_string(call, 1), name, sizeof name);

    return macro_return_int(call,
                            state_mark_set(&env->state, conv_int(number), name,
                                           position_of(macro_arg_int(call, 2)),
                                           position_of(macro_arg_int(call,
                                                                     3))) ==
                            0);
}


/* state_bookmark_get (number, path, line, column): the bookmark with the
 * number.  Returns 1 if there is one, else 0. */
static int
prim_state_bookmark_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t number = macro_arg_int(call, 0);
    const struct state_mark *mark = NULL;

    if (env != NULL && number >= 0 && number < STATE_MAX_MARKS) {
        mark = state_mark_get(&env->state, conv_int(number));
    }
    if (mark == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 1, mark->path) != 0 ||
        macro_out_int(call, 2, conv_i64(mark->line)) != 0 ||
        macro_out_int(call, 3, conv_i64(mark->column)) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* state_scrap_set (type, text): keep the scrap for the next session (the text
 * is cut to a limit).  Returns 1 or 0. */
static int
prim_state_scrap_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const char *text = macro_arg_string(call, 1);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call,
                            state_scrap_set(&env->state,
                                            macro_arg_string(call, 0), text,
                                            strlen(text)) == 0);
}


/* state_scrap_get (type, text): the scrap which the state holds.  Returns 1
 * if there is one, else 0. */
static int
prim_state_scrap_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL || env->state.has_scrap == 0) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 0, env->state.scrap_type) != 0 ||
        macro_out_string(call, 1, env->state.scrap_text != NULL ?
                         env->state.scrap_text : "") != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* state_search_set (pattern, replacement, regex, case, block, backward).
 * Returns 1 or 0. */
static int
prim_state_search_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call,
                            state_search_set(&env->state,
                                             macro_arg_string(call, 0),
                                             macro_arg_string(call, 1),
                                             macro_arg_int(call, 2) != 0,
                                             macro_arg_int(call, 3) != 0,
                                             macro_arg_int(call, 4) != 0,
                                             macro_arg_int(call, 5) != 0) ==
                            0);
}


/* state_search_get (pattern, replacement, regex, case, block, backward).
 * Returns 1 if the state holds search settings, else 0. */
static int
prim_state_search_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL || env->state.has_search == 0) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 0, env->state.search_pattern) != 0 ||
        macro_out_string(call, 1, env->state.search_replacement) != 0 ||
        macro_out_int(call, 2, env->state.search_regex) != 0 ||
        macro_out_int(call, 3, env->state.search_case) != 0 ||
        macro_out_int(call, 4, env->state.search_block) != 0 ||
        macro_out_int(call, 5, env->state.search_backward) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* state_section_set (name, text): keep a section of the state file for
 * another module; the text is its lines, separated by line ends (an empty
 * text removes the section).  Returns 1 or 0. */
static int
prim_state_section_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const char *text = macro_arg_string(call, 1);
    char *copy;
    const char **lines;
    size_t count = 0;
    size_t i;
    char *p;
    int result;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    copy = malloc(strlen(text) + 1);
    lines = malloc((strlen(text) + 2) * sizeof *lines);
    if (copy == NULL || lines == NULL) {
        free(copy);
        free(lines);
        complain(call, "Out of memory.");

        return macro_return_int(call, 0);
    }
    memcpy(copy, text, strlen(text) + 1);
    p = copy;
    while (*p != '\0') {
        char *end = strchr(p, '\n');

        if (end != NULL) {
            *end = '\0';
        }
        lines[count] = p;
        count++;
        if (end == NULL) {
            break;
        }
        p = end + 1;
    }
    for (i = 0; i < count; i++) {
        /* A blank line at the end would not survive a reading. */
        if (lines[i][0] == '\0') {
            count = i;
            break;
        }
    }
    result = state_section_set(&env->state, macro_arg_string(call, 0), lines,
                               count);
    free(lines);
    free(copy);
    if (result != 0) {
        complain(call, "The section name or one of its lines is not "
                 "allowed.");
    }

    return macro_return_int(call, result == 0);
}


/* state_section_get (name, text): the lines of the section, joined with
 * line ends.  Returns 1 if the section exists, else 0. */
static int
prim_state_section_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const struct state_section *section = NULL;
    char *joined;
    size_t total = 1;
    size_t i;

    if (env != NULL) {
        section = state_section_get(&env->state, macro_arg_string(call, 0));
    }
    if (section == NULL) {
        return macro_return_int(call, 0);
    }
    for (i = 0; i < section->lines.count; i++) {
        total += strlen(section->lines.items[i]) + 1;
    }
    joined = malloc(total);
    if (joined == NULL) {
        complain(call, "Out of memory.");

        return macro_return_int(call, 0);
    }
    joined[0] = '\0';
    for (i = 0; i < section->lines.count; i++) {
        strcat(joined, section->lines.items[i]);
        strcat(joined, "\n");
    }
    if (macro_out_string(call, 1, joined) != 0) {
        free(joined);

        return 1;
    }
    free(joined);

    return macro_return_int(call, 1);
}


/* ---- Colors ---- */

/* color_set (role, foreground, background): set the colors of a role, each
 * as #rrggbb, #rgb or X11::name; the display is drawn
 * again.  Returns 1 or 0 (a message tells). */
static int
prim_color_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role = colors_role_find(macro_arg_string(call, 0));
    struct rgb fg;
    struct rgb bg;
    char text[200];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (role < 0) {
        snprintf(text, sizeof text, "'%s' is not a color role.",
                 macro_arg_string(call, 0));
        complain(call, text);

        return macro_return_int(call, 0);
    }
    if (colors_parse_color(macro_arg_string(call, 1), &fg) != 0 ||
        colors_parse_color(macro_arg_string(call, 2), &bg) != 0) {
        complain(call, "A color is #rrggbb, #rgb or X11::name.");

        return macro_return_int(call, 0);
    }
    colors_set_role(&env->scheme, colors_role_of(role), &fg, &bg);
    env->palette_serial++;

    return macro_return_int(call, 1);
}


/* color_get (role, foreground, background): the colors of a role as
 * #rrggbb.  Returns 1, or 0 for a role which does not exist. */
static int
prim_color_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int role = colors_role_find(macro_arg_string(call, 0));
    struct rgb fg;
    struct rgb bg;
    char fg_text[8];
    char bg_text[8];

    if (env == NULL || role < 0) {
        return macro_return_int(call, 0);
    }
    colors_get_role(&env->scheme, colors_role_of(role), &fg, &bg);
    colors_format_color(&fg, fg_text);
    colors_format_color(&bg, bg_text);
    if (macro_out_string(call, 1, fg_text) != 0 ||
        macro_out_string(call, 2, bg_text) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* color_palette (number, color): the color of a palette number (0 to 255) as
 * #rrggbb.  Returns 1, or 0 for a number out of range. */
static int
prim_color_palette(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t number = macro_arg_int(call, 0);
    struct rgb color;
    char text[8];

    if (env == NULL || number < 0 || number >= TABLE_COUNT) {
        return macro_return_int(call, 0);
    }
    color = colors_rgb(&env->scheme, conv_uint(number));
    colors_format_color(&color, text);
    if (macro_out_string(call, 1, text) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* color_scheme (name): use the scheme of that name (a file NAME.scheme in the
 * directory schemes of the macro path, or "default"), remember it in the
 * configuration (colors::scheme) and draw the display again.  Returns 1 if the
 * scheme was used (also when some of its lines were bad: a message tells),
 * else 0. */
static int
prim_color_scheme(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    char message[PATH_MAX + 200];
    const char *name = macro_arg_string(call, 0);
    enum colors_status status;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    status = colors_load(&env->scheme, env->dirs, env->dir_count, name, NULL,
                         message, sizeof message);
    if (status == COLORS_NOT_FOUND || status == COLORS_ERROR) {
        complain(call, message);

        return macro_return_int(call, 0);
    }
    macro_colors2_clear(env);
    if (status == COLORS_PROBLEMS) {
        complain(call, message);
    }
    env->palette_serial++;
    config_set(&env->config, "colors::scheme", name);

    return macro_return_int(call, 1);
}


/* color_scheme_name (name): the name of the scheme in use. */
static int
prim_color_scheme_name(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 0, env->scheme.name) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* ---- Autosave ---- */

/* autosave_now (): write the recovery file of the buffer now, if it has
 * changes.  Returns the number of files written (0 or 1), or -1 after a
 * failure (a message tells). */
static int
prim_autosave_now(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    struct macro_editor *ed = editor_of(call);
    struct file *files[1];
    char message[PATH_MAX + 200];
    int result;

    if (env == NULL || ed->file == NULL) {
        return macro_return_int(call, 0);
    }
    files[0] = ed->file;
    result = autosave_now(&env->autosave, files, 1, message, sizeof message);
    if (result < 0) {
        complain(call, message);
    } else if (message[0] != '\0') {
        macro_call_message(call, 0, message);
    }

    return macro_return_int(call, result);
}


/* autosave_set (enabled, idle, interval): switch autosave on (not zero) or
 * off, and set the idle time and the forced interval in seconds (each at
 * least one).  Returns 1 or 0. */
static int
prim_autosave_set(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    int64_t idle = macro_arg_int(call, 1);
    int64_t interval = macro_arg_int(call, 2);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (idle < 1 || idle > 86400 || interval < 1 || interval > 86400) {
        complain(call, "The times of autosave are from 1 to 86400 seconds.");

        return macro_return_int(call, 0);
    }
    env->autosave.enabled = macro_arg_int(call, 0) != 0;
    env->autosave.idle_ms = idle * 1000;
    env->autosave.interval_ms = interval * 1000;

    return macro_return_int(call, 1);
}


/* autosave_get (enabled, idle, interval): the settings of autosave, the times
 * in seconds.  Returns 1. */
static int
prim_autosave_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 0, env->autosave.enabled) != 0 ||
        macro_out_int(call, 1, env->autosave.idle_ms / 1000) != 0 ||
        macro_out_int(call, 2, env->autosave.interval_ms / 1000) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* autosave_discard (): remove the recovery file of the buffer. */
static int
prim_autosave_discard(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    struct macro_editor *ed = editor_of(call);

    if (env != NULL && ed->file != NULL) {
        autosave_discard(&env->autosave, ed->file);
    }

    return macro_return_int(call, 1);
}


/* state_file_get (path, line, column, top): the record of a file, where it
 * was left.  Returns 1 if there is one, else 0 (the variables are not
 * changed). */
static int
prim_state_file_get(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    struct statedir_record record;
    char message[PATH_MAX + 200];
    char name[PATH_MAX * 2];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    whole_name(macro_arg_string(call, 0), name, sizeof name);
    if (statedir_record_get(&env->dir, name, &record, message,
                            sizeof message) != STATEDIR_OK) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 1, conv_i64(record.line)) != 0 ||
        macro_out_int(call, 2, conv_i64(record.column)) != 0 ||
        macro_out_int(call, 3, conv_i64(record.top_line)) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* state_file_put (path, line, column, top): write the record of a file (the
 * bookmarks of the file stay).  Returns 1 or 0. */
static int
prim_state_file_put(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    char message[PATH_MAX + 200];
    char name[PATH_MAX * 2];

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (env->dir.root[0] == '\0') {
        complain(call, "There is no state directory.");

        return macro_return_int(call, 0);
    }
    whole_name(macro_arg_string(call, 0), name, sizeof name);
    if (write_record(env, name, position_of(macro_arg_int(call, 1)),
                     position_of(macro_arg_int(call, 2)),
                     position_of(macro_arg_int(call, 3)), 1, message,
                     sizeof message) != STATEDIR_OK) {
        complain(call, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* state_prune (): remove the records of files not used for the number of
 * days of state::prune_days (a bounded number of records is looked at).
 * Returns the number removed. */
static int
prim_state_prune(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    char message[PATH_MAX + 200];
    size_t removed = 0;

    if (env == NULL) {
        return macro_return_int(call, 0);
    }
    if (statedir_prune(&env->dir, conv_ll(time(NULL)),
                       config_int(&env->config, "state::prune_days",
                                  STATEDIR_PRUNE_DAYS), STATEDIR_PRUNE_LOOK,
                       NULL, &removed, message, sizeof message) !=
        STATEDIR_OK) {
        complain(call, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(removed));
}


/* state_dir (path): the directory where the state is kept (empty for none).
 * Returns 1 if there is one, else 0. */
static int
prim_state_dir(struct macro_call *call)
{
    struct session_env *env = need_env(call);
    const char *path = env != NULL ? env->dir.root : "";

    if (macro_out_string(call, 0, path) != 0) {
        return 1;
    }

    return macro_return_int(call, path[0] != '\0');
}


/* ---- The hooks of the files ---- */

void
macro_config_file_opened(const char *path, struct view *view)
{
    struct session_env *env = attached;
    struct statedir_record record;
    char message[PATH_MAX + 200];
    char name[PATH_MAX * 2];
    size_t i;

    session_prims_lock_file(path);
    session_prims_file_used(path);
    if (env == NULL || env->dir.root[0] == '\0' || path == NULL ||
        path[0] == '\0' || view == NULL) {
        return;
    }
    whole_name(path, name, sizeof name);
    if (statedir_record_get(&env->dir, name, &record, message,
                            sizeof message) != STATEDIR_OK) {
        return;
    }
    view_goto(view, record.line - 1, record.column - 1);
    if (record.top_line - 1 <= view->line &&
        view->line < record.top_line - 1 + view->height) {
        view->top = record.top_line - 1;
    }
    for (i = 0; i < record.mark_count; i++) {
        if (state_mark_get(&env->state, record.marks[i].number) == NULL) {
            state_mark_set(&env->state, record.marks[i].number, record.path,
                           record.marks[i].line, record.marks[i].column);
        }
    }
}


/* Write the record of a file from its view; a file which was never written
 * has none. */
static void
leave_record(const char *path, const struct view *view)
{
    struct session_env *env = attached;
    char message[PATH_MAX + 200];
    char name[PATH_MAX * 2];

    if (env == NULL || env->dir.root[0] == '\0' || path == NULL ||
        path[0] == '\0' || view == NULL) {
        return;
    }
    whole_name(path, name, sizeof name);
    if (access(name, F_OK) != 0) {
        return;
    }
    write_record(env, name, view->line + 1, view->column + 1, view->top + 1,
                 view->left + 1, message, sizeof message);
}


void
macro_config_file_left(const char *path, const struct view *view)
{
    char name[PATH_MAX * 2];

    leave_record(path, view);
    session_prims_unlock_file(path);
    if (attached != NULL && path != NULL && path[0] != '\0') {
        whole_name(path, name, sizeof name);
        state_file_drop(&attached->state, name);
    }
}


void
macro_config_file_saved(const char *path, const struct view *view)
{
    leave_record(path, view);
    session_prims_file_used(path);
}


static const struct macro_primitive primitives[] = {
    { "config_get", "ssS", prim_config_get },
    { "config_set", "ss", prim_config_set },
    { "config_save", "", prim_config_save },
    { "config_unknown", "iS", prim_config_unknown },
    { "config_path", "S", prim_config_path },
    { "state_path", "S", prim_state_path },
    { "state_save", "", prim_state_save },
    { "state_restore", "", prim_state_restore },
    { "state_file_get", "sIII", prim_state_file_get },
    { "state_file_put", "siii", prim_state_file_put },
    { "state_prune", "", prim_state_prune },
    { "state_dir", "S", prim_state_dir },
    { "state_history_add", "ss", prim_state_history_add },
    { "state_history_count", "s", prim_state_history_count },
    { "state_history_get", "siS", prim_state_history_get },
    { "state_bookmark_set", "isii", prim_state_bookmark_set },
    { "state_bookmark_get", "iSII", prim_state_bookmark_get },
    { "state_scrap_set", "ss", prim_state_scrap_set },
    { "state_scrap_get", "SS", prim_state_scrap_get },
    { "state_search_set", "ssiiii", prim_state_search_set },
    { "state_search_get", "SSIIII", prim_state_search_get },
    { "state_section_set", "ss", prim_state_section_set },
    { "state_section_get", "sS", prim_state_section_get },
    { "color_set", "sss", prim_color_set },
    { "color_get", "sSS", prim_color_get },
    { "color_palette", "iS", prim_color_palette },
    { "color_scheme", "s", prim_color_scheme },
    { "color_scheme_name", "S", prim_color_scheme_name },
    { "autosave_now", "", prim_autosave_now },
    { "autosave_set", "iii", prim_autosave_set },
    { "autosave_get", "III", prim_autosave_get },
    { "autosave_discard", "", prim_autosave_discard }
};


int
macro_config_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
