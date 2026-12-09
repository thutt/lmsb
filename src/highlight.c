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
 * Syntax highlighting: the cache of the scanner states of a buffer.  See
 * highlight.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "highlight.h"

#include "bufferlist.h"
#include "langreg.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LANG_PLAIN LANG_PLAIN_NAME


void
highlight_init(struct highlight *hl, struct bufferlist *list,
               const struct lang_set *(*languages)(void *context),
               void *context)
{
    memset(hl, 0, sizeof *hl);
    hl->list = list;
    hl->limit = HL_LIMIT_DEFAULT;
    hl->languages = languages;
    hl->context = context;
}


static int
states_equal(const struct lang_state *a, const struct lang_state *b)
{
    return a->mode == b->mode && a->index == b->index &&
        a->depth == b->depth && a->preprocessor == b->preprocessor &&
        a->inside == b->inside && a->outer_mode == b->outer_mode &&
        a->outer_index == b->outer_index && a->sub == b->sub &&
        a->cut == b->cut && a->flags == b->flags &&
        a->open == b->open && a->close == b->close &&
        a->escape == b->escape && a->separator == b->separator &&
        a->waiting == b->waiting && a->value == b->value &&
        a->parameter == b->parameter && a->off == b->off &&
        memcmp(a->next_hash, b->next_hash, sizeof a->next_hash) == 0 &&
        memcmp(a->next_flags, b->next_flags, sizeof a->next_flags) == 0;
}


/* Forget everything which was learned about the text. */
static void
cache_reset(struct hl_cache *cache)
{
    memset(&cache->marks[0], 0, sizeof cache->marks[0]);
    cache->valid = 1;
    cache->stale = 1;
    cache->dirty = 0;
    cache->memo_ok = 0;
}


/* The observer of the buffer: only note what the change spoils. */
static void
observe(void *context, const struct change *change)
{
    struct hl_cache *cache = context;
    size_t first;

    if (change->kind == CHANGE_RESET) {
        cache_reset(cache);

        return;
    }
    if (cache->stale <= cache->valid) {
        cache->dirty = 0;
    }
    if (cache->memo_ok != 0 && cache->memo_line > change->line) {
        cache->memo_ok = 0;
    }
    first = change->line / HL_STRIDE;
    if (cache->valid > first + 1) {
        /* When the checkpoints from "valid" on are still the old ones, they
         * do not follow from the newer ones below them: only the newer ones
         * stay as candidates. */
        if (cache->valid < cache->stale) {
            cache->stale = cache->valid;
            cache->dirty = 0;
        }
        cache->valid = first + 1;
    }
    if (change->end_line != change->line) {
        cache->stale = cache->valid;
        cache->dirty = 0;
    } else if (change->line > cache->dirty) {
        cache->dirty = change->line;
    }
}


struct hl_cache *
highlight_cache(struct highlight *hl, struct bufent *entry)
{
    struct hl_cache *cache = entry->hl;

    LMSB_UNUSED(hl);
    if (cache != NULL) {
        return cache;
    }
    cache = calloc(1, sizeof *cache);
    if (cache == NULL) {
        return NULL;
    }
    cache->marks = calloc(16, sizeof cache->marks[0]);
    if (cache->marks == NULL) {
        free(cache);

        return NULL;
    }
    cache->capacity = 16;
    cache->buffer = entry->buffer;
    cache_reset(cache);
    if (buffer_add_observer(cache->buffer, observe, cache) != 0) {
        free(cache->marks);
        free(cache);

        return NULL;
    }
    entry->hl = cache;

    return cache;
}


void
highlight_cache_free(struct hl_cache *cache)
{
    if (cache == NULL) {
        return;
    }
    buffer_remove_observer(cache->buffer, observe, cache);
    free(cache->marks);
    free(cache->roles);
    free(cache);
}


const struct language *
highlight_language(struct highlight *hl, struct bufent *entry)
{
    const struct lang_set *set;
    const struct language *found = NULL;
    struct hl_cache *cache = highlight_cache(hl, entry);
    const struct file *file;

    set = hl->languages != NULL ? hl->languages(hl->context) : NULL;
    if (set == NULL || cache == NULL) {
        return NULL;
    }
    if (cache->chosen[0] != '\0') {
        found = lang_set_find(set, cache->chosen);
    } else {
        file = bufferlist_file(hl->list, entry);
        if (file != NULL && file->path != NULL) {
            found = lang_registry_by_first_line(set, file->path,
                                                cache->buffer);
            if (found == NULL) {
                found = lang_registry_for_file(set, file->path,
                                               cache->buffer);
            }
        }
    }
    if (found != NULL && strcmp(found->name, LANG_PLAIN) == 0) {
        return NULL;
    }

    return found;
}


void
highlight_choose(struct highlight *hl, struct bufent *entry, const char *name)
{
    struct hl_cache *cache = highlight_cache(hl, entry);

    if (cache != NULL) {
        snprintf(cache->chosen, sizeof cache->chosen, "%s", name);
    }
}


void
highlight_set(struct highlight *hl, struct bufent *entry, int on)
{
    struct hl_cache *cache = highlight_cache(hl, entry);

    if (cache != NULL) {
        cache->off = on == 0;
    }
}


int
highlight_get(struct highlight *hl, struct bufent *entry)
{
    struct hl_cache *cache = highlight_cache(hl, entry);

    return cache == NULL || cache->off == 0;
}


void
highlight_set_limit(struct highlight *hl, size_t limit)
{
    hl->limit = limit;
}


