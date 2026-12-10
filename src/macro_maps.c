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
 * Maps of the macro language: tables from strings to ints or strings, named by
 * a number (map_new).  See docs/MACRO-REDESIGN.txt section 8.3.  A table of
 * hashes with open addressing finds a key in constant time; the keys keep
 * the order in which they were added.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* The marks in the table of hashes: an empty place and a removed key. */
#define SLOT_EMPTY 0
#define SLOT_REMOVED SIZE_MAX


static size_t
hash_key(const char *key)
{
    size_t hash = 2166136261u;
    size_t i;

    for (i = 0; key[i] != '\0'; i++) {
        hash ^= conv_size(conv_uchar(key[i]));
        hash *= 16777619u;
    }

    return hash;
}


static void
map_clear(struct core_map *map)
{
    size_t i;

    for (i = 0; i < map->count; i++) {
        free(map->items[i].key);
        macro_value_clear(&map->items[i].value);
    }
    free(map->items);
    free(map->hash);
    memset(map, 0, sizeof *map);
}


void
macro_maps_free(struct macro_core *core)
{
    size_t i;

    for (i = 0; i < MAP_MAX; i++) {
        map_clear(&core->map[i]);
    }
}


/* Build the table of hashes again for the live items (and drop the dead
 * ones from the items).  Returns nonzero if memory is short. */
static int
rebuild(struct core_map *map, size_t want)
{
    size_t size = 64;
    size_t *table;
    size_t kept = 0;
    size_t i;

    while (size < want * 2) {
        size *= 2;
    }
    table = calloc(size, sizeof *table);
    if (table == NULL) {
        return 1;
    }
    for (i = 0; i < map->count; i++) {
        size_t at;

        if (map->items[i].key == NULL) {
            continue;
        }
        map->items[kept] = map->items[i];
        at = hash_key(map->items[kept].key) % size;
        while (table[at] != SLOT_EMPTY) {
            at = (at + 1) % size;
        }
        table[at] = kept + 1;
        kept++;
    }
    for (i = kept; i < map->count; i++) {
        memset(&map->items[i], 0, sizeof map->items[i]);
    }
    map->count = kept;
    free(map->hash);
    map->hash = table;
    map->hash_size = size;

    return 0;
}


/* The item of a key, or NULL; "slot" gets the place in the table. */
static struct core_map_item *
lookup(struct core_map *map, const char *key, size_t *slot)
{
    size_t at;

    if (map->hash_size == 0) {
        return NULL;
    }
    at = hash_key(key) % map->hash_size;
    for (;;) {
        size_t entry = map->hash[at];

        if (entry == SLOT_EMPTY) {
            return NULL;
        }
        if (entry != SLOT_REMOVED &&
            strcmp(map->items[entry - 1].key, key) == 0) {
            if (slot != NULL) {
                *slot = at;
            }

            return &map->items[entry - 1];
        }
        at = (at + 1) % map->hash_size;
    }
}


static int
map_add(struct core_map *map, const char *key, const struct macro_value *value)
{
    struct macro_value copy;
    size_t at;
    char *text;

    if (map->count + 1 > MAP_KEYS) {
        return 1;
    }
    if (map->hash_size == 0 || (map->count + 1) * 2 > map->hash_size) {
        if (rebuild(map, map->count + 1) != 0) {
            return 1;
        }
    }
    if (map->count == map->capacity) {
        size_t capacity = map->capacity == 0 ? 16 : map->capacity * 2;
        struct core_map_item *items = realloc(map->items,
                                              capacity * sizeof *items);

        if (items == NULL) {
            return 1;
        }
        map->items = items;
        map->capacity = capacity;
    }
    text = malloc(strlen(key) + 1);
    if (text == NULL) {
        return 1;
    }
    strcpy(text, key);
    memset(&copy, 0, sizeof copy);
    if (macro_value_copy(&copy, value) != 0) {
        free(text);

        return 1;
    }
    map->items[map->count].key = text;
    map->items[map->count].value = copy;
    map->count++;
    at = hash_key(key) % map->hash_size;
    while (map->hash[at] != SLOT_EMPTY && map->hash[at] != SLOT_REMOVED) {
        at = (at + 1) % map->hash_size;
    }
    map->hash[at] = map->count;

    return 0;
}


