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

#include "keytable.h"

#include "keynames.h"
#include "conv.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAMED_BASE 0x200000
#define SHIFT_BIT 0x1000000
#define CTRL_BIT 0x2000000
#define ALT_BIT 0x4000000
#define LINE_MAX_TEXT 400

/* The names of the keys which are not a single character. */
static const char *const named_keys[] = {
    "Left", "Right", "Up", "Down", "Home", "End", "PgUp", "PgDn", "Ins",
    "Del", "Backspace", "Tab", "Enter", "Esc", "space", "Pause", "PrtSc",
    "Menu", "ScrollLock", "minus", "equal", "comma", "period", "slash",
    "backslash", "semicolon", "apostrophe", "grave", "bracketleft",
    "bracketright",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11",
    "F12",
    "Keypad-Left", "Keypad-Right", "Keypad-Up", "Keypad-Down", "Keypad-Home",
    "Keypad-End", "Keypad-PgUp", "Keypad-PgDn", "Keypad-Ins", "Keypad-Del",
    "Keypad-Center", "Keypad-Enter", "Keypad-plus", "Keypad-minus",
    "Keypad-star", "Keypad-slash", "Keypad-equal", "Keypad-0", "Keypad-1",
    "Keypad-2", "Keypad-3", "Keypad-4", "Keypad-5", "Keypad-6", "Keypad-7",
    "Keypad-8", "Keypad-9", "Keypad-period",
    "Mouse-1", "Mouse-2", "Mouse-3", "Double-1", "Double-2", "Double-3",
    "Triple-1", "Triple-2", "Triple-3", "Drag-1", "Drag-2", "Drag-3",
    "Wheel-up", "Wheel-down", "Wheel-left", "Wheel-right"
};

#define NAMED_COUNT (sizeof named_keys / sizeof named_keys[0])


/* The size of what snprintf wrote, or the size given if it did not fit or
 * failed: a result which is at least "size" says that the text was cut. */
static size_t
printed(int n, size_t size)
{
    if (n < 0) {
        return size;
    }

    return conv_size(n);
}


/* Copy at most "size - 1" bytes of the "length" bytes at "from" and end the
 * copy with a NUL. */
static void
copy_part(char *to, size_t size, const char *from, size_t length)
{
    if (length >= size) {
        length = size - 1;
    }
    memcpy(to, from, length);
    to[length] = '\0';
}


static int
set_error(char *error, size_t size, const char *format, ...)
    __attribute__((format(printf, 3, 4)));


static int
set_error(char *error, size_t size, const char *format, ...)
{
    va_list args;

    if (error != NULL && size > 0) {
        va_start(args, format);
        vsnprintf(error, size, format, args);
        va_end(args);
    }

    return 1;
}


/* The length of the UTF-8 character at the start of the text, or zero if it
 * is not one valid character.  The code point is stored in "code". */
static size_t
utf8_char(const char *text, size_t length, unsigned long *code)
{
    size_t need;
    unsigned long value;
    unsigned long first;
    size_t i;

    if (length == 0) {
        return 0;
    }
    first = conv_byte(text[0]);
    if (first < 0x80) {
        *code = first;

        return 1;
    }
    if (first >= 0xc2 && first <= 0xdf) {
        need = 2;
        value = first & 0x1fu;
    } else if (first >= 0xe0 && first <= 0xef) {
        need = 3;
        value = first & 0x0fu;
    } else if (first >= 0xf0 && first <= 0xf4) {
        need = 4;
        value = first & 0x07u;
    } else {
        return 0;
    }
    if (length < need) {
        return 0;
    }
    for (i = 1; i < need; i++) {
        unsigned long next = conv_byte(text[i]);

        if ((next & 0xc0) != 0x80) {
            return 0;
        }
        value = (value << 6) | (next & 0x3fu);
    }
    if ((need == 3 && value < 0x800) || (need == 4 && value < 0x10000) ||
        value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
        return 0;
    }
    *code = value;

    return need;
}


static size_t
named_index(const char *base, size_t length)
{
    size_t i;

    for (i = 0; i < NAMED_COUNT; i++) {
        if (strlen(named_keys[i]) == length &&
            strncmp(named_keys[i], base, length) == 0) {
            return i;
        }
    }

    return NAMED_COUNT;
}


