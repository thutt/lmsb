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

#include "keynames.h"
#include "keytable.h"
#include "conv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void
keystroke_init(struct keystroke *ks)
{
    memset(ks, 0, sizeof *ks);
}


void
keystroke_free(struct keystroke *ks)
{
    free(ks->queue);
    memset(ks, 0, sizeof *ks);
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
