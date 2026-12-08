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
 * Unit test of the keystroke macros (src/keystroke.[ch]): recording, the key
 * which stops it, playback with a key which fails, nested playback, the file
 * of a keystroke macro, and the queue of pushed back keys.  No display and no
 * macro engine are needed.  The files are made in a directory which mkdtemp
 * makes inside TMPDIR (any length), and it is removed at the end.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "keystroke.h"
#include "test_tmp.h"
#include "unused.h"

#include <stdio.h>
#include <string.h>

struct sink {
    char seen[64][KS_NAME];
    size_t count;
    size_t fail_at;             /* The key (counting from one) which fails. */
    struct keystroke *ks;
    int nest;                   /* A key of this name plays back. */
};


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


static int
deliver(void *context, const struct ks_key *key)
{
    struct sink *sink = context;

    snprintf(sink->seen[sink->count], KS_NAME, "%s", key->name);
    sink->count++;
    if (sink->nest != 0 && strcmp(key->name, "F8") == 0) {
        int rc = keystroke_play(sink->ks, 1, deliver, sink);

        return rc;
    }

    return sink->fail_at != 0 && sink->count == sink->fail_at;
}


static void
record(struct keystroke *ks, const char *name, const char *text, int mods)
{
    struct ks_key key = key_of(name, text, mods);

    CHECK(keystroke_record(ks, &key) == 0);
}


static void
test_record(void)
{
    struct keystroke ks;
    struct ks_key key = key_of("a", "a", 0);

    keystroke_init(&ks);

    /* Nothing is recorded while idle. */
    CHECK(keystroke_record(&ks, &key) == 0);
    CHECK(ks.count == 0);
    CHECK(ks.state == KS_IDLE);

    CHECK(keystroke_toggle(&ks) == KS_RECORDING);
    record(&ks, "a", "a", 0);
    record(&ks, "Alt-x", "", 4);
    record(&ks, "F7", "", 0);
    CHECK(ks.count == 3);

    /* The key which stops the recording is not part of it. */
    CHECK(keystroke_toggle(&ks) == KS_IDLE);
    CHECK(ks.count == 2);
    CHECK_TEXT(ks.keys[0].name, "a");
    CHECK_TEXT(ks.keys[1].name, "Alt-x");
    CHECK(ks.keys[1].mods == 4);

    /* A new recording replaces the old one. */
    CHECK(keystroke_toggle(&ks) == KS_RECORDING);
    CHECK(ks.count == 0);
    record(&ks, "b", "b", 0);
    CHECK(keystroke_toggle(&ks) == KS_IDLE);
    CHECK(ks.count == 0);

    /* Stopping at once leaves an empty macro. */
    CHECK(keystroke_toggle(&ks) == KS_RECORDING);
    CHECK(keystroke_toggle(&ks) == KS_IDLE);
    CHECK(ks.count == 0);
    keystroke_free(&ks);
}