/*
 * Split a name into modifiers and base.  Returns zero, or nonzero with a
 * sentence.  "base" and "base_length" tell where the base is in the name.
 */
static int
split_name(const char *name, size_t length, int *mods, const char **base,
           size_t *base_length, char *error, size_t error_size)
{
    static const struct {
        const char *text;
        int mod;
    } table[] = { { "Shift-", MOD_SHIFT }, { "Ctrl-", MOD_CTRL },
                  { "Alt-", MOD_ALT } };
    size_t i;
    int found = 1;
    unsigned long code;
    size_t chars;

    *mods = 0;
    while (found != 0) {
        found = 0;
        for (i = 0; i < 3; i++) {
            size_t n = strlen(table[i].text);

            if (length > n && strncmp(name, table[i].text, n) == 0) {
                if ((*mods & table[i].mod) != 0) {
                    return set_error(error, error_size,
                                     "the modifier %s is given twice",
                                     table[i].text);
                }
                *mods |= table[i].mod;
                name += n;
                length -= n;
                found = 1;
                break;
            }
        }
    }
    if (length == 0) {
        return set_error(error, error_size, "the key name is empty");
    }
    *base = name;
    *base_length = length;
    if (named_index(name, length) < NAMED_COUNT) {
        return 0;
    }
    chars = utf8_char(name, length, &code);
    if (chars == length && ((code > ' ' && code < 0x7f) || code >= 0xa0)) {
        return 0;
    }

    {
        char shown[KT_SEQ];

        copy_part(shown, sizeof shown, name, length);

        return set_error(error, error_size, "unknown key name '%s'", shown);
    }
}


int
kt_canonical_name(const char *name, size_t length, char *out, size_t size,
                  char *error, size_t error_size)
{
    int mods;
    const char *base;
    size_t base_length;
    char base_text[KT_SEQ];
    int written;

    if (split_name(name, length, &mods, &base, &base_length, error,
                   error_size) != 0) {
        return 1;
    }
    copy_part(base_text, sizeof base_text, base, base_length);
    written = snprintf(out, size, "%s%s%s%s",
                       (mods & MOD_SHIFT) != 0 ? "Shift-" : "",
                       (mods & MOD_CTRL) != 0 ? "Ctrl-" : "",
                       (mods & MOD_ALT) != 0 ? "Alt-" : "", base_text);
    if (printed(written, size) >= size) {
        return set_error(error, error_size, "the key name is too long");
    }

    return 0;
}


int
kt_name_mods(const char *name, const char **base)
{
    int mods;
    size_t base_length;
    const char *found;

    if (split_name(name, strlen(name), &mods, &found, &base_length, NULL,
                   0) != 0) {
        return -1;
    }
    if (base != NULL) {
        *base = found;
    }

    return mods;
}


/* The end of the name which starts after the "<" at "start": the place of
 * its ">", or NULL.  The first character of the name may be ">". */
static const char *
name_end(const char *start)
{
    size_t length = strlen(start);

    if (length < 2) {
        return NULL;
    }

    return strchr(start + 1, '>');
}


int
kt_canonical_sequence(const char *text, char *out, size_t size, size_t *used,
                      char *error, size_t error_size)
{
    size_t keys = 0;
    size_t at = 0;
    size_t have = 0;

    if (size > 0) {
        out[0] = '\0';
    }
    while (text[at] == '<') {
        const char *end = name_end(text + at + 1);
        char one[KT_SEQ];
        int n;

        if (end == NULL) {
            return set_error(error, error_size,
                             "a key name has no closing '>'");
        }
        if (keys == KT_MAX_KEYS) {
            return set_error(error, error_size,
                             "a sequence has too many keys");
        }
        if (kt_canonical_name(text + at + 1,
                              conv_size(end - (text + at + 1)), one,
                              sizeof one, error, error_size) != 0) {
            return 1;
        }
        n = snprintf(out + have, size - have, "<%s>", one);
        if (printed(n, size - have) >= size - have) {
            return set_error(error, error_size,
                             "the key sequence is too long");
        }
        have += printed(n, size - have);
        at = conv_size(end - text) + 1;
        keys++;
    }
    if (keys == 0) {
        return set_error(error, error_size,
                         "a key must be written in angle brackets, "
                         "like <Alt-x>");
    }
    *used = at;

    return 0;
}


