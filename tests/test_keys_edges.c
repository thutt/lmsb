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
 * Test of the less common paths of the macros of the keys (item C212): the
 * recording of keystrokes which is changed under the filter, a recording
 * which reaches its limit, a file of keys with a text, too many keys, a
 * record started during a playback, the groups which the key list gives to a
 * command by its module, a key name of two characters, no room for the
 * buffer of the key bindings, the description of a key, a repeat prefix which
 * is started twice, the paste with a scrap which does not reach another
 * line, and the modules which have nothing to do.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "macro.h"
#include "edge_helpers.h"
#include "session_helpers.h"

#include <stdio.h>

static const char probe_module[] =
    "module kp {\n"
    "    int hammer(int n)\n"
    "    {\n"
    "        int i;\n"
    "        i = 0;\n"
    "        while (i < n) {\n"
    "            key_send(\"a\", \"a\");\n"
    "            i++;\n"
    "        }\n"
    "        return keystroke::count();\n"
    "    }\n"
    "    int fill(void)\n"
    "    {\n"
    "        int n;\n"
    "        n = 0;\n"
    "        while (create_buffer(\"filler\", \"\", 1) != 0) {\n"
    "            n++;\n"
    "        }\n"
    "        return n;\n"
    "    }\n"
    "    string describe(void)\n"
    "    {\n"
    "        return key::describe(\"<a>\", 97);\n"
    "    }\n"
    "    string groups(void)\n"
    "    {\n"
    "        list a;\n"
    "        list h;\n"
    "        list_append(a, \"<F1> search::x\");\n"
    "        list_append(a, \"<F2> windows::x\");\n"
    "        list_append(a, \"<F3> buffers::x\");\n"
    "        list_append(a, \"<F4> bookmarks::x\");\n"
    "        list_append(a, \"<F5> keys::x\");\n"
    "        list_append(a, \"<F6> key::x\");\n"
    "        list_append(a, \"<F7> colorcmd::x\");\n"
    "        list_append(a, \"<F8> colors::x\");\n"
    "        list_append(a, \"<F9> font::x\");\n"
    "        list_append(a, \"<F10> langcfg::x\");\n"
    "        list_append(a, \"<F11> highlight::x\");\n"
    "        list_append(a, \"<F12> errors::x\");\n"
    "        list_append(a, \"<Home> compile::x\");\n"
    "        list_append(a, \"<End> other::x\");\n"
    "        list_append(a, \"ab short::x\");\n"
    "        return list_join(keys::layout(a, h, 120, 0), \"\\n\");\n"
    "    }\n"
    "}\n";

static char root[PATH_MAX];
static struct editor ed;


static void
begin(const char *language, const char *text)
{
    edge_start(&ed, language, text);
    edge_load(&ed, "kp.cb", probe_module);
}


static void
put_file(const char *name, const char *text, char *path, size_t size)
{
    helper_path(root, name, path, size);
    CHECK(helper_put(path, text, strlen(text)) == 0);
}


static void
test_keystroke(void)
{
    char path[PATH_MAX];
    char saved[PATH_MAX];
    char command[PATH_MAX + 64];
    size_t length = 0;
    char *text;

    begin(NULL, "");

    /* A recording which is replaced by a load stops being a recording:
     * the next key unregisters the filter and is not kept. */
    edge_run_is(&ed, "keystroke::remember", "1");
    edge_run_is(&ed, "keystroke::state", "1");
    put_file("two.ks", "# keys\n<a>\n<Keypad-7> 7\n", path, sizeof path);
    snprintf(command, sizeof command, "keystroke::load \"%s\"", path);
    edge_run_is(&ed, command, "1");
    edge_run_is(&ed, "keystroke::state", "0");
    edge_run_is(&ed, "keystroke::count", "2");
    CHECK(editor_key(&ed, "q", "q", 0) == 0);
    edge_run_is(&ed, "keystroke::count", "2");
    edge_run_is(&ed, "keystroke::name_at 2", "Keypad-7");
    edge_run_is(&ed, "keystroke::name_at 0", "");
    edge_run_is(&ed, "keystroke::name_at 3", "");

    /* A key with a text which is not its name keeps the text in a file. */
    put_file("saved.ks", "", saved, sizeof saved);
    snprintf(command, sizeof command, "keystroke::save \"%s\"", saved);
    edge_run_is(&ed, command, "1");
    text = helper_get(saved, &length);
    CHECK(text != NULL);
    if (text != NULL) {
        CHECK(strstr(text, "\n<a>\n<Keypad-7> 7\n") != NULL);
    }
    free(text);

    /* A record started while a recording plays back is refused. */
    edge_run_is(&ed, "assign_to_key \"<F7>\" \"keystroke::remember\"", "void");
    put_file("f7.ks", "<F7>\n", path, sizeof path);
    snprintf(command, sizeof command, "keystroke::load \"%s\"", path);
    edge_run_is(&ed, command, "1");
    edge_run_is(&ed, "keystroke::playback 1", "1");
    CHECK(strstr(ed.message, "Cannot record while playing back.") != NULL ||
          strstr(ed.message, "Playback stopped") != NULL);
    edge_run_is(&ed, "keystroke::state", "0");

    /* A file with more keys than a recording may have is refused. */
    edge_run_is(&ed, "keystroke::set_max_keys 3", "void");
    put_file("four.ks", "<a>\n<b>\n<c>\n<d>\n", path, sizeof path);
    snprintf(command, sizeof command, "keystroke::load \"%s\"", path);
    edge_run_is(&ed, command, "0");
    CHECK(strstr(ed.message, "too many keys.") != NULL);

    /* A recording stops by itself at its limit. */
    edge_run_is(&ed, "keystroke::remember", "1");
    edge_run_is(&ed, "kp::hammer 5", "3");
    edge_run_is(&ed, "keystroke::state", "0");
    edge_run_is(&ed, "keystroke::set_max_keys 0", "void");
    editor_free(&ed);
}


