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

#include "keystroke.h"

#include "config.h"
#include "keynames.h"
#include "keytable.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_HEADER "# A keystroke macro of lmsb: one key on each line.\n"


void
keystroke_init(struct keystroke *ks)
{
    memset(ks, 0, sizeof *ks);
}


void
keystroke_free(struct keystroke *ks)
{
    free(ks->keys);
    free(ks->queue);
    memset(ks, 0, sizeof *ks);
}


enum ks_state
keystroke_toggle(struct keystroke *ks)
{
    if (ks->state == KS_PLAYING) {
        return KS_PLAYING;
    }
    if (ks->state == KS_RECORDING) {
        if (ks->count > 0) {
            ks->count--;
        }
        ks->state = KS_IDLE;

        return KS_IDLE;
    }
    ks->count = 0;
    ks->state = KS_RECORDING;

    return KS_RECORDING;
}


int
keystroke_record(struct keystroke *ks, const struct ks_key *key)
{
    if (ks->state != KS_RECORDING) {
        return 0;
    }
    if (ks->count >= KS_MAX_KEYS) {
        ks->state = KS_IDLE;

        return 1;
    }
    if (ks->count == ks->capacity) {
        size_t capacity = ks->capacity == 0 ? 64 : ks->capacity * 2;
        struct ks_key *bigger;

        bigger = realloc(ks->keys, capacity * sizeof ks->keys[0]);
        if (bigger == NULL) {
            ks->state = KS_IDLE;

            return 1;
        }
        ks->keys = bigger;
        ks->capacity = capacity;
    }
    ks->keys[ks->count] = *key;
    ks->count++;

    return 0;
}


int
keystroke_play(struct keystroke *ks, int64_t times, ks_deliver deliver,
               void *context)
{
    enum ks_state before = ks->state;
    int64_t round;
    int result = 0;

    if (times < 1) {
        return 4;
    }
    if (ks->count == 0) {
        return 2;
    }
    if (before == KS_RECORDING || ks->depth >= KS_MAX_DEPTH) {
        return 3;
    }
    ks->state = KS_PLAYING;
    ks->depth++;
    for (round = 0; round < times && result == 0; round++) {
        size_t i;

        /* A key may record or change the macro: play what was there. */
        for (i = 0; i < ks->count && result == 0; i++) {
            struct ks_key key = ks->keys[i];

            if (deliver(context, &key) != 0) {
                result = 1;
            }
        }
    }
    ks->depth--;
    if (ks->depth == 0) {
        ks->state = KS_IDLE;
    }

    return result;
}


int
keystroke_save(const struct keystroke *ks, const char *path, char *message,
               size_t size)
{
    size_t room = strlen(FILE_HEADER) + ks->count * (KS_NAME + KS_TEXT + 4) +
        1;
    char *text = malloc(room);
    size_t used;
    size_t i;
    int rc;

    if (text == NULL) {
        snprintf(message, size, "Out of memory.");

        return 1;
    }
    used = strlen(FILE_HEADER);
    memcpy(text, FILE_HEADER, used + 1);
    for (i = 0; i < ks->count; i++) {
        const struct ks_key *key = &ks->keys[i];
        int n;

        if (key->text[0] != '\0' && strcmp(key->text, key->name) != 0) {
            n = snprintf(text + used, room - used, "<%s> %s\n", key->name,
                         key->text);
        } else {
            n = snprintf(text + used, room - used, "<%s>\n", key->name);
        }
        used += n < 0 ? 0 : conv_size(n);
    }
    rc = config_write_atomic(path, text, used, message, size);
    free(text);

    return rc;
}