size_t
kt_sequence_length(const char *seq)
{
    size_t keys = 0;
    size_t at = 0;

    while (seq[at] == '<') {
        const char *end = name_end(seq + at + 1);

        if (end == NULL) {
            break;
        }
        at = conv_size(end - seq) + 1;
        keys++;
    }

    return keys;
}


int64_t
kt_key_to_int(const char *text)
{
    char canonical[KT_SEQ];
    size_t used;
    const char *base;
    int mods;
    size_t base_length;
    size_t index;
    unsigned long code = 0;
    int64_t result;
    char name[KT_SEQ];

    if (kt_canonical_sequence(text, canonical, sizeof canonical, &used, NULL,
                              0) != 0 || kt_sequence_length(canonical) != 1 ||
        text[used] != '\0') {
        return 0;
    }
    copy_part(name, sizeof name, canonical + 1, strlen(canonical) - 2);
    if (split_name(name, strlen(name), &mods, &base, &base_length, NULL,
                   0) != 0) {
        return 0;
    }
    index = named_index(base, base_length);
    if (index < NAMED_COUNT) {
        result = NAMED_BASE + conv_i64(index);
    } else {
        utf8_char(base, base_length, &code);
        result = conv_i64(code);
    }
    if ((mods & MOD_SHIFT) != 0) {
        result += SHIFT_BIT;
    }
    if ((mods & MOD_CTRL) != 0) {
        result += CTRL_BIT;
    }
    if ((mods & MOD_ALT) != 0) {
        result += ALT_BIT;
    }

    return result;
}


void
kt_int_to_key(int64_t code, char *out, size_t size)
{
    unsigned long base;
    unsigned char bytes[8];
    char text[8];
    const char *name = text;

    if (size == 0) {
        return;
    }
    out[0] = '\0';
    if (code <= 0 || code >= ALT_BIT * 2) {
        return;
    }
    base = code & (SHIFT_BIT - 1);
    memset(bytes, 0, sizeof bytes);
    if (base >= NAMED_BASE) {
        if (base - NAMED_BASE >= NAMED_COUNT) {
            return;
        }
        name = named_keys[base - NAMED_BASE];
    } else if (base > ' ' && base < 0x7f) {
        bytes[0] = base & 0x7f;
    } else if (base >= 0xa0 && base <= 0x10ffff &&
               (base < 0xd800 || base > 0xdfff)) {
        if (base < 0x800) {
            bytes[0] = 0xc0 | ((base >> 6) & 0x1f);
            bytes[1] = 0x80 | (base & 0x3f);
        } else if (base < 0x10000) {
            bytes[0] = 0xe0 | ((base >> 12) & 0x0f);
            bytes[1] = 0x80 | ((base >> 6) & 0x3f);
            bytes[2] = 0x80 | (base & 0x3f);
        } else {
            bytes[0] = 0xf0 | ((base >> 18) & 0x07);
            bytes[1] = 0x80 | ((base >> 12) & 0x3f);
            bytes[2] = 0x80 | ((base >> 6) & 0x3f);
            bytes[3] = 0x80 | (base & 0x3f);
        }
    } else {
        return;
    }
    if (name == text) {
        memcpy(text, bytes, sizeof text);
        text[sizeof text - 1] = '\0';
    }
    snprintf(out, size, "<%s%s%s%s>",
             (code & SHIFT_BIT) != 0 ? "Shift-" : "",
             (code & CTRL_BIT) != 0 ? "Ctrl-" : "",
             (code & ALT_BIT) != 0 ? "Alt-" : "", name);
}


int
keytable_init(struct keytable *table)
{
    memset(table, 0, sizeof *table);
    table->maps = calloc(4, sizeof table->maps[0]);
    if (table->maps == NULL) {
        return 1;
    }
    table->map_capacity = 4;
    table->map_count = 1;
    table->maps[0].id = KT_GLOBAL;
    snprintf(table->maps[0].name, sizeof table->maps[0].name, "global");
    table->next_id = KT_GLOBAL + 1;

    return 0;
}


