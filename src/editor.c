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

#define _POSIX_C_SOURCE 200809L

#include "editor.h"
#include "dircache.h"
#include <time.h>

#include "keynames.h"
#include "macro_colors2.h"
#include "macro_config.h"
#include "macro_build.h"
#include "macro_ide.h"
#include "netbuf.h"
#include "remdir.h"
#include "complete.h"
#include "macro_dialog.h"
#include "macro_term.h"
#include "macro_path.h"
#include "macro_ui.h"
#include "macro_dir.h"
#include "macro_files.h"
#include "macro_highlight.h"
#include "macro_lang.h"
#include "macro_windows.h"
#include "macro_search.h"
#include "macro_system.h"
#include "macro_help.h"
#include "macro_text.h"
#include "macro_mouse.h"
#include "macro_routines.h"
#include "session_prims.h"
#include "statusrow.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STARTUP_FILE "lmsb.cb"
#define INVALID_KEY_MACRO "lmsb::_invalid_key"
#define MAX_MACRO_FILE 1000000


static int
is(const char *name, const char *wanted)
{
    return strcmp(name, wanted) == 0;
}


/* Whether a path names a directory. */
static int
is_directory(const char *path)
{
    struct stat info;

    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}


size_t
macro_dirs(const char *exe_path, const char *env, char dirs[][PATH_MAX],
           size_t max)
{
    size_t count = 0;
    size_t reserve = max < 2 ? max : 2;
    char directory[PATH_MAX / 2];
    char *slash;
    const char *entry = env;

    while (entry != NULL && *entry != '\0' && count + reserve < max) {
        const char *end = strchr(entry, ':');
        size_t length = strlen(entry);

        if (end != NULL) {
            length = conv_size(end - entry);
        }
        if (length > 0 && length < PATH_MAX) {
            memcpy(dirs[count], entry, length);
            dirs[count][length] = '\0';
            if (is_directory(dirs[count]) != 0) {
                count++;
            }
        }
        entry = end != NULL ? end + 1 : NULL;
    }
    snprintf(directory, sizeof directory, "%s", exe_path);
    slash = strrchr(directory, '/');
    if (slash == NULL) {
        strcpy(directory, ".");
    } else if (slash == directory) {
        directory[1] = '\0';
    } else {
        *slash = '\0';
    }
    if (count < max) {
        snprintf(dirs[count], PATH_MAX, "%s/macros",
                 strcmp(directory, "/") == 0 ? "" : directory);
        count++;
    }
    if (count < max) {
        snprintf(dirs[count], PATH_MAX, "%s/../share/lmsb/macros", directory);
        count++;
    }

    return count;
}


void
editor_set_dirs(struct editor *editor, char dirs[][PATH_MAX], size_t count)
{
    size_t i;

    editor->dir_count = count < EDITOR_DIRS ? count : EDITOR_DIRS;
    macro_lang_set_dirs(&editor->macros, dirs, count);
    for (i = 0; i < editor->dir_count; i++) {
        snprintf(editor->dirs[i], PATH_MAX, "%s", dirs[i]);
    }
    build_set_dirs(&editor->build, dirs, editor->dir_count);
}


void
editor_message(struct editor *editor, int is_error, const char *text)
{
    snprintf(editor->message, sizeof editor->message, "%s", text);
    editor->message_is_error = is_error != 0;
}


static void
message_sink(void *context, int is_error, const char *text)
{
    struct editor *editor = context;

    if (macro_dialog_message(editor->macros.dialogs, is_error, text) == 0) {
        editor_message(editor, is_error, text);
    }
}


/* Read a whole file; a block from malloc, or NULL. */
static char *
read_text(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *text;
    size_t got;

    if (stream == NULL) {
        return NULL;
    }
    text = malloc(MAX_MACRO_FILE + 1);
    if (text == NULL) {
        fclose(stream);

        return NULL;
    }
    got = fread(text, 1, MAX_MACRO_FILE, stream);
    fclose(stream);
    *length = got;

    return text;
}


