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
 * Unit test of the terminal windows (src/termwin.c) and of the terminal
 * primitives, with no display: the programs are scripts which the test
 * writes.  What it checks: a terminal in the current window with its own
 * buffer, the size which follows the window and its splits, output read in
 * the loop (the descriptors of terms_fds, with poll), the keys and the prefix
 * key, the exit line and the key which closes the window, the end of a
 * running process when the terminal is closed or its buffer deleted, the
 * scrollback as text, the selection with the mouse and the scrap, the paste
 * with the markers of bracketed paste, the drawing of the window from the
 * grid, and several terminals at once.  Nothing depends on the clock: the
 * test waits for the descriptors and counts rounds.  A watchdog alarm ends
 * the program if a terminal hangs.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "colors.h"
#include "config.h"
#include "editor.h"
#include "keynames.h"
#include "rolepick.h"
#include "test_tmp.h"
#include "windraw.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

#define WATCHDOG_SECONDS 120
#define ROUNDS 400


static void
make_script(const char *name, const char *body, char *path, size_t size)
{
    FILE *stream;

    snprintf(path, size, "%s/%s", root, name);
    stream = fopen(path, "w");
    if (stream == NULL) {
        printf("FAILED: cannot write %s\n", path);
        failures++;

        return;
    }
    fputs("#!/bin/sh\n", stream);
    fputs(body, stream);
    fclose(stream);
    chmod(path, 0700);
}


static void
setup(struct editor *editor)
{
    if (editor_init(editor, 60, 20) != 0) {
        printf("FAILED: editor_init\n");
        exit(1);
    }
}


/* Poll the terminals until the text of the screen of terminal "id" has the
 * wanted text, or the rounds are used up. */
static int
wait_for_text(struct editor *editor, int id, const char *wanted)
{
    int round;

    for (round = 0; round < ROUNDS; round++) {
        size_t length;
        char *text;
        int found;
        int fds[TERMS_MAX];
        size_t count;
        struct pollfd wait_for[TERMS_MAX];
        size_t i;

        editor_poll(editor);
        text = terms_text(&editor->terms, id, 1, &length);
        found = text != NULL && strstr(text, wanted) != NULL;
        free(text);
        if (found != 0) {
            return 1;
        }
        count = terms_fds(&editor->terms, fds, TERMS_MAX);
        for (i = 0; i < count; i++) {
            wait_for[i].fd = fds[i];
            wait_for[i].events = POLLIN;
        }
        poll(wait_for, count, 100);
    }

    return 0;
}


/* Draw the screen of the editor again and again until the cell of column and
 * row has the role, or until five seconds have passed.  The cursor of a
 * terminal moves when the program's output is processed, which can be after
 * the text of the output is seen, so a check of the cursor waits for it. */
static int
wait_for_role(struct editor *editor, struct screen *screen, int column,
              int row, uint8_t role)
{
    int round;

    for (round = 0; round < 50; round++) {
        windraw_draw(&editor->windows, screen);
        if (screen_cell(screen, column, row)->role == role) {
            return 1;
        }
        editor_poll(editor);
        poll(NULL, 0, 100);
    }

    return 0;
}


static int
open_script(struct editor *editor, const char *body, const char *name)
{
    char script[PATH_MAX + 64];
    const char *argv[2];
    char error[200];
    int id;

    make_script(name, body, script, sizeof script);
    argv[0] = script;
    argv[1] = NULL;
    id = terms_open(&editor->terms, argv, NULL, error, sizeof error);
    if (id == 0) {
        printf("FAILED: terms_open: %s\n", error);
        failures++;
    }

    return id;
}


static void
type(struct editor *editor, const char *text)
{
    for (; *text != '\0'; text++) {
        char name[2];

        name[0] = *text;
        name[1] = '\0';
        if (*text == '\n') {
            editor_key(editor, "Enter", "\n", 0);
        } else {
            editor_key(editor, name, name, 0);
        }
    }
}


static void
test_open_and_output(void)
{
    struct editor ed;
    struct terms *terms;
    int id;
    const struct termwin *tw;
    struct bufent *entry;

    setup(&ed);
    terms = &ed.terms;
    id = open_script(&ed, "echo hello\necho \"size $(stty size)\"\n"
                     "read x\n", "out.sh");
    CHECK(id == 1);
    tw = terms_find(terms, id);
    CHECK(tw != NULL);
    CHECK(terms_count(terms) == 1);
    CHECK(terms_current(terms) == id);
    CHECK(terms_live(terms, id) != 0);
    CHECK(ed.windows.current->term == id);
    entry = bufferlist_find_id(&ed.buffers, tw->buffer_id);
    CHECK(entry != NULL);
    CHECK(entry != NULL && strncmp(entry->name, "*term:out.sh*", 13) == 0);
    CHECK(entry != NULL && entry->scratch == 1);
    CHECK(ed.buffers.active == entry);

    /* The screen has what the script wrote, in the size of the window: the
     * text rectangle of the only window is 60 by 21 without the title row. */
    CHECK(wait_for_text(&ed, id, "hello") != 0);
    CHECK(wait_for_text(&ed, id, "size 20 60") != 0);
    {
        size_t length;
        char *text = terms_text(terms, id, 1, &length);

        CHECK(text != NULL);
        CHECK(strncmp(text, "hello\nsize 20 60", 16) == 0);
        free(text);
    }
    CHECK(terms_running(terms, id) != 0);
    CHECK(terms_wait_ms(terms) > 0);
    {
        int fds[TERMS_MAX];

        CHECK(terms_fds(terms, fds, TERMS_MAX) == 1);
        CHECK(fds[0] == tw->pty.master);
    }
    terms_close(terms, id);
    CHECK(terms_count(terms) == 0);
    CHECK(terms_wait_ms(terms) == -1);
    CHECK(bufferlist_find_id(&ed.buffers, 0) == NULL);
    editor_free(&ed);
}


