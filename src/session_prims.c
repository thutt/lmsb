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
#include "session_lock.h"
#include "session_ring.h"
#include "session_routines.h"
#include "state.h"
#include "statedir.h"
#include "conv.h"
#include "unused.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SESSION_DIRS 16
#define SESSION_LOCKS 64
#define RING_FILE "ring.txt"
#define STATE_SCRAP_LIMIT 65536

/* The ring and what goes with it, for the process. */
static struct sring ring;
static int ring_ready;
static unsigned long saved_serial;
static int scrap_was_set;       /* This run had a scrap at some time. */
static const struct macro_editor *served;
static const struct session_env *served_env;

/* The symbol list. */
static struct srout_cache cache;
static struct srout_rules rules;
static char rules_language[SROUT_KEY_MAX];
static int rules_found;
static char rules_problem[SROUT_MESSAGE];
static int rules_ready;

/* The macro path. */
static char macro_path[SESSION_DIRS][PATH_MAX];
static size_t macro_path_count;

/* What the last lock found. */
static char lock_note[PATH_MAX + 200];
static int restoring_session;

/* The lock notes which this process holds. */
static char taken[SESSION_LOCKS][PATH_MAX];

/* The state directory of the notes, kept because the configuration is
 * detached before the editor is freed. */
static char taken_root[PATH_MAX];
static size_t taken_count;


/* ---- Settings ---- */

static size_t
ring_limit(void)
{
    long value = macro_config_int(SESSION_RING_KEY, SESSION_RING_DEFAULT);

    return value < 0 ? 0 : conv_size(value);
}


static size_t
ring_bytes(void)
{
    long value = macro_config_int(SESSION_RING_BYTES_KEY,
                                  SESSION_RING_BYTES_DEFAULT);

    return value < 1 ? 1 : conv_size(value);
}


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


/* ---- The ring and the state ---- */

static void
ring_path(const struct session_env *env, char *path, size_t size)
{
    snprintf(path, size, "%s/%s", env->dir.root, RING_FILE);
}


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


/* The kind of the scrap which the number of a ring entry means. */
static enum scrap_kind
kind_from_int(int kind)
{
    switch (kind) {
    case SCRAP_LINE:
        return SCRAP_LINE;
    case SCRAP_COLUMN:
        return SCRAP_COLUMN;
    default:
        break;
    }

    return SCRAP_CHAR;
}


/* Whether the ring entry is the scrap. */
static int
entry_is_scrap(const struct sring_entry *entry, const struct scrap *scrap)
{
    return kind_from_int(entry->kind) == scrap->kind &&
        entry->length == scrap->length &&
        memcmp(entry->bytes, scrap->bytes, scrap->length) == 0;
}


/* The first call for an editor and an environment: read the ring, the prompt
 * histories and the scrap back. */
static void
start_for(struct macro_editor *editor)
{
    struct session_env *env = macro_config_attached();
    char message[PATH_MAX + 200];
    char path[PATH_MAX + 64];
    size_t i;
    size_t j;

    if (served == editor && served_env == env && ring_ready != 0) {
        return;
    }
    if (ring_ready != 0) {
        sring_free(&ring);
    }
    sring_init(&ring, ring_limit(), ring_bytes());
    ring_ready = 1;
    served = editor;
    served_env = env;
    saved_serial = 0;
    scrap_was_set = 0;
    if (env == NULL || env->dir.root[0] == '\0') {
        return;
    }
    ring_path(env, path, sizeof path);
    if (sring_load(&ring, path, message, sizeof message) ==
        SRING_LOAD_ASIDE) {
        fprintf(stderr, "lmsb: %s\n", message);
    }
    saved_serial = ring.serial;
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
    if (editor->marks != NULL && editor->marks->scrap.kind == SCRAP_NONE) {
        const struct sring_entry *newest = sring_get(&ring, 0);

        if (newest != NULL) {
            scrap_set(&editor->marks->scrap, kind_from_int(newest->kind),
                      newest->bytes, newest->length, newest->width, 0);
        } else if (env->state.has_scrap != 0 &&
                   env->state.scrap_text != NULL) {
            enum scrap_kind kind = scrap_kind_of(env->state.scrap_type);

            scrap_set(&editor->marks->scrap, kind, env->state.scrap_text,
                      env->state.scrap_length,
                      widest_row(env->state.scrap_text,
                                 env->state.scrap_length), 0);
        }
    }
}