/* The loader of the engine: a name is looked for in each directory. */
static int
load_macro_file(void *context, const char *name, int system, char **text,
                size_t *length)
{
    struct editor *editor = context;
    char path[PATH_MAX * 2];
    size_t i;

    LMSB_UNUSED(system);
    if (name[0] == '/') {
        *text = read_text(name, length);

        return *text == NULL;
    }
    for (i = 0; i < editor->dir_count; i++) {
        snprintf(path, sizeof path, "%s/%s", editor->dirs[i], name);
        *text = read_text(path, length);
        if (*text != NULL) {
            return 0;
        }
    }

    return 1;
}


/* A key of a keystroke macro, given to the editor as if it was pressed.  It
 * failed if it had no command or its command ended with an error. */
static int
deliver_key(void *context, const struct ks_key *key)
{
    struct editor *editor = context;
    int failed = editor_key(editor, key->name, key->text, key->mods);

    return failed != 0 || editor->message_is_error != 0;
}


/* Text which arrived from the network is in the buffer: show it from the
 * start. */
static void
net_loaded(void *context)
{
    struct editor *editor = context;

    view_validate(&editor->view);
    view_goto(&editor->view, 0, 0);
}


/* The monotonic clock in milliseconds, for the look at the files. */
static long long
monotonic_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return conv_ll(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}


void
editor_poll(struct editor *editor)
{
    macro_core_poll(&editor->core);
    build_poll(&editor->build);
    ide_poll(&editor->ide);
    net_poll(&editor->net);
    if (net_take_watch_ready(&editor->net) != 0) {
        filewatch_collect(&editor->watch, editor);
    }
    terms_poll(&editor->terms);
    filewatch_poll(&editor->watch, editor, monotonic_ms());
}


int
editor_wait_ms(const struct editor *editor)
{
    int wait = build_wait_ms(&editor->build);
    int other = ide_wait_ms(&editor->ide);

    if (other >= 0 && (wait < 0 || other < wait)) {
        wait = other;
    }
    other = macro_core_wait_ms(&editor->core);
    if (other >= 0 && (wait < 0 || other < wait)) {
        wait = other;
    }
    other = net_wait_ms(&editor->net);
    if (other >= 0 && (wait < 0 || other < wait)) {
        wait = other;
    }
    other = terms_wait_ms(&editor->terms);
    if (other >= 0 && (wait < 0 || other < wait)) {
        wait = other;
    }
    other = filewatch_wait_ms(&editor->watch, monotonic_ms());
    if (wait < 0 || other < wait) {
        wait = other;
    }
    if (idle_has_work(&editor->idle) != 0 &&
        editor->macros.process_depth == 0) {
        wait = 0;
    }

    return wait;
}


/* The languages for the highlight module. */
static const struct lang_set *
editor_languages(void *context)
{
    struct editor *editor = context;

    return macro_lang_languages(&editor->macros);
}


/* A message of the terminals (termwin.h) is a message of the editor. */
static void
terms_message(void *context, int is_error, const char *text)
{
    editor_message(context, is_error, text);
}


/* A change of any buffer: the other windows, and the macros which listen. */
void
editor_changed(void *context, struct bufent *entry, const struct change *change)
{
    struct editor *editor = context;

    windows_changed(&editor->windows, entry, change);
    if (macro_core_listens(&editor->core, EV_BUFFER_CHANGED) != 0 &&
        change->kind != CHANGE_RESET) {
        macro_core_note_change(&editor->core, entry->id,
                               change->kind == CHANGE_INSERT ? 0 : 1,
                               change->line + 1, change->offset + 1,
                               change->length, change->end_line + 1,
                               change->end_offset + 1);
    }
}


/* A buffer was made or goes away: the events of the macros. */
static void
editor_lifetime(void *context, int id, int created, const char *path)
{
    struct editor *editor = context;

    if (created != 0) {
        macro_core_fire(&editor->core, EV_BUFFER_CREATED, "i", conv_long(id));
    } else {
        macro_core_fire(&editor->core, EV_BUFFER_DELETED, "i", conv_long(id));
        if (path[0] != '\0') {
            macro_core_fire(&editor->core, EV_FILE_CLOSED, "is", conv_long(id),
                            path);
        }
    }
}


