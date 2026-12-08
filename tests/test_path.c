/*
 * Copyright (c) 2026 Logic Magicians Software
 *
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
 * Unit test of the path names and the buffer names in the prompts (items C50
 * and C51): the sessions of the prompt for files, directories and buffers
 * with scripted keys (Tab once and twice, the list, the default text, Enter,
 * Esc, Backspace, the live list of the buffers), the widget with its list of
 * matches, the primitives inq_cwd and set_cwd, the macros of cwd.cb, and the
 * switch of buffers by name (Ctrl-B) in the real editor with the start-up
 * file.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "complete.h"
#include "config.h"
#include "editor.h"
#include "events.h"
#include "layer.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "picklist.h"
#include "prompt.h"
#include "test_tmp.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>


/* The text of a path inside the root. */
static void
in_root(char *out, size_t size, const char *name)
{
    int length = snprintf(out, size, "%s/%s", root, name);

    if (length < 0 || conv_size(length) >= size) {
        out[0] = '\0';
    }
}


static void
make_tree(void)
{
    tmp_write("", "alpha.txt", "a\n", 0);
    tmp_write("", "alpha.c", "a\n", 0);
    tmp_write("", "beta", "b\n", 0);
    tmp_write("", "with space.txt", "s\n", 0);
    tmp_write("", "UPPER.txt", "u\n", 0);
    tmp_write("", "upper2.txt", "u\n", 0);
    tmp_mkdir("src");
    tmp_write("src", "main.c", "m\n", 0);
    tmp_write("src", "main.h", "m\n", 0);
    tmp_write("src", "util.c", "u\n", 0);
    tmp_mkdir("src/deep");
    tmp_mkdir("empty");
}


/* A session for files with the text, which is in the root. */
static void
files_session(struct prompt_session *session, const char *tail,
              enum prompt_completion kind)
{
    char text[PATH_MAX * 2];

    in_root(text, sizeof text, tail);
    prompt_session_start(session, text, NULL, "file", kind, NULL, 0);
}


static void
expect_line(const struct prompt_session *session, const char *tail)
{
    char text[PATH_MAX * 2];

    in_root(text, sizeof text, tail);
    CHECK_TEXT(session->line.text, text);
}


static void
test_file_session(void)
{
    struct prompt_session session;
    char text[PATH_MAX * 2];

    /* Tab completes as far as the names agree, a second Tab asks for the
     * list, and the choice from the list is put into the line. */
    files_session(&session, "al", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "alpha.");
    CHECK(session.want_menu == 0);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1);
    CHECK(session.choices.count == 2);
    prompt_session_choose(&session, session.choices.items[1]);
    expect_line(&session, "alpha.txt");
    prompt_session_free(&session);

    /* A Tab which can add nothing shows the list at once. */
    files_session(&session, "alpha.", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 2);
    prompt_session_free(&session);

    /* A unique name is completed, a directory with its slash, and the next
     * Tab lists what is in it (nothing more can be added to the slash). */
    files_session(&session, "sr", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "src/");
    CHECK(session.want_menu == 0);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 4);
    prompt_session_free(&session);
    files_session(&session, "be", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "beta");
    CHECK(session.want_menu == 0 && session.tabbed == 0);
    prompt_session_free(&session);

    /* No match: nothing happens. */
    files_session(&session, "zz", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "zz");
    CHECK(session.want_menu == 0);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 0);
    prompt_session_free(&session);

    /* Directories only. */
    files_session(&session, "", PROMPT_COMPLETE_DIRS);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 2);
    in_root(text, sizeof text, "empty/");
    CHECK_TEXT(session.choices.items[0], text);
    prompt_session_free(&session);
    files_session(&session, "al", PROMPT_COMPLETE_DIRS);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "al");
    prompt_session_free(&session);

    /* A name with a blank in it. */
    files_session(&session, "with s", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "with space.txt");
    prompt_session_free(&session);

    /* The case of the letters matters, unless it is set not to. */
    files_session(&session, "up", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "\t");
    expect_line(&session, "upper2.txt");
    prompt_session_free(&session);
    files_session(&session, "up", PROMPT_COMPLETE_FILES);
    session.ignore_case = 1;
    prompt_session_keys(&session, "\t");
    expect_line(&session, "UPPER");
    CHECK(session.want_menu == 0);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 2);
    prompt_session_free(&session);

    /* The cursor in the middle: the text before it is completed. */
    files_session(&session, "alXYZ", PROMPT_COMPLETE_FILES);
    prompt_session_keys(&session, "");
    session.line.cursor -= 3;
    prompt_session_keys(&session, "\t");
    expect_line(&session, "alpha.XYZ");
    CHECK(session.line.cursor == strlen(root) + 1 + 6);
    prompt_session_free(&session);
}


static void
test_default_text(void)
{
    struct prompt_session session;
    char text[PATH_MAX * 2];

    /* The first key replaces the default if it starts a whole name. */
    in_root(text, sizeof text, "");
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "/etc/x");
    CHECK_TEXT(session.line.text, "/etc/x");
    prompt_session_free(&session);
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "~/x");
    CHECK_TEXT(session.line.text, "~/x");
    prompt_session_free(&session);
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "$HOME/x");
    CHECK_TEXT(session.line.text, "$HOME/x");
    prompt_session_free(&session);

    /* Any other key adds to it, and then the default is an ordinary text. */
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "a/b");
    in_root(text, sizeof text, "a/b");
    CHECK_TEXT(session.line.text, text);
    prompt_session_free(&session);
    in_root(text, sizeof text, "");
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "a/");
    prompt_session_keys(&session, "/");
    in_root(text, sizeof text, "a//");
    CHECK_TEXT(session.line.text, text);
    prompt_session_free(&session);

    /* Backspace erases from the end and keeps the rest. */
    in_root(text, sizeof text, "");
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "\b");
    CHECK(session.line.length == strlen(text) - 1);
    prompt_session_keys(&session, "/");
    in_root(text, sizeof text, "");
    CHECK_TEXT(session.line.text, text);
    prompt_session_free(&session);

    /* A key which moves the cursor first ends the default: a slash typed
     * after it goes in at the cursor. */
    in_root(text, sizeof text, "");
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_key(&session, "Left", "");
    prompt_session_keys(&session, "~");
    CHECK(strstr(session.line.text, "~/") != NULL);
    CHECK(strlen(session.line.text) == strlen(text) + 1);
    prompt_session_free(&session);

    /* Tab first completes in the current directory. */
    in_root(text, sizeof text, "");
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1);
    prompt_session_keys(&session, "x");
    in_root(text, sizeof text, "x");
    CHECK_TEXT(session.line.text, text);
    prompt_session_free(&session);

    /* A key with a modifier does not replace it. */
    in_root(text, sizeof text, "");
    prompt_session_start(&session, text, NULL, "file", PROMPT_COMPLETE_FILES,
                         NULL, 0);
    prompt_session_default_text(&session);
    prompt_session_key(&session, "Alt-slash", "/");
    CHECK(session.line.length == strlen(text));
    prompt_session_free(&session);
}


