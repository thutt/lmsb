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

#include "macro_keys.h"

#include "config.h"
#include "keynames.h"
#include "macro_core.h"
#include "macro_edit.h"
#include "macro_parse.h"
#include "macro_vm.h"
#include "conv.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define USER_HEADER "# The key assignments of the user, written by lmsb.\n"
#define IDLE_DEFAULT 2


static long
real_clock(void *context)
{
    LMSB_UNUSED(context);

    return time(NULL);
}


int
macro_keys_init(struct macro_keys *keys, struct macro_engine *engine)
{
    memset(keys, 0, sizeof *keys);
    keys->engine = engine;
    keys->idle_default = IDLE_DEFAULT;
    keys->clock = real_clock;
    keystroke_init(&keys->ks);

    return keytable_init(&keys->table);
}


void
macro_keys_free(struct macro_keys *keys)
{
    keytable_free(&keys->table);
    keystroke_free(&keys->ks);
    free(keys->user_text);
    keys->user_text = NULL;
}


void
macro_keys_set_user_path(struct macro_keys *keys, const char *path)
{
    snprintf(keys->user_path, sizeof keys->user_path, "%s", path);
}


void
macro_keys_set_deliver(struct macro_keys *keys, mk_deliver deliver,
                       void *context)
{
    keys->deliver = deliver;
    keys->deliver_context = context;
}


void
macro_keys_set_reader(struct macro_keys *keys, mk_reader reader,
                      void *context)
{
    keys->reader = reader;
    keys->reader_context = context;
}


void
macro_keys_set_clock(struct macro_keys *keys, mk_clock clock, void *context)
{
    keys->clock = clock;
    keys->clock_context = context;
}


void
macro_keys_note(struct macro_keys *keys, const char *name, const char *text,
                int mods)
{
    struct ks_key key;

    memset(&key, 0, sizeof key);
    snprintf(key.name, sizeof key.name, "%s", name);
    snprintf(key.text, sizeof key.text, "%s", text);
    key.mods = mods;
    if (keys->ks.state == KS_RECORDING) {
        keystroke_record(&keys->ks, &key);
    }
    if (keys->clock != NULL) {
        keys->last_key_time = keys->clock(keys->clock_context);
    }
}


enum mk_resolve
macro_keys_resolve(struct macro_keys *keys, const char *name, char *command,
                   size_t command_size, char *module, size_t module_size)
{
    char canonical[KT_SEQ];
    char bracketed[KT_SEQ + 4];
    const struct kt_binding *binding = NULL;
    int had_pending;
    enum kt_found found;

    if (kt_canonical_name(name, strlen(name), canonical, sizeof canonical,
                          NULL, 0) != 0) {
        had_pending = keys->table.pending[0] != '\0';
        keytable_cancel(&keys->table);

        return had_pending != 0 ? MK_BAD_SEQUENCE : MK_UNASSIGNED;
    }
    snprintf(bracketed, sizeof bracketed, "<%s>", canonical);
    found = keytable_key(&keys->table, bracketed, &binding, &had_pending);
    if (found == KT_EXACT) {
        snprintf(command, command_size, "%s", binding->command);
        snprintf(module, module_size, "%s", binding->module);

        return MK_RUN;
    }
    if (found == KT_PREFIX) {
        return MK_PENDING;
    }

    return had_pending != 0 ? MK_BAD_SEQUENCE : MK_UNASSIGNED;
}


int
macro_keys_next_pushed(struct macro_keys *keys, struct ks_key *key)
{
    return keystroke_pop_back(&keys->ks, key);
}


void
macro_keys_set_current(struct macro_keys *keys, const char *command)
{
    snprintf(keys->current, sizeof keys->current, "%s", command);
}


/* ---- Tables ---- */

/* Whether the character can be part of a name. */
static int
word_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_';
}


/* Whether the text of a module file has the name as a word followed by an
 * opening parenthesis, which is how a macro is declared. */
static int
declares(const char *text, size_t length, const char *name)
{
    size_t size = strlen(name);
    size_t i;

    for (i = 0; i + size <= length; i++) {
        size_t after = i + size;

        if (memcmp(text + i, name, size) != 0 ||
            (i > 0 && word_char(text[i - 1]) != 0)) {
            continue;
        }
        while (after < length &&
               (text[after] == ' ' || text[after] == '\t')) {
            after++;
        }
        if (after < length && text[after] == '(') {
            return 1;
        }
    }

    return 0;
}