int
editor_init(struct editor *editor, size_t width, size_t height)
{
    memset(editor, 0, sizeof *editor);
    mouse_init(&editor->mouse);
    editor->buffer = buffer_new();
    if (editor->buffer == NULL) {
        return 1;
    }
    view_init(&editor->view, editor->buffer, width, height);
    file_init(&editor->file, editor->buffer);
    macro_editor_init(&editor->macros, &editor->view);
    editor->macros.mouse = &editor->mouse;
    idle_init(&editor->idle);
    editor->macros.idle = &editor->idle;
    editor->macros.file = &editor->file;
    build_init(&editor->build, message_sink, editor);
    editor->macros.build = &editor->build;
    ide_init(&editor->ide, editor);
    net_init(&editor->net, editor->buffer, &editor->file, message_sink,
             net_loaded, editor);
    editor->macros.ide = &editor->ide;
    editor->macros.net = &editor->net;
    remdir_set_net(&editor->net);
    complete_set_remote(dircache_complete, NULL);
    dircache_set_want(macro_dir_want, &editor->core);
    netbuf_attach(editor);
    if (macro_marks_init(&editor->marks, editor->buffer, &editor->view) != 0) {
        editor_free(editor);

        return 1;
    }
    editor->macros.marks = &editor->marks;
    editor->macros.buffers = &editor->buffers;
    editor->macros.windows = &editor->windows;
    if (bufferlist_init(&editor->buffers,
                        (struct bufferlist_slot) { &editor->buffer,
                                                   &editor->view,
                                                   &editor->file,
                                                   &editor->marks }) != 0 ||
        windows_init(&editor->windows, &editor->buffers, &editor->view,
                     width, height + 1) != 0) {
        editor_free(editor);

        return 1;
    }
    editor->windows.match = &editor->macros.match;
    filewatch_init(&editor->watch);
    terms_init(&editor->terms, &editor->windows, &editor->buffers,
               &editor->marks.scrap, terms_message, editor);
    editor->macros.terms = &editor->terms;
    editor->windows.draw_term = terms_draw;
    editor->windows.term_context = &editor->terms;
    bufferlist_set_hooks(&editor->buffers, editor_changed, editor);
    bufferlist_set_lifetime(&editor->buffers, editor_lifetime, editor);
    highlight_init(&editor->highlight, &editor->buffers, editor_languages,
                   editor);
    editor->windows.highlight = &editor->highlight;
    editor->macros.highlight = &editor->highlight;
    editor->engine = macro_engine_new();
    if (editor->engine == NULL ||
        macro_lib_register(editor->engine) != 0 ||
        macro_core_init(&editor->core, editor->engine) != 0 ||
        macro_core_register(editor->engine) != 0 ||
        macro_general_register(editor->engine) != 0 ||
        macro_edit_register(editor->engine, &editor->macros) != 0 ||
        macro_config_register(editor->engine) != 0 ||
        macro_colors2_register(editor->engine) != 0 ||
        macro_files_register(editor->engine) != 0 ||
        macro_system_register(editor->engine) != 0 ||
        macro_dir_register(editor->engine) != 0 ||
        macro_path_register(editor->engine) != 0 ||
        macro_build_register(editor->engine) != 0 ||
        macro_ide_register(editor->engine) != 0 ||
        macro_dialog_register(editor->engine) != 0 ||
        macro_marks_register(editor->engine) != 0 ||
        macro_windows_register(editor->engine) != 0 ||
        macro_lang_register(editor->engine) != 0 ||
        macro_highlight_register(editor->engine) != 0 ||
        macro_search_register(editor->engine) != 0 ||
        macro_text_register(editor->engine) != 0 ||
        macro_routines_register(editor->engine) != 0 ||
        idle_register(editor->engine) != 0 ||
        macro_help_register(editor->engine) != 0 ||
        macro_ui_register(editor->engine) != 0 ||
        macro_term_register(editor->engine) != 0 ||
        macro_mouse_register(editor->engine) != 0 ||
        macro_keys_register(editor->engine) != 0 ||
        macro_keys_init(&editor->keys, editor->engine) != 0) {
        editor_free(editor);

        return 1;
    }
    editor->macros.core = &editor->core;
    macro_filehandler_attach(&editor->core, editor->net.buffers);
    editor->macros.keys = &editor->keys;
    macro_keys_set_deliver(&editor->keys, deliver_key, editor);
    macro_set_loader(editor->engine, load_macro_file, editor);
    macro_set_message_sink(editor->engine, message_sink, editor);
    macro_set_refusal(editor->engine, buffer_refusals, "Buffer is read only.");
    macro_lang_attach(&editor->macros, editor->engine);

    return 0;
}