void
session_prims_after_command(struct macro_editor *editor)
{
    const struct scrap *scrap;
    const struct sring_entry *newest;

    start_for(editor);
    sring_set_limits(&ring, ring_limit(), ring_bytes());
    if (editor->marks == NULL) {
        return;
    }
    scrap = &editor->marks->scrap;
    if (scrap->kind == SCRAP_NONE || scrap->length == 0) {
        return;
    }
    scrap_was_set = 1;
    newest = sring_get(&ring, 0);
    if (newest != NULL && entry_is_scrap(newest, scrap) != 0) {
        return;
    }
    sring_push(&ring, conv_int(scrap->kind), scrap->bytes, scrap->length,
               scrap->width);
}


void
session_prims_state_save(struct macro_editor *editor,
                         struct session_env *env)
{
    char path[PATH_MAX + 64];
    char message[PATH_MAX + 200];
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
    } else if (scrap_was_set != 0 && env->dir.root[0] != '\0') {
        /* The scrap was emptied (the ring was cleared): forget it for the
         * next run too. */
        snprintf(path, sizeof path, "%s/scrap.txt", env->dir.root);
        state_scrap_clear(&env->state);
        unlink(path);
        scrap_was_set = 0;
    }
    if (env->dir.root[0] == '\0' || ring.serial == saved_serial) {
        return;
    }
    ring_path(env, path, sizeof path);
    if (ring.count == 0) {
        unlink(path);
        saved_serial = ring.serial;

        return;
    }
    if (sring_save(&ring, path, message, sizeof message) == 0) {
        saved_serial = ring.serial;
    }
}


/* ---- Recent files and lock notes ---- */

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


const char *
session_prims_lock_note(void)
{
    return lock_note;
}


void
session_prims_lock_file(const char *path)
{
    struct session_env *env = macro_config_attached();
    char name[PATH_MAX];
    char message[PATH_MAX + 200];
    pid_t other = 0;
    size_t i;

    lock_note[0] = '\0';
    if (env == NULL || env->dir.root[0] == '\0' || path == NULL ||
        path[0] == '\0') {
        return;
    }
    statedir_canonical(path, name, sizeof name);
    if (slock_take(env->dir.root, name, getpid(), &other, message,
                   sizeof message) == SLOCK_HELD) {
        snprintf(lock_note, sizeof lock_note, "%s is also open in another "
                 "lmsb (process %d).", name, other);

        return;
    }
    for (i = 0; i < taken_count; i++) {
        if (strcmp(taken[i], name) == 0) {
            return;
        }
    }
    if (taken_count < SESSION_LOCKS) {
        snprintf(taken_root, sizeof taken_root, "%s", env->dir.root);
        snprintf(taken[taken_count], PATH_MAX, "%s", name);
        taken_count++;
    }
}


void
session_prims_unlock_file(const char *path)
{
    struct session_env *env = macro_config_attached();
    char name[PATH_MAX];
    size_t i;

    if (env == NULL || env->dir.root[0] == '\0' || path == NULL ||
        path[0] == '\0') {
        return;
    }
    statedir_canonical(path, name, sizeof name);
    for (i = 0; i < taken_count; i++) {
        if (strcmp(taken[i], name) == 0) {
            slock_release(env->dir.root, name, getpid());
            memmove(taken[i], taken[i + 1],
                    (taken_count - i - 1) * sizeof taken[0]);
            taken_count--;
            break;
        }
    }
}


void
session_prims_free(struct macro_editor *editor)
{
    LMSB_UNUSED(editor);
    while (taken_count > 0) {
        taken_count--;
        slock_release(taken_root, taken[taken_count], getpid());
    }
    if (ring_ready != 0) {
        sring_free(&ring);
        ring_ready = 0;
    }
    srout_cache_free(&cache);
    srout_rules_free(&rules);
    rules_ready = 0;
    served = NULL;
    served_env = NULL;
    scrap_was_set = 0;
}


/* ---- The primitives of the ring ---- */

/* The editor of the call, with the ring made ready and up to date: a macro
 * which changes the scrap and asks the ring at once sees the new scrap. */