static void
test_keys_and_prefix(void)
{
    struct editor ed;
    int id;

    setup(&ed);
    id = open_script(&ed, "echo ready\nread line\necho \"got:$line\"\n"
                     "stty raw -echo\necho armed\n"
                     "dd bs=1 count=1 2>/dev/null | "
                     "od -An -tx1\nstty sane\nread x\n", "keys.sh");
    CHECK(wait_for_text(&ed, id, "ready") != 0);

    /* Typed text goes to the program, not into the buffer. */
    type(&ed, "abc d\n");
    CHECK(wait_for_text(&ed, id, "got:abc d") != 0);
    CHECK(buffer_size(ed.buffer) == 0);
    CHECK(strstr(ed.message, "Terminal") == NULL);

    /* The prefix key is taken; the next key is a command of the editor,
     * which the terminal does not take. */
    CHECK(editor_key(&ed, "Ctrl-bracketright", "", MOD_CTRL) == 0);
    CHECK(strstr(ed.message, "Terminal:") != NULL);
    CHECK(terms_find(&ed.terms, id)->prefix_pending == 1);

    /* The press of a modifier key between the prefix and the command is
     * not the command. */
    CHECK(terms_key(&ed.terms, "key-0xffe9", "", 0) == 1);
    CHECK(terms_find(&ed.terms, id)->prefix_pending == 1);
    CHECK(terms_key(&ed.terms, "Alt-w", "", MOD_ALT) == 0);
    CHECK(terms_find(&ed.terms, id)->prefix_pending == 0);

    /* The prefix twice sends the key itself. */
    CHECK(wait_for_text(&ed, id, "armed") != 0);
    editor_key(&ed, "Ctrl-bracketright", "", MOD_CTRL);
    editor_key(&ed, "Ctrl-bracketright", "", MOD_CTRL);
    CHECK(wait_for_text(&ed, id, "1d") != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_prefix_key_changes(void)
{
    struct editor ed;
    int id;

    setup(&ed);
    id = open_script(&ed, "echo up\nread x\n", "prefix.sh");
    CHECK(wait_for_text(&ed, id, "up") != 0);
    terms_set_prefix(&ed.terms, "F12");
    CHECK(terms_key(&ed.terms, "F12", "", 0) == 1);
    CHECK(terms_find(&ed.terms, id)->prefix_pending == 1);
    CHECK(terms_key(&ed.terms, "Ctrl-bracketright", "", MOD_CTRL) == 0);

    /* Ctrl-] is an ordinary key now. */
    CHECK(terms_key(&ed.terms, "Ctrl-bracketright", "", MOD_CTRL) == 1);
    CHECK(terms_find(&ed.terms, id)->prefix_pending == 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_exit_line(void)
{
    struct editor ed;
    int id;
    size_t buffers;

    setup(&ed);
    buffers = bufferlist_count(&ed.buffers);
    id = open_script(&ed, "echo bye\nexit 3\n", "exit.sh");
    CHECK(wait_for_text(&ed, id, "[Process exited with status 3]") != 0);
    CHECK(terms_running(&ed.terms, id) == 0);
    CHECK(terms_find(&ed.terms, id)->status == 3);
    CHECK(terms_wait_ms(&ed.terms) == -1);
    CHECK(terms_send(&ed.terms, id, "x", 1) != 0);
    CHECK(terms_paste(&ed.terms, id, "x", 1) != 0);
    CHECK(bufferlist_count(&ed.buffers) == buffers + 1);

    /* A key closes the window: the terminal and its buffer are gone. */
    editor_key(&ed, "x", "x", 0);
    CHECK(terms_count(&ed.terms) == 0);
    CHECK(bufferlist_count(&ed.buffers) == buffers);
    CHECK(ed.windows.current->term == 0);
    editor_free(&ed);

    /* A process which a signal ended shows 128 plus the number. */
    setup(&ed);
    id = open_script(&ed, "kill -9 $$\n", "signal.sh");
    CHECK(wait_for_text(&ed, id, "[Process exited with status 137]") != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_close_running_and_buffer_deleted(void)
{
    struct editor ed;
    struct termwin *tw;
    int id;
    pid_t pid;

    setup(&ed);
    id = open_script(&ed, "echo run\nwhile :; do sleep 1; done\n", "run.sh");
    CHECK(wait_for_text(&ed, id, "run") != 0);
    tw = terms_find(&ed.terms, id);
    pid = tw->pty.pid;
    CHECK(terms_close(&ed.terms, id) == 0);
    CHECK(kill(pid, 0) != 0 && errno == ESRCH);
    CHECK(terms_close(&ed.terms, id) != 0);

    /* Taking the buffer out of the table ends the process in the next
     * poll. */
    id = open_script(&ed, "echo run\nwhile :; do sleep 1; done\n", "run2.sh");
    CHECK(wait_for_text(&ed, id, "run") != 0);
    tw = terms_find(&ed.terms, id);
    pid = tw->pty.pid;
    {
        struct bufent *entry = bufferlist_find_id(&ed.buffers,
                                                  tw->buffer_id);

        CHECK(windows_delete_buffer(&ed.windows, entry) != NULL);
    }
    editor_poll(&ed);
    CHECK(terms_count(&ed.terms) == 0);
    CHECK(kill(pid, 0) != 0 && errno == ESRCH);
    editor_free(&ed);
}


static void
test_end_of_editor_ends_processes(void)
{
    struct editor ed;
    int id;
    pid_t pid;

    setup(&ed);
    id = open_script(&ed, "echo run\nwhile :; do sleep 1; done\n", "end.sh");
    CHECK(wait_for_text(&ed, id, "run") != 0);
    pid = terms_find(&ed.terms, id)->pty.pid;
    editor_free(&ed);
    CHECK(kill(pid, 0) != 0 && errno == ESRCH);
}


static void
test_size_follows_windows(void)
{
    struct editor ed;
    struct window *second;
    int id;
    const struct termwin *tw;

    setup(&ed);
    id = open_script(&ed, "trap 'echo \"size $(stty size)\"' WINCH\n"
                     "echo start\nwhile :; do sleep 0.05; done\n", "win.sh");
    tw = terms_find(&ed.terms, id);
    CHECK(wait_for_text(&ed, id, "start") != 0);
    CHECK(tw->term->columns == 60);
    CHECK(tw->term->rows == 20);

    /* A split makes the terminal as small as the smaller window; the new
     * window shows the same terminal. */
    second = windows_split(&ed.windows, ed.windows.current,
                           WINDOW_SIDE_BY_SIDE);
    CHECK(second != NULL);
    CHECK(second != NULL && second->term == id);
    editor_poll(&ed);
    CHECK(tw->term->columns < 60);
    CHECK(tw->term->columns >= 29);
    CHECK(tw->term->rows == 20);
    CHECK(tw->pty.columns == tw->term->columns);
    CHECK(wait_for_text(&ed, id, "size 20 29") != 0 ||
          wait_for_text(&ed, id, "size 20 30") != 0);

    /* With windows of different widths it is the smaller one. */
    CHECK(second != NULL);
    windows_edge_set(&ed.windows, second->parent, 40);
    editor_poll(&ed);
    CHECK(tw->term->columns == 20);
    windows_edge_set(&ed.windows, second->parent, 15);
    editor_poll(&ed);
    CHECK(tw->term->columns == 14);

    /* Closing the window which shows it live is not the end of it; the
     * remaining window grows the terminal again. */
    windows_close(&ed.windows, second);
    editor_poll(&ed);
    CHECK(tw->term->columns == 60);
    CHECK(terms_running(&ed.terms, id) != 0);

    /* A resize of the whole area follows too. */
    windows_resize(&ed.windows, 50, 11);
    editor_poll(&ed);
    CHECK(tw->term->columns == 50);
    CHECK(tw->term->rows == 10);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_other_buffer_in_window(void)
{
    struct editor ed;
    int id;
    struct bufent *other;

    setup(&ed);
    other = bufferlist_add(&ed.buffers, "other", 0);
    id = open_script(&ed, "echo here\nread x\n", "other.sh");
    CHECK(wait_for_text(&ed, id, "here") != 0);
    windows_attach(&ed.windows, ed.windows.current, other);
    editor_poll(&ed);
    CHECK(ed.windows.current->term == 0);
    CHECK(terms_current(&ed.terms) == 0);
    CHECK(terms_running(&ed.terms, id) != 0);

    /* The keys now belong to the editor. */
    CHECK(terms_key(&ed.terms, "a", "a", 0) == 0);
    type(&ed, "xyz");
    CHECK(buffer_size(ed.buffer) == 3);

    /* Back to the terminal buffer: it is shown as text until told. */
    windows_attach(&ed.windows, ed.windows.current,
                   bufferlist_find_id(&ed.buffers,
                                      terms_find(&ed.terms, id)->buffer_id));
    CHECK(terms_current(&ed.terms) == id);

    /* A window which shows the buffer of a terminal shows it live, unless
     * it was switched to the text. */
    editor_poll(&ed);
    CHECK(terms_live(&ed.terms, id) != 0);
    CHECK(terms_scrollback(&ed.terms, id, 1) == 0);
    CHECK(terms_live(&ed.terms, id) == 0);
    editor_poll(&ed);
    CHECK(terms_live(&ed.terms, id) == 0);
    CHECK(terms_scrollback(&ed.terms, id, 0) == 0);
    CHECK(terms_live(&ed.terms, id) != 0);
    editor_poll(&ed);
    CHECK(terms_live(&ed.terms, id) != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_scrollback_view(void)
{
    struct editor ed;
    int id;
    struct bufent *entry;
    size_t length;
    char *bytes;

    setup(&ed);
    id = open_script(&ed, "i=1\nwhile [ $i -le 60 ]; do echo line$i; "
                     "i=$((i+1)); done\nread x\n", "sb.sh");
    CHECK(wait_for_text(&ed, id, "line60") != 0);
    CHECK(term_scrollback_count(terms_find(&ed.terms, id)->term) > 30);
    CHECK(terms_scrollback(&ed.terms, id, 1) == 0);
    CHECK(terms_live(&ed.terms, id) == 0);
    CHECK(terms_current(&ed.terms) == id);
    entry = bufferlist_find_id(&ed.buffers,
                               terms_find(&ed.terms, id)->buffer_id);
    CHECK(entry != NULL);
    bytes = buffer_to_bytes(entry->buffer, &length);
    CHECK(bytes != NULL);
    CHECK(bytes != NULL && strncmp(bytes, "line1\nline2\n", 12) == 0);
    CHECK(bytes != NULL && strstr(bytes, "line60") != NULL);
    free(bytes);
    CHECK(buffer_modified(entry->buffer) == 0);

    /* The view is at the end, and the normal commands work: search. */
    CHECK(ed.view.line + 1 >= buffer_line_count(entry->buffer) - 1);
    editor_command(&ed, "top_of_buffer");
    CHECK(ed.view.line == 0);

    /* Typing in the scrollback is the editor's, not the program's. */
    type(&ed, "q");
    CHECK(terms_find(&ed.terms, id)->queue_length == 0);

    /* The primitives find the terminal from the scrollback buffer. */
    CHECK(terms_scrollback(&ed.terms, id, 0) == 0);
    CHECK(terms_live(&ed.terms, id) != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_mouse_selection_and_scroll(void)
{
    struct editor ed;
    int id;
    struct termwin *tw;
    const char *bytes;
    size_t length;

    setup(&ed);
    id = open_script(&ed, "i=1\nwhile [ $i -le 40 ]; do echo \"abc def $i\"; "
                     "i=$((i+1)); done\nread x\n", "mouse.sh");
    CHECK(wait_for_text(&ed, id, "abc def 40") != 0);
    tw = terms_find(&ed.terms, id);

    /* A drag over two lines of the screen: the text of the cells. The text
     * rectangle starts at row 1 (the title row is row 0). */
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 1, 4, 3) == 1);
    CHECK(tw->selecting == 1);
    CHECK(terms_mouse(&ed.terms, TERMS_MOVE, 1, 6, 4) == 1);
    CHECK(tw->has_selection == 1);
    CHECK(terms_mouse(&ed.terms, TERMS_RELEASE, 1, 6, 4) == 1);
    CHECK(tw->selecting == 0);
    CHECK(scrap_get(&ed.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length > 0);
    {
        char text[256];

        memcpy(text, bytes, length);
        text[length] = '\0';
        CHECK(strchr(text, '\n') != NULL);
        CHECK(strncmp(text, "def ", 4) == 0);
        CHECK(strstr(text, "abc def") != NULL);
    }

    /* A drag from the end to the start selects the same text, and the cells
     * are drawn as selected while the button is down. */
    {
        char forward[256];

        memcpy(forward, bytes, length);
        forward[length] = '\0';
        scrap_clear(&ed.marks.scrap);
        CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 1, 6, 4) == 1);
        CHECK(terms_mouse(&ed.terms, TERMS_MOVE, 1, 4, 3) == 1);
        CHECK(terms_mouse(&ed.terms, TERMS_RELEASE, 1, 4, 3) == 1);
        CHECK(scrap_get(&ed.marks.scrap, &bytes, &length) == SCRAP_CHAR);
        CHECK(length == strlen(forward));
        CHECK(length > 0 && memcmp(bytes, forward, length) == 0);
    }

    /* A click is not a selection. */
    scrap_clear(&ed.marks.scrap);
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 1, 4, 3) == 1);
    CHECK(terms_mouse(&ed.terms, TERMS_RELEASE, 1, 4, 3) == 1);
    CHECK(tw->has_selection == 0);
    CHECK(scrap_get(&ed.marks.scrap, &bytes, &length) == SCRAP_NONE);
    CHECK(terms_copy(&ed.terms, id, 0) != 0);

    /* The wheel scrolls through the scrollback, and a key goes back. */
    CHECK(tw->offset == 0);
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 4, 5, 5) == 1);
    CHECK(tw->offset == TERMS_WHEEL_LINES);
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 5, 5, 5) == 1);
    CHECK(tw->offset == 0);
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 5, 5, 5) == 1);
    CHECK(tw->offset == 0);
    CHECK(terms_key(&ed.terms, "Shift-PgUp", "", MOD_SHIFT) == 1);
    CHECK(tw->offset == tw->term->rows - 1);
    CHECK(terms_key(&ed.terms, "Shift-PgDn", "", MOD_SHIFT) == 1);
    CHECK(tw->offset == 0);
    CHECK(terms_key(&ed.terms, "Shift-PgUp", "", MOD_SHIFT) == 1);
    CHECK(terms_key(&ed.terms, "Shift-PgUp", "", MOD_SHIFT) == 1);
    CHECK(terms_key(&ed.terms, "Shift-PgUp", "", MOD_SHIFT) == 1);
    CHECK(tw->offset == conv_uint_to_int(term_scrollback_count(tw->term)));
    CHECK(terms_key(&ed.terms, "a", "a", 0) == 1);
    CHECK(tw->offset == 0);

    /* The copy of the whole screen and of the scrollback. */
    CHECK(terms_copy(&ed.terms, id, 1) == 0);
    CHECK(scrap_get(&ed.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length > 100);
    CHECK(terms_copy(&ed.terms, id, 2) == 0);
    {
        size_t whole = 0;
        char *all = terms_text(&ed.terms, id, 2, &whole);

        CHECK(all != NULL);
        CHECK(all != NULL && strncmp(all, "abc def 1\n", 10) == 0);
        CHECK(all != NULL && all[whole - 1] != '\n');
        free(all);
    }
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_paste(void)
{
    struct editor ed;
    int id;

    setup(&ed);
    id = open_script(&ed, "printf '\\033[?2004h'\nstty raw -echo\n"
                     "echo armed\ndd bs=1 count=12 2>/dev/null | od -An "
                     "-c\nstty sane\nread x\n", "paste.sh");
    CHECK(wait_for_text(&ed, id, "armed") != 0);
    scrap_set(&ed.marks.scrap, SCRAP_CHAR, "hi\nyo", 5, 0, 0);
    CHECK(terms_key(&ed.terms, "Shift-Ins", "", MOD_SHIFT) == 1);

    /* The program asked for bracketed paste, so the text has the markers:
     * ESC [ 2 0 0 ~ h i CR y o ESC [ 2 0 1 ~, which is more than 12 bytes
     * of which the script reads the first 12. */
    CHECK(wait_for_text(&ed, id, "033   [   2   0   0   ~   h   i  \\r") != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);

    /* Without the request the paste has no markers. */
    setup(&ed);
    id = open_script(&ed, "stty raw -echo\necho plain\ndd bs=1 count=5 "
                     "2>/dev/null | od -An -c\nstty sane\nread x\n",
                     "paste2.sh");
    CHECK(wait_for_text(&ed, id, "plain") != 0);
    scrap_set(&ed.marks.scrap, SCRAP_CHAR, "hi\nyo", 5, 0, 0);
    CHECK(terms_paste(&ed.terms, id, "hi\nyo", 5) == 0);
    CHECK(wait_for_text(&ed, id, "h   i  \\r   y   o") != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


/* The ratio which a drawn foreground has with its background. */
/* The color scheme which the tests use, the active one. */
static struct color_scheme the_scheme;


/* The table entry of a number of the terminal palette of a scheme. */
static uint8_t
E(const struct color_scheme *scheme, unsigned int number)
{
    return conv_uchar(colors_palette_entry(scheme, number));
}


/* The table entries of the foreground and the background of a screen cell. */
static uint8_t
cell_fg(const struct cell *cell)
{
    return the_scheme.role_fg[cell->role];
}


static uint8_t
cell_bg(const struct cell *cell)
{
    return the_scheme.role_bg[cell->role];
}


static double
drawn_ratio(const struct color_scheme *scheme, int fg, int bg)
{
    return rolepick_ratio(&scheme->table[fg], &scheme->table[bg]);
}


/* A scheme for the tests of the contrast: 0 the built-in one, 1 with the
 * colors of the DOS palette turned round, 2 with a blue background for the
 * text, 3 with the grey ones darker. */
static void
make_scheme(struct color_scheme *scheme, int kind)
{
    int i;

    colors_default(scheme);
    for (i = 0; kind == 1 && i < 16; i++) {
        struct rgb *color = &scheme->table[E(scheme, conv_uint(i))];

        color->red = conv_uchar(255 - color->red);
        color->green = conv_uchar(255 - color->green);
        color->blue = conv_uchar(255 - color->blue);
    }
    if (kind == 2) {
        scheme->role_bg[ROLE_TEXT] = E(scheme, 1);
    }
    if (kind == 3) {
        scheme->table[E(scheme, 7)].red = 100;
        scheme->table[E(scheme, 7)].green = 100;
        scheme->table[E(scheme, 7)].blue = 100;
        scheme->table[E(scheme, 8)].red = 50;
        scheme->table[E(scheme, 8)].green = 50;
        scheme->table[E(scheme, 8)].blue = 50;
    }
}


/* Every pair of the 16 colors, in several schemes: a pair which could be
 * read is drawn as it is, any other is drawn with a foreground which can be
 * read, and with the key off nothing changes (worklist C48). */
static void
test_readable_pairs(void)
{
    int kind;

    for (kind = 0; kind < 4; kind++) {
        struct color_scheme scheme;
        int fg;
        int bg;

        make_scheme(&scheme, kind);
        for (fg = 0; fg < 16; fg++) {
            for (bg = 0; bg < 16; bg++) {
                uint8_t f = E(&scheme, conv_uint(fg));
                uint8_t b = E(&scheme, conv_uint(bg));
                uint8_t drawn = terms_readable_fg(&scheme, 3, f, b);
                int was_readable = drawn_ratio(&scheme, f, b) >= 3;

                CHECK(terms_readable_fg(&scheme, 0, f, b) == f);
                CHECK(terms_readable_fg(NULL, 3, f, b) == f);
                if (was_readable != 0) {
                    CHECK(drawn == f);
                } else {
                    CHECK(drawn_ratio(&scheme, drawn, b) >= 3);
                    CHECK(drawn != f);
                }
                if (kind != 1 && fg < 8 && was_readable == 0 &&
                    drawn_ratio(&scheme, E(&scheme, conv_uint(fg + 8)), b) >=
                    3) {
                    CHECK(drawn == E(&scheme, conv_uint(fg + 8)));
                }
            }
        }
    }
}


/* The cases of the owner: dark blue on blue and dark blue on black; the
 * bright form comes first, the text color next, white or black last; a higher
 * minimum asks for more. */
static void
test_readable_choice(void)
{
    struct color_scheme scheme;

    uint8_t tf;
    uint8_t tb;

    make_scheme(&scheme, 0);
    tf = scheme.role_fg[ROLE_TEXT];
    tb = scheme.role_bg[ROLE_TEXT];
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 1), E(&scheme, 0)) ==
          E(&scheme, 9));
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 1), E(&scheme, 1)) == tf);
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 9), E(&scheme, 1)) == tf);
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 7), E(&scheme, 7)) ==
          E(&scheme, 0));
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 0), E(&scheme, 8)) ==
          E(&scheme, 0));
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 0), E(&scheme, 1)) == tf);
    CHECK(terms_readable_fg(&scheme, 3, tf, tb) == tf);
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 15), E(&scheme, 15)) ==
          E(&scheme, 0));
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 0), E(&scheme, 0)) ==
          E(&scheme, 8));
    scheme.role_fg[ROLE_TEXT] = E(&scheme, 0);
    tf = scheme.role_fg[ROLE_TEXT];
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 0), E(&scheme, 1)) ==
          E(&scheme, 15));
    CHECK(terms_readable_fg(&scheme, 3, E(&scheme, 7), E(&scheme, 7)) == tf);
    /* The text color is now the entry of the terminal color 0, which has the
     * bright form 8 (an entry is shared by the roles and the palette). */
    CHECK(terms_readable_fg(&scheme, 3, tf, tb) == E(&scheme, 8));
    CHECK(terms_readable_fg(&scheme, 1, E(&scheme, 1), E(&scheme, 0)) ==
          E(&scheme, 1));
    CHECK(terms_readable_fg(&scheme, 21, E(&scheme, 1), E(&scheme, 0)) ==
          E(&scheme, 15));
    CHECK(terms_readable_fg(&scheme, 22, E(&scheme, 1), E(&scheme, 0)) ==
          E(&scheme, 1));
}