/*
 * A command exists if it is a primitive or a loaded macro, or if it names a
 * macro of a module whose file the loader can find (the module is then loaded
 * when the key is first used).
 */
static int
command_exists(void *context, const char *name)
{
    struct macro_keys *keys = context;
    struct macro_engine *engine = keys->engine;
    const char *colons = strstr(name, "::");
    char file[MK_MODULE + 8];
    char *text = NULL;
    size_t length = 0;
    int found;

    if (macro_exists(engine, name) != 0) {
        return 1;
    }
    if (colons == NULL || colons == name ||
        colons - name >= MK_MODULE) {
        return 0;
    }
    memcpy(file, name, conv_size(colons - name));
    strcpy(file + (colons - name), ".cb");
    if (engine->loader == NULL ||
        engine->loader(engine->loader_context, file, 0, &text, &length) != 0) {
        return 0;
    }
    found = declares(text, length, colons + 2);
    free(text);

    return found;
}


/* Make the engine know a key of the global map too, for macro_key_command. */
static void
mirror(struct macro_keys *keys, int map, const char *seq)
{
    const struct kt_binding *binding;
    char text[KT_SEQ];

    if (map != KT_GLOBAL) {
        return;
    }
    binding = keytable_find(&keys->table, map, seq);
    if (binding == NULL) {
        return;
    }
    snprintf(text, sizeof text, "%s", seq);
    macro_key_assign(keys->engine, text, binding->command,
                     binding->module[0] != '\0' ? binding->module : NULL);
}


/* Mirror every assignment of the global map. */
static void
mirror_all(struct macro_keys *keys)
{
    size_t i;
    size_t count = keytable_count(&keys->table, KT_GLOBAL);

    for (i = 0; i < count; i++) {
        mirror(keys, KT_GLOBAL, keytable_at(&keys->table, KT_GLOBAL, i)->seq);
    }
}


int
macro_keys_load_table(struct macro_keys *keys, const char *name,
                      struct kt_report *report)
{
    struct macro_engine *engine = keys->engine;
    char *text = NULL;
    size_t length = 0;
    int problems;

    if (engine->loader == NULL ||
        engine->loader(engine->loader_context, name, 0, &text, &length) !=
        0) {
        memset(report, 0, sizeof *report);
        snprintf(report->first, sizeof report->first,
                 "The key table %s was not found.", name);

        return -1;
    }
    problems = keytable_load(&keys->table, name, text, length, command_exists,
                             keys, report);
    free(text);
    mirror_all(keys);

    return problems;
}


int
macro_keys_load_user(struct macro_keys *keys, struct kt_report *report)
{
    char *text = NULL;
    size_t length = 0;
    int problems;

    memset(report, 0, sizeof *report);
    if (keys->user_path[0] == '\0' ||
        config_read_file(keys->user_path, &text, &length) != 0) {
        return 0;
    }
    free(keys->user_text);
    keys->user_text = text;
    keys->user_length = length;
    problems = keytable_load(&keys->table, keys->user_path, text, length,
                             command_exists, keys, report);
    mirror_all(keys);

    return problems;
}


/* Write the text of the user's key file to its file. */
static int
user_write(struct macro_keys *keys, char *message, size_t size)
{
    if (keys->user_path[0] == '\0') {
        snprintf(message, size, "There is no key file of the user.");

        return 1;
    }

    return config_write_atomic(keys->user_path,
                               keys->user_text != NULL ? keys->user_text : "",
                               keys->user_length, message, size);
}


/*
 * Make the new text of the user's file: every line of the global part which
 * is about the sequence is dropped, and "line" (or nothing) is added at the
 * end of the global part.
 */