/* The map of the number in argument 0, or NULL after a macro error. */
static struct core_map *
map_arg(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    int64_t id = macro_arg_int(call, 0);

    if (core == NULL) {
        return NULL;
    }
    if (id < 1 || id > MAP_MAX || core->map[id - 1].used == 0) {
        macro_fail(call, "map %" PRId64 " does not exist", id);

        return NULL;
    }

    return &core->map[id - 1];
}


static int
prim_map_new(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    for (i = 0; i < MAP_MAX; i++) {
        if (core->map[i].used == 0) {
            core->map[i].used = 1;

            return macro_return_int(call, conv_i64(i + 1));
        }
    }
    macro_core_set_error(core, "Too many maps.");

    return macro_return_int(call, 0);
}


static int
prim_map_free(struct macro_call *call)
{
    struct core_map *map = map_arg(call);

    if (map == NULL) {
        return 1;
    }
    map_clear(map);

    return macro_return_int(call, 1);
}


static int
prim_map_set(struct macro_call *call)
{
    struct core_map *map = map_arg(call);
    const struct macro_value *value = macro_arg_value(call, 2);
    const char *key = macro_arg_string(call, 1);
    struct core_map_item *item;

    if (map == NULL) {
        return 1;
    }
    if (value->type != MACRO_INT && value->type != MACRO_STRING &&
        value->type != MACRO_BOOL) {
        return macro_fail(call, "a map holds ints, strings and bools");
    }
    item = lookup(map, key, NULL);
    if (item != NULL) {
        struct macro_value copy;

        memset(&copy, 0, sizeof copy);
        if (macro_value_copy(&copy, value) != 0) {
            return macro_fail(call, "out of memory");
        }
        macro_value_clear(&item->value);
        item->value = copy;

        return macro_return_int(call, 1);
    }
    if (map_add(map, key, value) != 0) {
        return macro_fail(call, "the map is full or memory is short");
    }

    return macro_return_int(call, 1);
}


static int
prim_map_get(struct macro_call *call)
{
    struct core_map *map = map_arg(call);
    struct core_map_item *item;

    if (map == NULL) {
        return 1;
    }
    item = lookup(map, macro_arg_string(call, 1), NULL);
    if (item == NULL) {
        return 0;
    }

    return macro_return_value(call, &item->value);
}


static int
prim_map_has(struct macro_call *call)
{
    struct core_map *map = map_arg(call);

    if (map == NULL) {
        return 1;
    }

    return macro_return_bool(call,
                             lookup(map, macro_arg_string(call, 1), NULL) !=
                             NULL);
}


static int
prim_map_remove(struct macro_call *call)
{
    struct core_map *map = map_arg(call);
    struct core_map_item *item;
    size_t slot = 0;

    if (map == NULL) {
        return 1;
    }
    item = lookup(map, macro_arg_string(call, 1), &slot);
    if (item == NULL) {
        return macro_return_bool(call, false);
    }
    map->hash[slot] = SLOT_REMOVED;
    free(item->key);
    item->key = NULL;
    macro_value_clear(&item->value);

    return macro_return_bool(call, true);
}


static size_t
live_count(const struct core_map *map)
{
    size_t live = 0;
    size_t i;

    for (i = 0; i < map->count; i++) {
        if (map->items[i].key != NULL) {
            live++;
        }
    }

    return live;
}


static int
prim_map_count(struct macro_call *call)
{
    struct core_map *map = map_arg(call);

    if (map == NULL) {
        return 1;
    }

    return macro_return_int(call, conv_i64(live_count(map)));
}


static int
prim_map_keys(struct macro_call *call)
{
    struct core_map *map = map_arg(call);
    struct macro_value list;
    size_t i;
    int rc = 0;

    if (map == NULL) {
        return 1;
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < map->count && rc == 0; i++) {
        struct macro_value key;

        if (map->items[i].key == NULL) {
            continue;
        }
        memset(&key, 0, sizeof key);
        rc = macro_value_set_string(&key, map->items[i].key) != 0 ||
            macro_list_append(list.list, &key) != 0;
        macro_value_clear(&key);
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    } else {
        macro_fail(call, "out of memory");
    }
    macro_value_clear(&list);

    return rc;
}


static const struct macro_primitive primitives[] = {
    { "map_new", "", prim_map_new },
    { "map_free", "i", prim_map_free },
    { "map_set", "isv", prim_map_set },
    { "map_get", "is", prim_map_get },
    { "map_has", "is", prim_map_has },
    { "map_remove", "is", prim_map_remove },
    { "map_keys", "i", prim_map_keys },
    { "map_count", "i", prim_map_count }
};


int
macro_maps_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
