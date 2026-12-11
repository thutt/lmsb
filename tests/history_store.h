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
 * A store of lines for the tests which have no session state: the lines of
 * each kind, oldest first, with the rules of the state of the session (an
 * empty line is not added, a line which is there moves to the end, the oldest
 * goes over the limit).  history_double_prims are the primitives
 * state_history_add, state_history_count and state_history_get on this store,
 * for an engine which has no session environment; the module prompt keeps the
 * history of the prompts in the state with them.  The session tests give the
 * store to the services of the prompt.
 */

#ifndef HISTORY_STORE_H
#define HISTORY_STORE_H

#include "check.h"
#include "complete.h"
#include "conv.h"
#include "macro.h"
#include "prompt.h"

#include <stdlib.h>
#include <string.h>

/* A store of lines for the tests of the session: the lines of each kind,
 * oldest first, with the rules of the history of the prompt module (an empty
 * line is not added, a line which is there moves to the end, the oldest goes
 * over the limit).  The services of the session ask it for the history; the
 * choices of the completion come from the macros. */
struct store {
    char kind[8][HISTORY_NAME];
    struct completion lines[8];
    size_t kinds;
    size_t limit;
};


static inline void
store_init(struct store *store, size_t limit)
{
    memset(store, 0, sizeof *store);
    store->limit = limit;
}


static inline void
store_free(struct store *store)
{
    size_t i;

    for (i = 0; i < store->kinds; i++) {
        completion_free(&store->lines[i]);
    }
    store->kinds = 0;
}


static inline struct completion *
store_find(struct store *store, const char *kind, int create)
{
    size_t i;

    for (i = 0; i < store->kinds; i++) {
        if (strcmp(store->kind[i], kind) == 0) {
            return &store->lines[i];
        }
    }
    if (create == 0 || store->kinds == 8) {
        return NULL;
    }
    snprintf(store->kind[store->kinds], HISTORY_NAME, "%s", kind);
    store->kinds++;

    return &store->lines[store->kinds - 1];
}


static inline int
store_add(struct store *store, const char *kind, const char *text)
{
    struct completion *list = store_find(store, kind, 1);
    size_t i;

    if (text[0] == '\0' || list == NULL) {
        return 0;
    }
    for (i = 0; i < list->count; i++) {
        if (strcmp(list->items[i], text) == 0) {
            char *same = list->items[i];

            memmove(list->items + i, list->items + i + 1,
                    (list->count - i - 1) * sizeof *list->items);
            list->items[list->count - 1] = same;

            return 0;
        }
    }
    if (list->count >= store->limit) {
        free(list->items[0]);
        memmove(list->items, list->items + 1,
                (list->count - 1) * sizeof *list->items);
        list->count--;
    }

    return completion_add(list, text, "");
}


static inline size_t
store_count(struct store *store, const char *kind)
{
    struct completion *list = store_find(store, kind, 0);

    return list != NULL ? list->count : 0;
}


static inline const char *
store_entry(struct store *store, const char *kind, size_t index)
{
    struct completion *list = store_find(store, kind, 0);

    return list != NULL && index < list->count ? list->items[index] : NULL;
}


/* The store of the primitives which double the state. */
static inline struct store *
history_double_store(void)
{
    static struct store store;

    return &store;
}


static inline void
history_double_reset(void)
{
    store_free(history_double_store());
    store_init(history_double_store(), 50);
}


static inline int
double_add(struct macro_call *call)
{
    return macro_return_bool(call, history_double_store()->limit != 0 &&
                             store_add(history_double_store(),
                                       macro_arg_string(call, 0),
                                       macro_arg_string(call, 1)) == 0);
}


static inline int
double_count(struct macro_call *call)
{
    return macro_return_int(call, conv_i64(store_count(history_double_store(),
                                           macro_arg_string(call, 0))));
}


/* The entry with the number, the newest being zero. */
static inline int
double_get(struct macro_call *call)
{
    size_t count = store_count(history_double_store(),
                               macro_arg_string(call, 0));
    int64_t number = macro_arg_int(call, 1);

    if (number < 0 || conv_u64(number) >= count) {
        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 2, store_entry(history_double_store(),
                                              macro_arg_string(call, 0),
                                              count - 1 -
                                              conv_size(number))) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


/* Register the three primitives in the engine; returns nonzero on an error. */
static inline int
history_double_register(struct macro_engine *engine)
{
    static const struct macro_primitive prims[] = {
        { "state_history_add", "ss", double_add },
        { "state_history_count", "s", double_count },
        { "state_history_get", "siS", double_get }
    };

    history_double_reset();

    return macro_register_primitives(engine, prims, 3);
}

#endif