static struct macro_editor *
editor_for(struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);

    session_prims_after_command(editor);

    return editor;
}


/* scrap_ring_count (): the number of scraps in the ring. */
static int
prim_scrap_ring_count(struct macro_call *call)
{
    editor_for(call);

    return macro_return_int(call, conv_i64(ring.count));
}


/* scrap_ring_label (number, text): the text of the scrap with the number
 * (1 is the newest) for a list: its first line and its size.  Returns 1, or 0
 * for a number out of range. */
static int
prim_scrap_ring_label(struct macro_call *call)
{
    int64_t number = macro_arg_int(call, 0);
    const struct sring_entry *entry;
    char label[SRING_LABEL_COLUMNS + 64];

    editor_for(call);
    entry = number < 1 ? NULL : sring_get(&ring, conv_size(number - 1));
    if (entry == NULL) {
        return macro_return_int(call, 0);
    }
    sring_label(entry, label, sizeof label);
    if (macro_out_string(call, 1, label) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* scrap_ring_use (number): make the scrap with the number the scrap (it moves
 * to the front of the ring).  Paste then inserts it.  Returns 1, or 0 for a
 * number out of range. */
static int
prim_scrap_ring_use(struct macro_call *call)
{
    int64_t number = macro_arg_int(call, 0);
    struct macro_editor *editor = editor_for(call);
    const struct sring_entry *entry;
    struct sring_entry copy;
    int result;

    entry = number < 1 ? NULL : sring_get(&ring, conv_size(number - 1));
    if (entry == NULL || editor->marks == NULL) {
        return macro_return_int(call, 0);
    }
    copy = *entry;
    copy.bytes = malloc(copy.length);
    if (copy.bytes == NULL) {
        return macro_fail(call, "out of memory");
    }
    memcpy(copy.bytes, entry->bytes, copy.length);
    result = scrap_set(&editor->marks->scrap, kind_from_int(copy.kind),
                       copy.bytes, copy.length, copy.width, 0);
    if (result == 0) {
        sring_push(&ring, copy.kind, copy.bytes, copy.length, copy.width);
    }
    free(copy.bytes);

    return macro_return_int(call, result == 0);
}


/* scrap_ring_clear (): empty the ring and the scrap.  Returns the number of
 * scraps which were in the ring. */
static int
prim_scrap_ring_clear(struct macro_call *call)
{
    struct macro_editor *editor = editor_for(call);
    size_t count = ring.count;

    sring_clear(&ring);
    if (editor->marks != NULL) {
        scrap_clear(&editor->marks->scrap);
    }

    return macro_return_int(call, conv_i64(count));
}


/* ---- The symbol list ---- */

void
session_prims_set_dirs(char dirs[][PATH_MAX], size_t count)
{
    size_t i;

    macro_path_count = count < SESSION_DIRS ? count : SESSION_DIRS;
    for (i = 0; i < macro_path_count; i++) {
        snprintf(macro_path[i], PATH_MAX, "%s", dirs[i]);
    }
    rules_ready = 0;
}


/* Make the rules of the language ready (read again if the language or the
 * directories changed).  Returns nonzero when there is a rules file. */
static int
rules_for(struct macro_editor *editor, const char *language)
{
    if (rules_ready != 0 && strcmp(rules_language, language) == 0) {
        return rules_found;
    }
    srout_rules_free(&rules);
    srout_rules_init(&rules);
    rules_problem[0] = '\0';
    rules_found = srout_rules_load(&rules, macro_path, macro_path_count,
                                   language, rules_problem,
                                   sizeof rules_problem) == 0;
    snprintf(rules_language, sizeof rules_language, "%s", language);
    rules_ready = 1;
    if (rules_problem[0] != '\0') {
        char note[256];

        snprintf(note, sizeof note, "%s.routines: %s", language,
                 rules_problem);
        macro_lang_add_note(editor, note);
    }

    return rules_found;
}


/* The addresses of the buffers which exist, to forget the lists of the
 * buffers which were closed. */
static void
prune_cache(struct macro_editor *editor)
{
    const struct buffer *alive[BUFFERLIST_MAX];
    size_t count = 0;
    size_t i;

    if (editor->buffers == NULL) {
        return;
    }
    for (i = 0; i < bufferlist_count(editor->buffers) &&
             count < BUFFERLIST_MAX; i++) {
        alive[count] = bufferlist_at(editor->buffers, i)->buffer;
        count++;
    }
    if (count < BUFFERLIST_MAX) {
        alive[count] = editor->view->buffer;
        count++;
    }
    srout_cache_prune(&cache, alive, count);
}


/* The analysis of the buffer, if it is the one of the language (the masks
 * and the words need it), else NULL. */
static struct lang_an *
scan_analysis(struct macro_editor *editor, const char *language)
{
    struct lang_an *an = macro_lang_analysis(editor);

    if (an != NULL && (an->lang == NULL ||
                       strcmp(an->lang->name, language) != 0)) {
        an = NULL;
    }

    return an;
}


/* The key of the cache: the language, and a mark for the scan by words. */
static void
cache_key(char *key, size_t size, const char *language,
          const struct srout_rules *use)
{
    snprintf(key, size, "%s%s", use == NULL ? "words:" : "", language);
}


/* routine_scan (language, found, problem): the routines of the buffer by the
 * rules of the language (lang/NAME.routines), as the list kind, name, line,
 * kind, name, line and so on (lines from one).  "problem" is the description
 * of the first bad rule, or "".  A language which has no rules file is read by
 * its routine words (the kind is "routine").  Returns the number of routines,
 * or -1 when the language has no rules file and no analysis. */
static int
prim_routine_scan(struct macro_call *call)
{
    struct macro_editor *editor = editor_for(call);
    const char *language = macro_arg_string(call, 0);
    const struct srout_rules *use = &rules;
    const struct srout_list *list;
    struct lang_an *an;
    struct macro_value out;
    char key[SROUT_KEY_MAX];
    size_t i;
    int rc = 0;

    memset(&out, 0, sizeof out);
    if (rules_for(editor, language) == 0) {
        use = NULL;
    }
    an = scan_analysis(editor, language);
    if (use == NULL && an == NULL) {
        macro_out_string(call, 2, "");

        return macro_return_int(call, -1);
    }
    prune_cache(editor);
    cache_key(key, sizeof key, language, use);
    list = srout_cache_get(&cache, use, key, editor->view->buffer, an);
    if (list == NULL || macro_value_set_list(&out) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < list->count && rc == 0; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        rc = macro_value_set_string(&item, list->items[i].kind);
        if (rc == 0) {
            rc = macro_list_append(out.list, &item);
        }
        macro_value_clear(&item);
        if (rc == 0) {
            rc = macro_value_set_string(&item, list->items[i].name);
        }
        if (rc == 0) {
            rc = macro_list_append(out.list, &item);
        }
        macro_value_clear(&item);
        if (rc == 0) {
            macro_value_set_int(&item, conv_i64(list->items[i].line) + 1);
            rc = macro_list_append(out.list, &item);
        }
    }
    if (rc != 0) {
        macro_value_clear(&out);

        return macro_fail(call, "out of memory");
    }
    rc = macro_out_value(call, 1, &out);
    macro_value_clear(&out);
    if (rc != 0 || macro_out_string(call, 2, rules_problem) != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(list->count));
}


/*
 * routine_scan_step (language, milliseconds): read the buffer for its routines
 * by the rules of the language for at most the given time, and go on later
 * where this stopped (a scan which is not done is kept for the buffer, as
 * the finished lists are).  Returns 1 when there is more to read (call it
 * again), 0 when the list of the buffer is whole (routine_scan gives it at
 * once), and -1 when the language has neither rules nor routine words.  A
 * few lines are read every time, so that a call of 0 milliseconds goes on.
 */
static int
prim_routine_scan_step(struct macro_call *call)
{
    struct macro_editor *editor = editor_for(call);
    const char *language = macro_arg_string(call, 0);
    int64_t milliseconds = macro_arg_int(call, 1);
    const struct srout_rules *use = &rules;
    char key[SROUT_KEY_MAX];
    long long deadline;
    struct lang_an *an;
    int rc;

    if (rules_for(editor, language) == 0) {
        use = NULL;
    }
    an = scan_analysis(editor, language);
    if (use == NULL && an == NULL) {
        return macro_return_int(call, -1);
    }
    prune_cache(editor);
    cache_key(key, sizeof key, language, use);
    deadline = idle_now_ms() + (milliseconds > 0 ? milliseconds : 0);
    rc = srout_cache_step(&cache, use, key, editor->view->buffer, an,
                          deadline);
    if (rc < 0) {
        return macro_fail(call, "out of memory");
    }

    return macro_return_int(call, rc);
}


/*
 * routine_rows (language, first, count, name, text): the lines of the list of
 * the routines of the buffer, from the finished scan, for the entries from
 * number "first" (from 1) to at most "count" of them.  A line is made like
 * "kind  name  (line N)", or, with a buffer name, like "kind  name  (NAME:N)";
 * the lines are in "text" with a line end between them and none after the
 * last.  A list made by a macro of the lines of a big buffer takes a time
 * which grows with the square of its length, because a macro hands a list on
 * by copying it; this makes the text in C.  Returns how many lines are in
 * "text" (0 past the end), or -1 when the scan of the buffer is not whole.
 */
static int
prim_routine_rows(struct macro_call *call)
{
    struct macro_editor *editor = editor_for(call);
    const char *language = macro_arg_string(call, 0);
    int64_t first = macro_arg_int(call, 1);
    int64_t count = macro_arg_int(call, 2);
    const char *name = macro_arg_string(call, 3);
    const struct srout_list *list;
    const struct srout_rules *use = &rules;
    char key[SROUT_KEY_MAX];
    struct lang_an *an;
    char *text;
    size_t used = 0;
    size_t capacity;
    int64_t done = 0;
    int rc;

    if (rules_for(editor, language) == 0) {
        use = NULL;
    }
    an = scan_analysis(editor, language);
    cache_key(key, sizeof key, language, use);
    if (first < 1 || count < 0 || (use == NULL && an == NULL)) {
        macro_out_string(call, 4, "");

        return macro_return_int(call, -1);
    }
    rc = srout_cache_step(&cache, use, key, editor->view->buffer, an, 1);
    if (rc != 0) {
        macro_out_string(call, 4, "");

        return macro_return_int(call, -1);
    }
    list = srout_cache_get(&cache, use, key, editor->view->buffer, an);
    if (list == NULL) {
        return macro_fail(call, "out of memory");
    }
    capacity = conv_size(count) * (SROUT_KIND_MAX + SROUT_NAME_MAX +
                                   PATH_MAX + 48) + 1;
    text = malloc(capacity);
    if (text == NULL) {
        return macro_fail(call, "out of memory");
    }
    text[0] = '\0';
    while (done < count && conv_size(first - 1 + done) < list->count) {
        const struct srout_item *item = &list->items[first - 1 + done];
        int written;

        if (done > 0) {
            text[used] = '\n';
            used++;
        }
        if (name[0] == '\0') {
            written = snprintf(text + used, capacity - used,
                               "%-10s %s  (line %zu)", item->kind,
                               item->name, item->line + 1);
        } else {
            written = snprintf(text + used, capacity - used,
                               "%-10s %s  (%s:%zu)", item->kind, item->name,
                               name, item->line + 1);
        }
        if (written < 0 || conv_size(written) >= capacity - used) {
            free(text);

            return macro_fail(call, "a routine line is too long");
        }
        used += conv_size(written);
        done++;
    }
    rc = macro_out_string(call, 4, text);
    free(text);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, done);
}


/* routine_scans (): how many scans of buffers the symbol list made since the
 * start; two calls on an unchanged buffer make one. */
static int
prim_routine_scans(struct macro_call *call)
{
    return macro_return_int(call, conv_i64(cache.scans));
}


static const struct macro_primitive primitives[] = {
    { "scrap_ring_count", "", prim_scrap_ring_count },
    { "scrap_ring_label", "iS", prim_scrap_ring_label },
    { "scrap_ring_use", "i", prim_scrap_ring_use },
    { "scrap_ring_clear", "", prim_scrap_ring_clear },
    { "routine_scan", "sLS", prim_routine_scan },
    { "routine_scans", "", prim_routine_scans },
    { "routine_scan_step", "si", prim_routine_scan_step },
    { "routine_rows", "siisS", prim_routine_rows }
};


int
session_prims_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