static void
test_play(void)
{
    struct keystroke ks;
    struct sink sink;

    keystroke_init(&ks);
    memset(&sink, 0, sizeof sink);
    sink.ks = &ks;

    /* Nothing recorded. */
    CHECK(keystroke_play(&ks, 1, deliver, &sink) == 2);
    CHECK(sink.count == 0);

    keystroke_toggle(&ks);
    record(&ks, "a", "a", 0);
    record(&ks, "b", "b", 0);
    record(&ks, "c", "c", 0);
    record(&ks, "F7", "", 0);
    keystroke_toggle(&ks);
    CHECK(ks.count == 3);

    /* Not while recording. */
    keystroke_toggle(&ks);
    record(&ks, "a", "a", 0);
    CHECK(keystroke_play(&ks, 1, deliver, &sink) == 3);
    CHECK(ks.state == KS_RECORDING);
    keystroke_toggle(&ks);
    keystroke_toggle(&ks);
    record(&ks, "a", "a", 0);
    record(&ks, "b", "b", 0);
    record(&ks, "c", "c", 0);
    record(&ks, "F7", "", 0);
    keystroke_toggle(&ks);
    CHECK(sink.count == 0);

    CHECK(keystroke_play(&ks, 1, deliver, &sink) == 0);
    CHECK(sink.count == 3);
    CHECK_TEXT(sink.seen[0], "a");
    CHECK_TEXT(sink.seen[2], "c");
    CHECK(ks.state == KS_IDLE);

    /* A count plays it again and again; a bad count plays nothing. */
    sink.count = 0;
    CHECK(keystroke_play(&ks, 4, deliver, &sink) == 0);
    CHECK(sink.count == 12);
    CHECK_TEXT(sink.seen[3], "a");
    sink.count = 0;
    CHECK(keystroke_play(&ks, 0, deliver, &sink) == 4);
    CHECK(keystroke_play(&ks, -2, deliver, &sink) == 4);
    CHECK(sink.count == 0);

    /* A key which fails stops the playback there. */
    sink.fail_at = 2;
    CHECK(keystroke_play(&ks, 3, deliver, &sink) == 1);
    CHECK(sink.count == 2);
    CHECK(ks.state == KS_IDLE);
    CHECK(ks.depth == 0);

    /* The playback of the first round which fails does not start another. */
    sink.count = 0;
    sink.fail_at = 4;
    CHECK(keystroke_play(&ks, 3, deliver, &sink) == 1);
    CHECK(sink.count == 4);
    CHECK_TEXT(sink.seen[3], "a");
    sink.fail_at = 0;
    keystroke_free(&ks);
}


static void
test_nested(void)
{
    struct keystroke ks;
    struct sink sink;

    keystroke_init(&ks);
    memset(&sink, 0, sizeof sink);
    sink.ks = &ks;
    sink.nest = 1;
    keystroke_toggle(&ks);
    record(&ks, "x", "x", 0);
    record(&ks, "F8", "", 0);
    record(&ks, "y", "y", 0);
    record(&ks, "F7", "", 0);
    keystroke_toggle(&ks);

    /* A macro which plays itself goes on to the depth limit, and stops. */
    CHECK(keystroke_play(&ks, 1, deliver, &sink) == 1);
    CHECK(sink.count == 2 * KS_MAX_DEPTH);
    CHECK(ks.depth == 0);
    CHECK(ks.state == KS_IDLE);
    keystroke_free(&ks);
}


static void
test_limits(void)
{
    struct keystroke ks;
    struct ks_key key = key_of("a", "a", 0);
    int i;

    /* Recording stops by itself at the limit, and says so. */
    keystroke_init(&ks);
    keystroke_toggle(&ks);
    for (i = 0; i < KS_MAX_KEYS; i++) {
        if (keystroke_record(&ks, &key) != 0) {
            break;
        }
    }
    CHECK(i == KS_MAX_KEYS);
    CHECK(ks.count == KS_MAX_KEYS);
    CHECK(ks.state == KS_RECORDING);
    CHECK(keystroke_record(&ks, &key) == 1);
    CHECK(ks.state == KS_IDLE);
    CHECK(ks.count == KS_MAX_KEYS);
    keystroke_free(&ks);

    /* The queue of pushed back keys has the same limit. */
    keystroke_init(&ks);
    for (i = 0; i < KS_MAX_KEYS; i++) {
        if (keystroke_push_back(&ks, &key) != 0) {
            break;
        }
    }
    CHECK(i == KS_MAX_KEYS);
    CHECK(keystroke_push_back(&ks, &key) == 1);
    CHECK(ks.queue_count == KS_MAX_KEYS);
    keystroke_free(&ks);
}


