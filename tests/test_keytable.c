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
 * Unit test of the key table and the key maps (src/keytable.[ch]): the key
 * names, the integers of keys, the maps and their stack, the lookup with key
 * sequences, and the reading of a table file with its errors.  No display and
 * no macro engine are needed.
 */

#include "check.h"
#include "keytable.h"
#include "conv.h"
#include "unused.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int exists_calls;


/* A command exists if its name does not begin with "no_". */
static int
exists(void *context, const char *name)
{
    LMSB_UNUSED(context);
    exists_calls++;

    return strncmp(name, "no_", 3) != 0;
}


/* Canonical form of a name, or the error text. */
static const char *
canon(const char *name)
{
    static char out[KT_SEQ];
    static char error[KT_ERROR_TEXT];

    if (kt_canonical_name(name, strlen(name), out, sizeof out, error,
                          sizeof error) != 0) {
        return error;
    }

    return out;
}


static const char *
seq_of(const char *text)
{
    static char out[KT_SEQ];
    static char error[KT_ERROR_TEXT];
    size_t used;

    if (kt_canonical_sequence(text, out, sizeof out, &used, error,
                              sizeof error) != 0) {
        return error;
    }

    return out;
}


static void
test_names(void)
{
    CHECK_TEXT(canon("Left"), "Left");
    CHECK_TEXT(canon("Alt-x"), "Alt-x");
    CHECK_TEXT(canon("Alt-Ctrl-x"), "Ctrl-Alt-x");
    CHECK_TEXT(canon("Alt-Shift-Ctrl-F5"), "Shift-Ctrl-Alt-F5");
    CHECK_TEXT(canon("Ctrl-Keypad-Left"), "Ctrl-Keypad-Left");
    CHECK_TEXT(canon("}"), "}");
    CHECK_TEXT(canon("-"), "-");
    CHECK_TEXT(canon("Alt--"), "Alt--");
    CHECK_TEXT(canon("<"), "<");
    CHECK_TEXT(canon(">"), ">");
    CHECK_TEXT(canon("\xc3\xa9"), "\xc3\xa9");
    CHECK_TEXT(canon("Ctrl-minus"), "Ctrl-minus");
    CHECK_TEXT(canon("space"), "space");
    CHECK_TEXT(canon("F12"), "F12");
    CHECK(strstr(canon("F13"), "unknown key name 'F13'") != NULL);
    CHECK(strstr(canon("Alt-Alt-x"), "given twice") != NULL);
    CHECK(strstr(canon("Alt-"), "unknown key name") != NULL);
    CHECK(strstr(canon(""), "empty") != NULL);
    CHECK(strstr(canon("ab"), "unknown key name 'ab'") != NULL);
    CHECK(strstr(canon("left"), "unknown key name") != NULL);
    CHECK(strstr(canon("Meta-x"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xc3"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xc3\xa9\xc3\xa9"), "unknown key name") != NULL);
    CHECK(strstr(canon("Alt- "), "unknown key name") != NULL);
    CHECK(strstr(canon("Alt-\xc0\x80"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xed\xa0\x80"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xf4\x90\x80\x80"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xe0\x80\x80"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xc1\xa1"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xc0\xa1"), "unknown key name") != NULL);
    CHECK(strstr(canon("\xf0\x80\x80\x80"), "unknown key name") != NULL);
}


static void
test_sequences(void)
{
    size_t used = 0;
    char out[KT_SEQ];
    char error[KT_ERROR_TEXT];

    CHECK_TEXT(seq_of("<Alt-w>"), "<Alt-w>");
    CHECK_TEXT(seq_of("<Alt-k><x>"), "<Alt-k><x>");
    CHECK_TEXT(seq_of("<Alt-Ctrl-k><Shift-x>"), "<Ctrl-Alt-k><Shift-x>");
    CHECK_TEXT(seq_of("<>>"), "<>>");
    CHECK_TEXT(seq_of("<<>"), "<<>");
    CHECK_TEXT(seq_of("<a><b><c><d>"), "<a><b><c><d>");
    CHECK(strstr(seq_of("<a><b><c><d><e>"), "too many keys") != NULL);
    CHECK(strstr(seq_of("Alt-x"), "angle brackets") != NULL);
    CHECK(strstr(seq_of("<Alt-x"), "no closing") != NULL);
    CHECK(strstr(seq_of("<>"), "no closing") != NULL);
    CHECK(strstr(seq_of("<Foo>"), "unknown key name 'Foo'") != NULL);
    CHECK(strstr(seq_of(""), "angle brackets") != NULL);

    /* The text after the keys is not read. */
    CHECK(kt_canonical_sequence("<Alt-x> cmd", out, sizeof out, &used, error,
                                sizeof error) == 0);
    CHECK(used == 7);
    CHECK(kt_canonical_sequence("<a>x", out, sizeof out, &used, error,
                                sizeof error) == 0);
    CHECK(used == 3);

    /* A result which does not fit. */
    CHECK(kt_canonical_sequence("<Alt-k><x>", out, 8, &used, error,
                                sizeof error) != 0);
    CHECK(strstr(error, "too long") != NULL);
    CHECK(kt_canonical_name("Shift-Ctrl-Alt-Left", 19, out, 8, error,
                            sizeof error) != 0);

    CHECK(kt_sequence_length("<Alt-k><x>") == 2);
    CHECK(kt_sequence_length("<Alt-k>") == 1);
    CHECK(kt_sequence_length("<>><a>") == 2);
    CHECK(kt_sequence_length("") == 0);
}


static void
test_integers(void)
{
    char name[KT_SEQ];

    CHECK(kt_key_to_int("<a>") == 'a');
    CHECK(kt_key_to_int("<A>") == 'A');
    CHECK(kt_key_to_int("<}>") == '}');
    CHECK(kt_key_to_int("<Ctrl-a>") == 'a' + 0x2000000);
    CHECK(kt_key_to_int("<Alt-a>") == 'a' + 0x4000000);
    CHECK(kt_key_to_int("<Shift-a>") == 'a' + 0x1000000);
    CHECK(kt_key_to_int("<Alt-Ctrl-a>") == 'a' + 0x6000000);
    CHECK(kt_key_to_int("<Left>") == 0x200000);
    CHECK(kt_key_to_int("<Right>") == 0x200001);
    CHECK(kt_key_to_int("<Alt-F10>") > 0x4000000);
    CHECK(kt_key_to_int("<Keypad-5>") != kt_key_to_int("<5>"));
    CHECK(kt_key_to_int("<Keypad-Left>") != kt_key_to_int("<Left>"));
    CHECK(kt_key_to_int("<\xc3\xa9>") == 0xe9);
    CHECK(kt_key_to_int("<\xe2\x82\xac>") == 0x20ac);
    CHECK(kt_key_to_int("<\xf0\x9f\x98\x80>") == 0x1f600);

    /* Not a key, or more than one key. */
    CHECK(kt_key_to_int("a") == 0);
    CHECK(kt_key_to_int("<Foo>") == 0);
    CHECK(kt_key_to_int("<a><b>") == 0);
    CHECK(kt_key_to_int("<a>x") == 0);
    CHECK(kt_key_to_int("") == 0);

    kt_int_to_key('a', name, sizeof name);
    CHECK_TEXT(name, "<a>");
    kt_int_to_key(0x6000000 + 'a', name, sizeof name);
    CHECK_TEXT(name, "<Ctrl-Alt-a>");
    kt_int_to_key(0x7000000 + 0x200000, name, sizeof name);
    CHECK_TEXT(name, "<Shift-Ctrl-Alt-Left>");
    kt_int_to_key(0xe9, name, sizeof name);
    CHECK_TEXT(name, "<\xc3\xa9>");
    kt_int_to_key(0x20ac, name, sizeof name);
    CHECK_TEXT(name, "<\xe2\x82\xac>");
    kt_int_to_key(0x1f600, name, sizeof name);
    CHECK_TEXT(name, "<\xf0\x9f\x98\x80>");
    kt_int_to_key(0, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(-5, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(' ', name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(0x7f, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(0x80, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(0xd800, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(0x110000, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(0x200000 + 1000, name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(0x8000000 + 'a', name, sizeof name);
    CHECK_TEXT(name, "");
    kt_int_to_key(kt_key_to_int("<Keypad-period>"), name, sizeof name);
    CHECK_TEXT(name, "<Keypad-period>");
    CHECK(kt_key_to_int("<Keypad-period>") > 0x200000 + 60);
    CHECK(kt_key_to_int("<Keypad-period>") < 0x200000 + 80);

    /* Every name which key_to_int accepts comes back the same. */
    {
        static const char *const names[] = {
            "<Left>", "<Ctrl-Home>", "<Alt-F10>", "<Shift-Tab>",
            "<Keypad-plus>", "<Ctrl-Keypad-Left>", "<space>", "<Esc>",
            "<z>", "<9>", "<Alt-minus>", "<Menu>", "<ScrollLock>",
            "<Shift-Ctrl-Alt-bracketleft>", "<Keypad-0>", "<Keypad-equal>"
        };
        size_t i;

        for (i = 0; i < sizeof names / sizeof names[0]; i++) {
            int64_t code = kt_key_to_int(names[i]);

            CHECK(code != 0);
            kt_int_to_key(code, name, sizeof name);
            CHECK_TEXT(name, names[i]);
        }
    }
}


static void
test_name_mods(void)
{
    const char *base = NULL;

    CHECK(kt_name_mods("Left", &base) == 0);
    CHECK_TEXT(base, "Left");
    CHECK(kt_name_mods("Shift-Ctrl-Alt-x", &base) == 7);
    CHECK_TEXT(base, "x");
    CHECK(kt_name_mods("Ctrl-Keypad-Left", &base) == 2);
    CHECK_TEXT(base, "Keypad-Left");
    CHECK(kt_name_mods("Alt-F1", NULL) == 4);
    CHECK(kt_name_mods("Shift-Home", NULL) == 1);
    CHECK(kt_name_mods("Nope", &base) == -1);
}


static void
test_maps(void)
{
    struct keytable t;
    int a;
    int b;
    int c;
    const struct kt_binding *found;

    CHECK(keytable_init(&t) == 0);
    CHECK(keytable_map_exists(&t, KT_GLOBAL));
    CHECK(keytable_map_exists(&t, 0) == 0);
    CHECK(keytable_map_exists(&t, 99) == 0);
    CHECK(keytable_find_map(&t, "global") == KT_GLOBAL);
    CHECK(keytable_find_map(&t, "other") == 0);
    CHECK(keytable_top(&t) == KT_GLOBAL);
    CHECK(t.local == 0);

    a = keytable_new_map(&t, "a");
    b = keytable_new_map(&t, "b");
    CHECK(a != 0 && b != 0 && a != b && a != KT_GLOBAL);
    CHECK(keytable_find_map(&t, "b") == b);
    CHECK(keytable_assign(&t, a, "<F1>", "one", "m") == 0);
    CHECK(keytable_assign(&t, a, "<F2>", "two", "") == 0);
    CHECK(keytable_count(&t, a) == 2);
    CHECK(keytable_count(&t, b) == 0);
    CHECK(keytable_count(&t, 99) == 0);
    found = keytable_find(&t, a, "<F1>");
    CHECK(found != NULL && strcmp(found->command, "one") == 0);
    CHECK(found != NULL && strcmp(found->module, "m") == 0);
    CHECK(keytable_find(&t, b, "<F1>") == NULL);
    CHECK(keytable_find(&t, 99, "<F1>") == NULL);
    CHECK(keytable_assign(&t, 99, "<F1>", "x", "") != 0);

    /* A replacement keeps one assignment. */
    CHECK(keytable_assign(&t, a, "<F1>", "uno", "") == 0);
    CHECK(keytable_count(&t, a) == 2);
    found = keytable_find(&t, a, "<F1>");
    CHECK(found != NULL && strcmp(found->command, "uno") == 0);
    CHECK(found != NULL && strcmp(found->module, "") == 0);
    CHECK(keytable_at(&t, a, 0) != NULL);
    CHECK(keytable_at(&t, a, 2) == NULL);
    CHECK(keytable_at(&t, 99, 0) == NULL);

    /* A copy is a map of its own. */
    c = keytable_copy_map(&t, a);
    CHECK(c != 0 && c != a);
    CHECK(keytable_count(&t, c) == 2);
    CHECK(keytable_assign(&t, c, "<F1>", "copy", "") == 0);
    found = keytable_find(&t, a, "<F1>");
    CHECK(found != NULL && strcmp(found->command, "uno") == 0);
    found = keytable_find(&t, c, "<F2>");
    CHECK(found != NULL && strcmp(found->command, "two") == 0);
    CHECK(keytable_assign(&t, a, "<F9>", "nine", "mod") == 0);
    {
        int d = keytable_copy_map(&t, a);

        found = keytable_find(&t, d, "<F9>");
        CHECK(found != NULL && strcmp(found->module, "mod") == 0);
        CHECK(keytable_unassign(&t, a, "<F9>") == 0);
        CHECK(keytable_delete_map(&t, d) == 0);
    }
    CHECK(keytable_copy_map(&t, 99) == 0);

    /* Unassign. */
    CHECK(keytable_unassign(&t, a, "<F2>") == 0);
    CHECK(keytable_unassign(&t, a, "<F2>") != 0);
    CHECK(keytable_unassign(&t, 99, "<F2>") != 0);
    CHECK(keytable_count(&t, a) == 1);

    /* The stack. */
    CHECK(keytable_push(&t, a) == 0);
    CHECK(keytable_top(&t) == a);
    CHECK(keytable_push(&t, b) == 0);
    CHECK(keytable_top(&t) == b);
    CHECK(keytable_push(&t, 99) != 0);
    CHECK(keytable_delete_map(&t, a) != 0);
    CHECK(keytable_pop(&t) == b);
    CHECK(keytable_top(&t) == a);
    CHECK(keytable_pop(&t) == a);
    CHECK(keytable_pop(&t) == 0);
    CHECK(keytable_top(&t) == KT_GLOBAL);

    /* The stack is limited. */
    {
        int i;

        for (i = 0; i < KT_STACK; i++) {
            CHECK(keytable_push(&t, a) == 0);
        }
        CHECK(keytable_push(&t, a) != 0);
        for (i = 0; i < KT_STACK; i++) {
            CHECK(keytable_pop(&t) == a);
        }
    }

    /* Deleting. */
    CHECK(keytable_delete_map(&t, KT_GLOBAL) != 0);
    CHECK(keytable_delete_map(&t, 99) != 0);
    CHECK(keytable_use_local(&t, b) == 0);
    CHECK(keytable_delete_map(&t, b) != 0);
    CHECK(keytable_use_local(&t, 99) != 0);
    CHECK(t.local == b);
    CHECK(keytable_use_local(&t, 0) == 0);
    CHECK(keytable_delete_map(&t, b) == 0);
    CHECK(keytable_map_exists(&t, b) == 0);
    CHECK(keytable_map_exists(&t, a));
    CHECK(keytable_map_exists(&t, c));
    CHECK(keytable_delete_map(&t, a) == 0);
    CHECK(keytable_delete_map(&t, c) == 0);
    CHECK(keytable_new_map(&t, "d") > c);
    keytable_free(&t);
}


/* Give a sequence of keys (names in angle brackets, as one text) and tell
 * what the last one found. */
static enum kt_found
keys_in(struct keytable *t, const char *text, const char **command)
{
    const struct kt_binding *binding = NULL;
    enum kt_found found = KT_NONE;
    size_t at = 0;

    *command = NULL;
    while (text[at] != '\0') {
        const char *end = strchr(text + at + 1, '>');
        char one[KT_SEQ];
        int had;

        memcpy(one, text + at, conv_size(end - (text + at)) + 1);
        one[end - (text + at) + 1] = '\0';
        found = keytable_key(t, one, &binding, &had);
        at = conv_size(end - text) + 1;
    }
    if (found == KT_EXACT) {
        *command = binding->command;
    }

    return found;
}


static void
test_lookup(void)
{
    struct keytable t;
    const char *command;
    int map = 0;
    int top;
    int local;
    const struct kt_binding *found;

    CHECK(keytable_init(&t) == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F1>", "global_f1", "") == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F2>", "global_f2", "") == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F3>", "global_f3", "") == 0);
    top = keytable_new_map(&t, "top");
    local = keytable_new_map(&t, "local");
    CHECK(keytable_assign(&t, top, "<F1>", "top_f1", "") == 0);
    CHECK(keytable_assign(&t, local, "<F1>", "local_f1", "") == 0);
    CHECK(keytable_assign(&t, local, "<F2>", "local_f2", "") == 0);

    /* Only the global map. */
    found = keytable_resolve(&t, "<F1>", &map);
    CHECK(found != NULL && strcmp(found->command, "global_f1") == 0);
    CHECK(map == KT_GLOBAL);
    CHECK(keytable_resolve(&t, "<F9>", &map) == NULL);

    /* The local map before the global one. */
    CHECK(keytable_use_local(&t, local) == 0);
    found = keytable_resolve(&t, "<F1>", &map);
    CHECK(found != NULL && strcmp(found->command, "local_f1") == 0);
    CHECK(map == local);
    found = keytable_resolve(&t, "<F3>", &map);
    CHECK(found != NULL && strcmp(found->command, "global_f3") == 0);
    CHECK(map == KT_GLOBAL);

    /* The stack before the local map. */
    CHECK(keytable_push(&t, top) == 0);
    found = keytable_resolve(&t, "<F1>", &map);
    CHECK(found != NULL && strcmp(found->command, "top_f1") == 0);
    CHECK(map == top);
    found = keytable_resolve(&t, "<F2>", &map);
    CHECK(found != NULL && strcmp(found->command, "local_f2") == 0);
    found = keytable_resolve(&t, "<F3>", &map);
    CHECK(found != NULL && strcmp(found->command, "global_f3") == 0);

    /* Through keytable_key as well. */
    CHECK(keys_in(&t, "<F1>", &command) == KT_EXACT);
    CHECK_TEXT(command, "top_f1");
    CHECK(keys_in(&t, "<F2>", &command) == KT_EXACT);
    CHECK_TEXT(command, "local_f2");
    CHECK(keys_in(&t, "<F9>", &command) == KT_NONE);
    CHECK(command == NULL);

    CHECK(keytable_pop(&t) == top);
    CHECK(keys_in(&t, "<F1>", &command) == KT_EXACT);
    CHECK_TEXT(command, "local_f1");
    CHECK(keytable_use_local(&t, 0) == 0);
    CHECK(keys_in(&t, "<F1>", &command) == KT_EXACT);
    CHECK_TEXT(command, "global_f1");

    /* Two maps on the stack: the one pushed last is looked in first. */
    {
        int upper = keytable_new_map(&t, "upper");

        CHECK(keytable_assign(&t, upper, "<F1>", "upper_f1", "") == 0);
        CHECK(keytable_push(&t, top) == 0);
        CHECK(keytable_push(&t, upper) == 0);
        found = keytable_resolve(&t, "<F1>", &map);
        CHECK(found != NULL && strcmp(found->command, "upper_f1") == 0);
        CHECK(map == upper);
        found = keytable_resolve(&t, "<F2>", &map);
        CHECK(found != NULL && strcmp(found->command, "global_f2") == 0);
        CHECK(keytable_pop(&t) == upper);
        found = keytable_resolve(&t, "<F1>", &map);
        CHECK(found != NULL && strcmp(found->command, "top_f1") == 0);
        CHECK(map == top);
        CHECK(keytable_pop(&t) == top);
    }
    keytable_free(&t);
}


static void
test_sequence_lookup(void)
{
    struct keytable t;
    const char *command;
    int top;

    CHECK(keytable_init(&t) == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<Alt-k><x>", "kx", "") == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<Alt-k><y>", "ky", "") == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<Alt-k><Alt-z><1>", "kz1", "") ==
          0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F1>", "f1", "") == 0);

    CHECK(keys_in(&t, "<Alt-k>", &command) == KT_PREFIX);
    CHECK_TEXT(t.pending, "<Alt-k>");
    CHECK(keys_in(&t, "<x>", &command) == KT_EXACT);
    CHECK_TEXT(command, "kx");
    CHECK_TEXT(t.pending, "");

    CHECK(keys_in(&t, "<Alt-k><y>", &command) == KT_EXACT);
    CHECK_TEXT(command, "ky");

    /* Three keys. */
    CHECK(keys_in(&t, "<Alt-k><Alt-z>", &command) == KT_PREFIX);
    CHECK_TEXT(t.pending, "<Alt-k><Alt-z>");
    CHECK(keys_in(&t, "<1>", &command) == KT_EXACT);
    CHECK_TEXT(command, "kz1");

    /* The next key decides: a key which is not in the sequence ends it and
     * is not run. */
    {
        const struct kt_binding *binding = NULL;
        int had = 0;

        CHECK(keytable_key(&t, "<Alt-k>", &binding, &had) == KT_PREFIX);
        CHECK(had == 0);
        CHECK(keytable_key(&t, "<F1>", &binding, &had) == KT_NONE);
        CHECK(had == 1);
        CHECK_TEXT(t.pending, "");
        CHECK(keytable_key(&t, "<F1>", &binding, &had) == KT_EXACT);
        CHECK(had == 0);
        CHECK_TEXT(binding->command, "f1");
    }

    /* Cancel forgets the keys. */
    CHECK(keys_in(&t, "<Alt-k>", &command) == KT_PREFIX);
    keytable_cancel(&t);
    CHECK_TEXT(t.pending, "");
    CHECK(keys_in(&t, "<x>", &command) == KT_NONE);

    /* A sequence of the top map shadows a key of the global map. */
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F2>", "g2", "") == 0);
    top = keytable_new_map(&t, "top");
    CHECK(keytable_assign(&t, top, "<F2><a>", "f2a", "") == 0);
    CHECK(keytable_push(&t, top) == 0);
    CHECK(keys_in(&t, "<F2>", &command) == KT_PREFIX);
    CHECK(keys_in(&t, "<a>", &command) == KT_EXACT);
    CHECK_TEXT(command, "f2a");
    CHECK(keys_in(&t, "<F2><b>", &command) == KT_NONE);
    CHECK(keytable_pop(&t) == top);
    CHECK(keys_in(&t, "<F2>", &command) == KT_EXACT);
    CHECK_TEXT(command, "g2");

    /* An assignment which would hide or be hidden is replaced. */
    CHECK(keytable_assign(&t, KT_GLOBAL, "<Alt-k>", "plain", "") == 0);
    CHECK(keytable_find(&t, KT_GLOBAL, "<Alt-k><x>") == NULL);
    CHECK(keys_in(&t, "<Alt-k>", &command) == KT_EXACT);
    CHECK_TEXT(command, "plain");
    CHECK(keytable_assign(&t, KT_GLOBAL, "<Alt-k><q>", "kq", "") == 0);
    CHECK(keytable_find(&t, KT_GLOBAL, "<Alt-k>") == NULL);
    CHECK(keys_in(&t, "<Alt-k>", &command) == KT_PREFIX);
    keytable_cancel(&t);

    /* A key is not a prefix of a name which merely starts like it. */
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F1><a>", "f1a", "") == 0);
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F10>", "f10", "") == 0);
    CHECK(keys_in(&t, "<F10>", &command) == KT_EXACT);
    CHECK_TEXT(command, "f10");
    CHECK(keytable_find(&t, KT_GLOBAL, "<F10>") != NULL);

    keytable_free(&t);
}


static void
test_command_limit(void)
{
    struct keytable t;
    char big[KT_COMMAND + 10];

    CHECK(keytable_init(&t) == 0);
    memset(big, 'a', sizeof big);
    big[KT_COMMAND - 1] = '\0';
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F1>", big, "") == 0);
    big[KT_COMMAND] = '\0';
    big[KT_COMMAND - 1] = 'a';
    CHECK(keytable_assign(&t, KT_GLOBAL, "<F2>", big, "") != 0);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F2>") == NULL);
    keytable_free(&t);
}


static void
test_load(void)
{
    struct keytable t;
    struct kt_report report;
    const struct kt_binding *found;
    const char *text =
        "# A table.\n"
        "\n"
        "<Alt-w>   write_buffer\n"
        "  <Alt-x>\texit\n"
        "<Alt-k><x> mark 1\n"
        "<Ctrl-Alt-q> quit\r\n"
        "<F1>\n"
        "<Foo> left\n"
        "<F2> no_such_macro 1\n"
        "<Alt-w> up\n"
        "<Alt-k> down\n"
        "<Alt-k><x><y> down\n"
        "Alt-v left\n"
        "<F3> left # not a comment\n"
        "unassign <F9>\n"
        "unassign <Alt-w> extra\n"
        "<F4> left\n"
        "unassign <F4>\n"
        "<Alt-Ctrl-t> right\n";
    int problems;

    CHECK(keytable_init(&t) == 0);
    problems = keytable_load(&t, "t.keys", text, strlen(text), exists, NULL,
                             &report);
    CHECK(problems == 9);
    CHECK(report.count == 9);
    CHECK(strstr(report.all, "t.keys:7: the key has no command") != NULL);
    CHECK(strstr(report.all, "t.keys:8: unknown key name 'Foo'") != NULL);
    CHECK(strstr(report.all, "t.keys:9: unknown command 'no_such_macro'") !=
          NULL);
    CHECK(strstr(report.all, "t.keys:10: duplicate key <Alt-w>") != NULL);
    CHECK(strstr(report.all, "t.keys:11: the key <Alt-k> conflicts") != NULL);
    CHECK(strstr(report.all, "t.keys:12: the key <Alt-k><x><y> conflicts") !=
          NULL);
    CHECK(strstr(report.all, "t.keys:13: a key must be written in angle") !=
          NULL);
    CHECK(strstr(report.all, "t.keys:15: <F9> is not assigned") != NULL);
    CHECK(strstr(report.all, "t.keys:16: unassign takes a key and nothing "
                 "else") != NULL);
    CHECK(strncmp(report.first, "t.keys:7:", 9) == 0);

    found = keytable_find(&t, KT_GLOBAL, "<Alt-w>");
    CHECK(found != NULL && strcmp(found->command, "write_buffer") == 0);
    found = keytable_find(&t, KT_GLOBAL, "<Alt-x>");
    CHECK(found != NULL && strcmp(found->command, "exit") == 0);
    found = keytable_find(&t, KT_GLOBAL, "<Alt-k><x>");
    CHECK(found != NULL && strcmp(found->command, "mark 1") == 0);
    found = keytable_find(&t, KT_GLOBAL, "<Ctrl-Alt-q>");
    CHECK(found != NULL && strcmp(found->command, "quit") == 0);
    found = keytable_find(&t, KT_GLOBAL, "<F3>");
    CHECK(found != NULL && strcmp(found->command, "left # not a comment") ==
          0);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F4>") == NULL);
    found = keytable_find(&t, KT_GLOBAL, "<Ctrl-Alt-t>");
    CHECK(found != NULL && strcmp(found->command, "right") == 0);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F1>") == NULL);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F2>") == NULL);
    CHECK(keytable_find(&t, KT_GLOBAL, "<Alt-k>") == NULL);
    CHECK(keytable_count(&t, KT_GLOBAL) == 6);

    /* The next load is the user's: it replaces silently, and may take a key
     * of the system away; a conflict with the system table is resolved for
     * the user. */
    {
        const char *user =
            "<Alt-w> write_buffer 1\n"
            "unassign <Alt-x>\n"
            "<Alt-k> plain\n";

        problems = keytable_load(&t, "user.keys", user, strlen(user), exists,
                                 NULL, &report);
        CHECK(problems == 0);
        CHECK(report.count == 0);
        found = keytable_find(&t, KT_GLOBAL, "<Alt-w>");
        CHECK(found != NULL && strcmp(found->command, "write_buffer 1") == 0);
        CHECK(keytable_find(&t, KT_GLOBAL, "<Alt-x>") == NULL);
        found = keytable_find(&t, KT_GLOBAL, "<Alt-k>");
        CHECK(found != NULL && strcmp(found->command, "plain") == 0);
        CHECK(keytable_find(&t, KT_GLOBAL, "<Alt-k><x>") == NULL);
    }
    keytable_free(&t);
}


static void
test_load_maps(void)
{
    struct keytable t;
    struct kt_report report;
    int sub;
    const char *text =
        "<F1> one\n"
        "map text\n"
        "<F1> two\n"
        "<F2> three\n"
        "map global\n"
        "<F2> four\n"
        "map\n"
        "<F3> lost\n"
        "map text\n"
        "unassign <F2>\n"
        "map .c\n"
        "<F5> five\n";
    const struct kt_binding *found;
    int problems;

    CHECK(keytable_init(&t) == 0);
    problems = keytable_load(&t, "m.keys", text, strlen(text), NULL, NULL,
                             &report);
    CHECK(problems == 2);
    CHECK(strstr(report.all, "m.keys:7: a map line needs a name") != NULL);
    CHECK(strstr(report.all, "m.keys:8: skipped") != NULL);
    sub = keytable_find_map(&t, "text");
    CHECK(sub != 0);
    found = keytable_find(&t, KT_GLOBAL, "<F1>");
    CHECK(found != NULL && strcmp(found->command, "one") == 0);
    found = keytable_find(&t, KT_GLOBAL, "<F2>");
    CHECK(found != NULL && strcmp(found->command, "four") == 0);
    found = keytable_find(&t, sub, "<F1>");
    CHECK(found != NULL && strcmp(found->command, "two") == 0);
    CHECK(keytable_find(&t, sub, "<F2>") == NULL);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F3>") == NULL);
    CHECK(keytable_find(&t, sub, "<F3>") == NULL);
    sub = keytable_find_map(&t, ".c");
    CHECK(sub != 0);
    found = keytable_find(&t, sub, "<F5>");
    CHECK(found != NULL && strcmp(found->command, "five") == 0);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F5>") == NULL);

    /* The same sequence in two maps is no duplicate. */
    keytable_free(&t);
}


static void
test_load_limits(void)
{
    struct keytable t;
    struct kt_report report;
    char line[600];
    char many[200 * 40];
    size_t used = 0;
    int i;

    CHECK(keytable_init(&t) == 0);

    /* A line which is too long, and one with a zero byte. */
    memset(line, 'a', sizeof line);
    memcpy(line, "<F1> ", 5);
    line[500] = '\n';
    CHECK(keytable_load(&t, "x", line, 501, NULL, NULL, &report) == 1);
    CHECK(strstr(report.all, "x:1: the line is too long") != NULL);
    CHECK(keytable_load(&t, "x", "<F1> a\0b\n", 9, NULL, NULL, &report) == 1);
    CHECK(strstr(report.all, "x:1: the line has a zero byte") != NULL);
    CHECK(keytable_count(&t, KT_GLOBAL) == 0);

    /* A file with no final newline, an empty file, only blank lines. */
    CHECK(keytable_load(&t, "x", "<F1> a", 6, NULL, NULL, &report) == 0);
    CHECK(keytable_count(&t, KT_GLOBAL) == 1);
    CHECK(keytable_load(&t, "x", "", 0, NULL, NULL, &report) == 0);
    CHECK(keytable_load(&t, "x", "\n\n  \n", 5, NULL, NULL, &report) == 0);
    CHECK(keytable_load(&t, "x", "<F1> a", 3, NULL, NULL, &report) == 1);

    /* Many problems keep the first and a bounded text. */
    for (i = 0; i < 200; i++) {
        used += conv_size(snprintf(many + used, sizeof many - used,
                                  "<Foo%d> a\n", i));
    }
    CHECK(keytable_load(&t, "many.keys", many, used, NULL, NULL, &report) ==
          200);
    CHECK(report.count == 200);
    CHECK(strncmp(report.first, "many.keys:1:", 12) == 0);
    CHECK(strlen(report.all) < sizeof report.all);

    /* A report is not needed. */
    CHECK(keytable_load(&t, "x", "<Foo> a\n", 8, NULL, NULL, NULL) == 1);

    /* The checker of commands sees the first word only. */
    exists_calls = 0;
    CHECK(keytable_load(&t, "x", "<F7> no_x 1 2\n<F8> ok  1\n", 24, exists,
                        NULL, &report) == 1);
    CHECK(exists_calls == 2);
    CHECK(keytable_find(&t, KT_GLOBAL, "<F8>") != NULL);
    keytable_free(&t);
}


static void
test_format(void)
{
    char out[200];

    CHECK(keytable_format(out, sizeof out, "<Alt-x>", "exit") > 0);
    CHECK(strncmp(out, "<Alt-x>", 7) == 0);
    CHECK(strstr(out, " exit\n") != NULL);
    CHECK(keytable_format(out, sizeof out, "<Alt-x>", NULL) > 0);
    CHECK_TEXT(out, "unassign <Alt-x>\n");
}


int
main(void)
{
    test_names();
    test_sequences();
    test_integers();
    test_name_mods();
    test_maps();
    test_lookup();
    test_sequence_lookup();
    test_command_limit();
    test_load();
    test_load_maps();
    test_load_limits();
    test_format();
    if (failures != 0) {
        printf("test_keytable: %d checks failed\n", failures);

        return 1;
    }
    printf("test_keytable: all checks passed\n");

    return 0;
}