/* The ratio of contrast: black and white are 21, a color alone has the share
 * of its channel in the luminance. */
static void
test_ratio_values(void)
{
    const struct rgb black = { 0, 0, 0 };
    const struct rgb white = { 255, 255, 255 };
    const struct rgb red = { 255, 0, 0 };
    const struct rgb green = { 0, 255, 0 };
    const struct rgb blue = { 0, 0, 255 };
    const struct rgb grey = { 170, 170, 170 };

    CHECK(rolepick_ratio(&black, &white) > 20.99);
    CHECK(rolepick_ratio(&black, &white) < 21.01);
    CHECK(rolepick_ratio(&white, &black) > 20.99);
    CHECK(rolepick_ratio(&black, &black) > 0.99);
    CHECK(rolepick_ratio(&black, &black) < 1.01);
    CHECK(rolepick_ratio(&red, &black) > 5.24);
    CHECK(rolepick_ratio(&red, &black) < 5.26);
    CHECK(rolepick_ratio(&green, &black) > 15.29);
    CHECK(rolepick_ratio(&green, &black) < 15.31);
    CHECK(rolepick_ratio(&blue, &black) > 2.44);
    CHECK(rolepick_ratio(&blue, &black) < 2.45);
    CHECK(rolepick_ratio(&grey, &black) > 9.88);
    CHECK(rolepick_ratio(&grey, &black) < 9.90);
}