void
editor_free(struct editor *editor)
{
    macro_core_free(&editor->core);
    if (editor->engine != NULL) {
        macro_engine_free(editor->engine);
        editor->engine = NULL;
    }
    macro_keys_free(&editor->keys);
    build_free(&editor->build);
    terms_free(&editor->terms);
    windows_free(&editor->windows);
    ide_stop(&editor->ide);
    bufferlist_free(&editor->buffers);
    net_free(&editor->net);
    remdir_set_net(NULL);
    complete_set_remote(NULL, NULL);
    dircache_set_want(NULL, NULL);
    dircache_forget_all();
    macro_dir_unwant();
    macro_lang_release(&editor->macros);
    session_prims_free(&editor->macros);
    macro_routines_free();
    macro_search_release(&editor->macros);
    macro_system_release(&editor->macros);
    file_release(&editor->file);
    macro_marks_free(&editor->marks);
    mouse_free(&editor->mouse);
    if (editor->buffer != NULL) {
        buffer_free(editor->buffer);
        editor->buffer = NULL;
    }
}


void
editor_set_hooks(struct editor *editor, void *context, macro_edit_ask ask,
                 macro_edit_prompt prompt)
{
    editor->macros.hook_context = context;
    editor->macros.ask = ask;
    editor->macros.prompt = prompt;
}


/* Load the macro file of the user, if there is one; the text of an error is
 * kept for editor_user_startup.  Returns zero on success. */
static int
load_user_macro(struct editor *editor)
{
    struct macro_error error;
    char detail[300];

    editor->user_error[0] = '\0';
    if (editor->user_macro[0] == '\0' ||
        access(editor->user_macro, F_OK) != 0) {
        return 0;
    }
    if (macro_load_file(editor->engine, editor->user_macro, &error) != 0) {
        macro_error_format(&error, detail, sizeof detail);
        snprintf(editor->user_error, sizeof editor->user_error,
                 "The macro file of the user failed: %s", detail);

        return 1;
    }

    return 0;
}


int
editor_startup(struct editor *editor, char *text, size_t size)
{
    struct macro_error error;
    char *found = NULL;
    size_t length = 0;
    size_t i;
    char list[PATH_MAX * 2];

    if (load_macro_file(editor, STARTUP_FILE, 0, &found, &length) != 0) {
        list[0] = '\0';
        for (i = 0; i < editor->dir_count; i++) {
            size_t used = strlen(list);

            snprintf(list + used, sizeof list - used, "%s%s", i > 0 ? ", " : "",
                     editor->dirs[i]);
        }
        snprintf(text, size, "The start-up file %s was not found (looked in "
                 "%s); using the built-in keys.", STARTUP_FILE,
                 list[0] != '\0' ? list : "no directory");
        editor->builtin_keys = 1;
        editor_message(editor, 1, "lmsb.cb was not found; using the built-in "
                       "keys.");

        return 1;
    }
    free(found);
    if (macro_load_file(editor->engine, STARTUP_FILE, &error) != 0) {
        char detail[300];

        macro_error_format(&error, detail, sizeof detail);
        editor->builtin_keys = 1;
        snprintf(text, size, "%s; using the built-in keys.", detail);
        editor_message(editor, 1, text);
        snprintf(text, size, "The start-up file %s failed: %s; using the "
                 "built-in keys.", STARTUP_FILE, detail);

        return 2;
    }
    editor->builtin_keys = 0;
    text[0] = '\0';

    /* The order of the start: lmsb.cb (the keys of default.keys), then the
     * macro file of the user, then the key file of the person, so that a
     * line of keys.txt wins and may name a command of user.cb. */
    load_user_macro(editor);
    if (macro_exists(editor->engine, "lmsb::user_keys") != 0) {
        macro_execute(editor->engine, "lmsb::user_keys", NULL, &error);
    }

    return 0;
}