static void
test_enter_and_cancel(void)
{
    struct prompt_session session;
    struct history history;
    char text[PATH_MAX * 2];

    history_init(&history, 10);
    CHECK(setenv("HOME", root, 1) == 0);
    CHECK(setenv("LMT_PATH_ROOT", root, 1) == 0);

    /* The tilde and the variables are expanded when the line ends, for a
     * file or a directory, and the history has the expanded line. */
    prompt_session_start(&session, "~/beta", &history, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    expect_line(&session, "beta");
    in_root(text, sizeof text, "beta");
    CHECK_TEXT(history_entry(&history, "file", 0), text);
    prompt_session_free(&session);
    prompt_session_start(&session, "$LMT_PATH_ROOT/src", &history, "dir",
                         PROMPT_COMPLETE_DIRS, NULL, 0);
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    expect_line(&session, "src");
    prompt_session_free(&session);
    prompt_session_start(&session, "~/beta", &history, "other",
                         PROMPT_COMPLETE_NONE, NULL, 0);
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "~/beta");
    prompt_session_free(&session);

    /* Esc and Ctrl-G give up. */
    prompt_session_start(&session, "abc", &history, "file",
                         PROMPT_COMPLETE_FILES, NULL, 0);
    CHECK(prompt_session_key(&session, "Ctrl-g", "\007") == PROMPT_CANCELLED);
    CHECK(prompt_session_key(&session, "Ctrl-G", "\007") == PROMPT_CANCELLED);
    CHECK(prompt_session_key(&session, "Esc", "\033") == PROMPT_CANCELLED);
    CHECK(history_count(&history, "file") == 1);
    prompt_session_free(&session);
    CHECK(prompt_choice("yn", "Ctrl-g", "\007") == 0);
    CHECK(prompt_choice("yn", "Esc", "\033") == 0);
    CHECK(prompt_choice("yn", "Ctrl-h", "\010") == -1);
    history_free(&history);
}


/* The buffers of a session: names and paths. */
struct set {
    struct complete_buffer list[1100];
    char names[1100][40];
    char paths[1100][80];
    size_t count;
};


static void
set_add(struct set *set, const char *name, const char *path, int current)
{
    struct complete_buffer *buffer = &set->list[set->count];

    snprintf(set->names[set->count], sizeof set->names[0], "%s", name);
    snprintf(set->paths[set->count], sizeof set->paths[0], "%s", path);
    buffer->name = set->names[set->count];
    buffer->path = set->paths[set->count];
    buffer->order = set->count;
    buffer->current = current;
    set->count++;
}


/* The name of the buffer which is the n-th of the live list. */
static const char *
live_name(const struct prompt_session *session, size_t n)
{
    return session->buffers[session->ranked[n]].name;
}


static void
buffer_session(struct prompt_session *session, struct set *set,
               struct history *history, const char *initial)
{
    prompt_session_start(session, initial, history, "buffer",
                         PROMPT_COMPLETE_NONE, NULL, 0);
    CHECK(prompt_session_buffers(session, set->list, set->count) == 0);
}


static void
test_buffer_session(void)
{
    static struct set set;
    struct prompt_session session;
    struct history history;

    history_init(&history, 10);
    set.count = 0;
    set_add(&set, "main.c", "/p/src/main.c", 1);
    set_add(&set, "makefile", "/p/Makefile", 0);
    set_add(&set, "notes.txt", "/p/doc/notes.txt", 0);
    set_add(&set, "main.h", "/p/src/main.h", 0);
    set_add(&set, "scratch", "", 0);
    set_add(&set, "a b.c", "/p/a b.c", 0);

    /* Nothing typed: every buffer, the one used last first, the current one
     * last; an empty line stays empty at Enter. */
    buffer_session(&session, &set, &history, "");
    CHECK(session.matches == 6);
    CHECK_TEXT(live_name(&session, 0), "makefile");
    CHECK_TEXT(live_name(&session, 5), "main.c");
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "");
    prompt_session_free(&session);

    /* The list follows the typing: prefix first, then part of the name, then
     * part of the path. */
    buffer_session(&session, &set, &history, "");
    prompt_session_keys(&session, "ma");
    CHECK(session.matches == 3);
    CHECK_TEXT(live_name(&session, 0), "makefile");
    CHECK_TEXT(live_name(&session, 1), "main.h");
    CHECK_TEXT(live_name(&session, 2), "main.c");
    prompt_session_keys(&session, "\b\b");
    CHECK(session.matches == 6);
    prompt_session_keys(&session, "c");
    CHECK(session.matches == 5);
    CHECK_TEXT(live_name(&session, 0), "scratch");
    prompt_session_keys(&session, "\bsrc/");
    CHECK(session.matches == 2);
    CHECK_TEXT(live_name(&session, 0), "main.h");
    prompt_session_keys(&session, "zz");
    CHECK(session.matches == 0);
    CHECK(prompt_session_keys(&session, "\n") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "src/zz");
    prompt_session_free(&session);

    /* Up and Down choose, and Enter puts the name of the chosen buffer. */
    buffer_session(&session, &set, &history, "ma");
    CHECK(session.selected == 0);
    prompt_session_key(&session, "Down", "");
    CHECK(session.selected == 1);
    prompt_session_key(&session, "Down", "");
    prompt_session_key(&session, "Down", "");
    CHECK(session.selected == 2);
    prompt_session_key(&session, "Up", "");
    CHECK(session.selected == 1);
    prompt_session_key(&session, "Up", "");
    prompt_session_key(&session, "Up", "");
    CHECK(session.selected == 0);
    prompt_session_key(&session, "Down", "");
    CHECK(prompt_session_key(&session, "Enter", "\r") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "main.h");
    CHECK_TEXT(history_entry(&history, "buffer",
                             history_count(&history, "buffer") - 1),
               "main.h");
    prompt_session_free(&session);

    /* Enter without Up or Down takes the first. */
    buffer_session(&session, &set, &history, "");
    prompt_session_keys(&session, "not");
    CHECK(prompt_session_key(&session, "Enter", "\r") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "notes.txt");
    prompt_session_free(&session);

    /* Up and Down on the empty line choose, and Enter then takes it; typing
     * starts again at the first. */
    buffer_session(&session, &set, &history, "");
    prompt_session_key(&session, "Down", "");
    prompt_session_key(&session, "Down", "");
    CHECK(prompt_session_key(&session, "Enter", "\r") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "main.h");
    prompt_session_free(&session);
    buffer_session(&session, &set, &history, "");
    prompt_session_key(&session, "Down", "");
    prompt_session_keys(&session, "n");
    CHECK(session.selected == 0 && session.moved == 0);
    prompt_session_free(&session);

    /* Tab: the common start of the names which start with the text, the
     * whole name when only one buffer matches at all, and the list when
     * nothing can be added. */
    buffer_session(&session, &set, &history, "m");
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "ma");
    CHECK(session.want_menu == 0);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1 && session.choices.count == 3);
    CHECK_TEXT(session.choices.items[0], "makefile");
    prompt_session_choose(&session, session.choices.items[2]);
    CHECK_TEXT(session.line.text, "main.c");
    CHECK(prompt_session_key(&session, "Enter", "\r") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "main.c");
    prompt_session_free(&session);
    buffer_session(&session, &set, &history, "tes");
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "notes.txt");
    prompt_session_free(&session);
    buffer_session(&session, &set, &history, "notes.txt");
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 0 && session.matches == 1);
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 0);
    prompt_session_free(&session);
    buffer_session(&session, &set, &history, "xyz");
    prompt_session_keys(&session, "\t");
    CHECK_TEXT(session.line.text, "xyz");
    CHECK(session.want_menu == 0);
    prompt_session_free(&session);
    buffer_session(&session, &set, &history, "ma");
    prompt_session_keys(&session, "\t");
    CHECK(session.want_menu == 1);
    prompt_session_free(&session);

    /* A name which is exactly the text wins even when it was used long
     * ago. */
    set_add(&set, "mak", "", 0);
    buffer_session(&session, &set, &history, "mak");
    CHECK_TEXT(live_name(&session, 0), "mak");
    prompt_session_free(&session);

    /* The history is not walked with Up and Down. */
    history_add(&history, "buffer", "older");
    buffer_session(&session, &set, &history, "");
    prompt_session_key(&session, "Up", "");
    CHECK_TEXT(session.line.text, "");
    prompt_session_free(&session);

    /* Esc and Ctrl-G. */
    buffer_session(&session, &set, &history, "ma");
    CHECK(prompt_session_key(&session, "Esc", "\033") == PROMPT_CANCELLED);
    prompt_session_free(&session);
    buffer_session(&session, &set, &history, "ma");
    CHECK(prompt_session_key(&session, "Ctrl-g", "\007") == PROMPT_CANCELLED);
    prompt_session_free(&session);
    history_free(&history);
}