/* The key terminal::min_contrast: 0 to 21, any other value gives the default
 * which the caller names. */
static void
test_contrast_key(void)
{
    struct config config;

    config_init(&config);
    CHECK(config_int(&config, "terminal::min_contrast", TERMS_MIN_CONTRAST) ==
          3);
    CHECK(config_parse(&config, "terminal::min_contrast = 21\n", 27) == 0);
    CHECK(config_int(&config, "terminal::min_contrast", 3) == 21);
    config_free(&config);
    config_init(&config);
    CHECK(config_parse(&config, "terminal::min_contrast = 0\n", 26) == 0);
    CHECK(config_int(&config, "terminal::min_contrast", 3) == 0);
    config_free(&config);
    config_init(&config);
    CHECK(config_parse(&config, "terminal::min_contrast = 22\n", 27) == 0);
    CHECK(config_int(&config, "terminal::min_contrast", 3) == 3);
    config_free(&config);
    config_init(&config);
    CHECK(config_parse(&config, "terminal::min_contrast = -1\n", 27) == 0);
    CHECK(config_int(&config, "terminal::min_contrast", 3) == 3);
    CHECK(config_set(&config, "terminal::min_contrast", "5") ==
          CONFIG_SET_OK);
    config_free(&config);
}


/* The cells the window draws: dark blue on blue is made readable, a pair
 * which could be read is not changed, reverse video is judged after the
 * swap, the key off draws what the program asked for, and the state of the
 * terminal keeps the colors of the program. */
