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
 * Unit test of the keys as data (src/keystroke.[ch]): the queue of pushed back
 * keys and the key made from a name.  The recording and the playback of
 * keystroke macros are the module keystroke and are tested with the editor
 * (tests/test_macro_keys.c and tests/test_probe_commands.c).  No display and no
 * macro engine are needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "keystroke.h"

#include <stdio.h>
#include <string.h>

static struct ks_key
key_of(const char *name, const char *text, int mods)
{
    struct ks_key key;

    memset(&key, 0, sizeof key);
    snprintf(key.name, sizeof key.name, "%s", name);
    snprintf(key.text, sizeof key.text, "%s", text);
    key.mods = mods;

    return key;
}


static void
test_push_back(void)
{
    struct keystroke ks;
    struct ks_key key;
    const struct ks_key *peek;
    struct ks_key one = key_of("a", "a", 0);
    struct ks_key two = key_of("b", "b", 0);
    struct ks_key three = key_of("c", "c", 0);

    keystroke_init(&ks);
    CHECK(keystroke_pop_back(&ks, &key) == 0);
    CHECK(keystroke_peek_back(&ks) == NULL);

    /* The key pushed last is the next one. */
    CHECK(keystroke_push_back(&ks, &one) == 0);
    CHECK(keystroke_push_back(&ks, &two) == 0);
    CHECK(keystroke_push_back(&ks, &three) == 0);
    peek = keystroke_peek_back(&ks);
    CHECK(peek != NULL && strcmp(peek->name, "c") == 0);
    CHECK(ks.queue_count == 3);
    CHECK(keystroke_pop_back(&ks, &key) == 1);
    CHECK_TEXT(key.name, "c");
    CHECK(keystroke_pop_back(&ks, &key) == 1);
    CHECK_TEXT(key.name, "b");
    CHECK(keystroke_push_back(&ks, &three) == 0);
    CHECK(keystroke_pop_back(&ks, &key) == 1);
    CHECK_TEXT(key.name, "c");
    CHECK(keystroke_pop_back(&ks, &key) == 1);
    CHECK_TEXT(key.name, "a");
    CHECK(keystroke_pop_back(&ks, &key) == 0);

    /* Flush. */
    CHECK(keystroke_push_back(&ks, &one) == 0);
    keystroke_flush(&ks);
    CHECK(keystroke_pop_back(&ks, &key) == 0);

    /* Many keys, past the first block. */
    {
        int i;

        for (i = 0; i < 1000; i++) {
            char name[8];

            snprintf(name, sizeof name, "F%d", i % 12 + 1);
            key = key_of(name, "", 0);
            CHECK(keystroke_push_back(&ks, &key) == 0);
        }
        CHECK(ks.queue_count == 1000);
        for (i = 999; i >= 0; i--) {
            char name[8];

            snprintf(name, sizeof name, "F%d", i % 12 + 1);
            CHECK(keystroke_pop_back(&ks, &key) == 1);
            CHECK_TEXT(key.name, name);
        }
    }
    keystroke_free(&ks);
}


static void
test_key_from_name(void)
{
    struct ks_key key;

    CHECK(keystroke_key_from_name("<a>", &key) == 0);
    CHECK_TEXT(key.name, "a");
    CHECK_TEXT(key.text, "a");
    CHECK(key.mods == 0);
    CHECK(keystroke_key_from_name("<Alt-a>", &key) == 0);
    CHECK_TEXT(key.name, "Alt-a");
    CHECK_TEXT(key.text, "");
    CHECK(key.mods == 4);
    CHECK(keystroke_key_from_name("<Alt-Ctrl-a>", &key) == 0);
    CHECK_TEXT(key.name, "Ctrl-Alt-a");
    CHECK(key.mods == 6);
    CHECK(keystroke_key_from_name("<Left>", &key) == 0);
    CHECK_TEXT(key.text, "");
    CHECK(keystroke_key_from_name("<Keypad-7>", &key) == 0);
    CHECK_TEXT(key.text, "7");
    CHECK(keystroke_key_from_name("<Keypad-plus>", &key) == 0);
    CHECK_TEXT(key.text, "");
    CHECK(keystroke_key_from_name("<Shift-a>", &key) == 0);
    CHECK(key.mods == 1);
    CHECK_TEXT(key.text, "");
    CHECK(keystroke_key_from_name("<\xc3\xa9>", &key) == 0);
    CHECK_TEXT(key.text, "\xc3\xa9");
    CHECK(keystroke_key_from_name("<}>", &key) == 0);
    CHECK_TEXT(key.text, "}");
    CHECK(keystroke_key_from_name("<a><b>", &key) == 1);
    CHECK(keystroke_key_from_name("a", &key) == 1);
    CHECK(keystroke_key_from_name("<Foo>", &key) == 1);
    CHECK(keystroke_key_from_name("", &key) == 1);
}


int
main(void)
{
    test_push_back();
    test_key_from_name();
    if (failures != 0) {
        printf("test_keystroke: %d checks failed\n", failures);

        return 1;
    }
    printf("test_keystroke: all checks passed\n");

    return 0;
}