static void
test_buffer_hundred(void)
{
    static struct set set;
    struct prompt_session session;
    char name[40];
    char path[80];
    size_t i;

    set.count = 0;
    for (i = 0; i < 100; i++) {
        snprintf(name, sizeof name, "file_%03zu.c", i);
        snprintf(path, sizeof path, "/proj/dir%zu/file_%03zu.c", i / 10, i);
        set_add(&set, name, path, i == 99);
    }

    /* A unique prefix, an ambiguous one, a part of the name, a part of the
     * path, a path with a slash and a name with a blank. */
    buffer_session(&session, &set, NULL, "file_042");
    CHECK(session.matches == 1);
    CHECK_TEXT(live_name(&session, 0), "file_042.c");
    prompt_session_free(&session);
    buffer_session(&session, &set, NULL, "file_05");
    CHECK(session.matches == 10);
    CHECK_TEXT(live_name(&session, 0), "file_050.c");
    CHECK_TEXT(live_name(&session, 9), "file_059.c");
    prompt_session_free(&session);
    buffer_session(&session, &set, NULL, "7.c");
    CHECK(session.matches == 10);
    prompt_session_free(&session);
    buffer_session(&session, &set, NULL, "dir7");
    CHECK(session.matches == 10);
    CHECK_TEXT(live_name(&session, 0), "file_070.c");
    prompt_session_free(&session);
    buffer_session(&session, &set, NULL, "dir7/file_07");
    CHECK(session.matches == 10);
    prompt_session_free(&session);
    buffer_session(&session, &set, NULL, "dir7/file_075");
    CHECK(session.matches == 1);
    prompt_session_free(&session);

    /* The current buffer comes last among the buffers of a class. */
    buffer_session(&session, &set, NULL, "file_09");
    CHECK(session.matches == 10);
    CHECK_TEXT(live_name(&session, 9), "file_099.c");
    CHECK_TEXT(live_name(&session, 0), "file_090.c");
    prompt_session_free(&session);

    /* The first eight are shown, all are chosen among. */
    buffer_session(&session, &set, NULL, "");
    CHECK(session.matches == 100);
    {
        size_t i2;

        for (i2 = 0; i2 < 120; i2++) {
            prompt_session_key(&session, "Down", "");
        }
    }
    CHECK(session.selected == 99);
    CHECK(prompt_session_key(&session, "Enter", "\r") == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "file_099.c");
    prompt_session_free(&session);
}


static long
nanoseconds(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    return now.tv_sec * 1000000000L + now.tv_nsec;
}


static void
test_buffer_speed(void)
{
    static struct set set;
    struct prompt_session session;
    const char *typed = "dir12/file_0123.c";
    char name[40];
    char path[80];
    size_t counts[2] = { 100, 1000 };
    size_t k;
    size_t i;

    for (k = 0; k < 2; k++) {
        long start;
        long spent;

        set.count = 0;
        for (i = 0; i < counts[k]; i++) {
            snprintf(name, sizeof name, "file_%04zu.c", i);
            snprintf(path, sizeof path, "/proj/dir%zu/file_%04zu.c", i / 10,
                     i);
            set_add(&set, name, path, i == 0);
        }
        buffer_session(&session, &set, NULL, "");
        start = nanoseconds();
        for (i = 0; typed[i] != '\0'; i++) {
            char key[2] = { typed[i], '\0' };

            prompt_session_key(&session, key, key);
        }
        spent = nanoseconds() - start;
        CHECK(strlen(typed) >= 17);
        CHECK(spent < 50000000L);
        if (spent >= 50000000L) {
            printf("  typing took %ld nanoseconds\n", spent);
        }
        prompt_session_free(&session);
    }
}


/* The widget with the live list. */

struct fixture {
    struct screen *screen;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
};


static void
fixture_start(struct fixture *fx)
{
    fx->screen = screen_new(SCREEN_COLUMNS, SCREEN_ROWS);
    layer_stack_init(&fx->stack);
    script_host(&fx->host, &fx->stack, &fx->script);
    script_reset(&fx->script);
}


static void
row_of(struct fixture *fx, int row, char *out, size_t size)
{
    screen_fill(fx->screen, 0, 0, SCREEN_COLUMNS, SCREEN_ROWS, '.', 7, 0);
    layer_stack_compose(&fx->stack, fx->screen);
    screen_row_text(fx->screen, row, 0, SCREEN_COLUMNS, out, size);
}


static void
key_to(struct layer *layer, const char *name, const char *text)
{
    struct layer_event event;

    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "%s", name);
    snprintf(event.text, sizeof event.text, "%s", text);
    layer->ops->key(layer, &event);
}