static void
map_clear(struct kt_map *map)
{
    size_t i;

    for (i = 0; i < map->count; i++) {
        free(map->items[i].command);
        free(map->items[i].module);
    }
    free(map->items);
    map->items = NULL;
    map->count = 0;
    map->capacity = 0;
}


void
keytable_free(struct keytable *table)
{
    size_t i;

    for (i = 0; i < table->map_count; i++) {
        map_clear(&table->maps[i]);
    }
    free(table->maps);
    memset(table, 0, sizeof *table);
}


static struct kt_map *
map_of(const struct keytable *table, int id)
{
    size_t i;

    for (i = 0; i < table->map_count; i++) {
        if (table->maps[i].id == id) {
            return &table->maps[i];
        }
    }

    return NULL;
}


int
keytable_map_exists(const struct keytable *table, int map)
{
    return map_of(table, map) != NULL;
}


int
keytable_check_id(const struct keytable *table, int64_t id)
{
    size_t i;

    for (i = 0; i < table->map_count; i++) {
        if (table->maps[i].id == id) {
            return table->maps[i].id;
        }
    }

    return 0;
}


int
keytable_new_map(struct keytable *table, const char *name)
{
    struct kt_map *made;

    if (table->map_count == table->map_capacity) {
        struct kt_map *bigger = realloc(table->maps, table->map_capacity * 2 *
                                        sizeof table->maps[0]);

        if (bigger == NULL) {
            return 0;
        }
        table->maps = bigger;
        table->map_capacity *= 2;
    }
    made = &table->maps[table->map_count];
    memset(made, 0, sizeof *made);
    made->id = table->next_id;
    snprintf(made->name, sizeof made->name, "%s", name);
    table->next_id++;
    table->map_count++;

    return made->id;
}


int
keytable_find_map(const struct keytable *table, const char *name)
{
    size_t i;

    for (i = 0; i < table->map_count; i++) {
        if (strcmp(table->maps[i].name, name) == 0) {
            return table->maps[i].id;
        }
    }

    return 0;
}


/* Put a copy of text, or NULL if memory is short. */
static char *
copy_text(const char *text)
{
    size_t length = strlen(text) + 1;
    char *copy = malloc(length);

    if (copy != NULL) {
        memcpy(copy, text, length);
    }

    return copy;
}


/* Make room for one more item in a map. */
static int
map_room(struct kt_map *map)
{
    if (map->count == map->capacity) {
        size_t capacity = map->capacity == 0 ? 8 : map->capacity * 2;
        struct kt_binding *bigger = realloc(map->items, capacity *
                                            sizeof map->items[0]);

        if (bigger == NULL) {
            return 1;
        }
        map->items = bigger;
        map->capacity = capacity;
    }

    return 0;
}


int
keytable_copy_map(struct keytable *table, int map)
{
    const struct kt_map *from = map_of(table, map);
    size_t count;
    int id;
    size_t i;

    if (from == NULL) {
        return 0;
    }
    count = from->count;
    id = keytable_new_map(table, "");
    if (id == 0) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        /* The table may have moved: find the source again. */
        const struct kt_map *source = map_of(table, map);
        const struct kt_binding *item;

        if (source == NULL) {
            return 0;
        }
        item = &source->items[i];

        if (keytable_assign(table, id, item->seq, item->command,
                            item->module) != 0) {
            keytable_delete_map(table, id);

            return 0;
        }
    }

    return id;
}


int
keytable_delete_map(struct keytable *table, int map)
{
    size_t i;
    size_t at = table->map_count;

    if (map == KT_GLOBAL || map == table->local) {
        return 1;
    }
    for (i = 0; i < table->depth; i++) {
        if (table->stack[i] == map) {
            return 1;
        }
    }
    for (i = 0; i < table->map_count; i++) {
        if (table->maps[i].id == map) {
            at = i;
        }
    }
    if (at == table->map_count) {
        return 1;
    }
    map_clear(&table->maps[at]);
    for (i = at; i + 1 < table->map_count; i++) {
        table->maps[i] = table->maps[i + 1];
    }
    table->map_count--;

    return 0;
}