void
editor_set_user_macro(struct editor *editor, const char *path)
{
    snprintf(editor->user_macro, sizeof editor->user_macro, "%s", path);
}


int
editor_user_startup(struct editor *editor, char *text, size_t size)
{
    snprintf(text, size, "%s", editor->user_error);
    if (editor->user_error[0] != '\0') {
        editor_message(editor, 1, text);

        return 1;
    }

    return 0;
}


enum files_status
editor_open(struct editor *editor, const char *path, char *text, size_t size)
{
    enum files_status status = file_open(&editor->file, path, text, size);

    view_validate(&editor->view);
    view_goto(&editor->view, 0, 0);
    bufferlist_sync_name(&editor->buffers);
    if (status == FILES_OK || status == FILES_NEW) {
        macro_config_file_opened(path, &editor->view);
        macro_core_fire(&editor->core, EV_FILE_OPENED, "is",
                        conv_long(macro_core_buffer_id(&editor->macros)),
                        path);
    }

    /* The language is found from the name of the file, which sets its tab
     * stops from the start (and those of the configuration, if it has any
     * for the extension). */
    if (status == FILES_OK || status == FILES_NEW) {
        macro_ui_file_opened(&editor->macros);
    }

    return status;
}


/* The text which the key puts into the buffer, if it is a typing key. */
static void
set_typed(struct editor *editor, const char *name, const char *text, int mods)
{
    char *typed = editor->macros.typed;
    unsigned int first = text[0] & 0xff;

    typed[0] = '\0';
    if (is(name, "Enter") != 0 || is(name, "Keypad-Enter") != 0) {
        strcpy(typed, "\n");
    } else if (is(name, "Tab") != 0) {
        strcpy(typed, "\t");
    } else if ((mods & (MOD_CTRL | MOD_ALT)) != 0) {
        return;
    } else if (is(name, "space") != 0) {
        strcpy(typed, " ");
    } else if (first > ' ' && first != 0x7f &&
               strlen(text) < MACRO_EDIT_TYPED) {
        strcpy(typed, text);
    }
}


/* The command of a key of the built-in table, or NULL. */
static const char *
builtin_command(const char *name)
{
    static const struct {
        const char *key;
        const char *command;
    } table[] = {
        { "Left", "left" }, { "Keypad-Left", "left" },
        { "Right", "right" }, { "Keypad-Right", "right" },
        { "Up", "up" }, { "Keypad-Up", "up" },
        { "Down", "down" }, { "Keypad-Down", "down" },
        { "Home", "beginning_of_line" },
        { "Keypad-Home", "beginning_of_line" },
        { "End", "end_of_line" }, { "Keypad-End", "end_of_line" },
        { "PgUp", "page_up" }, { "Keypad-PgUp", "page_up" },
        { "PgDn", "page_down" }, { "Keypad-PgDn", "page_down" },
        { "Ctrl-Left", "prev_word" }, { "Ctrl-Keypad-Left", "prev_word" },
        { "Ctrl-Right", "next_word" }, { "Ctrl-Keypad-Right", "next_word" },
        { "Ctrl-Home", "top_of_buffer" },
        { "Ctrl-Keypad-Home", "top_of_buffer" },
        { "Ctrl-End", "end_of_buffer" },
        { "Ctrl-Keypad-End", "end_of_buffer" },
        { "Enter", "self_insert" }, { "Keypad-Enter", "self_insert" },
        { "Backspace", "backspace" }, { "Del", "delete_char 1" },
        { "Keypad-Del", "delete_char 1" }, { "Tab", "self_insert" },
        { "Alt-w", "write_buffer" }, { "Alt-x", "exit" },
        { "Alt-e", "edit_file" }
    };
    size_t i;

    for (i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (is(name, table[i].key) != 0) {
            return table[i].command;
        }
    }

    return NULL;
}