static int
user_rewrite(struct macro_keys *keys, const char *seq, const char *line)
{
    const char *old = keys->user_text != NULL ? keys->user_text : "";
    size_t old_length = keys->user_text != NULL ? keys->user_length : 0;
    size_t room = old_length + strlen(line) + strlen(USER_HEADER) + 32;
    char *fresh = malloc(room);
    size_t used = 0;
    size_t at = 0;
    int in_global = 1;
    int saw_map = 0;

    if (fresh == NULL) {
        return 1;
    }
    if (old_length == 0) {
        used = strlen(USER_HEADER);
        memcpy(fresh, USER_HEADER, used + 1);
    }
    while (at < old_length) {
        size_t end = at;
        char text[KT_COMMAND + 8];
        size_t n;
        const char *scan;
        int drop = 0;

        while (end < old_length && old[end] != '\n') {
            end++;
        }
        n = end - at;
        if (n >= sizeof text) {
            n = sizeof text - 1;
        }
        memcpy(text, old + at, n);
        text[n] = '\0';
        scan = text;
        while (*scan == ' ') {
            scan++;
        }
        if (strncmp(scan, "map", 3) == 0 &&
            (scan[3] == ' ' || scan[3] == '\0')) {
            const char *name = scan + 3;

            while (*name == ' ') {
                name++;
            }
            in_global = strcmp(name, "global") == 0;
            saw_map = 1;
        } else if (in_global != 0) {
            char canonical[KT_SEQ];
            size_t taken;

            if (strncmp(scan, "unassign ", 9) == 0) {
                scan += 9;
                while (*scan == ' ') {
                    scan++;
                }
            }
            if (kt_canonical_sequence(scan, canonical, sizeof canonical,
                                      &taken, NULL, 0) == 0 &&
                strcmp(canonical, seq) == 0) {
                drop = 1;
            }
        }
        if (drop == 0) {
            memcpy(fresh + used, old + at, end - at);
            used += end - at;
            fresh[used] = '\n';
            used++;
        }
        at = end + 1;
    }
    if (line[0] != '\0') {
        if (saw_map != 0 && in_global == 0) {
            strcpy(fresh + used, "map global\n");
            used += strlen("map global\n");
        }
        strcpy(fresh + used, line);
        used += strlen(line);
    }
    fresh[used] = '\0';
    free(keys->user_text);
    keys->user_text = fresh;
    keys->user_length = used;

    return 0;
}


int
macro_keys_user_set(struct macro_keys *keys, const char *seq,
                    const char *command, char *message, size_t size)
{
    char canonical[KT_SEQ];
    char line[KT_COMMAND + KT_SEQ + 24];
    size_t used;

    if (kt_canonical_sequence(seq, canonical, sizeof canonical, &used,
                              message, size) != 0) {
        return 1;
    }
    if (seq[used] != '\0') {
        snprintf(message, size, "Only a key is wanted, not '%s'.", seq);

        return 1;
    }
    if (command != NULL &&
        (command[0] == '\0' || strlen(command) >= KT_COMMAND)) {
        snprintf(message, size, "The command is empty or too long.");

        return 1;
    }
    if (command != NULL) {
        keytable_format(line, sizeof line, canonical, command);
        if (keytable_assign(&keys->table, KT_GLOBAL, canonical, command,
                            "") != 0) {
            snprintf(message, size, "Out of memory.");

            return 1;
        }
        mirror(keys, KT_GLOBAL, canonical);
    } else {
        keytable_format(line, sizeof line, canonical, NULL);
        keytable_unassign(&keys->table, KT_GLOBAL, canonical);
    }
    if (user_rewrite(keys, canonical, line) != 0) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }

    return user_write(keys, message, size);
}


int
macro_keys_user_reset(struct macro_keys *keys, const char *seq, char *message,
                      size_t size)
{
    char canonical[KT_SEQ];
    size_t used;

    if (kt_canonical_sequence(seq, canonical, sizeof canonical, &used,
                              message, size) != 0) {
        return 1;
    }
    if (user_rewrite(keys, canonical, "") != 0) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }

    return user_write(keys, message, size);
}


/* ---- Primitives ---- */

static struct macro_keys *
keys_of(const struct macro_call *call)
{
    const struct macro_editor *editor = macro_call_user(call);

    return editor->keys;
}


/* The name of the module which runs the primitive, or "". */
static const char *
module_of(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);

    if (frame == NULL || frame->module == NULL) {
        return "";
    }

    return frame->module->name;
}


/* The key in the first argument, canonical; zero if it is good, else a
 * failure is raised. */
static int
key_arg(struct macro_call *call, size_t n, char *canonical, size_t size)
{
    const char *text = macro_arg_string(call, n);
    char error[KT_ERROR_TEXT];
    size_t used;

    if (kt_canonical_sequence(text, canonical, size, &used, error,
                              sizeof error) != 0) {
        return macro_fail(call, "%s: %s", call->name, error);
    }
    if (text[used] != '\0') {
        return macro_fail(call, "%s: extra text after the key: '%s'",
                          call->name, text + used);
    }

    return 0;
}


/* The id of a map from an argument, or zero if there is no such map. */
static int
map_arg(const struct macro_call *call, size_t n)
{
    return keytable_check_id(&keys_of(call)->table, macro_arg_int(call, n));
}