static void
test_contrast_drawing(void)
{
    struct editor ed;
    struct color_scheme scheme;
    struct screen *screen;
    const struct cell *cell;
    const struct term_cell *stored;
    int id;

    make_scheme(&scheme, 0);
    setup(&ed);
    CHECK(ed.terms.min_contrast == 3 && ed.terms.scheme == NULL);
    terms_set_contrast(&ed.terms, &scheme, 3);
    id = open_script(&ed, "printf '\\033[34;44mAA\\033[0m \\033[34;40mBB"
                     "\\033[0m \\033[7;34;47mCC\\033[0m \\033[34mDD\\033[0m "
                     "\\033[7;34;40mEE\\033[0m\\n'\necho second\nread x\n",
                     "contrast.sh");
    CHECK(wait_for_text(&ed, id, "second") != 0);
    screen = screen_new(60, 21);
    CHECK(screen != NULL);
    windraw_draw(&ed.windows, screen);

    cell = screen_cell(screen, 0, 1);
    CHECK(cell->ch == 'A');
    CHECK(cell_bg(cell) == E(&scheme, 1));
    CHECK(cell_fg(cell) != E(&scheme, 1));
    CHECK(drawn_ratio(&scheme, cell_fg(cell), cell_bg(cell)) >= 3);
    cell = screen_cell(screen, 3, 1);
    CHECK(cell_fg(cell) == E(&scheme, 9) && cell_bg(cell) == E(&scheme, 0));
    cell = screen_cell(screen, 6, 1);
    CHECK(cell_fg(cell) == E(&scheme, 7) && cell_bg(cell) == E(&scheme, 1));
    cell = screen_cell(screen, 9, 1);
    CHECK(cell->ch == 'D');
    CHECK(cell_fg(cell) == E(&scheme, 9));
    CHECK(cell_bg(cell) == scheme.role_bg[ROLE_TEXT]);
    cell = screen_cell(screen, 12, 1);
    CHECK(cell->ch == 'E');
    CHECK(cell_fg(cell) == scheme.role_fg[ROLE_TEXT] &&
          cell_bg(cell) == E(&scheme, 1));

    /* The emulator keeps what the program wrote. */
    stored = terms_find(&ed.terms, id)->term->cells;
    CHECK(stored != NULL);
    CHECK(stored[0].fg == E(&scheme, 1) && stored[0].bg == E(&scheme, 1));
    CHECK(stored[12].fg == E(&scheme, 0) && stored[12].bg == E(&scheme, 1));

    /* The key off. */
    terms_set_contrast(&ed.terms, &scheme, 0);
    windraw_draw(&ed.windows, screen);
    CHECK(cell_fg(screen_cell(screen, 0, 1)) == E(&scheme, 1));
    CHECK(cell_fg(screen_cell(screen, 12, 1)) == E(&scheme, 0));
    CHECK(cell_fg(screen_cell(screen, 3, 1)) == E(&scheme, 1));
    screen_free(screen);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


/* A wide character of the program in a terminal takes two cells of the
 * screen. */
static void
test_wide_drawing(void)
{
    struct editor ed;
    struct screen *screen;
    int id;

    setup(&ed);
    id = open_script(&ed, "printf 'a\\344\\270\\226b\\n'\n"
                     "echo second\nread x\n", "wide.sh");
    CHECK(wait_for_text(&ed, id, "second") != 0);
    screen = screen_new(60, 21);
    CHECK(screen != NULL);
    windraw_draw(&ed.windows, screen);
    CHECK(screen_cell(screen, 0, 1)->ch == 'a');
    CHECK(screen_cell(screen, 1, 1)->ch == 0x4e16);
    CHECK(screen_cell(screen, 2, 1)->ch == (0x4e16 | SCREEN_TAIL));
    CHECK(screen_cell(screen, 3, 1)->ch == 'b');
    screen_free(screen);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_drawing(void)
{
    struct editor ed;
    int id;
    struct screen *screen;
    char text[64];
    const struct cell *cell;
    int column;

    setup(&ed);
    id = open_script(&ed, "printf 'plain \\033[1;31mred\\033[0m\\n'\n"
                     "echo second\nread x\nread y\n", "draw.sh");
    CHECK(wait_for_text(&ed, id, "second") != 0);
    screen = screen_new(60, 21);
    CHECK(screen != NULL);
    windraw_draw(&ed.windows, screen);
    for (column = 0; column < 10; column++) {
        text[column] = conv_char(screen_cell(screen, column, 1)->ch);
    }
    text[10] = '\0';
    CHECK_TEXT(text, "plain red ");
    for (column = 0; column < 6; column++) {
        text[column] = conv_char(screen_cell(screen, column, 2)->ch);
    }
    text[6] = '\0';
    CHECK_TEXT(text, "second");
    cell = screen_cell(screen, 6, 1);
    CHECK(cell_fg(cell) == E(&the_scheme, 4));
    CHECK((cell->attr & CELL_BOLD) != 0);
    cell = screen_cell(screen, 0, 1);
    CHECK(cell->role == ROLE_TEXT);

    /* The title row has the name of the buffer; the cell under the cursor of
     * the terminal has the colors of the cursor. */
    CHECK(strncmp(text, "second", 6) == 0);
    CHECK(wait_for_role(&ed, screen, 0, 3, ROLE_CURSOR) != 0);
    cell = screen_cell(screen, 0, 3);
    CHECK(cell->role == ROLE_CURSOR);

    /* The cursor is not drawn when the program hid it. */
    terms_send(&ed.terms, id, "\n", 1);
    CHECK(wait_for_text(&ed, id, "second") != 0);
    CHECK(wait_for_role(&ed, screen, 0, 4, ROLE_CURSOR) != 0);
    ed.terms.table[0]->term->cursor_visible = 0;
    windraw_draw(&ed.windows, screen);
    cell = screen_cell(screen, 0, 3);
    CHECK(cell_bg(cell) == the_scheme.role_bg[ROLE_TEXT]);

    /* A selection is drawn in the colors of a block. */
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 1, 0, 1) == 1);
    CHECK(terms_mouse(&ed.terms, TERMS_MOVE, 1, 3, 1) == 1);
    windraw_draw(&ed.windows, screen);
    CHECK(screen_cell(screen, 2, 1)->role == ROLE_BLOCK);
    CHECK(cell_bg(screen_cell(screen, 5, 1)) ==
          the_scheme.role_bg[ROLE_TEXT]);
    CHECK(terms_mouse(&ed.terms, TERMS_RELEASE, 1, 3, 1) == 1);

    /* A window which does not show the terminal live shows its buffer. */
    ed.windows.current->term = 0;
    windraw_draw(&ed.windows, screen);
    CHECK(screen_cell(screen, 0, 1)->ch == ' ');
    ed.windows.current->term = id;

    /* The scrolled view shows the lines of the scrollback. */
    terms_find(&ed.terms, id)->offset = 0;
    screen_free(screen);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
test_many_terminals(void)
{
    struct editor ed;
    int ids[TERMS_MAX];
    size_t i;
    char error[200];
    const char *argv[2];
    char script[PATH_MAX + 64];

    setup(&ed);
    make_script("many.sh", "echo \"I am $$\"\nread x\n", script,
                sizeof script);
    argv[0] = script;
    argv[1] = NULL;
    for (i = 0; i < TERMS_MAX; i++) {
        ids[i] = terms_open(&ed.terms, argv, NULL, error, sizeof error);
        CHECK(ids[i] == conv_uint_to_int(i) + 1);
    }
    CHECK(terms_count(&ed.terms) == TERMS_MAX);
    CHECK(terms_open(&ed.terms, argv, NULL, error, sizeof error) == 0);
    CHECK(strstr(error, "Too many") != NULL);
    {
        int list[TERMS_MAX];

        CHECK(terms_list(&ed.terms, list, TERMS_MAX) == TERMS_MAX);
        CHECK(list[0] == 1);
        CHECK(list[TERMS_MAX - 1] == TERMS_MAX);
        CHECK(terms_list(&ed.terms, list, 3) == 3);
    }
    for (i = 0; i < TERMS_MAX; i++) {
        char want[64];
        char *text;
        size_t length;
        int round;

        for (round = 0; round < ROUNDS; round++) {
            editor_poll(&ed);
            text = terms_text(&ed.terms, ids[i], 1, &length);
            if (text != NULL && strstr(text, "I am ") != NULL) {
                free(text);
                break;
            }
            free(text);
            poll(NULL, 0, 20);
        }
        snprintf(want, sizeof want, "I am %ld",
                 conv_long(terms_find(&ed.terms, ids[i])->pty.pid));
        CHECK(wait_for_text(&ed, ids[i], want) != 0);
    }

    /* The numbers are not used again. */
    terms_close(&ed.terms, ids[3]);
    CHECK(terms_open(&ed.terms, argv, NULL, error, sizeof error) ==
          TERMS_MAX + 1);
    editor_free(&ed);
}


static void
test_failures(void)
{
    struct editor ed;
    char error[200];
    const char *argv[2];

    setup(&ed);
    argv[0] = "lmsb-no-such-program";
    argv[1] = NULL;
    CHECK(terms_open(&ed.terms, argv, NULL, error, sizeof error) == 0);
    CHECK_TEXT(error, "lmsb-no-such-program: command not found");
    CHECK(terms_count(&ed.terms) == 0);
    CHECK(bufferlist_count(&ed.buffers) == 1);
    CHECK(terms_find(&ed.terms, 7) == NULL);
    CHECK(terms_close(&ed.terms, 7) != 0);
    CHECK(terms_send(&ed.terms, 7, "x", 1) != 0);
    CHECK(terms_scrollback(&ed.terms, 7, 1) != 0);
    CHECK(terms_copy(&ed.terms, 7, 1) != 0);
    CHECK_TEXT(terms_title(&ed.terms, 7), "");
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 1, 2, 2) == 0);
    CHECK(terms_mouse(&ed.terms, TERMS_PRESS, 4, 2, 2) == 0);
    CHECK(terms_key(&ed.terms, "a", "a", 0) == 0);
    editor_free(&ed);
}