/* The size of the text, kept for as long as the text is not changed. */
static size_t
text_size(struct hl_cache *cache)
{
    unsigned long change = buffer_change_count(cache->buffer);

    if (cache->change != change || cache->size == 0) {
        cache->size = buffer_size(cache->buffer);
        cache->change = change;
    }

    return cache->size;
}


/* Whether the buffer is above the limit; the first time it is, a notice is
 * made. */
static int
check_size(struct highlight *hl, struct bufent *entry, struct hl_cache *cache)
{
    int big = hl->limit != 0 && text_size(cache) > hl->limit;

    if (big != 0 && cache->notified == 0) {
        snprintf(hl->notice, sizeof hl->notice,
                 "Highlighting is off for %s: the text is larger than "
                 "%zu bytes.", entry->name, hl->limit);
        hl->notice_pending = 1;
    }
    cache->notified = big;
    cache->too_big = big;

    return big;
}


int
highlight_active(struct highlight *hl, struct bufent *entry)
{
    struct hl_cache *cache = highlight_cache(hl, entry);

    if (cache == NULL || cache->off != 0) {
        return 0;
    }

    return highlight_language(hl, entry) != NULL &&
        check_size(hl, entry, cache) == 0;
}


static int
grow_marks(struct hl_cache *cache, size_t wanted)
{
    struct lang_state *bigger;
    size_t capacity = cache->capacity;

    if (wanted <= capacity) {
        return 0;
    }
    while (capacity < wanted) {
        capacity *= 2;
    }
    bigger = realloc(cache->marks, capacity * sizeof cache->marks[0]);
    if (bigger == NULL) {
        return 1;
    }
    cache->marks = bigger;
    cache->capacity = capacity;

    return 0;
}


/* Scan a line for its state only, or for its roles too. */
static void
scan_one(struct hl_cache *cache, struct lang_state *state, size_t line,
         unsigned char *roles)
{
    size_t length = 0;
    const char *text = buffer_line_text(cache->buffer, line, &length);

    if (text != NULL) {
        lang_scan_line(cache->lang, state, text, length, roles);
    }
    cache->scanned++;
}


/* Make the checkpoints up to number "wanted" right.  Returns nonzero if
 * memory is short. */
static int
ensure(struct hl_cache *cache, size_t wanted)
{
    size_t lines = buffer_line_count(cache->buffer);

    while (cache->valid <= wanted) {
        size_t next = cache->valid;
        struct lang_state state = cache->marks[next - 1];
        size_t line;

        if (grow_marks(cache, next + 1) != 0) {
            return 1;
        }
        for (line = (next - 1) * HL_STRIDE;
             line < next * HL_STRIDE && line < lines; line++) {
            scan_one(cache, &state, line, NULL);
        }
        if (next < cache->stale && next * HL_STRIDE > cache->dirty &&
            states_equal(&state, &cache->marks[next]) != 0) {
            cache->valid = cache->stale;
            cache->dirty = 0;

            continue;
        }
        cache->marks[next] = state;
        cache->valid = next + 1;
        if (cache->stale < cache->valid) {
            cache->stale = cache->valid;
        }
    }

    return 0;
}


static int
roles_room(struct hl_cache *cache, size_t length)
{
    unsigned char *bigger;

    if (length + 1 <= cache->roles_capacity) {
        return 0;
    }
    bigger = realloc(cache->roles, length + 64);
    if (bigger == NULL) {
        return 1;
    }
    cache->roles = bigger;
    cache->roles_capacity = length + 64;

    return 0;
}


size_t
highlight_line(struct highlight *hl, struct bufent *entry, size_t line,
               const unsigned char **roles)
{
    struct hl_cache *cache = highlight_cache(hl, entry);
    const struct language *lang;
    struct lang_state state;
    size_t first;
    size_t length = 0;

    *roles = NULL;
    if (cache == NULL || cache->off != 0) {
        return 0;
    }
    lang = highlight_language(hl, entry);
    if (lang == NULL || check_size(hl, entry, cache) != 0) {
        return 0;
    }
    if (line >= buffer_line_count(cache->buffer)) {
        return 0;
    }
    if (cache->lang != lang || cache->revision != lang->revision) {
        cache->lang = lang;
        cache->revision = lang->revision;
        cache_reset(cache);
    }
    if (ensure(cache, line / HL_STRIDE) != 0) {
        return 0;
    }
    first = line / HL_STRIDE * HL_STRIDE;
    state = cache->marks[line / HL_STRIDE];
    if (cache->memo_ok != 0 && cache->memo_line >= first &&
        cache->memo_line <= line) {
        first = cache->memo_line;
        state = cache->memo_state;
    }
    for (; first < line; first++) {
        scan_one(cache, &state, first, NULL);
    }
    buffer_line_text(cache->buffer, line, &length);
    if (roles_room(cache, length) != 0) {
        return 0;
    }
    scan_one(cache, &state, line, cache->roles);
    cache->memo_line = line + 1;
    cache->memo_state = state;
    cache->memo_ok = 1;
    *roles = cache->roles;

    return length;
}


unsigned long
highlight_scanned(struct highlight *hl, struct bufent *entry)
{
    struct hl_cache *cache = highlight_cache(hl, entry);

    return cache != NULL ? cache->scanned : 0;
}


int
highlight_take_notice(struct highlight *hl, char *text, size_t size)
{
    if (hl->notice_pending == 0) {
        return 0;
    }
    snprintf(text, size, "%s", hl->notice);
    hl->notice_pending = 0;

    return 1;
}