/* Alt-e of the built-in keys: ask for a name, and edit that file.  The
 * primitive edit_file wants the name, so the editor asks for it, as the
 * macro lmsb::edit_key does. */
static void
builtin_edit_file(struct editor *editor)
{
    char name[PATH_MAX];
    char command[PATH_MAX * 2 + 16];
    size_t used;
    size_t i;

    name[0] = '\0';
    if (editor->macros.prompt == NULL ||
        editor->macros.prompt(editor->macros.hook_context, "Edit file: ", "",
                              name, sizeof name) != 0 ||
        name[0] == '\0') {
        editor_message(editor, 1, "Cancelled.");

        return;
    }
    used = conv_size(snprintf(command, sizeof command, "edit_file \""));
    for (i = 0; name[i] != '\0'; i++) {
        if (name[i] == '"' || name[i] == '\\') {
            command[used] = '\\';
            used++;
        }
        command[used] = name[i];
        used++;
    }
    command[used] = '"';
    command[used + 1] = '\0';
    editor_command(editor, command);
}


/* An error of a macro is the message; the editor goes on. */
static int
finish_command(struct editor *editor, int rc, const struct macro_error *error,
               struct macro_value *result)
{
    if (rc != 0) {
        char detail[EDITOR_MESSAGE];

        macro_error_format(error, detail, sizeof detail);
        editor_message(editor, 1, detail);
    }
    macro_value_clear(result);
    bufferlist_sync_name(&editor->buffers);
    session_prims_after_command(&editor->macros);
    if (editor->macros.quit != 0) {
        editor->quit = 1;
    }

    return rc;
}


static int
execute(struct editor *editor, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int rc;

    memset(&result, 0, sizeof result);
    rc = macro_execute(editor->engine, command, &result, &error);

    return finish_command(editor, rc, &error, &result);
}


/* Run the command of a task.  Returns 1 if it returned a number which is not
 * zero (more work), else 0 (done, or failed). */
static int
run_task_command(struct editor *editor, const char *module,
                 const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int more;
    int rc;

    macro_marks_command(&editor->marks);
    memset(&result, 0, sizeof result);
    macro_set_run_budget(editor->engine, IDLE_RUN_BUDGET_MS);
    rc = macro_execute_in(editor->engine, module[0] != '\0' ? module : NULL,
                          command, &result, &error);
    more = rc == 0 && result.type == MACRO_INT && result.i != 0;
    finish_command(editor, rc, &error, &result);

    return more;
}


/* The order of use of the buffers, which a slice of a task must not change
 * even when its macro shows other buffers (a macro cannot read a buffer
 * which is not the current one). */
struct use_order {
    int ids[BUFFERLIST_MAX];
    unsigned long used[BUFFERLIST_MAX];
    size_t count;
};


static void
use_order_save(struct editor *editor, struct use_order *order)
{
    size_t i;

    order->count = bufferlist_count(&editor->buffers);
    if (order->count > BUFFERLIST_MAX) {
        order->count = BUFFERLIST_MAX;
    }
    for (i = 0; i < order->count; i++) {
        const struct bufent *entry = bufferlist_at(&editor->buffers, i);

        order->ids[i] = entry->id;
        order->used[i] = entry->used;
    }
}