int
keytable_push(struct keytable *table, int map)
{
    if (map_of(table, map) == NULL || table->depth == KT_STACK) {
        return 1;
    }
    table->stack[table->depth] = map;
    table->depth++;

    return 0;
}


int
keytable_pop(struct keytable *table)
{
    if (table->depth == 0) {
        return 0;
    }
    table->depth--;

    return table->stack[table->depth];
}


int
keytable_top(const struct keytable *table)
{
    return table->depth == 0 ? KT_GLOBAL : table->stack[table->depth - 1];
}


int
keytable_use_local(struct keytable *table, int map)
{
    if (map != 0 && map_of(table, map) == NULL) {
        return 1;
    }
    table->local = map;

    return 0;
}


const struct kt_binding *
keytable_find(const struct keytable *table, int map, const char *seq)
{
    const struct kt_map *found = map_of(table, map);
    size_t i;

    if (found == NULL) {
        return NULL;
    }
    for (i = 0; i < found->count; i++) {
        if (strcmp(found->items[i].seq, seq) == 0) {
            return &found->items[i];
        }
    }

    return NULL;
}


/* Whether "longer" is "shorter" followed by more keys. */
static int
extends(const char *longer, const char *shorter)
{
    size_t n = strlen(shorter);

    return strlen(longer) > n && strncmp(longer, shorter, n) == 0 &&
        longer[n] == '<';
}


static void
map_remove_at(struct kt_map *map, size_t index)
{
    free(map->items[index].command);
    free(map->items[index].module);
    memmove(&map->items[index], &map->items[index + 1],
            (map->count - index - 1) * sizeof map->items[0]);
    map->count--;
}


int
keytable_assign(struct keytable *table, int map, const char *seq,
                const char *command, const char *module)
{
    struct kt_map *target = map_of(table, map);
    char *new_command;
    char *new_module;
    size_t i;

    if (target == NULL || strlen(seq) >= KT_SEQ ||
        strlen(command) >= KT_COMMAND) {
        return 1;
    }
    new_command = copy_text(command);
    new_module = copy_text(module);
    if (new_command == NULL || new_module == NULL) {
        free(new_command);
        free(new_module);

        return 1;
    }

    /* A sequence which would be unreachable, or would hide this one, goes. */
    i = 0;
    while (i < target->count) {
        if (extends(target->items[i].seq, seq) != 0 ||
            extends(seq, target->items[i].seq) != 0) {
            map_remove_at(target, i);
        } else {
            i++;
        }
    }
    for (i = 0; i < target->count; i++) {
        if (strcmp(target->items[i].seq, seq) == 0) {
            free(target->items[i].command);
            free(target->items[i].module);
            target->items[i].command = new_command;
            target->items[i].module = new_module;
            target->items[i].load = table->load;

            return 0;
        }
    }
    if (map_room(target) != 0) {
        free(new_command);
        free(new_module);

        return 1;
    }
    memset(&target->items[target->count], 0, sizeof target->items[0]);
    snprintf(target->items[target->count].seq, KT_SEQ, "%s", seq);
    target->items[target->count].command = new_command;
    target->items[target->count].module = new_module;
    target->items[target->count].load = table->load;
    target->count++;

    return 0;
}


int
keytable_unassign(struct keytable *table, int map, const char *seq)
{
    struct kt_map *target = map_of(table, map);
    size_t i;

    if (target == NULL) {
        return 1;
    }
    for (i = 0; i < target->count; i++) {
        if (strcmp(target->items[i].seq, seq) == 0) {
            map_remove_at(target, i);

            return 0;
        }
    }

    return 1;
}


size_t
keytable_count(const struct keytable *table, int map)
{
    const struct kt_map *found = map_of(table, map);

    return found == NULL ? 0 : found->count;
}


const struct kt_binding *
keytable_at(const struct keytable *table, int map, size_t index)
{
    const struct kt_map *found = map_of(table, map);

    if (found == NULL || index >= found->count) {
        return NULL;
    }

    return &found->items[index];
}


/* The maps to look in, in order: the stack from the top, local, global. */
static size_t
chain(const struct keytable *table, int *ids)
{
    size_t count = 0;
    size_t i;

    for (i = table->depth; i > 0; i--) {
        ids[count] = table->stack[i - 1];
        count++;
    }
    if (table->local != 0) {
        ids[count] = table->local;
        count++;
    }
    ids[count] = KT_GLOBAL;
    count++;

    return count;
}