static int
prim_assign_to_key(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    char seq[KT_SEQ];
    const char *command = macro_arg_string(call, 1);
    int map = keytable_top(&keys->table);

    if (key_arg(call, 0, seq, sizeof seq) != 0) {
        return 1;
    }
    if (command[0] == '\0' || strlen(command) >= KT_COMMAND) {
        return macro_fail(call, "assign_to_key: the command of %s is empty "
                          "or too long", seq);
    }
    if (keytable_assign(&keys->table, map, seq, command,
                        module_of(call)) != 0) {
        return macro_fail(call, "assign_to_key: cannot assign %s", seq);
    }
    mirror(keys, map, seq);

    return 0;
}


/* inq_assignment (key): the command of the key in the maps in use, or an
 * empty string. */
static int
prim_inq_assignment(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    char seq[KT_SEQ];
    const struct kt_binding *binding;

    if (key_arg(call, 0, seq, sizeof seq) != 0) {
        return 1;
    }
    binding = keytable_resolve(&keys->table, seq, NULL);

    return macro_return_string(call, binding != NULL ? binding->command : "");
}


static int
prim_inq_command(struct macro_call *call)
{
    return macro_return_string(call, keys_of(call)->current);
}


static int
prim_inq_keyboard(struct macro_call *call)
{
    return macro_return_int(call, keytable_top(&keys_of(call)->table));
}


static int
prim_inq_local_keyboard(struct macro_call *call)
{
    return macro_return_int(call, keys_of(call)->table.local);
}


static int
prim_new_keyboard(struct macro_call *call)
{
    return macro_return_int(call, keytable_new_map(&keys_of(call)->table,
                                                   ""));
}


static int
prim_copy_keyboard(struct macro_call *call)
{
    return macro_return_int(call, keytable_copy_map(&keys_of(call)->table,
                                                    map_arg(call, 0)));
}


static int
prim_keyboard_push(struct macro_call *call)
{
    return macro_return_int(call, keytable_push(&keys_of(call)->table,
                                                map_arg(call, 0)) == 0);
}


/* keyboard_pop (delete): take the top map off the stack and return its id,
 * or 0 if the stack is empty; with a nonzero argument the map is deleted. */
static int
prim_keyboard_pop(struct macro_call *call)
{
    struct keytable *table = &keys_of(call)->table;
    int map = keytable_pop(table);

    if (map != 0 && macro_arg_int(call, 0) != 0) {
        keytable_delete_map(table, map);
    }

    return macro_return_int(call, map);
}


static int
prim_use_local_keyboard(struct macro_call *call)
{
    struct keytable *table = &keys_of(call)->table;
    int old = table->local;

    if (macro_arg_int(call, 0) != 0 && map_arg(call, 0) == 0) {
        return macro_fail(call, "use_local_keyboard: there is no such "
                          "keyboard");
    }
    keytable_use_local(table, map_arg(call, 0));

    return macro_return_int(call, old);
}


/* use_file_type_keyboard (extension): use the map named ".ext" as the local
 * map, if there is one; returns its id, or 0 (and no local map). */
static int
prim_use_file_type_keyboard(struct macro_call *call)
{
    struct keytable *table = &keys_of(call)->table;
    char name[KT_NAME];
    const char *extension = macro_arg_string(call, 0);
    int map;

    snprintf(name, sizeof name, "%s%s", extension[0] == '.' ? "" : ".",
             extension);
    map = keytable_find_map(table, name);
    keytable_use_local(table, map);

    return macro_return_int(call, map);
}


/* keyboard_typeables (): every key which types a character runs
 * self_insert in the map on top. */
static int
prim_keyboard_typeables(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    int map = keytable_top(&keys->table);
    char seq[8];
    int c;

    for (c = '!'; c < 0x7f; c++) {
        snprintf(seq, sizeof seq, "<%c>", c);
        if (keytable_assign(&keys->table, map, seq, "self_insert", "") != 0) {
            return macro_fail(call, "out of memory");
        }
    }
    if (keytable_assign(&keys->table, map, "<space>", "self_insert", "") !=
        0) {
        return macro_fail(call, "out of memory");
    }

    return 0;
}


static int
prim_keyboard_flush(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);

    keystroke_flush(&keys->ks);
    keytable_cancel(&keys->table);

    return 0;
}


/* key_times (count): the editor runs the command of the key which it is
 * handling count times (as one step of undo) and not once.  It is meant for a
 * command of the event key_filter, which gives 0 to let the key through.  A
 * count of 0 runs nothing.  The count is from 0 to 1000000.  Returns 1, or 0
 * for a count out of range. */