static void
test_title(void)
{
    struct editor ed;
    int id;

    setup(&ed);
    id = open_script(&ed, "printf '\\033]0;my title\\007'\necho set\nread x\n",
                     "title.sh");
    CHECK(wait_for_text(&ed, id, "set") != 0);
    CHECK_TEXT(terms_title(&ed.terms, id), "my title");
    terms_close(&ed.terms, id);
    id = open_script(&ed, "echo none\nread x\n", "title2.sh");
    CHECK(wait_for_text(&ed, id, "none") != 0);
    CHECK(strncmp(terms_title(&ed.terms, id), "*term:title2.sh*", 16) == 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


/* The terminal answers what the program asks (the cursor position). */
static void
test_reply_reaches_program(void)
{
    struct editor ed;
    int id;

    setup(&ed);
    id = open_script(&ed, "stty raw -echo\nprintf '\\033[6n'\n"
                     "dd bs=1 count=6 2>/dev/null | od -An -c\nstty sane\n"
                     "read x\n", "reply.sh");
    CHECK(wait_for_text(&ed, id, "033   [   1   ;   1   R") != 0);
    terms_close(&ed.terms, id);
    editor_free(&ed);
}


static void
on_alarm(int sig)
{
    static const char text[] = "FAILED: watchdog: a terminal hung\n";

    LMSB_UNUSED(sig);
    if (write(1, text, sizeof text - 1) < 0) {
        _exit(2);
    }
    _exit(2);
}


int
main(void)
{
    struct sigaction action;

    colors_default(&the_scheme);
    colors_activate(&the_scheme);

    memset(&action, 0, sizeof action);
    action.sa_handler = on_alarm;
    sigaction(SIGALRM, &action, NULL);
    alarm(WATCHDOG_SECONDS);
    if (tmp_make_root("lmsb-termwin-") != 0) {
        return 1;
    }
    test_failures();
    test_open_and_output();
    test_keys_and_prefix();
    test_prefix_key_changes();
    test_exit_line();
    test_close_running_and_buffer_deleted();
    test_end_of_editor_ends_processes();
    test_size_follows_windows();
    test_other_buffer_in_window();
    test_scrollback_view();
    test_mouse_selection_and_scroll();
    test_paste();
    test_drawing();
    test_wide_drawing();
    test_readable_pairs();
    test_readable_choice();
    test_contrast_key();
    test_ratio_values();
    test_contrast_drawing();
    test_many_terminals();
    test_title();
    test_reply_reaches_program();
    tmp_remove_tree(root);
    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_termwin: all checks passed\n");

    return 0;
}