/* Look a sequence up through the chain.  The first map which has the
 * sequence, or which has longer ones, decides. */
static enum kt_found
lookup(const struct keytable *table, const char *seq,
       const struct kt_binding **binding, int *map)
{
    int ids[KT_STACK + 2];
    size_t count = chain(table, ids);
    size_t i;
    size_t k;

    for (i = 0; i < count; i++) {
        const struct kt_map *found = map_of(table, ids[i]);
        const struct kt_binding *exact = keytable_find(table, ids[i], seq);

        if (exact != NULL) {
            if (binding != NULL) {
                *binding = exact;
            }
            if (map != NULL) {
                *map = ids[i];
            }

            return KT_EXACT;
        }
        for (k = 0; found != NULL && k < found->count; k++) {
            if (extends(found->items[k].seq, seq) != 0) {
                return KT_PREFIX;
            }
        }
    }

    return KT_NONE;
}


const struct kt_binding *
keytable_resolve(const struct keytable *table, const char *seq, int *map)
{
    const struct kt_binding *binding = NULL;
    int found_map = 0;

    if (lookup(table, seq, &binding, &found_map) != KT_EXACT) {
        return NULL;
    }
    if (map != NULL) {
        *map = found_map;
    }

    return binding;
}


void
keytable_cancel(struct keytable *table)
{
    table->pending[0] = '\0';
}


enum kt_found
keytable_key(struct keytable *table, const char *key,
             const struct kt_binding **binding, int *had_pending)
{
    char seq[KT_SEQ];
    enum kt_found found;
    int n;

    *had_pending = table->pending[0] != '\0';
    n = snprintf(seq, sizeof seq, "%s%s", table->pending, key);
    if (printed(n, sizeof seq) >= sizeof seq) {
        table->pending[0] = '\0';

        return KT_NONE;
    }
    found = lookup(table, seq, binding, NULL);
    if (found == KT_PREFIX) {
        snprintf(table->pending, sizeof table->pending, "%s", seq);
    } else {
        table->pending[0] = '\0';
    }

    return found;
}


size_t
keytable_format(char *out, size_t size, const char *seq, const char *command)
{
    int n;

    if (command == NULL) {
        n = snprintf(out, size, "unassign %s\n", seq);
    } else {
        n = snprintf(out, size, "%-16s %s\n", seq, command);
    }

    return printed(n, size);
}


static void
report_add(struct kt_report *report, const char *source, int line,
           const char *message)
{
    char text[KT_ERROR_TEXT * 2];
    size_t used = strlen(report->all);

    snprintf(text, sizeof text, "%s:%d: %s", source, line, message);
    if (report->count == 0) {
        snprintf(report->first, sizeof report->first, "%s", text);
    }
    report->count++;
    if (used + strlen(text) + 2 < sizeof report->all) {
        snprintf(report->all + used, sizeof report->all - used, "%s\n", text);
    }
}


/* The first word of a command. */
static void
first_word(const char *command, char *word, size_t size)
{
    size_t n = 0;

    while (command[n] != '\0' && command[n] != ' ' && command[n] != '\t') {
        n++;
    }
    if (n >= size) {
        n = size - 1;
    }
    memcpy(word, command, n);
    word[n] = '\0';
}


/* Whether the sequence conflicts with an assignment made in this load. */
static int
conflicts(const struct keytable *table, int map, const char *seq)
{
    const struct kt_map *found = map_of(table, map);
    size_t i;

    for (i = 0; found != NULL && i < found->count; i++) {
        if (found->items[i].load == table->load &&
            (extends(found->items[i].seq, seq) != 0 ||
             extends(seq, found->items[i].seq) != 0)) {
            return 1;
        }
    }

    return 0;
}


/* One line of a table file, without its newline. */
static void
load_line(struct keytable *table, const char *source, int number,
          const char *line, int *map, kt_exists exists, void *context,
          struct kt_report *report, int *bad)
{
    char error[KT_ERROR_TEXT];
    char message[KT_ERROR_TEXT * 2 - 40];
    char seq[KT_SEQ];
    char word[128];
    size_t used = 0;
    const char *rest;
    int unassign = 0;