static void
test_widget_live_list(void)
{
    static struct set set;
    struct fixture fx;
    struct prompt_session session;
    struct prompt_widget *widget;
    struct layer *layer;
    const struct cell *cell;
    char row[100];
    size_t i;

    fixture_start(&fx);
    set.count = 0;
    for (i = 0; i < 12; i++) {
        char name[40];

        snprintf(name, sizeof name, "buf%02zu", i);
        set_add(&set, name, i % 2 == 0 ? "/p/x.c" : "", 0);
    }
    set_add(&set, "other", "", 0);
    prompt_session_start(&session, "", NULL, "buffer", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    CHECK(prompt_session_buffers(&session, set.list, set.count) == 0);
    widget = prompt_widget_line(&session, "Buffer: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    CHECK(widget != NULL);
    layer = prompt_widget_layer(widget);
    CHECK(layer->surface->rows == 1 + PROMPT_LIVE_LINES);
    CHECK(layer->y == SCREEN_ROWS - 1 - PROMPT_LIVE_LINES);
    layer_stack_push(&fx.stack, layer);

    /* The line is at the bottom, the eight best matches are above it, best
     * first, and the rows above them show the screen. */
    row_of(&fx, SCREEN_ROWS - 1, row, sizeof row);
    CHECK(strncmp(row, " Buffer: ", 9) == 0);
    row_of(&fx, SCREEN_ROWS - 9, row, sizeof row);
    CHECK(strncmp(row, " buf00   /p/x.c", 15) == 0);
    row_of(&fx, SCREEN_ROWS - 8, row, sizeof row);
    CHECK(strncmp(row, " buf01 ", 7) == 0);
    row_of(&fx, SCREEN_ROWS - 2, row, sizeof row);
    CHECK(strncmp(row, " buf07 ", 7) == 0);
    row_of(&fx, SCREEN_ROWS - 10, row, sizeof row);
    CHECK(row[0] == '.' && row[79] == '.');
    cell = screen_cell(fx.screen, 3, SCREEN_ROWS - 9);
    CHECK(cell != NULL && cell->bg == LAYER_SELECT_BG);
    cell = screen_cell(fx.screen, 3, SCREEN_ROWS - 8);
    CHECK(cell != NULL && cell->bg == LAYER_MENU_BG);

    /* Typing narrows the list; fewer lines than the room are drawn next to
     * the line. */
    key_to(layer, "o", "o");
    key_to(layer, "t", "t");
    CHECK(session.matches == 1);
    row_of(&fx, SCREEN_ROWS - 2, row, sizeof row);
    CHECK(strncmp(row, " other", 6) == 0);
    row_of(&fx, SCREEN_ROWS - 3, row, sizeof row);
    CHECK(row[0] == '.');
    row_of(&fx, SCREEN_ROWS - 1, row, sizeof row);
    CHECK(strncmp(row, " Buffer: ot", 11) == 0);
    key_to(layer, "x", "x");
    CHECK(session.matches == 0);
    row_of(&fx, SCREEN_ROWS - 2, row, sizeof row);
    CHECK(row[0] == '.');

    /* Down moves the highlight, and the list scrolls to keep it in sight. */
    key_to(layer, "Backspace", "\b");
    key_to(layer, "Backspace", "\b");
    key_to(layer, "Backspace", "\b");
    CHECK(session.matches == 13);
    for (i = 0; i < 7; i++) {
        key_to(layer, "Down", "");
    }
    row_of(&fx, SCREEN_ROWS - 9, row, sizeof row);
    CHECK(strncmp(row, " buf00", 6) == 0);
    key_to(layer, "Down", "");
    CHECK(session.selected == 8);
    row_of(&fx, SCREEN_ROWS - 9, row, sizeof row);
    CHECK(strncmp(row, " buf01", 6) == 0);
    row_of(&fx, SCREEN_ROWS - 2, row, sizeof row);
    CHECK(strncmp(row, " buf08", 6) == 0);
    for (i = 0; i < 2; i++) {
        key_to(layer, "Down", "");
    }
    CHECK(session.selected == 10);
    row_of(&fx, SCREEN_ROWS - 9, row, sizeof row);
    CHECK(strncmp(row, " buf03", 6) == 0);
    row_of(&fx, SCREEN_ROWS - 2, row, sizeof row);
    CHECK(strncmp(row, " buf10", 6) == 0);
    cell = screen_cell(fx.screen, 3, SCREEN_ROWS - 2);
    CHECK(cell != NULL && cell->bg == LAYER_SELECT_BG);
    CHECK(cell->fg == LAYER_SELECT_FG);
    cell = screen_cell(fx.screen, 3, SCREEN_ROWS - 3);
    CHECK(cell != NULL && cell->bg == LAYER_MENU_BG);
    CHECK(cell->fg == LAYER_MENU_FG);

    /* A click on the line puts the cursor there; a click on the list does
     * not. */
    key_to(layer, "Home", "");
    CHECK(session.line.length == 0);
    key_to(layer, "a", "a");
    key_to(layer, "b", "b");
    key_to(layer, "c", "c");
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_MOUSE;
        event.action = LAYER_PRESS;
        event.button = 1;
        event.row = SCREEN_ROWS - 1;
        event.column = 1 + layer_text_width("Buffer: ") + 1;
        layer->ops->mouse(layer, &event);
        CHECK(session.line.cursor == 1);
        event.row = SCREEN_ROWS - 3;
        event.column = 20;
        layer->ops->mouse(layer, &event);
        CHECK(session.line.cursor == 1);
    }
    layer_stack_remove(&fx.stack, layer);
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* The whole run with scripted keys, and the mouse click on the line. */
    script_reset(&fx.script);
    script_type(&fx.script, "buf1");
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    prompt_session_start(&session, "", NULL, "buffer", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    CHECK(prompt_session_buffers(&session, set.list, set.count) == 0);
    widget = prompt_widget_line(&session, "Buffer: ", SCREEN_COLUMNS,
                                SCREEN_ROWS);
    CHECK(layer_host_run(&fx.host, prompt_widget_layer(widget)) == 0);
    CHECK(prompt_widget_state(widget) == PROMPT_DONE);
    CHECK_TEXT(session.line.text, "buf11");
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* A layer of one row for the other prompts. */
    prompt_session_start(&session, "", NULL, "k", PROMPT_COMPLETE_NONE, NULL,
                         0);
    widget = prompt_widget_line(&session, "Q: ", SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(prompt_widget_layer(widget)->surface->rows == 1);
    prompt_widget_free(widget);
    prompt_session_free(&session);

    /* A screen with fewer rows than the layer. */
    prompt_session_start(&session, "", NULL, "buffer", PROMPT_COMPLETE_NONE,
                         NULL, 0);
    CHECK(prompt_session_buffers(&session, set.list, set.count) == 0);
    widget = prompt_widget_line(&session, "Buffer: ", SCREEN_COLUMNS, 4);
    CHECK(prompt_widget_layer(widget)->surface->rows == 4);
    CHECK(prompt_widget_layer(widget)->y == 0);
    prompt_widget_free(widget);
    prompt_session_free(&session);
    screen_free(fx.screen);
}


static void
test_picklist(void)
{
    static const char *const names[] = {
        "main.c   /p/src/main.c", "Makefile   /p/Makefile", "notes.txt",
        "MAIN.h   /p/src/MAIN.h", "scratch"
    };
    char *lines[5];
    char *many[30];
    char text[30][16];
    struct fixture fx;
    struct picklist *list;
    struct layer *layer;
    const struct cell *cell;
    char row[100];
    size_t i;

    fixture_start(&fx);
    for (i = 0; i < 5; i++) {
        lines[i] = malloc(strlen(names[i]) + 1);
        CHECK(lines[i] != NULL);
        strcpy(lines[i], names[i]);
    }
    list = picklist_new("Buffers", lines, 5, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(list != NULL);
    layer = picklist_layer(list);
    CHECK(layer->surface->columns == 40 && layer->surface->rows == 7);
    CHECK(layer->x == 20 && layer->y == 8);
    layer_stack_push(&fx.stack, layer);
    CHECK(picklist_matches(list) == 5 && picklist_selected(list) == 0);

    /* The title, the filter line, the lines, and the chosen one marked. */
    row_of(&fx, 8, row, sizeof row);
    CHECK(strncmp(row + 20, " Buffers", 8) == 0);
    row_of(&fx, 9, row, sizeof row);
    CHECK(strncmp(row + 20, " Filter: _", 10) == 0);
    row_of(&fx, 10, row, sizeof row);
    CHECK(strncmp(row + 20, " main.c   /p/src/main.c", 23) == 0);
    cell = screen_cell(fx.screen, 25, 10);
    CHECK(cell != NULL && cell->bg == LAYER_SELECT_BG);
    cell = screen_cell(fx.screen, 25, 11);
    CHECK(cell != NULL && cell->bg == LAYER_MENU_BG);

    /* A person who keeps Alt down moves with Alt-Down and Alt-Up. */
    key_to(layer, "Alt-Down", "");
    CHECK(picklist_selected(list) == 1);
    key_to(layer, "Alt-Up", "");
    CHECK(picklist_selected(list) == 0);

    /* Letters narrow the list without regard to case; the choice is the
     * first match. */
    key_to(layer, "m", "m");
    key_to(layer, "A", "A");
    CHECK_TEXT(picklist_filter(list), "mA");
    CHECK(picklist_matches(list) == 3);
    CHECK(picklist_match_at(list, 0) == 1 && picklist_match_at(list, 1) == 2 &&
          picklist_match_at(list, 2) == 4 && picklist_match_at(list, 3) == 0);
    row_of(&fx, 9, row, sizeof row);
    CHECK(strncmp(row + 20, " Filter: mA_", 12) == 0);
    row_of(&fx, 11, row, sizeof row);
    CHECK(strncmp(row + 20, " Makefile", 9) == 0);
    row_of(&fx, 13, row, sizeof row);
    CHECK(row[20 + 1] == ' ' && row[20 + 5] == ' ');

    /* A filter which has a blank, and one which is a part of the file. */
    key_to(layer, "Backspace", "\b");
    key_to(layer, "Backspace", "\b");
    CHECK(picklist_matches(list) == 5);
    key_to(layer, "Backspace", "\b");
    CHECK(picklist_matches(list) == 5);
    key_to(layer, "space", " ");
    key_to(layer, "/", "/");
    key_to(layer, "p", "p");
    CHECK(picklist_matches(list) == 3);
    CHECK_TEXT(picklist_filter(list), " /p");
    key_to(layer, "Backspace", "\b");
    key_to(layer, "Backspace", "\b");
    key_to(layer, "Backspace", "\b");

    /* Keys with modifiers and keys which make no text do not type. */
    key_to(layer, "Ctrl-x", "\030");
    key_to(layer, "Alt-x", "x");
    key_to(layer, "F5", "");
    key_to(layer, "Tab", "\t");
    CHECK_TEXT(picklist_filter(list), "");

    /* Up, Down and the others stay inside the list; Enter takes the one
     * chosen, as its place in the lines given. */
    key_to(layer, "Up", "");
    CHECK(picklist_selected(list) == 0);
    key_to(layer, "Down", "");
    key_to(layer, "Down", "");
    CHECK(picklist_selected(list) == 2);
    key_to(layer, "End", "");
    CHECK(picklist_selected(list) == 4);
    key_to(layer, "Down", "");
    CHECK(picklist_selected(list) == 4);
    key_to(layer, "Home", "");
    CHECK(picklist_selected(list) == 0);
    key_to(layer, "PgDn", "");
    CHECK(picklist_selected(list) == 4);
    key_to(layer, "PgUp", "");
    CHECK(picklist_selected(list) == 0);
    key_to(layer, "m", "m");
    key_to(layer, "Down", "");
    key_to(layer, "Enter", "\r");
    CHECK(layer->finished == 1 && picklist_result(list) == 2);
    layer_stack_remove(&fx.stack, layer);
    picklist_free(list);

    /* Esc, Ctrl-G, Enter with no match, the window close and a click. */
    list = picklist_new("B", lines, 5, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    layer = picklist_layer(list);
    key_to(layer, "Esc", "\033");
    CHECK(layer->finished == 1 && picklist_result(list) == 0);
    picklist_free(list);
    list = picklist_new("B", lines, 5, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    layer = picklist_layer(list);
    key_to(layer, "Ctrl-g", "\007");
    CHECK(layer->finished == 1 && picklist_result(list) == 0);
    picklist_free(list);
    list = picklist_new("B", lines, 5, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    layer = picklist_layer(list);
    key_to(layer, "q", "q");
    key_to(layer, "q", "q");
    CHECK(picklist_matches(list) == 0 && picklist_selected(list) == 0);
    key_to(layer, "Down", "");
    key_to(layer, "Enter", "\r");
    CHECK(layer->finished == 1 && picklist_result(list) == 0);
    picklist_free(list);
    list = picklist_new("B", lines, 5, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    layer = picklist_layer(list);
    layer->ops->close(layer);
    CHECK(layer->finished == 1 && picklist_result(list) == 0);
    picklist_free(list);
    list = picklist_new("B", lines, 5, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    layer = picklist_layer(list);
    script_reset(&fx.script);
    {
        struct layer_event event;

        memset(&event, 0, sizeof event);
        event.type = LAYER_EVENT_MOUSE;
        event.action = LAYER_PRESS;
        event.button = 5;
        layer->ops->mouse(layer, &event);
        CHECK(picklist_selected(list) == 1);
        event.button = 4;
        layer->ops->mouse(layer, &event);
        CHECK(picklist_selected(list) == 0);
        event.button = 1;
        event.row = layer->y + 2 + 3;
        event.action = LAYER_RELEASE;
        layer->ops->mouse(layer, &event);
        CHECK(layer->finished == 0);
        event.action = LAYER_PRESS;
        layer->ops->mouse(layer, &event);
        CHECK(layer->finished == 1 && picklist_result(list) == 4);
    }
    picklist_free(list);

    /* The line which starts chosen. */
    list = picklist_new("B", lines, 5, 3, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(picklist_selected(list) == 2);
    picklist_free(list);
    list = picklist_new("B", lines, 5, 2, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(picklist_selected(list) == 1);
    key_to(picklist_layer(list), "Down", "");
    CHECK(picklist_selected(list) == 2);
    key_to(picklist_layer(list), "s", "s");
    CHECK(picklist_selected(list) == 0);
    picklist_free(list);
    list = picklist_new("B", lines, 5, 9, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(picklist_selected(list) == 0);
    picklist_free(list);

    /* A long list shows fifteen lines and scrolls with the choice. */
    for (i = 0; i < 30; i++) {
        snprintf(text[i], sizeof text[i], "item %02zu", i + 1);
        many[i] = text[i];
    }
    list = picklist_new("Long", many, 30, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    layer = picklist_layer(list);
    CHECK(layer->surface->rows == 17);
    layer_stack_push(&fx.stack, layer);
    key_to(layer, "End", "");
    CHECK(picklist_selected(list) == 29);
    row_of(&fx, layer->y + 16, row, sizeof row);
    CHECK(strncmp(row + layer->x, " item 30", 8) == 0);
    row_of(&fx, layer->y + 2, row, sizeof row);
    CHECK(strncmp(row + layer->x, " item 16", 8) == 0);
    cell = screen_cell(fx.screen, layer->x + 3, layer->y + 16);
    CHECK(cell != NULL && cell->bg == LAYER_SELECT_BG);
    key_to(layer, "PgUp", "");
    CHECK(picklist_selected(list) == 15);
    key_to(layer, "Home", "");
    for (i = 0; i < 15; i++) {
        key_to(layer, "Down", "");
    }
    CHECK(picklist_selected(list) == 15);
    row_of(&fx, layer->y + 2, row, sizeof row);
    CHECK(strncmp(row + layer->x, " item 02", 8) == 0);
    key_to(layer, "Home", "");
    row_of(&fx, layer->y + 2, row, sizeof row);
    CHECK(strncmp(row + layer->x, " item 01", 8) == 0);
    key_to(layer, "2", "2");
    key_to(layer, "9", "9");
    CHECK(picklist_matches(list) == 1);
    key_to(layer, "Enter", "\r");
    CHECK(picklist_result(list) == 29);
    layer_stack_remove(&fx.stack, layer);
    picklist_free(list);

    /* No lines at all, and a screen too small. */
    list = picklist_new("None", many, 0, 0, SCREEN_COLUMNS, SCREEN_ROWS);
    CHECK(list != NULL && picklist_matches(list) == 0);
    key_to(picklist_layer(list), "Enter", "\r");
    CHECK(picklist_result(list) == 0);
    picklist_free(list);
    CHECK(picklist_new("Small", many, 5, 0, 20, 2) == NULL);
    list = picklist_new("Small", many, 30, 0, 20, 6);
    CHECK(list != NULL && picklist_layer(list)->surface->rows == 6);
    CHECK(picklist_layer(list)->surface->columns == 20);
    picklist_free(list);
    for (i = 0; i < 5; i++) {
        free(lines[i]);
    }
    screen_free(fx.screen);
}


static void
test_status_name(void)
{
    char out[200];

    complete_status_name("main.c", "/home/me/src/main.c", "/home/me/src", out,
                         sizeof out);
    CHECK_TEXT(out, "main.c");
    complete_status_name("main.c", "/home/me/src/main.c", "/home/me/src/", out,
                         sizeof out);
    CHECK_TEXT(out, "main.c");
    complete_status_name("main.c", "/home/me/src/main.c", "/home/me", out,
                         sizeof out);
    CHECK_TEXT(out, "main.c  (/home/me/src)");
    complete_status_name("main.c", "src/main.c", "/home/me", out, sizeof out);
    CHECK_TEXT(out, "main.c  (/home/me/src)");
    complete_status_name("main.c", "main.c", "/home/me", out, sizeof out);
    CHECK_TEXT(out, "main.c");
    complete_status_name("x", "/x", "/", out, sizeof out);
    CHECK_TEXT(out, "x");
    complete_status_name("x", "/x", "/home", out, sizeof out);
    CHECK_TEXT(out, "x  (/)");
    complete_status_name("scratch", "", "/home", out, sizeof out);
    CHECK_TEXT(out, "scratch");
    complete_status_name("scratch", NULL, "/home", out, sizeof out);
    CHECK_TEXT(out, "scratch");
    complete_status_name("main.c", "/home/me/src/main.c", "/home/me", out, 12);
    CHECK_TEXT(out, "main.c  (/h");
}


static void
test_config_keys(void)
{
    struct config config;

    config_init(&config);
    CHECK(config_set(&config, "prompt::ignore_case", "true") == CONFIG_SET_OK);
    CHECK(config_bool(&config, "prompt::ignore_case", 0) == 1);
    CHECK(config_set(&config, "prompt::ignore_case", "maybe") != CONFIG_SET_OK);
    CHECK(config_set(&config, "window::show_dir", "true") == CONFIG_SET_OK);
    CHECK(config_bool(&config, "window::show_dir", 0) == 1);
    CHECK(config_bool(&config, "window.nothing", 7) == 7);
    config_free(&config);
}


/* The real editor with the macros. */

static struct editor editor;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog state;
static char dirs[EDITOR_DIRS][PATH_MAX];
static char message_text[EDITOR_MESSAGE];

static const char probe_source[] =
    "module probe {\n"
    "    string s1, s2;\n"
    "    int n1, n2;\n"
    "    int cwd_get(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        return inq_cwd(s1);\n"
    "    }\n"
    "    int cwd_set(string path)\n"
    "    {\n"
    "        return set_cwd(path);\n"
    "    }\n"
    "    int why(void)\n"
    "    {\n"
    "        s2 = \"\";\n"
    "        return inq_dir_error(s2);\n"
    "    }\n"
    "    int read(string how, string question, string initial)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        return prompt_read(question, \"probe\", how, initial, s1);\n"
    "    }\n"
    "    int make(string title, string file)\n"
    "    {\n"
    "        return create_buffer(title, file, 0);\n"
    "    }\n"
    "    int scrap(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        return inq_scrap_text(s1, n1);\n"
    "    }\n"
    "    int pick(int first)\n"
    "    {\n"
    "        list l;\n"
    "        l += \"a\";\n"
    "        l += \"b\";\n"
    "        l += \"c\";\n"
    "        return choice_filter(\"T\", l, first);\n"
    "    }\n"
    "    int found(string name)\n"
    "    {\n"
    "        return find_buffer(name);\n"
    "    }\n"
    "}\n";


static void
editor_start(void)
{
    struct macro_error error;

    CHECK(editor_init(&editor, 80, 24) == 0);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&state, &host);
    macro_dialog_install(&editor.macros, &state);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message_text, sizeof message_text) == 0);
    CHECK(macro_load_string(editor.engine, "probe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
}


static void
editor_stop(void)
{
    macro_dialog_free(&state);
    editor_free(&editor);
}


/* Run a macro command and give its int (or -999). */
static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999;

    memset(&result, 0, sizeof result);
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    } else if (result.type == MACRO_INT) {
        value = result.i;
    }
    macro_value_clear(&result);

    return value;
}


static const char *
probe_text(const char *name)
{
    char full[64];
    const struct macro_value *value;

    snprintf(full, sizeof full, "probe::%s", name);
    value = macro_variable(editor.engine, full);
    CHECK(value != NULL && value->s != NULL);

    return value != NULL && value->s != NULL ? value->s : "";
}


static void
test_cwd_primitives(void)
{
    char here[PATH_MAX];
    char want[PATH_MAX * 2];
    char command[PATH_MAX * 2];

    CHECK(getcwd(here, sizeof here) != NULL);
    CHECK(chdir(root) == 0);
    CHECK(run("probe::cwd_get") == 1);
    {
        char real[PATH_MAX];

        CHECK(getcwd(real, sizeof real) != NULL);
        CHECK_TEXT(probe_text("s1"), real);
    }

    /* Changing, relative to the current directory, and back. */
    CHECK(run("probe::cwd_set \"src\"") == 1);
    CHECK(run("probe::cwd_get") == 1);
    in_root(want, sizeof want, "src");
    CHECK(strcmp(probe_text("s1"), want) == 0 ||
          strstr(probe_text("s1"), "/src") != NULL);
    CHECK(run("probe::cwd_set \"..\"") == 1);
    CHECK(run("probe::cwd_get") == 1);
    CHECK(strcmp(probe_text("s1"), want) != 0);

    /* The tilde and variables are expanded. */
    CHECK(setenv("HOME", root, 1) == 0);
    CHECK(run("probe::cwd_set \"~/src\"") == 1);
    CHECK(run("probe::cwd_get") == 1);
    CHECK(strstr(probe_text("s1"), "/src") != NULL);
    CHECK(setenv("LMT_PATH_ROOT", root, 1) == 0);
    CHECK(run("probe::cwd_set \"$LMT_PATH_ROOT/empty\"") == 1);
    CHECK(run("probe::cwd_get") == 1);
    CHECK(strstr(probe_text("s1"), "/empty") != NULL);
    CHECK(run("probe::cwd_set \"${LMT_PATH_ROOT}\"") == 1);

    /* Refusals keep the reason. */
    CHECK(run("probe::cwd_set \"nonesuch\"") == 0);
    CHECK(run("probe::why") == 1);
    CHECK(strstr(probe_text("s2"), "nonesuch: No such file or directory") !=
          NULL);
    CHECK(run("probe::cwd_set \"alpha.txt\"") == 0);
    CHECK(run("probe::why") == 1);
    CHECK(strstr(probe_text("s2"), "Not a directory") != NULL);
    CHECK(run("probe::cwd_set \"\"") == 0);
    CHECK(run("probe::why") == 1);
    CHECK(strstr(probe_text("s2"), "No such file or directory") != NULL);
    CHECK(run("probe::cwd_set \"/\"") == 1);
    CHECK(run("probe::cwd_get") == 1);
    CHECK_TEXT(probe_text("s1"), "/");
    CHECK(run("probe::why") == 0);
    snprintf(command, sizeof command, "probe::cwd_set \"%s\"", root);
    CHECK(run(command) == 1);

    /* The directory is gone: inq_cwd fails with the reason. */
    tmp_mkdir("doomed");
    CHECK(run("probe::cwd_set \"doomed\"") == 1);
    in_root(want, sizeof want, "doomed");
    CHECK(rmdir(want) == 0);
    CHECK(run("probe::cwd_get") == 0);
    CHECK(run("probe::why") == 1);
    CHECK(strstr(probe_text("s2"), "No such file or directory") != NULL);
    CHECK(chdir(here) == 0);
    CHECK(chdir(root) == 0);
}


static void
test_cwd_keys(void)
{
    char want[PATH_MAX * 2];
    char real[PATH_MAX];

    CHECK(chdir(root) == 0);
    CHECK(getcwd(real, sizeof real) != NULL);

    /* Alt-slash shows the directory; twice in a row it also fills the
     * scrap. */
    CHECK(editor_key(&editor, "Alt-slash", "/", MOD_ALT) == 0);
    CHECK_TEXT(editor.message, real);
    CHECK(editor.message_is_error == 0);
    CHECK(editor_key(&editor, "Alt-slash", "/", MOD_ALT) == 0);
    CHECK(strstr(editor.message, "is in the scrap") != NULL);
    CHECK(run("probe::scrap") == 1);
    CHECK_TEXT(probe_text("s1"), real);
    {
        const struct macro_value *kind = macro_variable(editor.engine,
                                                        "probe::n1");

        CHECK(kind != NULL && kind->i == 1);
    }

    /* Ctrl-D changes it: the prompt starts with the directory, and the
     * name typed is added to it. */
    script_reset(&script);
    script_type(&script, "src");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-d", "\004", MOD_CTRL) == 0);
    CHECK(run("probe::cwd_get") == 1);
    in_root(want, sizeof want, "src");
    CHECK(strstr(probe_text("s1"), "/src") != NULL);
    CHECK(strstr(editor.message, "Directory is now") != NULL);
    CHECK(editor.message_is_error == 0);

    /* Tab completes directories only: "d" completes "deep/", and a slash
     * replaces the default so that an absolute name can be typed. */
    script_reset(&script);
    script_type(&script, "de");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-d", "\004", MOD_CTRL) == 0);
    CHECK(run("probe::cwd_get") == 1);
    CHECK(strstr(probe_text("s1"), "/src/deep") != NULL);
    script_reset(&script);
    script_type(&script, real);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-d", "\004", MOD_CTRL) == 0);
    CHECK(run("probe::cwd_get") == 1);
    CHECK_TEXT(probe_text("s1"), real);

    /* A name which is no directory is an error with the reason. */
    script_reset(&script);
    script_type(&script, "alpha.txt");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-d", "\004", MOD_CTRL) == 0);
    CHECK(editor.message_is_error == 1);
    CHECK(strstr(editor.message, "Not a directory") != NULL);
    CHECK(run("probe::cwd_get") == 1);
    CHECK_TEXT(probe_text("s1"), real);

    /* Esc and Ctrl-G leave it as it was. */
    script_reset(&script);
    script_type(&script, "src");
    script_key(&script, "Esc", "\033", 0);
    CHECK(editor_key(&editor, "Ctrl-d", "\004", MOD_CTRL) == 0);
    CHECK(editor.message_is_error == 1);
    CHECK_TEXT(editor.message, "Cancelled.");
    script_reset(&script);
    script_type(&script, "src");
    script_key(&script, "Ctrl-g", "\007", MOD_CTRL);
    CHECK(editor_key(&editor, "Ctrl-d", "\004", MOD_CTRL) == 0);
    CHECK_TEXT(editor.message, "Cancelled.");
    CHECK(run("probe::cwd_get") == 1);
    CHECK_TEXT(probe_text("s1"), real);
}


static void
test_prompt_kinds(void)
{
    char want[PATH_MAX * 2];

    CHECK(chdir(root) == 0);

    /* The completion "file" and "dir". */
    script_reset(&script);
    script_type(&script, "be");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::read \"file\" \"Pick: \" \"\"") == 1);
    in_root(want, sizeof want, "beta");
    CHECK_TEXT(probe_text("s1"), want);
    script_reset(&script);
    script_type(&script, "be");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::read \"dir\" \"Pick: \" \"\"") == 1);
    in_root(want, sizeof want, "be");
    CHECK_TEXT(probe_text("s1"), want);

    /* A question which asks for a directory completes directories even with
     * the completion "file". */
    script_reset(&script);
    script_type(&script, "be");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::read \"file\" \"Pick a directory: \" \"\"") == 1);
    CHECK_TEXT(probe_text("s1"), want);

    /* An initial text is kept as it is, with no current directory. */
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::read \"file\" \"Pick: \" \"given\"") == 1);
    CHECK_TEXT(probe_text("s1"), "given");

    /* The slash replaces the default; a tilde is expanded at Enter. */
    script_reset(&script);
    script_type(&script, "~/alpha.c");
    script_key(&script, "Enter", "\r", 0);
    CHECK(setenv("HOME", root, 1) == 0);
    CHECK(run("probe::read \"file\" \"Pick: \" \"\"") == 1);
    in_root(want, sizeof want, "alpha.c");
    CHECK_TEXT(probe_text("s1"), want);

    /* The case of the letters of file names comes from the configuration. */
    script_reset(&script);
    script_type(&script, "UP");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::read \"file\" \"Pick: \" \"\"") == 1);
    in_root(want, sizeof want, "UPPER.txt");
    CHECK_TEXT(probe_text("s1"), want);
    {
        struct session_env env;

        session_env_init(&env);
        CHECK(config_set(&env.config, "prompt::ignore_case", "true") ==
              CONFIG_SET_OK);
        macro_config_attach(&env);
        script_reset(&script);
        script_type(&script, "UP");
        script_key(&script, "Tab", "\t", 0);
        script_key(&script, "Enter", "\r", 0);
        CHECK(run("probe::read \"file\" \"Pick: \" \"\"") == 1);
        in_root(want, sizeof want, "UPPER");
        CHECK_TEXT(probe_text("s1"), want);
        macro_config_attach(NULL);
        session_env_free(&env);
    }

    /* The kind none has no default and no completion. */
    script_reset(&script);
    script_type(&script, "be");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::read \"none\" \"Pick: \" \"\"") == 1);
    CHECK_TEXT(probe_text("s1"), "be");

    /* A kind which is not known is an error of the macro. */
    {
        struct macro_value result;
        struct macro_error error;

        memset(&result, 0, sizeof result);
        CHECK(macro_execute(editor.engine, "probe::read \"x\" \"Q: \" \"\"",
                            &result, &error) != 0);
        CHECK(strstr(error.message, "relative, name or buffer") != NULL);
        macro_value_clear(&result);
    }
}