static void
test_files(void)
{
    struct keystroke ks;
    struct keystroke back;
    char path[PATH_MAX * 2];
    char message[300];
    struct ks_key key;

    CHECK(tmp_make_root("keystroke") == 0);
    keystroke_init(&ks);
    keystroke_init(&back);
    keystroke_toggle(&ks);
    record(&ks, "a", "a", 0);
    record(&ks, "\xc3\xa9", "\xc3\xa9", 0);
    record(&ks, "Alt-x", "", 4);
    record(&ks, "Shift-Ctrl-Keypad-Left", "", 3);
    record(&ks, "Keypad-5", "5", 0);
    record(&ks, "space", "", 0);
    record(&ks, "Enter", "", 0);
    record(&ks, "F7", "", 0);
    keystroke_toggle(&ks);
    CHECK(ks.count == 7);

    tmp_path(path, sizeof path, "", "one.keys");
    CHECK(keystroke_save(&ks, path, message, sizeof message) == 0);
    CHECK(keystroke_load(&back, path, message, sizeof message) == 0);
    CHECK(back.count == 7);
    CHECK_TEXT(back.keys[0].name, "a");
    CHECK_TEXT(back.keys[0].text, "a");
    CHECK_TEXT(back.keys[1].name, "\xc3\xa9");
    CHECK_TEXT(back.keys[1].text, "\xc3\xa9");
    CHECK_TEXT(back.keys[2].name, "Alt-x");
    CHECK(back.keys[2].mods == 4);
    CHECK(back.keys[2].text[0] == '\0');
    CHECK_TEXT(back.keys[3].name, "Shift-Ctrl-Keypad-Left");
    CHECK(back.keys[3].mods == 3);
    CHECK_TEXT(back.keys[4].name, "Keypad-5");
    CHECK_TEXT(back.keys[4].text, "5");
    CHECK_TEXT(back.keys[5].name, "space");
    CHECK_TEXT(back.keys[6].name, "Enter");
    CHECK(back.state == KS_IDLE);

    /* The file is text which can be read and written by a person. */
    {
        char *text = NULL;
        size_t length = 0;

        CHECK(config_read_file(path, &text, &length) == 0);
        CHECK(text != NULL && strstr(text, "<Alt-x>\n") != NULL);
        CHECK(text != NULL && strstr(text, "<Keypad-5> 5\n") != NULL);
        free(text);
    }

    /* A file which is hand made: comments, blank lines, CR. */
    tmp_write("", "hand.keys", "# Mine.\n\n<Ctrl-a>\n<b> b\n<Alt-F10>\n",
              0);
    tmp_path(path, sizeof path, "", "hand.keys");
    CHECK(keystroke_load(&back, path, message, sizeof message) == 0);
    CHECK(back.count == 3);
    CHECK_TEXT(back.keys[0].name, "Ctrl-a");
    CHECK(back.keys[0].mods == 2);
    CHECK_TEXT(back.keys[1].text, "b");
    CHECK_TEXT(back.keys[2].name, "Alt-F10");

    /* A bad file changes nothing, and says where. */
    tmp_write("", "bad.keys", "<a>\n<Nope>\n<b>\n", 0);
    tmp_path(path, sizeof path, "", "bad.keys");
    CHECK(keystroke_load(&back, path, message, sizeof message) != 0);
    CHECK(strstr(message, "bad.keys:2:") != NULL);
    CHECK(back.count == 3);
    CHECK_TEXT(back.keys[0].name, "Ctrl-a");
    tmp_write("", "bad2.keys", "a\n", 0);
    tmp_path(path, sizeof path, "", "bad2.keys");
    CHECK(keystroke_load(&back, path, message, sizeof message) != 0);
    CHECK(strstr(message, "bad2.keys:1:") != NULL);

    /* A file which is not there; a directory which cannot be made. */
    tmp_path(path, sizeof path, "", "none.keys");
    CHECK(keystroke_load(&back, path, message, sizeof message) != 0);
    CHECK(strstr(message, "Cannot read") != NULL);
    tmp_path(path, sizeof path, "one.keys", "x.keys");
    CHECK(keystroke_save(&ks, path, message, sizeof message) != 0);
    CHECK(message[0] != '\0');

    /* An empty file is an empty macro. */
    tmp_write("", "empty.keys", "", 0);
    tmp_path(path, sizeof path, "", "empty.keys");
    CHECK(keystroke_load(&back, path, message, sizeof message) == 0);
    CHECK(back.count == 0);
    LMSB_UNUSED(key);
    keystroke_free(&ks);
    keystroke_free(&back);
    tmp_remove_tree(root);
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
    test_record();
    test_play();
    test_nested();
    test_limits();
    test_files();
    test_push_back();
    test_key_from_name();
    if (failures != 0) {
        printf("test_keystroke: %d checks failed\n", failures);

        return 1;
    }
    printf("test_keystroke: all checks passed\n");

    return 0;
}
