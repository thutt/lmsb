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
 * The services of the prompt for the tests which have no editor: an engine
 * with the modules complete and prompt of the source tree, and the services
 * of macro_dialog.c which ask them (the history and the completion are
 * macros).  A test which includes this file calls services_start and
 * services_stop, and uses the functions service_path, service_names,
 * service_rank and service_text, which ask for the choices as the prompt
 * does.
 */

#ifndef PROMPT_SERVICES_H
#define PROMPT_SERVICES_H

#include "check.h"
#include "history_store.h"
#include "complete.h"
#include "macro.h"
#include "macro_core.h"
#include "macro_dialog.h"
#include "macro_dir.h"
#include "macro_path.h"
#include "prompt.h"
#include "unused.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

/* The macros which make the choices come from the source tree. */
static inline int
load_module(void *context, const char *name, int system, char **text,
            size_t *length)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    char *block;
    size_t got;

    LMSB_UNUSED(context);
    LMSB_UNUSED(system);
    snprintf(path, sizeof path, "%s/%s", LMSB_MACROS_SOURCE, name);
    stream = fopen(path, "rb");
    if (stream == NULL) {
        return 1;
    }
    block = malloc(65536);
    if (block == NULL) {
        fclose(stream);

        return 1;
    }
    got = fread(block, 1, 65535, stream);
    fclose(stream);
    block[got] = '\0';
    *text = block;
    *length = got;

    return 0;
}


static struct macro_engine *engine;
static struct macro_dialog dialogs;


/* The choices which complete a path, as the prompt gets them. */
static inline int
service_path(const char *text, int dirs_only, int ignore_case,
             struct completion *completion)
{
    memset(completion, 0, sizeof *completion);

    return dialogs.services.complete(dialogs.services.context,
                                     dirs_only != 0 ? PROMPT_COMPLETE_DIRS :
                                     PROMPT_COMPLETE_FILES, text, ignore_case,
                                     NULL, 0, completion);
}


/* The choices which complete a name of a list of names. */
static inline int
service_names(const char *text, char *const *names, size_t count,
              struct completion *completion)
{
    memset(completion, 0, sizeof *completion);

    return dialogs.services.complete(dialogs.services.context,
                                     PROMPT_COMPLETE_NAMES, text, 0, names,
                                     count, completion);
}


/* The buffers which match the text, best first, in "out": how many. */
static inline size_t
service_rank(const char *typed, const struct complete_buffer *list,
             size_t count, size_t *out)
{
    size_t matches = 0;

    CHECK(dialogs.services.buffer_rank(dialogs.services.context, typed, list,
                                       count, out, &matches) == 0);

    return matches;
}


/* The text which Tab adds for the ranked buffers of a list of seven. */
static inline int
service_text(const char *typed, const struct complete_buffer *list,
             const size_t *ranked, size_t matches, char *out, size_t size)
{
    return dialogs.services.buffer_text(dialogs.services.context, typed, list,
                                        7, ranked, matches, out, size);
}


static inline int
stub_load(void *context, const char *kind, struct completion *lines)
{
    struct store *store = context;
    size_t i;
    size_t count = store != NULL ? store_count(store, kind) : 0;

    for (i = 0; i < count; i++) {
        if (completion_add(lines, store_entry(store, kind, i), "") != 0) {
            return 1;
        }
    }

    return 0;
}


static inline int
stub_add(void *context, const char *kind, const char *text)
{
    struct store *store = context;

    return store != NULL ? store_add(store, kind, text) : 0;
}


static inline int
stub_complete(void *context, enum prompt_completion kind, const char *text,
              int ignore_case, char *const *names, size_t name_count,
              struct completion *out)
{
    LMSB_UNUSED(context);

    return dialogs.services.complete(dialogs.services.context, kind, text,
                                     ignore_case, names, name_count, out);
}


static inline int
stub_rank(void *context, const char *typed,
          const struct complete_buffer *buffers, size_t count, size_t *out,
          size_t *matches)
{
    LMSB_UNUSED(context);

    return dialogs.services.buffer_rank(dialogs.services.context, typed,
                                        buffers, count, out, matches);
}


static inline int
stub_text(void *context, const char *typed,
          const struct complete_buffer *buffers, size_t count,
          const size_t *ranked, size_t matches, char *out, size_t size)
{
    LMSB_UNUSED(context);

    return dialogs.services.buffer_text(dialogs.services.context, typed,
                                        buffers, count, ranked, matches, out,
                                        size);
}


/* The services of a session: the history in the store (none for NULL) and the
 * completion by the macros. */
static inline const struct prompt_services *
services_of(struct store *store)
{
    static struct prompt_services services;

    services.context = store;
    services.history_load = stub_load;
    services.history_add = stub_add;
    services.complete = stub_complete;
    services.buffer_rank = stub_rank;
    services.buffer_text = stub_text;

    return &services;
}


static inline void
services_start(void)
{
    engine = macro_engine_new();
    CHECK(engine != NULL);
    CHECK(macro_lib_register(engine) == 0);
    CHECK(macro_general_register(engine) == 0);
    CHECK(macro_dir_register(engine) == 0);
    CHECK(macro_path_register(engine) == 0);
    CHECK(macro_dialog_register(engine) == 0);
    macro_set_loader(engine, load_module, NULL);
    macro_dialog_init(&dialogs, NULL);
}


static inline void
services_stop(void)
{
    macro_engine_free(engine);
    macro_dialog_free(&dialogs);
}

#endif