/* The name of the buffer which the editor shows. */
static const char *
shown_buffer(void)
{
    return editor.buffers.active->name;
}


static void
make_buffers(void)
{
    char command[PATH_MAX * 2];
    char path[PATH_MAX];
    size_t i;

    in_root(path, sizeof path, "src/main.c");
    snprintf(command, sizeof command, "probe::make \"main.c\" \"%s\"", path);
    CHECK(run(command) > 0);
    in_root(path, sizeof path, "src/util.c");
    snprintf(command, sizeof command, "probe::make \"util.c\" \"%s\"", path);
    CHECK(run(command) > 0);
    CHECK(run("probe::make \"notes\" \"\"") > 0);
    CHECK(run("probe::make \"two words\" \"\"") > 0);
    for (i = 0; i < 100; i++) {
        snprintf(command, sizeof command,
                 "probe::make \"module_%03zu.txt\" \"\"", i);
        CHECK(run(command) > 0);
    }
}


static void
test_switch(void)
{
    char first[256];

    make_buffers();

    /* A unique prefix; Enter switches the window to it. */
    script_reset(&script);
    script_type(&script, "not");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "notes");
    snprintf(first, sizeof first, "%s", "notes");

    /* An empty answer goes back to the buffer used before, and again. */
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK(strcmp(shown_buffer(), "notes") != 0);
    snprintf(first, sizeof first, "%s", shown_buffer());
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "notes");
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), first);

    /* A part of the name, with a blank, and a part of the path. */
    script_reset(&script);
    script_type(&script, "wor");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "two words");
    script_reset(&script);
    script_type(&script, "o w");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "two words");
    script_reset(&script);
    script_type(&script, "src/ut");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "util.c");

    /* Ambiguous: the first of the list (the buffer used last first, the
     * one shown now last), or the one chosen with Down. */
    script_reset(&script);
    script_type(&script, "module_05");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "module_059.txt");
    script_reset(&script);
    script_type(&script, "module_05");
    script_key(&script, "Down", "", 0);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "module_056.txt");

    /* Tab cannot add to "module_07": the list opens, and the choice from it
     * goes into the line. */
    script_reset(&script);
    script_type(&script, "module_07");
    script_key(&script, "Tab", "\t", 0);
    script_key(&script, "Down", "", 0);
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "module_078.txt");

    /* A name which is a file but no buffer: the question, n cancels. */
    script_reset(&script);
    script_type(&script, "alpha.c");
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "n", "n", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "module_078.txt");
    script_reset(&script);
    script_type(&script, "alpha.c");
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "y", "y", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "alpha.c");
    CHECK(editor.file.path != NULL && strstr(editor.file.path, "alpha.c") !=
          NULL);

    /* A name which is nothing: the question to create it. */
    script_reset(&script);
    script_type(&script, "brand new");
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "n", "n", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "alpha.c");
    CHECK(run("probe::found \"brand new\"") == 0);
    script_reset(&script);
    script_type(&script, "brand new");
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "y", "y", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "brand new");
    CHECK(run("probe::found \"brand new\"") > 0);

    /* A directory is no file to open: the question is to create it. */
    script_reset(&script);
    script_type(&script, "empty");
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "n", "n", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "brand new");
    CHECK(run("probe::found \"empty\"") == 0);

    /* Esc leaves it as it is. */
    script_reset(&script);
    script_type(&script, "not");
    script_key(&script, "Esc", "\033", 0);
    CHECK(editor_key(&editor, "Ctrl-b", "\002", MOD_CTRL) == 0);
    CHECK_TEXT(shown_buffer(), "brand new");

    /* The line which starts chosen in the filtered list. */
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::pick 3") == 3);
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::pick 1") == 1);
    script_reset(&script);
    script_type(&script, "b");
    script_key(&script, "Enter", "\r", 0);
    CHECK(run("probe::pick 3") == 2);
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    CHECK(run("probe::pick 2") == 0);

    /* The list of buffers (Alt-b) narrows as letters are typed. */
    script_reset(&script);
    script_type(&script, "module_091");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Alt-b", "b", MOD_ALT) == 0);
    CHECK_TEXT(shown_buffer(), "module_091.txt");
    script_reset(&script);
    script_type(&script, "UTIL");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Alt-b", "b", MOD_ALT) == 0);
    CHECK_TEXT(shown_buffer(), "util.c");
    script_reset(&script);
    script_type(&script, "MAIN.C");
    script_type(&script, "x");
    script_key(&script, "Backspace", "\b", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Alt-b", "b", MOD_ALT) == 0);
    CHECK_TEXT(shown_buffer(), "main.c");
    script_reset(&script);
    script_type(&script, "zzzz");
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Alt-b", "b", MOD_ALT) == 0);
    CHECK_TEXT(shown_buffer(), "main.c");
    script_reset(&script);
    script_type(&script, "notes");
    script_key(&script, "Esc", "\033", 0);
    CHECK(editor_key(&editor, "Alt-b", "b", MOD_ALT) == 0);
    CHECK_TEXT(shown_buffer(), "main.c");
    script_reset(&script);
    script_type(&script, "src");
    script_key(&script, "Down", "", 0);
    script_key(&script, "Enter", "\r", 0);
    CHECK(editor_key(&editor, "Alt-b", "b", MOD_ALT) == 0);
    CHECK(strcmp(shown_buffer(), "main.c") != 0);
    CHECK(editor.message_is_error == 0 ||
          strstr(editor.message, "Cancelled") != NULL);
}


int
main(void)
{
    char saved[PATH_MAX];

    if (tmp_make_root("bpath") != 0) {
        return 1;
    }
    CHECK(getcwd(saved, sizeof saved) != NULL);
    make_tree();
    CHECK(chdir(root) == 0);
    CHECK(getcwd(root, sizeof root) != NULL);
    CHECK(setenv("HOME", root, 1) == 0);

    test_file_session();
    test_default_text();
    test_enter_and_cancel();
    test_buffer_session();
    test_buffer_hundred();
    test_buffer_speed();
    test_widget_live_list();
    test_picklist();
    test_status_name();
    test_config_keys();
    editor_start();
    test_cwd_primitives();
    test_cwd_keys();
    test_prompt_kinds();
    test_switch();
    editor_stop();

    CHECK(chdir(saved) == 0);
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("test_path: %d checks failed\n", failures);

        return 1;
    }
    printf("test_path: all checks passed\n");

    return 0;
}