static void
test_groups(void)
{
    char *text;

    begin(NULL, "");
    text = edge_run(&ed, "kp::groups");
    CHECK(strstr(text, "\nSearch and replace\n<F1>  ") != NULL);
    CHECK(strstr(text, "\nWindows and buffers\n") != NULL);
    CHECK(strstr(text, "\nMarks and bookmarks\n") != NULL);
    CHECK(strstr(text, "\nMacros and keystroke macros\n") != NULL);
    CHECK(strstr(text, "\nColors and fonts\n") != NULL);
    CHECK(strstr(text, "\nBuild and errors\n") != NULL);
    CHECK(strstr(text, "\nOther\n") != NULL);
    CHECK(strstr(text, "ab      short::x") != NULL);
    free(text);

    /* The description of a key. */
    edge_run_is(&ed, "kp::describe", "<a>   (number 97, hexadecimal 61)");

    /* No room for the buffer of the key bindings. */
    CHECK(strtol(edge_run(&ed, "kp::fill"), NULL, 10) > 100);
    CHECK(editor_command(&ed, "keys::bindings") == 0);
    CHECK(strstr(ed.message,
                 "There is no room for a buffer of the key bindings.") !=
          NULL);
    editor_free(&ed);
}


static void
test_others(void)
{
    struct macro_error error;

    /* The modules which have nothing to do load and do nothing. */
    begin("c", "  int a;\n");
    CHECK(macro_load_file(ed.engine, "g1_keys.cb", &error) == 0);
    CHECK(macro_load_file(ed.engine, "s1_keys.cb", &error) == 0);
    edge_text_is(&ed, "  int a;\n", "modules without work");

    /* The macros are read again while the prefix of a repeat waits: the
     * filter is still registered and the prefix is forgotten, so the key is
     * typed once and the filter goes away. */
    edge_run_is(&ed, "repeat::prefix", "void");
    CHECK(macro_load_file(ed.engine, "repeat.cb", &error) == 0);
    CHECK(editor_key(&ed, "x", "x", 0) == 0);
    edge_text_is(&ed, "x  int a;\n", "typed once");
    CHECK(editor_key(&ed, "y", "y", 0) == 0);
    edge_text_is(&ed, "xy  int a;\n", "filter gone");

    /* The block is marked or not: the Tab key slides it in. */
    edge_run_is(&ed, "indent::block_is_marked", "0");
    CHECK(editor_command(&ed, "mark 1") == 0);
    edge_run_is(&ed, "indent::block_is_marked", "1");

    /* A scrap of characters pasted in the middle of a line reaches no other
     * line, so there is nothing to indent. */
    CHECK(editor_command(&ed, "move_abs 1 6") == 0);
    edge_run_is(&ed, "set_scrap_info \"zz\" 1", "1");
    edge_run_is(&ed, "indent::paste_key", "0");
    edge_text_is(&ed, "xy  izznt a;\n", "pasted");
    editor_free(&ed);
}


int
main(void)
{
    CHECK(helper_make_root(root, sizeof root, "keyedge") == 0);
    test_keystroke();
    test_groups();
    test_others();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_keys_edges: %d failures\n", failures);

        return 1;
    }
    printf("test_keys_edges: all checks passed\n");

    return 0;
}