static void
use_order_restore(struct editor *editor, const struct use_order *order)
{
    size_t i;

    for (i = 0; i < order->count; i++) {
        struct bufent *entry = bufferlist_find_id(&editor->buffers,
                                                  order->ids[i]);

        if (entry != NULL) {
            entry->used = order->used[i];
        }
    }
}


int
editor_idle_run(struct editor *editor, int budget_ms)
{
    struct idle *idle = &editor->idle;
    struct idle_task *task;
    struct bufent *entry = NULL;
    struct bufent *back;
    struct use_order order;
    char command[IDLE_COMMAND];
    char module[IDLE_MODULE];
    int saved_id;
    int id;
    int more;

    if (idle->current != 0 || editor->macros.process_depth != 0) {
        return 0;
    }
    task = idle_next(idle);
    if (task == NULL) {
        return 0;
    }
    id = task->id;
    if (task->buffer != 0) {
        entry = bufferlist_find_id(&editor->buffers, task->buffer);
        if (entry == NULL) {
            idle_cancel(idle, id);

            return 1;
        }
    }
    snprintf(command, sizeof command, "%s", task->command);
    snprintf(module, sizeof module, "%s", task->module);
    saved_id = editor->buffers.active->id;
    use_order_save(editor, &order);
    if (entry != NULL && entry != editor->buffers.active) {
        windows_attach(&editor->windows, editor->windows.current, entry);
        if (editor->buffers.active != entry) {
            /* The current window cannot show it (it is not a leaf). */
            use_order_restore(editor, &order);
            idle_cancel(idle, id);

            return 1;
        }
    }
    idle->current = id;
    idle->deadline_ms = idle_now_ms() + budget_ms;
    more = run_task_command(editor, module, command);
    idle->current = 0;
    task = idle_find(idle, id);
    if (task != NULL) {
        task->runs++;
        if (more == 0) {
            idle_cancel(idle, id);
        }
    }
    back = bufferlist_find_id(&editor->buffers, saved_id);
    if (back != NULL && editor->buffers.active != back) {
        windows_attach(&editor->windows, editor->windows.current, back);
    }
    use_order_restore(editor, &order);

    return 1;
}


size_t
editor_events_run(struct editor *editor, int budget_ms)
{
    size_t done;

    if (editor->idle.current != 0 || editor->macros.process_depth != 0) {
        return 0;
    }
    macro_marks_command(&editor->marks);
    done = macro_core_deliver(&editor->core, budget_ms);
    if (done > 0) {
        editor_keys_pushed(editor);
        bufferlist_sync_name(&editor->buffers);
        session_prims_after_command(&editor->macros);
        if (editor->macros.quit != 0) {
            editor->quit = 1;
        }
    }

    return done;
}


int
editor_command(struct editor *editor, const char *command)
{
    macro_marks_command(&editor->marks);

    return execute(editor, command);
}


/* Run the command which the key table gave to a key, as the module which
 * gave it ("" for none). */
static int
run_assigned(struct editor *editor, const char *module, const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int rc;

    memset(&result, 0, sizeof result);
    rc = macro_execute_in(editor->engine, module[0] != '\0' ? module : NULL,
                          command, &result, &error);

    return finish_command(editor, rc, &error, &result);
}


/* The map of the type of the current file, named by its extension (".c"),
 * or zero. */
static int
file_type_map(struct editor *editor)
{
    char name[KT_NAME];
    const char *path = editor->file.path;
    const char *slash;
    const char *dot;

    if (path == NULL) {
        return 0;
    }
    slash = strrchr(path, '/');
    dot = strrchr(path, '.');
    if (dot == NULL || (slash != NULL && dot < slash) ||
        strlen(dot) >= sizeof name) {
        return 0;
    }
    snprintf(name, sizeof name, "%s", dot);

    return keytable_find_map(&editor->keys.table, name);
}