static int
prim_key_times(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    int64_t count = macro_arg_int(call, 0);

    if (count < 0 || count > KEY_TIMES_MAX) {
        return macro_return_int(call, 0);
    }
    keys->times = conv_ulong(count);

    return macro_return_int(call, 1);
}


static int
prim_push_back(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    char text[KT_SEQ];
    struct ks_key key;

    kt_int_to_key(macro_arg_int(call, 0), text, sizeof text);
    if (text[0] == '\0' || keystroke_key_from_name(text, &key) != 0 ||
        keystroke_push_back(&keys->ks, &key) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* The most keys which one call of push_keys takes. */
#define PUSH_KEYS_MAX 256


/* push_keys (keys): put keys into the input of the editor.  The keys are
 * names separated by blanks, each with or without the angle brackets ("a",
 * "<Ctrl-A>", "<Esc>"); they are handled in the order given, as if typed,
 * after the key which is being handled (or, from an event, at once).  Returns
 * the number of keys pushed; when a name is not a key or the queue is full,
 * no key is pushed and the result is 0. */
static int
prim_push_keys(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    const char *text = macro_arg_string(call, 0);
    struct ks_key found[PUSH_KEYS_MAX];
    size_t count = 0;
    size_t i;

    while (text[0] != '\0') {
        char name[KT_SEQ + 4];
        size_t length;
        int width;

        while (text[0] == ' ' || text[0] == '\t') {
            text++;
        }
        if (text[0] == '\0') {
            break;
        }
        length = strcspn(text, " \t");
        if (length >= KT_SEQ || count >= PUSH_KEYS_MAX) {
            return macro_return_int(call, 0);
        }
        width = conv_int(conv_i64(length));
        if (text[0] == '<') {
            snprintf(name, sizeof name, "%.*s", width, text);
        } else {
            snprintf(name, sizeof name, "<%.*s>", width, text);
        }
        if (keystroke_key_from_name(name, &found[count]) != 0) {
            return macro_return_int(call, 0);
        }
        count++;
        text += length;
    }
    for (i = count; i > 0; i--) {
        if (keystroke_push_back(&keys->ks, &found[i - 1]) != 0) {
            return macro_return_int(call, 0);
        }
    }

    return macro_return_int(call, conv_int(conv_i64(count)));
}


/* key_send (name, text): give a key to the editor as if it was pressed, now.
 * The name is the plain name of the key ("a", "Ctrl-s", "F7") and the text
 * is what the key makes; with no text, a key of one character makes that
 * character.  Returns 1 if the key worked, and 0 if it had no command, its
 * command failed, the name is not a key, or there is no editor. */
static int
prim_key_send(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    const char *name = macro_arg_string(call, 0);
    const char *text = macro_arg_string(call, 1);
    char bracketed[KT_SEQ + 2];
    struct ks_key key;
    const char *base;
    int mods;

    if (keys->deliver == NULL || strlen(name) + 3 > sizeof bracketed ||
        strlen(name) >= sizeof key.name || strlen(text) >= sizeof key.text) {
        return macro_return_int(call, 0);
    }
    snprintf(bracketed, sizeof bracketed, "<%s>", name);
    if (keystroke_key_from_name(bracketed, &key) != 0) {
        mods = kt_name_mods(name, &base);
        if (mods < 0) {
            return macro_return_int(call, 0);
        }
        memset(&key, 0, sizeof key);
        snprintf(key.name, sizeof key.name, "%s", name);
        key.mods = mods;
    }
    if (text[0] != '\0') {
        snprintf(key.text, sizeof key.text, "%s", text);
    }

    return macro_return_int(call, keys->deliver(keys->deliver_context,
                                                &key) == 0);
}


static int64_t
key_code(const struct ks_key *key)
{
    char bracketed[KT_SEQ];

    snprintf(bracketed, sizeof bracketed, "<%s>", key->name);

    return kt_key_to_int(bracketed);
}


/* read_char (): the next key as its integer: a pushed back key, else a key
 * read from the person.  0 if there is no way to read one. */
static int
prim_read_char(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    struct ks_key key;

    if (keystroke_pop_back(&keys->ks, &key) == 0 &&
        (keys->reader == NULL ||
         keys->reader(keys->reader_context, &key) == 0)) {
        return macro_return_int(call, 0);
    }
    if (keys->ks.state == KS_RECORDING) {
        keystroke_record(&keys->ks, &key);
    }

    /* The key passes the key filter too, so that a macro which records keys
     * sees the keys which other macros read.  The answer is not used. */
    macro_core_key_filter(macro_core_of(call), key.name, key.text);

    return macro_return_int(call, key_code(&key));
}


static int
prim_inq_kbd_char(struct macro_call *call)
{
    const struct ks_key *key = keystroke_peek_back(&keys_of(call)->ks);

    return macro_return_int(call, key != NULL ? key_code(key) : 0);
}


static int
prim_inq_keystroke_macro(struct macro_call *call)
{
    return macro_return_int(call, keys_of(call)->ks.state);
}


/* remember (): start recording, or stop; returns 1 while recording. */
static int
prim_remember(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    enum ks_state state = keystroke_toggle(&keys->ks);

    if (state == KS_RECORDING) {
        macro_call_message(call, 0, "Remembering keystrokes.");
    } else if (state == KS_IDLE) {
        macro_call_message(call, 0, "Keystrokes remembered.");
    } else {
        macro_call_message(call, 1, "Cannot record while playing back.");
    }

    return macro_return_int(call, state == KS_RECORDING);
}


/* playback (times): play the recording; returns 0 if every key worked,
 * and otherwise 1 (a key failed), 2 (nothing recorded), 3 (recording, or too
 * deep) or 4 (a bad count), with an error message. */
static int
prim_playback(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    int64_t times = macro_arg_int(call, 0);
    int rc;

    if (keys->deliver == NULL) {
        return macro_return_int(call, 3);
    }
    rc = keystroke_play(&keys->ks, times, keys->deliver,
                        keys->deliver_context);
    if (rc == 1) {
        macro_call_message(call, 1, "Playback stopped: a key failed.");
    } else if (rc == 2) {
        macro_call_message(call, 1, "No keystroke macro was recorded.");
    } else if (rc == 3) {
        macro_call_message(call, 1, "Cannot play back now.");
    } else if (rc == 4) {
        macro_call_message(call, 1, "The count of a playback is at least "
                           "one.");
    }

    return macro_return_int(call, rc);
}


static int
prim_save_keystroke_macro(struct macro_call *call)
{
    char message[300];

    if (keystroke_save(&keys_of(call)->ks, macro_arg_string(call, 0), message,
                       sizeof message) != 0) {
        macro_call_message(call, 1, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static int
prim_load_keystroke_macro(struct macro_call *call)
{
    char message[300];

    if (keystroke_load(&keys_of(call)->ks, macro_arg_string(call, 0), message,
                       sizeof message) != 0) {
        macro_call_message(call, 1, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static int
prim_key_to_int(struct macro_call *call)
{
    return macro_return_int(call, kt_key_to_int(macro_arg_string(call, 0)));
}


static int
prim_int_to_key(struct macro_call *call)
{
    char text[KT_SEQ];

    kt_int_to_key(macro_arg_int(call, 0), text, sizeof text);

    return macro_return_string(call, text);
}


static int
prim_inq_idle_time(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    long now;
    long idle;

    if (keys->clock == NULL) {
        return macro_return_int(call, 0);
    }
    now = keys->clock(keys->clock_context);
    idle = now - keys->last_key_time;

    return macro_return_int(call, idle < 0 ? 0 : idle);
}


static int
prim_inq_idle_default(struct macro_call *call)
{
    return macro_return_int(call, keys_of(call)->idle_default);
}


static int
prim_set_ctrl_state(struct macro_call *call)
{
    struct macro_keys *keys = keys_of(call);
    long old = keys->ctrl_state;

    keys->ctrl_state = macro_arg_int(call, 0);

    return macro_return_int(call, old);
}


/* The problems of a load, as the message of the macro. */
static void
say_problems(struct macro_call *call, const struct kt_report *report)
{
    if (report->count > 0) {
        macro_call_message(call, 1, report->first);
    }
}


static int
prim_load_key_table(struct macro_call *call)
{
    struct kt_report report;
    int problems = macro_keys_load_table(keys_of(call),
                                         macro_arg_string(call, 0), &report);

    if (problems < 0) {
        return macro_fail(call, "%s", report.first);
    }
    say_problems(call, &report);

    return macro_return_int(call, problems);
}


static int
prim_load_user_keys(struct macro_call *call)
{
    struct kt_report report;
    int problems = macro_keys_load_user(keys_of(call), &report);

    say_problems(call, &report);

    return macro_return_int(call, problems);
}


/* save_user_key (key, command): assign now, and keep it in the user's key
 * file.  Returns 1 if it was saved; otherwise an error message and 0. */
static int
prim_save_user_key(struct macro_call *call)
{
    char message[300];

    if (macro_keys_user_set(keys_of(call), macro_arg_string(call, 0),
                            macro_arg_string(call, 1), message,
                            sizeof message) != 0) {
        macro_call_message(call, 1, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static int
prim_remove_user_key(struct macro_call *call)
{
    char message[300];

    if (macro_keys_user_set(keys_of(call), macro_arg_string(call, 0), NULL,
                            message, sizeof message) != 0) {
        macro_call_message(call, 1, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static int
prim_reset_user_key(struct macro_call *call)
{
    char message[300];

    if (macro_keys_user_reset(keys_of(call), macro_arg_string(call, 0),
                              message, sizeof message) != 0) {
        macro_call_message(call, 1, message);

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static int
prim_user_keys_file(struct macro_call *call)
{
    return macro_return_string(call, keys_of(call)->user_path);
}


/* keyboard_assignments (map, list): the assignments of a map as the strings
 * "<key> command", in the order of the table; returns how many. */
static int
prim_keyboard_assignments(struct macro_call *call)
{
    struct keytable *table = &keys_of(call)->table;
    int map = map_arg(call, 0);
    size_t count = keytable_count(table, map);
    struct macro_value list;
    size_t i;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < count; i++) {
        const struct kt_binding *binding = keytable_at(table, map, i);
        char text[KT_SEQ + KT_COMMAND + 2];
        struct macro_value piece;

        memset(&piece, 0, sizeof piece);
        snprintf(text, sizeof text, "%s %s", binding->seq, binding->command);
        if (macro_value_set_string(&piece, text) != 0 ||
            macro_list_append(list.list, &piece) != 0) {
            macro_value_clear(&piece);
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
        macro_value_clear(&piece);
    }
    if (macro_out_value(call, 1, &list) != 0) {
        macro_value_clear(&list);

        return 1;
    }
    macro_value_clear(&list);

    return macro_return_int(call, conv_i64(count));
}


/*
 * The common part of read_data_file and read_data_lines: the lines of a data
 * file found in the macro path go into the list argument 1.  With "all" zero
 * the empty lines and the lines which begin with a number sign are left out
 * and a carriage return at the end of a line is taken away; with "all"
 * nonzero every line is given as it is.  Returns the number of lines, -1 if
 * the file is not there, or DATA_LINES_FAILED after a macro error.
 */
#define DATA_LINES_FAILED (-2)

static int64_t
data_lines(struct macro_call *call, int all)
{
    struct macro_engine *engine = call->engine;
    char *text = NULL;
    size_t length = 0;
    size_t at = 0;
    int64_t found = -1;
    struct macro_value list;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        macro_fail(call, "out of memory");

        return DATA_LINES_FAILED;
    }
    if (engine->loader != NULL &&
        engine->loader(engine->loader_context, macro_arg_string(call, 0), 0,
                       &text, &length) == 0) {
        while (at < length) {
            size_t end = at;
            char *line;
            struct macro_value piece;
            int failed = 0;

            while (end < length && text[end] != '\n') {
                end++;
            }
            line = malloc(end - at + 1);
            if (line == NULL) {
                free(text);
                macro_value_clear(&list);
                macro_fail(call, "out of memory");

                return DATA_LINES_FAILED;
            }
            memcpy(line, text + at, end - at);
            line[end - at] = '\0';
            memset(&piece, 0, sizeof piece);
            if (all == 0 && end > at && line[end - at - 1] == '\r') {
                line[end - at - 1] = '\0';
            }
            at = end + 1;
            if (all != 0 || (line[0] != '\0' && line[0] != '#')) {
                failed = macro_value_set_string(&piece, line) != 0 ||
                    macro_list_append(list.list, &piece) != 0;
            }
            macro_value_clear(&piece);
            free(line);
            if (failed != 0) {
                free(text);
                macro_value_clear(&list);
                macro_fail(call, "out of memory");

                return DATA_LINES_FAILED;
            }
        }
        free(text);
        found = conv_i64(list.list->count);
    }
    if (macro_out_value(call, 1, &list) != 0) {
        macro_value_clear(&list);

        return DATA_LINES_FAILED;
    }
    macro_value_clear(&list);

    return found;
}


/*
 * read_data_file (name, list): the lines of a data file found in the macro
 * path, without the empty lines and the lines which begin with a number sign,
 * go into the list (a variable); returns how many, or 0 if the file is not
 * there.
 */
static int
prim_read_data_file(struct macro_call *call)
{
    int64_t count = data_lines(call, 0);

    if (count == DATA_LINES_FAILED) {
        return 1;
    }

    return macro_return_int(call, count < 0 ? 0 : count);
}


/*
 * read_data_lines (name, list): every line of a data file found in the macro
 * path, as it is (empty lines, comments and a carriage return stay), goes
 * into the list (a variable); returns how many, or -1 if the file is not
 * there.  A last line without a line end counts; the end of the last line
 * makes no empty line.
 */
static int
prim_read_data_lines(struct macro_call *call)
{
    int64_t count = data_lines(call, 1);

    if (count == DATA_LINES_FAILED) {
        return 1;
    }

    return macro_return_int(call, count);
}


/*
 * read_data_text (name, text): the whole text of a data file found in the
 * macro path, as it is (with its comments, empty lines and line ends).
 * Returns 1, or 0 if the file is not there or holds a zero byte.
 */
static int
prim_read_data_text(struct macro_call *call)
{
    struct macro_engine *engine = call->engine;
    char *text = NULL;
    char *whole;
    size_t length = 0;
    int rc;

    if (engine->loader == NULL ||
        engine->loader(engine->loader_context, macro_arg_string(call, 0), 0,
                       &text, &length) != 0) {
        macro_out_string(call, 1, "");

        return macro_return_int(call, 0);
    }
    if (memchr(text, '\0', length) != NULL) {
        free(text);
        macro_out_string(call, 1, "");

        return macro_return_int(call, 0);
    }
    whole = malloc(length + 1);
    if (whole == NULL) {
        free(text);

        return macro_fail(call, "out of memory");
    }
    memcpy(whole, text, length);
    whole[length] = '\0';
    free(text);
    rc = macro_out_string(call, 1, whole);
    free(whole);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "inq_assignment", "s", prim_inq_assignment },
    { "inq_command", "", prim_inq_command },
    { "inq_keyboard", "", prim_inq_keyboard },
    { "inq_local_keyboard", "", prim_inq_local_keyboard },
    { "new_keyboard", "", prim_new_keyboard },
    { "copy_keyboard", "i", prim_copy_keyboard },
    { "keyboard_push", "i", prim_keyboard_push },
    { "keyboard_pop", "i", prim_keyboard_pop },
    { "use_local_keyboard", "i", prim_use_local_keyboard },
    { "use_file_type_keyboard", "s", prim_use_file_type_keyboard },
    { "keyboard_typeables", "", prim_keyboard_typeables },
    { "keyboard_flush", "", prim_keyboard_flush },
    { "key_times", "i", prim_key_times },
    { "key_send", "ss", prim_key_send },
    { "push_back", "i", prim_push_back },
    { "push_keys", "s", prim_push_keys },
    { "read_char", "", prim_read_char },
    { "inq_kbd_char", "", prim_inq_kbd_char },
    { "inq_keystroke_macro", "", prim_inq_keystroke_macro },
    { "remember", "", prim_remember },
    { "playback", "i", prim_playback },
    { "save_keystroke_macro", "s", prim_save_keystroke_macro },
    { "load_keystroke_macro", "s", prim_load_keystroke_macro },
    { "key_to_int", "s", prim_key_to_int },
    { "int_to_key", "i", prim_int_to_key },
    { "inq_idle_time", "", prim_inq_idle_time },
    { "inq_idle_default", "", prim_inq_idle_default },
    { "set_ctrl_state", "i", prim_set_ctrl_state },
    { "load_key_table", "s", prim_load_key_table },
    { "load_user_keys", "", prim_load_user_keys },
    { "save_user_key", "ss", prim_save_user_key },
    { "remove_user_key", "s", prim_remove_user_key },
    { "reset_user_key", "s", prim_reset_user_key },
    { "user_keys_file", "", prim_user_keys_file },
    { "keyboard_assignments", "iL", prim_keyboard_assignments },
    { "read_data_file", "sL", prim_read_data_file },
    { "read_data_lines", "sL", prim_read_data_lines },
    { "read_data_text", "sS", prim_read_data_text }
};


int
macro_keys_register(struct macro_engine *engine)
{
    struct macro_name *entry = macro_find_name(engine, "assign_to_key");

    /* The engine's own assign_to_key stores into its flat table of keys; the
     * one here stores into the maps, and into that table as well. */
    if (entry == NULL || entry->func == NULL) {
        return 1;
    }
    entry->func->primitive.function = prim_assign_to_key;

    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