int
keystroke_key_from_name(const char *bracketed, struct ks_key *key)
{
    int64_t code = kt_key_to_int(bracketed);
    char canonical[KT_SEQ];
    const char *base;
    int mods;

    memset(key, 0, sizeof *key);
    if (code == 0) {
        return 1;
    }
    kt_int_to_key(code, canonical, sizeof canonical);
    if (strlen(canonical) - 2 >= sizeof key->name) {
        return 1;
    }
    memcpy(key->name, canonical + 1, strlen(canonical) - 2);
    mods = kt_name_mods(key->name, &base);
    if (mods < 0) {
        return 1;
    }
    key->mods = mods;
    if (mods == 0 && (code & 0xffffff) < 0x200000) {
        snprintf(key->text, sizeof key->text, "%s", base);
    } else if (mods == 0 && strncmp(base, "Keypad-", 7) == 0 &&
               base[7] >= '0' && base[7] <= '9' && base[8] == '\0') {
        snprintf(key->text, sizeof key->text, "%s", base + 7);
    }

    return 0;
}


int
keystroke_load(struct keystroke *ks, const char *path, char *message,
               size_t size)
{
    char *text = NULL;
    size_t length = 0;
    struct keystroke fresh;
    size_t at = 0;
    int number = 1;
    int rc = config_read_file(path, &text, &length);

    if (rc != 0) {
        snprintf(message, size, "Cannot read %s.", path);
        free(text);

        return 1;
    }
    keystroke_init(&fresh);
    fresh.state = KS_RECORDING;
    while (at < length) {
        char line[200];
        size_t end = at;
        size_t n;
        struct ks_key key;
        char *blank;

        while (end < length && text[end] != '\n') {
            end++;
        }
        n = end - at;
        if (n >= sizeof line) {
            snprintf(message, size, "%s:%d: the line is too long.", path,
                     number);
            goto fail;
        }
        memcpy(line, text + at, n);
        line[n] = '\0';
        at = end + 1;
        number++;
        if (line[0] == '#' || line[0] == '\0') {
            continue;
        }
        blank = strchr(line + 1, ' ');
        if (blank != NULL && blank[-1] == '>') {
            *blank = '\0';
        } else {
            blank = NULL;
        }
        if (keystroke_key_from_name(line, &key) != 0) {
            snprintf(message, size, "%s:%d: not a key: %s", path, number - 1,
                     line);
            goto fail;
        }
        if (blank != NULL) {
            snprintf(key.text, sizeof key.text, "%s", blank + 1);
        }
        if (keystroke_record(&fresh, &key) != 0) {
            snprintf(message, size, "%s: too many keys.", path);
            goto fail;
        }
    }
    free(text);
    free(ks->keys);
    ks->keys = fresh.keys;
    ks->count = fresh.count;
    ks->capacity = fresh.capacity;
    ks->state = KS_IDLE;

    return 0;

fail:
    free(text);
    keystroke_free(&fresh);

    return 1;
}


int
keystroke_push_back(struct keystroke *ks, const struct ks_key *key)
{
    if (ks->queue_count >= KS_MAX_KEYS) {
        return 1;
    }
    if (ks->queue_count == ks->queue_capacity) {
        size_t capacity = ks->queue_capacity == 0 ? 16 :
            ks->queue_capacity * 2;
        struct ks_key *bigger;

        bigger = realloc(ks->queue, capacity * sizeof ks->queue[0]);
        if (bigger == NULL) {
            return 1;
        }
        ks->queue = bigger;
        ks->queue_capacity = capacity;
    }
    ks->queue[ks->queue_count] = *key;
    ks->queue_count++;

    return 0;
}


int
keystroke_pop_back(struct keystroke *ks, struct ks_key *key)
{
    if (ks->queue_count == 0) {
        return 0;
    }
    ks->queue_count--;
    *key = ks->queue[ks->queue_count];

    return 1;
}


const struct ks_key *
keystroke_peek_back(const struct keystroke *ks)
{
    return ks->queue_count == 0 ? NULL : &ks->queue[ks->queue_count - 1];
}


void
keystroke_flush(struct keystroke *ks)
{
    ks->queue_count = 0;
}