static int
handle_key(struct editor *editor, const char *name, const char *text,
           int mods)
{
    char command_text[MK_COMMAND];
    char module_text[MK_MODULE];
    char note[EDITOR_MESSAGE];
    const char *command;
    unsigned long times;
    int assigned = 0;

    editor->message[0] = '\0';
    editor->message_is_error = 0;
    macro_marks_command(&editor->marks);
    set_typed(editor, name, text, mods);
    macro_keys_note(&editor->keys, name, text, mods);
    module_text[0] = '\0';
    if (editor->builtin_keys != 0) {
        command = builtin_command(name);
    } else {
        int saved_local = editor->keys.table.local;
        int buffer_map = macro_dir_buffer_map(&editor->macros);
        enum mk_resolve found;

        /* The key map of the buffer, if it has one, is the local map; else
         * the map of the type of the file, if no macro chose a local map. */
        if (buffer_map == 0 && saved_local == 0) {
            buffer_map = file_type_map(editor);
        }
        if (buffer_map != 0) {
            editor->keys.table.local = buffer_map;
        }
        found = macro_keys_resolve(&editor->keys, name, command_text,
                                   sizeof command_text, module_text,
                                   sizeof module_text);
        editor->keys.table.local = saved_local;
        command = NULL;
        if (found == MK_PENDING) {
            return 0;
        }
        if (found == MK_BAD_SEQUENCE) {
            editor_message(editor, 1, "That key sequence is not assigned.");

            return 1;
        }
        if (found == MK_RUN) {
            command = command_text;
            assigned = 1;
        }
    }
    if (command == NULL && editor->macros.typed[0] != '\0') {
        command = macro_exists(editor->engine, INVALID_KEY_MACRO) != 0 ?
            INVALID_KEY_MACRO : "self_insert";
    }
    macro_keys_set_current(&editor->keys, command != NULL ? command : "");
    matchmark_key(&editor->macros.match, command);
    times = macro_marks_key(&editor->marks, name, text, command, note,
                            sizeof note);
    if (note[0] != '\0') {
        editor_message(editor, 0, note);
    }
    if (times == 0) {
        return 0;
    }
    if (command == NULL) {
        return 1;
    }
    if (strcmp(command, editor->macros.last_command) == 0) {
        editor->macros.repeat++;
    } else {
        macro_help_set_prior(editor->macros.last_command);
        snprintf(editor->macros.last_command,
                 sizeof editor->macros.last_command, "%s", command);
        editor->macros.repeat = 1;
    }
    while (times > 0) {
        int failed = 0;

        if (assigned != 0) {
            failed = run_assigned(editor, module_text, command);
        } else if (editor->builtin_keys != 0 &&
                   is(command, "edit_file") != 0) {
            builtin_edit_file(editor);
        } else {
            failed = execute(editor, command);
        }
        if (failed != 0) {
            break;
        }
        times--;
    }

    return 0;
}


int
editor_status_state(struct editor *editor)
{
    int state = editor->macros.overwrite != 0 ? STATUS_OVERWRITE : 0;

    if (buffer_read_only(editor->buffer) != 0) {
        /* The mark of a read only buffer says all there is to say: a list
         * which a macro made and then protected has changes but no file. */
        state |= STATUS_READ_ONLY;
    } else if (file_is_modified(&editor->file) != 0) {
        state |= STATUS_MODIFIED;
    }

    return state;
}


int
editor_key(struct editor *editor, const char *name, const char *text,
           int mods)
{
    int result;

    if (terms_key(&editor->terms, name, text, mods) != 0) {
        return 0;
    }
    if (macro_core_key_filter(&editor->core, name, text) != 0) {
        result = 0;
    } else {
        result = handle_key(editor, name, text, mods);
    }
    editor_keys_pushed(editor);

    return result;
}


void
editor_keys_pushed(struct editor *editor)
{
    struct ks_key key;

    /* The keys which a macro pushed back are handled next, in order. */
    while (editor->keys.depth < KS_MAX_DEPTH &&
           macro_keys_next_pushed(&editor->keys, &key) != 0) {
        editor->keys.depth++;
        editor_key(editor, key.name, key.text, key.mods);
        editor->keys.depth--;
    }
}