    while (*line == ' ' || *line == '\t') {
        line++;
    }
    if (*line == '\0' || *line == '#') {
        return;
    }
    if (strncmp(line, "map ", 4) == 0 || strcmp(line, "map") == 0) {
        const char *name = line + 3;
        int id;

        while (*name == ' ' || *name == '\t') {
            name++;
        }
        if (*name == '\0' || strlen(name) >= KT_NAME) {
            snprintf(message, sizeof message, "%s",
                     "a map line needs a name of fewer than 32 characters");
            report_add(report, source, number, message);
            *bad = 1;

            return;
        }
        id = keytable_find_map(table, name);
        if (id == 0) {
            id = keytable_new_map(table, name);
        }
        if (id == 0) {
            report_add(report, source, number, "out of memory");
            *bad = 1;

            return;
        }
        *map = id;
        *bad = 0;

        return;
    }
    if (strncmp(line, "unassign ", 9) == 0) {
        unassign = 1;
        line += 9;
        while (*line == ' ' || *line == '\t') {
            line++;
        }
    }
    if (*bad != 0) {
        /* The map of the lines which follow a bad map line is unknown. */
        report_add(report, source, number,
                   "skipped, the map line above it was bad");

        return;
    }
    if (kt_canonical_sequence(line, seq, sizeof seq, &used, error,
                              sizeof error) != 0) {
        report_add(report, source, number, error);

        return;
    }
    rest = line + used;
    while (*rest == ' ' || *rest == '\t') {
        rest++;
    }
    if (unassign != 0) {
        if (*rest != '\0') {
            report_add(report, source, number,
                       "unassign takes a key and nothing else");
        } else if (keytable_unassign(table, *map, seq) != 0) {
            snprintf(message, sizeof message, "%s is not assigned", seq);
            report_add(report, source, number, message);
        }

        return;
    }
    if (*rest == '\0') {
        report_add(report, source, number,
                   "the key has no command after it");

        return;
    }
    first_word(rest, word, sizeof word);
    if (exists != NULL && exists(context, word) == 0) {
        snprintf(message, sizeof message, "unknown command '%s'", word);
        report_add(report, source, number, message);

        return;
    }
    {
        const struct kt_binding *old = keytable_find(table, *map, seq);

        if (old != NULL && old->load == table->load) {
            snprintf(message, sizeof message,
                     "duplicate key %s (the first assignment stays)", seq);
            report_add(report, source, number, message);

            return;
        }
    }
    if (conflicts(table, *map, seq) != 0) {
        snprintf(message, sizeof message,
                 "the key %s conflicts with another sequence of this file",
                 seq);
        report_add(report, source, number, message);

        return;
    }
    if (keytable_assign(table, *map, seq, rest, "") != 0) {
        report_add(report, source, number, "out of memory");
    }
}


int
keytable_load(struct keytable *table, const char *source, const char *text,
              size_t length, kt_exists exists, void *context,
              struct kt_report *report)
{
    struct kt_report local;
    size_t at = 0;
    int number = 1;
    int map = KT_GLOBAL;
    int bad = 0;

    if (report == NULL) {
        report = &local;
    }
    memset(report, 0, sizeof *report);
    table->load++;
    while (at < length) {
        char line[LINE_MAX_TEXT + 1];
        size_t end = at;
        size_t n;

        while (end < length && text[end] != '\n') {
            end++;
        }
        n = end - at;
        if (n > 0 && text[at + n - 1] == '\r') {
            n--;
        }
        while (n > 0 && (text[at + n - 1] == ' ' || text[at + n - 1] == '\t')) {
            n--;
        }
        if (n > LINE_MAX_TEXT) {
            report_add(report, source, number, "the line is too long");
        } else {
            memcpy(line, text + at, n);
            line[n] = '\0';
            if (strlen(line) != n) {
                report_add(report, source, number,
                           "the line has a zero byte");
            } else {
                load_line(table, source, number, line, &map, exists,
                          context, report, &bad);
            }
        }
        number++;
        at = end + 1;
    }

    return report->count;
}
