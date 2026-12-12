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
 * Unit test of the mouse (src/mouse.c, src/mouse_text.c and
 * src/macro_mouse.c): the count of clicks with times which the test gives,
 * the key names, the state machine, the marks which clicks and drags make
 * (stream, column, word, line, Shift), tabs and wide cells, drags beyond the
 * window, the PRIMARY and CLIPBOARD selections through fake hooks, windows and
 * edges, assigned mouse keys and the primitives.  No display is needed and no
 * test depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "editor.h"
#include "events.h"
#include "macro_dialog.h"
#include "mouse_text.h"
#include "scrap.h"
#include "conv.h"
#include "unused.h"

#include <stdlib.h>
#include <string.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

#define COLUMNS 80
#define ROWS 25

static struct editor editor;

/* The fake selections. */
static char owned[2][256];
static int own_count[2];
static char offered[2][256];
static int fetch_ok[2];

static const char *const probe_module =
    "module mt {\n"
    "    void setup(void)\n"
    "    {\n"
    "        assign_to_key(\"<Wheel-up>\", \"mt::wheel\");\n"
    "        assign_to_key(\"<Shift-Double-1>\", \"mt::shift_double\");\n"
    "        assign_to_key(\"<Drag-3>\", \"mt::drag3\");\n"
    "        assign_to_key(\"<Alt-Mouse-2>\", \"mt::alt_two\");\n"
    "    }\n"
    "\n"
    "    void note(string tag)\n"
    "    {\n"
    "        int c, r, b, n, m;\n"
    "        string text;\n"
    "\n"
    "        inq_mouse(c, r, b, n, m);\n"
    "        sprintf(text, \"%s%d,%d,%d,%d,%d;\", tag, c, r, b, n, m);\n"
    "        insert(text);\n"
    "    }\n"
    "\n"
    "    void wheel(void) { note(\"W\"); }\n"
    "    void shift_double(void) { note(\"S\"); }\n"
    "    void drag3(void) { note(\"D\"); }\n"
    "    void alt_two(void) { note(\"A\"); }\n"
    "\n"
    "    void local_click(void) { note(\"L\"); }\n"
    "\n"
    "    void local_setup(void)\n"
    "    {\n"
    "        int map = new_keyboard();\n"
    "\n"
    "        keyboard_push(map);\n"
    "        assign_to_key(\"<Mouse-1>\", \"mt::local_click\");\n"
    "        assign_to_key(\"<Double-1>\", \"mt::local_click\");\n"
    "        keyboard_pop(0);\n"
    "        set_buffer_keyboard(map);\n"
    "    }\n"
    "\n"
    "    void area(void)\n"
    "    {\n"
    "        int line, column;\n"
    "        string text;\n"
    "        int a = inq_mouse_text(line, column);\n"
    "\n"
    "        sprintf(text, \"a%d:%d,%d;\", a, line, column);\n"
    "        insert(text);\n"
    "    }\n"
    "\n"
    "    void state(void)\n"
    "    {\n"
    "        int d, g, c, r, n, m;\n"
    "        string text;\n"
    "        int held = inq_mouse_state(d, g, c, r, n, m);\n"
    "\n"
    "        sprintf(text, \"s%d:%d,%d,%d,%d,%d,%d;\", held, d, g, c, r,\n"
    "            n, m);\n"
    "        insert(text);\n"
    "    }\n"
    "\n"
    "    void defaults(void)\n"
    "    {\n"
    "        string text;\n"
    "        string many;\n"
    "        int n;\n"
    "\n"
    "        many = \"mouse::\";\n"
    "        n = 0;\n"
    "        while (n < 20) {\n"
    "            many = many + \"0123456789\" + \"0123456789\";\n"
    "            n = n + 1;\n"
    "        }\n"
    "        sprintf(text, \"e%d%d%d%d;\", mouse_default(0, \"x\"),\n"
    "                mouse_default(4, \"x\"), mouse_default(1, many),\n"
    "                mouse_default(1, \"\"));\n"
    "        insert(text);\n"
    "    }\n"
    "\n"
    "    void cell(void)\n"
    "    {\n"
    "        string text;\n"
    "\n"
    "        sprintf(text, \"c%d%d%d;\", mouse_cell(1, 1), mouse_cell(2, 3),\n"
    "                mouse_cell(0, 0));\n"
    "        insert(text);\n"
    "    }\n"
    "\n"
    "    void by_hand(void)\n"
    "    {\n"
    "        mouse::goto_here();\n"
    "        mouse::select_word();\n"
    "    }\n"
    "\n"
    "    void by_line(void)\n"
    "    {\n"
    "        mouse::goto_here();\n"
    "        drop_anchor(3);\n"
    "        mouse_set_made(1);\n"
    "        mouse_primary();\n"
    "    }\n"
    "\n"
    "    void by_drag(void) { mouse::drag_by(2); }\n"
    "    void by_drag_text(void)\n"
    "    {\n"
    "        int line;\n"
    "        int column;\n"
    "        string text;\n"
    "\n"
    "        mouse_drag_text(line, column);\n"
    "        sprintf(text, \"%d,%d;\", line, column);\n"
    "        insert(text);\n"
    "    }\n"
    "    void by_view_at(void)\n"
    "    {\n"
    "        int line;\n"
    "        int column;\n"
    "        string text;\n"
    "\n"
    "        mouse_view_at(2, 40);\n"
    "        inq_position(line, column);\n"
    "        sprintf(text, \"%d,%d;\", line, column);\n"
    "        insert(text);\n"
    "    }\n"
    "    void by_extend(void) { mouse::extend_here(); }\n"
    "    void by_paste(void) { mouse_paste(1); }\n"
    "    void by_bad(void) { insert(mouse_paste(5) ? \"y\" : \"n\"); }\n"
    "    void by_primary(void) { mouse_primary(); }\n"
    "    int seen_id;\n"
    "    int seen_term;\n"
    "    void note_here(void)\n"
    "    {\n"
    "        seen_id = inq_mouse_window();\n"
    "        seen_term = bool_to_int(window_terminal(seen_id));\n"
    "    }\n"
    "    int seen_edge;\n"
    "    int seen_title;\n"
    "    void note_edge(void)\n"
    "    {\n"
    "        seen_edge = mouse_edge_at();\n"
    "        seen_title = window_title_length(inq_mouse_window());\n"
    "    }\n"
    "    void seq_setup(void)\n"
    "    {\n"
    "        assign_to_key(\"<Ctrl-Alt-F10><Ctrl-Alt-F11>\", \"mt::seq\");\n"
    "    }\n"
    "    void seq(void) { insert(\"SEQ;\"); }\n"
    "}\n";


static void
fake_own(void *context, int which, const char *bytes, size_t length)
{
    LMSB_UNUSED(context);
    snprintf(owned[which], sizeof owned[which], "%.*s",
             conv_uint_to_int(length), bytes);
    own_count[which]++;
}


static int
fake_fetch(void *context, int which, char **bytes, size_t *length)
{
    LMSB_UNUSED(context);
    CHECK(which == MOUSE_PRIMARY || which == MOUSE_CLIPBOARD);
    if (which < 0 || which > 1 || fetch_ok[which] == 0) {
        return 1;
    }
    *bytes = malloc(strlen(offered[which]) + 1);
    CHECK(*bytes != NULL);
    memcpy(*bytes, offered[which], strlen(offered[which]) + 1);
    *length = strlen(offered[which]);

    return 0;
}


static void
start(const char *text)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    char message[EDITOR_MESSAGE];
    struct macro_error error;

    CHECK(editor_init(&editor, COLUMNS, ROWS - 1) == 0);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(macro_load_string(editor.engine, "mt.cb", probe_module,
                            strlen(probe_module), &error) == 0);
    windows_set_scrollbar(&editor.windows, 1);
    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
    view_goto(&editor.view, 0, 0);
    memset(owned, 0, sizeof owned);
    memset(own_count, 0, sizeof own_count);
    memset(offered, 0, sizeof offered);
    memset(fetch_ok, 0, sizeof fetch_ok);
    editor.mouse.hooks.own = fake_own;
    editor.mouse.hooks.fetch = fake_fetch;
}


static void
stop(void)
{
    editor_free(&editor);
}


/* The cell of the text at a line and column of the current window. */
static void
cell_of(size_t line, size_t column, int *x, int *y)
{
    int tx;
    int ty;
    int width;
    int height;

    windows_text_rect(&editor.windows, editor.windows.current, &tx, &ty,
                      &width, &height);
    *x = tx + conv_uint_to_int(column - editor.view.left);
    *y = ty + conv_uint_to_int(line - editor.view.top);
}


static int
send(enum mouse_action action, int button, int x, int y, int mods,
     int clicks)
{
    struct mouse_event event;

    memset(&event, 0, sizeof event);
    event.action = action;
    event.button = button;
    event.column = x;
    event.row = y;
    event.mods = mods;
    event.clicks = clicks;

    return mouse_handle(&editor, &event);
}


/* A press, optional moves and a release, in text places. */
static void
press_at(size_t line, size_t column, int button, int mods, int clicks)
{
    int x;
    int y;

    cell_of(line, column, &x, &y);
    send(MOUSE_PRESS, button, x, y, mods, clicks);
}


static void
move_to(size_t line, size_t column, int mods)
{
    int x;
    int y;

    cell_of(line, column, &x, &y);
    send(MOUSE_MOVE, 0, x, y, mods, 1);
}


static void
release_at(size_t line, size_t column, int button, int mods)
{
    int x;
    int y;

    cell_of(line, column, &x, &y);
    send(MOUSE_RELEASE, button, x, y, mods, 1);
}


/* The window whose title row was pressed, which the module mouse keeps. */
static int64_t
title_id_now(void)
{
    const struct macro_value *value = macro_variable(editor.engine,
                                                     "mouse::title_id");

    CHECK(value != NULL);

    return value != NULL ? value->i : -1;
}


/* The value of an int variable of the module mt, or -1. */
static int64_t
probe_int_now(const char *name)
{
    const struct macro_value *value = macro_variable(editor.engine, name);

    CHECK(value != NULL);

    return value != NULL ? value->i : -1;
}


/* The text of the mark, or "" with no mark; the kind is stored. */
static char marked_text[512];

static enum mark_kind
mark_now(void)
{
    struct mark_block block;
    char *bytes;
    size_t length;
    size_t width;

    marked_text[0] = '\0';
    if (marks_block(&editor.marks.marks, editor.view.line, editor.view.column,
                    &block) != 0) {
        return MARK_NONE;
    }
    if (scrap_extract(editor.buffer, &block, &bytes, &length, &width) != 0) {
        return MARK_NONE;
    }
    snprintf(marked_text, sizeof marked_text, "%.*s", conv_uint_to_int(length),
             bytes);
    free(bytes);

    return marks_kind(&editor.marks.marks);
}


static void
buffer_text(char *out, size_t size)
{
    size_t length = 0;
    char *got = buffer_to_bytes(editor.buffer, &length);

    snprintf(out, size, "%.*s", conv_uint_to_int(length), got);
    free(got);
}


/* ---- Clicks, names and the state machine ---- */

static void
test_clicks(void)
{
    struct mouse_clicks clicks;

    memset(&clicks, 0, sizeof clicks);
    CHECK(mouse_click_count(&clicks, 1, 5, 5, 1000, 400) == 1);
    CHECK(mouse_click_count(&clicks, 1, 5, 5, 1400, 400) == 2);
    CHECK(mouse_click_count(&clicks, 1, 5, 5, 1800, 400) == 3);

    /* The press after a triple click starts again. */
    CHECK(mouse_click_count(&clicks, 1, 5, 5, 1900, 400) == 1);
    CHECK(mouse_click_count(&clicks, 1, 5, 5, 2301, 400) == 1);
    CHECK(mouse_click_count(&clicks, 1, 5, 5, 2700, 400) == 2);

    /* Another cell, another button, or too long a wait starts again. */
    CHECK(mouse_click_count(&clicks, 1, 6, 5, 2800, 400) == 1);
    CHECK(mouse_click_count(&clicks, 1, 6, 6, 2900, 400) == 1);
    CHECK(mouse_click_count(&clicks, 2, 6, 6, 3000, 400) == 1);
    CHECK(mouse_click_count(&clicks, 2, 6, 6, 3401, 400) == 1);
    CHECK(mouse_click_count(&clicks, 2, 6, 6, 3401, 400) == 2);

    /* The window is a setting. */
    CHECK(mouse_click_count(&clicks, 3, 0, 0, 10000, 1000) == 1);
    CHECK(mouse_click_count(&clicks, 3, 0, 0, 10900, 1000) == 2);
    CHECK(mouse_click_count(&clicks, 3, 9, 0, 10950, 100) == 1);
    CHECK(mouse_click_count(&clicks, 3, 9, 0, 11051, 100) == 1);

    /* The time of the server wraps around at 2^32. */
    memset(&clicks, 0, sizeof clicks);
    CHECK(mouse_click_count(&clicks, 1, 1, 1, 0xfffffff0ul, 400) == 1);
    CHECK(mouse_click_count(&clicks, 1, 1, 1, 0x10ul, 400) == 2);
}


static void
test_wheel_lines(void)
{
    CHECK(mouse_wheel_lines() == 3);
    mouse_set_wheel_lines(5);
    CHECK(mouse_wheel_lines() == 5);
    mouse_set_wheel_lines(0);
    CHECK(mouse_wheel_lines() == 1);
    mouse_set_wheel_lines(-4);
    CHECK(mouse_wheel_lines() == 1);
    mouse_set_wheel_lines(20);
    CHECK(mouse_wheel_lines() == 20);
    mouse_set_wheel_lines(21);
    CHECK(mouse_wheel_lines() == 20);
    mouse_set_wheel_lines(1000);
    CHECK(mouse_wheel_lines() == 20);
    mouse_set_wheel_lines(3);
}


static void
test_names(void)
{
    char name[MOUSE_NAME];

    mouse_key_name(name, sizeof name, MOUSE_KIND_PRESS, 1, 0);
    CHECK_TEXT(name, "Mouse-1");
    mouse_key_name(name, sizeof name, MOUSE_KIND_DOUBLE, 2, MOD_SHIFT);
    CHECK_TEXT(name, "Shift-Double-2");
    mouse_key_name(name, sizeof name, MOUSE_KIND_TRIPLE, 3, MOD_CTRL);
    CHECK_TEXT(name, "Ctrl-Triple-3");
    mouse_key_name(name, sizeof name, MOUSE_KIND_DRAG, 1,
                   MOD_SHIFT | MOD_CTRL | MOD_ALT);
    CHECK_TEXT(name, "Shift-Ctrl-Alt-Drag-1");
    mouse_key_name(name, sizeof name, MOUSE_KIND_DRAG, 1, MOD_ALT);
    CHECK_TEXT(name, "Alt-Drag-1");
    mouse_key_name(name, sizeof name, MOUSE_KIND_WHEEL, 4, 0);
    CHECK_TEXT(name, "Wheel-up");
    mouse_key_name(name, sizeof name, MOUSE_KIND_WHEEL, 5, 0);
    CHECK_TEXT(name, "Wheel-down");
    mouse_key_name(name, sizeof name, MOUSE_KIND_WHEEL, 6, 0);
    CHECK_TEXT(name, "Wheel-left");
    mouse_key_name(name, sizeof name, MOUSE_KIND_WHEEL, 7, MOD_CTRL);
    CHECK_TEXT(name, "Ctrl-Wheel-right");

    /* Buttons which have no name. */
    mouse_key_name(name, sizeof name, MOUSE_KIND_PRESS, 0, 0);
    CHECK_TEXT(name, "");
    mouse_key_name(name, sizeof name, MOUSE_KIND_PRESS, 4, 0);
    CHECK_TEXT(name, "");
    mouse_key_name(name, sizeof name, MOUSE_KIND_WHEEL, 3, 0);
    CHECK_TEXT(name, "");
    mouse_key_name(name, 5, MOUSE_KIND_DRAG, 1, MOD_CTRL);
    CHECK_TEXT(name, "Ctrl");
}


static struct mouse_event
event_of(enum mouse_action action, int button, int column, int row, int mods,
         int clicks)
{
    struct mouse_event event;

    memset(&event, 0, sizeof event);
    event.action = action;
    event.button = button;
    event.column = column;
    event.row = row;
    event.mods = mods;
    event.clicks = clicks;

    return event;
}


static void
test_config_keys(void)
{
    struct config config;

    config_init(&config);
    CHECK(config_key_known("mouse::enable") != 0);
    CHECK(config_key_known("mouse::double_click_ms") != 0);
    CHECK(config_set(&config, "mouse::double_click_ms", "99") !=
          CONFIG_SET_OK);
    CHECK(config_set(&config, "mouse::double_click_ms", "2001") !=
          CONFIG_SET_OK);
    CHECK(config_set(&config, "mouse::double_click_ms", "1500") ==
          CONFIG_SET_OK);
    CHECK(config_int(&config, "mouse::double_click_ms", 400) == 1500);
    CHECK(config_set(&config, "mouse::double_click_ms", "100") ==
          CONFIG_SET_OK);
    CHECK(config_set(&config, "mouse::double_click_ms", "2000") ==
          CONFIG_SET_OK);
    CHECK(config_bool(&config, "mouse::enable", 1) == 1);
    CHECK(config_set(&config, "mouse::enable", "false") == CONFIG_SET_OK);
    CHECK(config_bool(&config, "mouse::enable", 1) == 0);
    CHECK(config_set(&config, "mouse::enable", "maybe") != CONFIG_SET_OK);
    config_free(&config);
}


static void
test_machine(void)
{
    struct mouse mouse;
    struct mouse_step step;
    struct mouse_event event;

    mouse_init(&mouse);

    /* A move with no button held is nothing. */
    event = event_of(MOUSE_MOVE, 0, 3, 3, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    CHECK(mouse.seen == 0);

    /* Press, move inside the cell, move to another cell, release. */
    event = event_of(MOUSE_PRESS, 1, 3, 4, MOD_CTRL, 1);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK(step.kind == MOUSE_STEP_PRESS && step.clicks == 1);
    CHECK_TEXT(step.name, "Ctrl-Mouse-1");
    CHECK(mouse.down == 1 && mouse.seen == 1);
    event = event_of(MOUSE_MOVE, 0, 3, 4, MOD_CTRL, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    event = event_of(MOUSE_MOVE, 0, 4, 4, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK(step.kind == MOUSE_STEP_DRAG && step.button == 1);

    /* The drag has the modifiers of the press. */
    CHECK_TEXT(step.name, "Ctrl-Drag-1");
    CHECK(step.mods == MOD_CTRL);
    CHECK(mouse.button == 1 && mouse.mods == 0 && mouse.column == 4);
    CHECK(mouse.dragging != 0);

    /* The same cell again is not a new step, and going back is one. */
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    event = event_of(MOUSE_MOVE, 0, 3, 4, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK(step.kind == MOUSE_STEP_DRAG);

    /* A second button pressed during the drag is ignored. */
    event = event_of(MOUSE_PRESS, 2, 3, 4, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    event = event_of(MOUSE_RELEASE, 2, 3, 4, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    CHECK(mouse.down == 1);
    event = event_of(MOUSE_RELEASE, 1, 3, 4, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK(step.kind == MOUSE_STEP_RELEASE && step.name[0] == '\0');
    CHECK(mouse.down == 0);

    /* A release with no press is nothing. */
    CHECK(mouse_step(&mouse, &event, &step) == 0);

    /* Double and triple clicks have names; four clicks are three. */
    event = event_of(MOUSE_PRESS, 3, 1, 1, MOD_SHIFT, 2);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK_TEXT(step.name, "Shift-Double-3");
    event = event_of(MOUSE_RELEASE, 3, 1, 1, MOD_SHIFT, 2);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    event = event_of(MOUSE_PRESS, 2, 1, 1, 0, 3);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK_TEXT(step.name, "Triple-2");
    event = event_of(MOUSE_RELEASE, 2, 1, 1, 0, 3);
    mouse_step(&mouse, &event, &step);
    event = event_of(MOUSE_PRESS, 1, 1, 1, 0, 9);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK_TEXT(step.name, "Triple-1");
    CHECK(mouse.clicks == 3);
    event = event_of(MOUSE_RELEASE, 1, 1, 1, 0, 9);
    mouse_step(&mouse, &event, &step);
    event = event_of(MOUSE_PRESS, 1, 1, 1, 0, 0);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK_TEXT(step.name, "Mouse-1");
    event = event_of(MOUSE_RELEASE, 1, 1, 1, 0, 0);
    mouse_step(&mouse, &event, &step);

    /* Wheel notches: the press is one, the release is nothing. */
    event = event_of(MOUSE_PRESS, 5, 7, 7, MOD_CTRL, 1);
    CHECK(mouse_step(&mouse, &event, &step) != 0);
    CHECK(step.kind == MOUSE_STEP_WHEEL);
    CHECK_TEXT(step.name, "Ctrl-Wheel-down");
    CHECK(mouse.down == 0);
    event = event_of(MOUSE_RELEASE, 5, 7, 7, MOD_CTRL, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    event = event_of(MOUSE_PRESS, 8, 7, 7, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    event = event_of(MOUSE_PRESS, 0, 7, 7, 0, 1);
    CHECK(mouse_step(&mouse, &event, &step) == 0);
    mouse_free(&mouse);
}


/* ---- The text ---- */

static const char *const sample =
    "alpha beta\n"
    "\tgamma delta\n"
    "short\n"
    "\n"
    "last line here\n"
    "\xe6\x97\xa5\xe6\x9c\xac x\n"
    "foo_bar baz\n";


static void
test_click_and_cursor(void)
{
    start(sample);
    press_at(0, 3, 1, 0, 1);
    release_at(0, 3, 1, 0);
    CHECK(editor.view.line == 0 && editor.view.column == 3);
    CHECK(mark_now() == MARK_NONE);
    CHECK(own_count[0] == 0);

    /* Beyond the end of the line: virtual space. */
    press_at(2, 40, 1, 0, 1);
    release_at(2, 40, 1, 0);
    CHECK(editor.view.line == 2 && editor.view.column == 40);

    /* Inside a tab. */
    press_at(1, 3, 1, 0, 1);
    release_at(1, 3, 1, 0);
    CHECK(editor.view.line == 1 && editor.view.column == 3);

    /* A window scrolled to the right: the cell is the column minus left. */
    view_goto(&editor.view, 0, 20);
    editor.view.left = 5;
    press_at(0, 7, 1, 0, 1);
    release_at(0, 7, 1, 0);
    CHECK(editor.view.line == 0 && editor.view.column == 7);
    editor.view.left = 0;

    /* An empty line, and rows below the text go to the last line. */
    press_at(3, 0, 1, 0, 1);
    release_at(3, 0, 1, 0);
    CHECK(editor.view.line == 3 && editor.view.column == 0);
    press_at(10, 2, 1, 0, 1);
    release_at(10, 2, 1, 0);
    CHECK(editor.view.line == 7 && editor.view.column == 2);

    /* A wide character takes two columns; the second is part of it. */
    press_at(5, 1, 1, 0, 1);
    release_at(5, 1, 1, 0);
    CHECK(editor.view.line == 5 && editor.view.column == 1);
    press_at(5, 1, 1, 0, 2);
    release_at(5, 1, 1, 0);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "\xe6\x97\xa5\xe6\x9c\xac");
    stop();
}


static void
test_drag(void)
{
    start(sample);
    press_at(0, 3, 1, 0, 1);
    move_to(0, 8, 0);
    CHECK(mark_now() == MARK_NONINCLUSIVE);
    CHECK_TEXT(marked_text, "ha be");
    CHECK(own_count[0] == 0);
    release_at(0, 8, 1, 0);
    CHECK_TEXT(owned[0], "ha be");
    CHECK(own_count[0] == 1);
    CHECK(own_count[1] == 0);

    /* A click removes the mark of the mouse and takes nothing. */
    press_at(0, 1, 1, 0, 1);
    release_at(0, 1, 1, 0);
    CHECK(mark_now() == MARK_NONE);
    CHECK(own_count[0] == 1);

    /* Dragging backward and over several lines. */
    press_at(1, 9, 1, 0, 1);
    move_to(0, 6, 0);
    release_at(0, 6, 1, 0);
    CHECK(mark_now() == MARK_NONINCLUSIVE);
    CHECK_TEXT(marked_text, "beta\n\tg");
    CHECK_TEXT(owned[0], "beta\n\tg");

    /* A drag which returns to the cell of the press marks nothing. */
    press_at(0, 2, 1, 0, 1);
    move_to(0, 5, 0);
    move_to(0, 2, 0);
    release_at(0, 2, 1, 0);
    CHECK(mark_now() == MARK_NONINCLUSIVE);
    CHECK_TEXT(marked_text, "");
    CHECK_TEXT(owned[0], "beta\n\tg");

    /* One character is a selection. */
    press_at(0, 0, 1, 0, 1);
    move_to(0, 1, 0);
    release_at(0, 1, 1, 0);
    CHECK_TEXT(owned[0], "a");

    /* A keyboard mark stays on a click; a drag replaces it. */
    press_at(0, 1, 1, 0, 1);
    release_at(0, 1, 1, 0);
    marks_drop(&editor.marks.marks, MARK_LINE, 4, 0);
    press_at(0, 1, 1, 0, 1);
    release_at(0, 1, 1, 0);
    CHECK(mark_now() == MARK_LINE);
    press_at(0, 0, 1, 0, 1);
    move_to(0, 4, 0);
    release_at(0, 4, 1, 0);
    CHECK(mark_now() == MARK_NONINCLUSIVE);
    CHECK_TEXT(marked_text, "alph");
    stop();
}


static void
test_column_blocks(void)
{
    start(sample);
    press_at(0, 2, 1, MOD_CTRL, 1);
    move_to(2, 4, MOD_CTRL);
    release_at(2, 4, 1, MOD_CTRL);
    CHECK(mark_now() == MARK_COLUMN);
    CHECK_TEXT(owned[0], "pha\n\t\nort\n");
    press_at(0, 0, 1, 0, 1);
    release_at(0, 0, 1, 0);
    press_at(0, 6, 1, MOD_ALT, 1);
    move_to(0, 8, MOD_ALT);
    release_at(0, 8, 1, MOD_ALT);
    CHECK(mark_now() == MARK_COLUMN);
    CHECK_TEXT(marked_text, "bet\n");
    stop();
}


static void
test_word_and_line(void)
{
    start(sample);
    press_at(0, 7, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "beta");
    CHECK_TEXT(owned[0], "beta");
    release_at(0, 7, 1, 0);
    CHECK(own_count[0] == 2);

    /* The run of blanks. */
    press_at(0, 5, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, " ");
    release_at(0, 5, 1, 0);

    /* A word with an underscore, a tab, and the last word of a line. */
    press_at(6, 3, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "foo_bar");
    release_at(6, 3, 1, 0);
    press_at(1, 3, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "\t");
    release_at(1, 3, 1, 0);
    press_at(4, 12, 1, 0, 2);
    CHECK_TEXT(owned[0], "here");
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "here");
    release_at(4, 12, 1, 0);
    press_at(2, 3, 1, 0, 1);
    release_at(2, 3, 1, 0);

    /* A double click past the end of the line marks nothing. */
    press_at(0, 30, 1, 0, 2);
    release_at(0, 30, 1, 0);
    CHECK(mark_now() == MARK_NONE);

    /* The word of the middle of a word, and dragging by words. */
    press_at(0, 2, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "alpha");
    move_to(0, 8, 0);
    mark_now();
    CHECK_TEXT(marked_text, "alpha beta");
    move_to(1, 9, 0);
    mark_now();
    CHECK_TEXT(marked_text, "alpha beta\n\tgamma");
    release_at(1, 9, 1, 0);
    CHECK_TEXT(owned[0], "alpha beta\n\tgamma");
    press_at(1, 3, 1, 0, 2);
    move_to(0, 1, 0);
    release_at(0, 1, 1, 0);
    CHECK(mark_now() == MARK_INCLUSIVE);

    /* A triple click marks the line, and a drag goes on by lines. */
    press_at(2, 2, 1, 0, 3);
    CHECK(mark_now() == MARK_LINE);
    CHECK_TEXT(marked_text, "short\n");
    CHECK_TEXT(owned[0], "short\n");
    move_to(4, 5, 0);
    mark_now();
    CHECK_TEXT(marked_text, "short\n\nlast line here\n");
    release_at(4, 5, 1, 0);
    CHECK_TEXT(owned[0], "short\n\nlast line here\n");
    stop();
}


static void
test_blank_runs(void)
{
    start("a \t b\n");
    press_at(0, 1, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, " \t ");
    release_at(0, 1, 1, 0);
    press_at(0, 0, 1, 0, 2);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "a");
    release_at(0, 0, 1, 0);
    stop();
}


static void
test_shift_click(void)
{
    start(sample);
    press_at(0, 2, 1, 0, 1);
    release_at(0, 2, 1, 0);
    press_at(0, 7, 1, MOD_SHIFT, 1);
    release_at(0, 7, 1, MOD_SHIFT);
    CHECK(mark_now() == MARK_NONINCLUSIVE);
    CHECK_TEXT(marked_text, "pha b");
    CHECK_TEXT(owned[0], "pha b");
    press_at(0, 9, 1, MOD_SHIFT, 1);
    release_at(0, 9, 1, MOD_SHIFT);
    mark_now();
    CHECK_TEXT(marked_text, "pha bet");
    press_at(0, 0, 1, MOD_SHIFT, 1);
    release_at(0, 0, 1, MOD_SHIFT);
    mark_now();
    CHECK_TEXT(marked_text, "al");
    stop();
}


static void
test_drag_beyond_window(void)
{
    size_t lines;
    char text[8000];
    size_t at = 0;
    int x;
    int top_row;
    int width;
    int height;
    size_t top;

    for (lines = 0; lines < 100; lines++) {
        at += conv_size(snprintf(text + at, sizeof text - at, "line %zu\n",
                                lines));
    }
    start(text);
    windows_text_rect(&editor.windows, editor.windows.current, &x, &top_row,
                      &width, &height);
    press_at(5, 0, 1, 0, 1);
    send(MOUSE_MOVE, 0, x + 4, top_row + height + 2, 0, 1);
    CHECK(editor.view.top == 3);
    CHECK(editor.view.line == 3 + conv_size(height) - 1);
    CHECK(mark_now() == MARK_NONINCLUSIVE);
    send(MOUSE_MOVE, 0, x + 4, top_row + height + 40, 0, 1);
    CHECK(editor.view.top == 3 + 41);
    send(MOUSE_RELEASE, 1, x + 4, top_row + height + 40, 0, 1);
    CHECK(own_count[0] == 1);
    CHECK(owned[0][0] == 'l');

    /* Above the window it scrolls back, and beyond the sides the column
     * stops at the edge. */
    top = editor.view.top;
    press_at(top + 3, 0, 1, 0, 1);
    send(MOUSE_MOVE, 0, x + 2, top_row - 2, 0, 1);
    CHECK(editor.view.top == top - 2);
    CHECK(editor.view.line == top - 2);
    send(MOUSE_MOVE, 0, x - 5, top_row + 2, 0, 1);
    CHECK(editor.view.column == 0);
    send(MOUSE_MOVE, 0, x + width + 5, top_row + 2, 0, 1);
    CHECK(editor.view.column == conv_size(width) - 1);
    send(MOUSE_RELEASE, 1, x - 5, top_row + 2, 0, 1);
    stop();
}


static void
test_paste_and_clipboard(void)
{
    char text[256];
    const char *bytes;
    size_t length;

    start(sample);
    scrap_set(&editor.marks.scrap, SCRAP_LINE, "keep\n", 5, 0, 0);

    /* No selection: nothing is pasted and the message says so. */
    press_at(2, 2, 2, 0, 1);
    release_at(2, 2, 2, 0);
    buffer_text(text, sizeof text);
    CHECK(strncmp(text, "alpha beta\n\tgamma delta\nshort\n", 30) == 0);
    CHECK(editor.view.line == 2 && editor.view.column == 2);
    CHECK_TEXT(editor.message, "Nothing is selected.");

    /* The primary selection goes in at the pointer, as characters, and the
     * scrap is left alone. */
    fetch_ok[MOUSE_PRIMARY] = 1;
    snprintf(offered[MOUSE_PRIMARY], sizeof offered[0], "XY\nZ");
    press_at(2, 2, 2, 0, 1);
    release_at(2, 2, 2, 0);
    buffer_text(text, sizeof text);
    CHECK(strncmp(text, "alpha beta\n\tgamma delta\nshXY\nZort\n", 33) == 0);
    CHECK(editor.view.line == 3 && editor.view.column == 1);
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_LINE);
    CHECK(length == 5 && memcmp(bytes, "keep\n", 5) == 0);

    /* One step of undo takes it back. */
    CHECK(editor_command(&editor, "undo 1") == 0);
    buffer_text(text, sizeof text);
    CHECK(strncmp(text, "alpha beta\n\tgamma delta\nshort\n", 30) == 0);

    /* One character is pasted too. */
    snprintf(offered[MOUSE_PRIMARY], sizeof offered[0], "Q");
    press_at(0, 0, 2, 0, 1);
    release_at(0, 0, 2, 0);
    buffer_text(text, sizeof text);
    CHECK(text[0] == 'Q');
    CHECK(editor_command(&editor, "undo 1") == 0);

    /* The scrap is offered as the clipboard once per change. */
    mouse_sync_clipboard(&editor);
    CHECK(own_count[MOUSE_CLIPBOARD] == 1);
    CHECK_TEXT(owned[MOUSE_CLIPBOARD], "keep\n");
    mouse_sync_clipboard(&editor);
    CHECK(own_count[MOUSE_CLIPBOARD] == 1);
    scrap_set(&editor.marks.scrap, SCRAP_CHAR, "next", 4, 0, 0);
    mouse_sync_clipboard(&editor);
    CHECK(own_count[MOUSE_CLIPBOARD] == 2);
    CHECK_TEXT(owned[MOUSE_CLIPBOARD], "next");
    scrap_clear(&editor.marks.scrap);
    mouse_sync_clipboard(&editor);
    CHECK(own_count[MOUSE_CLIPBOARD] == 2);

    /* Another program takes the clipboard: its text is the scrap and is
     * not offered again. */
    fetch_ok[MOUSE_CLIPBOARD] = 1;
    snprintf(offered[MOUSE_CLIPBOARD], sizeof offered[0], "from outside");
    mouse_clipboard_taken(&editor);
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 12 && memcmp(bytes, "from outside", 12) == 0);
    mouse_sync_clipboard(&editor);
    CHECK(own_count[MOUSE_CLIPBOARD] == 2);

    /* A paste key looks at a clipboard which another program owns. */
    fetch_ok[MOUSE_CLIPBOARD] = 1;
    snprintf(offered[MOUSE_CLIPBOARD], sizeof offered[0], "third");
    mouse_before_key(&editor, "Ctrl-Alt-F12");
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 12);
    mouse_before_key(&editor, "Keypad-Ins");
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 5 && memcmp(bytes, "third", 5) == 0);
    snprintf(offered[MOUSE_CLIPBOARD], sizeof offered[0], "thir");
    mouse_before_key(&editor, "Keypad-Ins");
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 4 && memcmp(bytes, "thir", 4) == 0);
    snprintf(offered[MOUSE_CLIPBOARD], sizeof offered[0], "third");
    mouse_before_key(&editor, "Keypad-Ins");
    snprintf(offered[MOUSE_CLIPBOARD], sizeof offered[0], "fourth");
    mouse_before_key(&editor, "Left");
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 5 && memcmp(bytes, "third", 5) == 0);
    fetch_ok[MOUSE_CLIPBOARD] = 0;
    mouse_before_key(&editor, "Keypad-Ins");
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 5);
    fetch_ok[MOUSE_CLIPBOARD] = 1;
    mouse_sync_clipboard(&editor);
    CHECK(own_count[MOUSE_CLIPBOARD] == 2);

    /* An owner which does not answer leaves the scrap as it is. */
    fetch_ok[MOUSE_CLIPBOARD] = 0;
    mouse_clipboard_taken(&editor);
    CHECK(scrap_get(&editor.marks.scrap, &bytes, &length) == SCRAP_CHAR);
    CHECK(length == 5);

    /* A scrap of the largest size is offered, one byte more is not. */
    {
        char *exact = malloc(MOUSE_SELECTION_MAX);

        CHECK(exact != NULL);
        memset(exact, 'e', MOUSE_SELECTION_MAX);
        scrap_set(&editor.marks.scrap, SCRAP_CHAR, exact,
                  MOUSE_SELECTION_MAX, 0, 0);
        mouse_sync_clipboard(&editor);
        CHECK(own_count[MOUSE_CLIPBOARD] == 3);
        free(exact);
    }
    {
        char *big = malloc(MOUSE_SELECTION_MAX + 1);

        CHECK(big != NULL);
        memset(big, 'q', MOUSE_SELECTION_MAX + 1);
        scrap_set(&editor.marks.scrap, SCRAP_CHAR, big,
                  MOUSE_SELECTION_MAX + 1, 0, 0);
        mouse_sync_clipboard(&editor);
        CHECK(own_count[MOUSE_CLIPBOARD] == 3);
        free(big);
    }
    stop();
}


static void
test_windows(void)
{
    struct window *second;
    int x;
    int y;
    int width;
    int height;
    int first_width;

    start(sample);
    second = windows_split(&editor.windows, editor.windows.current,
                           WINDOW_SIDE_BY_SIDE);
    CHECK(second != NULL);
    windows_layout(&editor.windows);

    /* A click in the other window makes it current and moves its cursor. */
    windows_text_rect(&editor.windows, second, &x, &y, &width, &height);
    send(MOUSE_PRESS, 1, x + 4, y + 2, 0, 1);
    send(MOUSE_RELEASE, 1, x + 4, y + 2, 0, 1);
    CHECK(editor.windows.current == second);
    CHECK(editor.view.line == 2 && editor.view.column == 4);

    /* A click on a title row changes the window and not the cursor. */
    windows_text_rect(&editor.windows, editor.windows.root->first, &x, &y,
                      &width, &height);
    send(MOUSE_PRESS, 1, x + 2, y - 1, 0, 1);
    send(MOUSE_RELEASE, 1, x + 2, y - 1, 0, 1);
    CHECK(editor.windows.current == editor.windows.root->first);
    CHECK(editor.view.line == 0 && editor.view.column == 0);

    /* A double click on a title row zooms, and another ends the zoom. */
    send(MOUSE_PRESS, 1, x + 2, y - 1, 0, 2);
    send(MOUSE_RELEASE, 1, x + 2, y - 1, 0, 2);
    CHECK(editor.windows.zoomed != NULL);
    windows_text_rect(&editor.windows, editor.windows.current, &x, &y,
                      &width, &height);
    send(MOUSE_PRESS, 1, x + 2, y - 1, 0, 2);
    send(MOUSE_RELEASE, 1, x + 2, y - 1, 0, 2);
    CHECK(editor.windows.zoomed == NULL);

    /* The drag of the shared edge resizes the two windows. */
    windows_text_rect(&editor.windows, editor.windows.root->first, &x, &y,
                      &width, &height);
    first_width = editor.windows.root->first->width;
    send(MOUSE_PRESS, 1, first_width - 1, y - 1, 0, 1);
    CHECK(editor.mouse.edge != NULL);
    send(MOUSE_MOVE, 0, first_width + 9, y - 1, 0, 1);
    CHECK(editor.windows.root->first->width == first_width + 10);
    send(MOUSE_RELEASE, 1, first_width + 9, y - 1, 0, 1);
    CHECK(editor.mouse.edge == NULL);
    send(MOUSE_MOVE, 0, first_width - 9, y - 1, 0, 1);
    CHECK(editor.windows.root->first->width == first_width + 10);
    stop();
}


/* What the top layer showed since the script began: the rows of text. */
static char seen[8192];
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;


static int
capture_next(void *context, struct layer_event *event)
{
    if (stack.count > 0) {
        const struct layer *layer = stack.layers[stack.count - 1];
        int row;

        for (row = 0; row < layer->surface->rows; row++) {
            char text[256];

            screen_row_text(layer->surface, row, 0, layer->surface->columns,
                            text, sizeof text);
            if (strstr(seen, text) == NULL &&
                strlen(seen) + strlen(text) + 2 < sizeof seen) {
                strcat(seen, text);
                strcat(seen, "\n");
            }
        }
    }

    return script_next(context, event);
}


/* A click on the status row starts the prompt of the command line (C68):
 * "Command: " is asked, the name which is typed is run, and a click on the
 * text starts nothing. */
static void
test_status_prompt(void)
{
    char text[512];
    int x;
    int y;
    int rows;

    start(sample);
    seen[0] = '\0';
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    host.next_event = capture_next;
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    rows = editor.windows.rows;
    script_type(&script, "mt::area");
    script_key(&script, "Enter", "\r", 0);

    /* A click on the text asks nothing, and a double click on the status row
     * neither (it is one click and then another). */
    cell_of(1, 2, &x, &y);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    send(MOUSE_PRESS, 1, 5, rows, 0, 2);
    send(MOUSE_RELEASE, 1, 5, rows, 0, 2);
    CHECK(script.next == 0);
    CHECK(strstr(seen, "Command:") == NULL);

    /* A click on the status row asks for a command and runs it. */
    send(MOUSE_PRESS, 1, 5, rows, 0, 1);
    send(MOUSE_RELEASE, 1, 5, rows, 0, 1);
    CHECK(strstr(seen, "Command:") != NULL);
    CHECK(script.next == script.count);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "a5:") != NULL);

    /* Button 3 on the status row opens no prompt. */
    seen[0] = '\0';
    script_reset(&script);
    send(MOUSE_PRESS, 3, 5, rows, 0, 1);
    send(MOUSE_RELEASE, 3, 5, rows, 0, 1);
    CHECK(strstr(seen, "Command:") == NULL);
    macro_dialog_free(&dialogs);
    stop();
}


/* The windows which show an entry, and the first leaf of a split. */
static int
shown_count(const struct bufent *entry)
{
    size_t i;
    int count = 0;

    for (i = 0; i < windows_count(&editor.windows); i++) {
        if (windows_at(&editor.windows, i)->entry == entry) {
            count++;
        }
    }

    return count;
}


/* Dragging a title row to another window (C69). */
static void
test_title_drag(void)
{
    struct windows *ws;
    struct window *first;
    struct window *second;
    struct window *lower;
    struct bufent *main_entry;
    struct bufent *other;
    int x;
    int y;
    int width;
    int height;
    int fx;
    int fy;

    start(sample);
    ws = &editor.windows;
    first = ws->current;
    main_entry = first->entry;
    other = bufferlist_add(&editor.buffers, "other", 0);
    CHECK(other != NULL);
    second = windows_split(ws, first, WINDOW_SIDE_BY_SIDE);
    CHECK(second != NULL);
    windows_layout(ws);
    windows_attach(ws, second, other);
    windows_text_rect(ws, first, &fx, &fy, &width, &height);
    windows_text_rect(ws, second, &x, &y, &width, &height);

    /* A press and a release in the same window shows nothing new. */
    send(MOUSE_PRESS, 1, fx + 2, fy - 1, 0, 1);
    send(MOUSE_RELEASE, 1, fx + 2, fy - 1, 0, 1);
    CHECK(windows_count(ws) == 2 && second->entry == other);
    CHECK(ws->current == first);

    /* A drag from a title row to the text of another window shows the buffer
     * there; the first window keeps it too, and the other window becomes
     * current. */
    send(MOUSE_PRESS, 1, fx + 2, fy - 1, 0, 1);
    CHECK(editor.mouse.edge == NULL);
    send(MOUSE_MOVE, 0, x + 3, y + 2, 0, 1);
    send(MOUSE_RELEASE, 1, x + 3, y + 2, 0, 1);
    CHECK(windows_count(ws) == 2);
    CHECK(second->entry == main_entry && first->entry == main_entry);
    CHECK(ws->current == second);
    CHECK(shown_count(other) == 0);

    /* The window under the last event is the window of its cell, and it is
     * not a terminal. */
    send(MOUSE_PRESS, 1, x + 3, y + 2, 0, 1);
    send(MOUSE_RELEASE, 1, x + 3, y + 2, 0, 1);
    CHECK(editor_command(&editor, "mt::note_here") == 0);
    CHECK(probe_int_now("mt::seen_id") == second->id);
    CHECK(probe_int_now("mt::seen_term") == 0);

    /* The drag of the title row of the second window onto the title row of
     * the first makes a new window below the first one. */
    windows_attach(ws, second, other);
    send(MOUSE_PRESS, 1, x + 2, y - 1, 0, 1);
    send(MOUSE_MOVE, 0, fx + 3, fy - 1, 0, 1);
    send(MOUSE_RELEASE, 1, fx + 3, fy - 1, 0, 1);
    CHECK(windows_count(ws) == 3);
    CHECK(first->entry == main_entry && second->entry == other);
    CHECK(ws->current->entry == other && ws->current != second);
    CHECK(ws->current->parent == first->parent);
    CHECK(first->parent->split == WINDOW_STACKED);

    /* The drag onto the border column of a window makes a new window at the
     * right of it. */
    lower = ws->current;
    windows_text_rect(ws, first, &fx, &fy, &width, &height);
    send(MOUSE_PRESS, 1, x + 2, y - 1, 0, 1);
    send(MOUSE_MOVE, 0, fx + width, fy + 1, 0, 1);
    send(MOUSE_RELEASE, 1, fx + width, fy + 1, 0, 1);
    CHECK(windows_count(ws) == 4);
    CHECK(ws->current != lower && ws->current->entry == other);
    CHECK(ws->current->y == first->y && ws->current->x > first->x);
    stop();

    /* The title row of a window below another is the edge between them: the
     * name is the handle of the window and the rest of the row drags the
     * edge. */
    start(sample);
    ws = &editor.windows;
    first = ws->current;
    lower = windows_split(ws, first, WINDOW_STACKED);
    CHECK(lower != NULL);
    windows_layout(ws);
    send(MOUSE_PRESS, 1, lower->x + 1, lower->y, 0, 1);
    CHECK(editor.mouse.edge == NULL && title_id_now() == lower->id);
    send(MOUSE_RELEASE, 1, lower->x + 1, lower->y, 0, 1);
    send(MOUSE_PRESS, 1, lower->x + 40, lower->y, 0, 1);
    CHECK(editor.mouse.edge != NULL && title_id_now() == 0);
    send(MOUSE_RELEASE, 1, lower->x + 40, lower->y, 0, 1);
    stop();
}


/* A double click on an edge splits (C69). */
static void
test_edge_split(void)
{
    struct windows *ws;
    struct window *first;
    struct window *lower;
    int edge_column;
    int count;

    /* The edge between side by side windows: the window at the left is split
     * into an upper and a lower one at the row of the click. */
    start(sample);
    ws = &editor.windows;
    first = ws->current;
    CHECK(windows_split(ws, first, WINDOW_SIDE_BY_SIDE) != NULL);
    windows_layout(ws);
    edge_column = first->x + first->width - 1;
    send(MOUSE_PRESS, 1, edge_column, 10, 0, 1);
    send(MOUSE_RELEASE, 1, edge_column, 10, 0, 1);
    CHECK(windows_count(ws) == 2);
    CHECK(editor_command(&editor, "mt::note_edge") == 0);
    CHECK(probe_int_now("mt::seen_edge") == 1);
    send(MOUSE_PRESS, 1, edge_column, 10, 0, 2);
    send(MOUSE_RELEASE, 1, edge_column, 10, 0, 2);
    CHECK(windows_count(ws) == 3);
    CHECK(first->parent->split == WINDOW_STACKED);
    CHECK(first->parent->second->y == 10 && first->height == 10);
    CHECK(ws->zoomed == NULL);

    /* On the title row cell of the edge, which is the top of the window,
     * the halves are equal. */
    send(MOUSE_PRESS, 1, edge_column, 0, 0, 2);
    send(MOUSE_RELEASE, 1, edge_column, 0, 0, 2);
    CHECK(windows_count(ws) == 4);
    stop();

    /* The edge between stacked windows, away from the name: the window
     * below is split into a left and a right one at the column. */
    start(sample);
    ws = &editor.windows;
    first = ws->current;
    lower = windows_split(ws, first, WINDOW_STACKED);
    CHECK(lower != NULL);
    windows_layout(ws);
    send(MOUSE_PRESS, 1, lower->x + 40, lower->y, 0, 1);
    send(MOUSE_RELEASE, 1, lower->x + 40, lower->y, 0, 1);
    CHECK(editor_command(&editor, "mt::note_edge") == 0);
    CHECK(probe_int_now("mt::seen_edge") == 2);
    CHECK(probe_int_now("mt::seen_title") > 0);
    send(MOUSE_PRESS, 1, lower->x + 40, lower->y, 0, 2);
    send(MOUSE_RELEASE, 1, lower->x + 40, lower->y, 0, 2);
    CHECK(windows_count(ws) == 3);
    CHECK(lower->parent->split == WINDOW_SIDE_BY_SIDE);
    CHECK(lower->width == 41);
    CHECK(ws->zoomed == NULL);

    /* A double click on the name of the title zooms, as it did. */
    count = conv_uint_to_int(windows_count(ws));
    send(MOUSE_PRESS, 1, lower->x + 1, lower->y, 0, 2);
    send(MOUSE_RELEASE, 1, lower->x + 1, lower->y, 0, 2);
    CHECK(ws->zoomed != NULL);
    CHECK(conv_uint_to_int(windows_count(ws)) == count);
    stop();
}



static void
test_keys_and_primitives(void)
{
    char text[512];
    int x;
    int y;

    start(sample);
    CHECK(editor_command(&editor, "mt::setup") == 0);

    /* An assigned wheel key runs before the scroll code and sees the event. */
    {
        struct mouse_event wheel = event_of(MOUSE_PRESS, 4, 5, 6, MOD_SHIFT,
                                            1);

        CHECK(mouse_wheel_override(&editor, &wheel) == 0);
        wheel.mods = 0;
        CHECK(mouse_wheel_override(&editor, &wheel) != 0);
        wheel.button = 5;
        CHECK(mouse_wheel_override(&editor, &wheel) == 0);
        wheel.button = 4;
        wheel.action = MOUSE_RELEASE;
        CHECK(mouse_wheel_override(&editor, &wheel) == 0);
    }
    buffer_text(text, sizeof text);
    CHECK(strncmp(text, "W6,7,4,1,0;alpha", 16) == 0);

    /* A double click with Shift runs its key and not the default. */
    view_goto(&editor.view, 2, 0);
    press_at(2, 1, 1, MOD_SHIFT, 2);
    release_at(2, 1, 1, MOD_SHIFT);
    CHECK(mark_now() == MARK_NONE);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "S") != NULL);

    /* A drag of button 3 runs its key, and Alt with button 2 its press. */
    cell_of(4, 2, &x, &y);
    send(MOUSE_PRESS, 2, x, y, MOD_ALT, 1);
    send(MOUSE_RELEASE, 2, x, y, MOD_ALT, 1);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "A") != NULL);
    stop();

    /* The macros of the module mouse, assigned to the keys. */
    start(sample);
    CHECK(editor_command(&editor, "load_macro mouse.cb") == 0);
    CHECK(editor_command(&editor, "mt::setup") == 0);
    CHECK(editor_command(&editor,
                         "assign_to_key \"<Double-1>\" \"mouse::word_here\"")
          == 0);
    press_at(1, 10, 1, 0, 2);
    release_at(1, 10, 1, 0);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "gamma");
    stop();

    /* The primitives which place and mark, called from macros. */
    start(sample);
    editor_command(&editor, "mt::setup");
    cell_of(0, 7, &x, &y);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    CHECK(editor.mouse.seen == 1 && editor.mouse.column == x);
    CHECK(editor_command(&editor, "mt::by_hand") == 0);
    CHECK(mark_now() == MARK_INCLUSIVE);
    CHECK_TEXT(marked_text, "beta");
    CHECK(editor_command(&editor, "mt::by_line") == 0);
    CHECK(mark_now() == MARK_LINE);
    CHECK(editor_command(&editor, "mt::by_primary") == 0);
    CHECK_TEXT(owned[0], "alpha beta\n");
    cell_of(0, 0, &x, &y);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    send(MOUSE_PRESS, 1, x + 2, y, 0, 1);
    CHECK(editor_command(&editor, "mt::by_drag") == 0);
    CHECK(mark_now() == MARK_COLUMN);
    send(MOUSE_MOVE, 0, x + 4, y, 0, 1);
    CHECK(mark_now() == MARK_COLUMN);
    send(MOUSE_RELEASE, 1, x + 4, y, 0, 1);
    CHECK(editor_command(&editor, "mt::area") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "a1:1,5;") != NULL);
    CHECK(editor_command(&editor, "mt::by_bad") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "n") != NULL);
    cell_of(0, 1, &x, &y);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    snprintf(offered[0], sizeof offered[0], "PP");
    fetch_ok[0] = 1;
    CHECK(editor_command(&editor, "mt::by_paste") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "PP") != NULL);
    CHECK(editor_command(&editor, "mt::cell") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "c210;") != NULL);
    stop();
}


/* The commands which handle the mouse when no key is assigned. */
static void
test_mouse_defaults(void)
{
    char text[512];
    int x;
    int y;

    start(sample);
    editor_command(&editor, "mt::setup");
    cell_of(0, 6, &x, &y);

    /* A kind which is no kind and a command which is too long are refused;
     * an empty command takes the default away. */
    CHECK(editor_command(&editor, "mt::defaults") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "e0001;") != NULL);
    view_goto(&editor.view, 0, 0);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    CHECK(editor.view.line == 0 && editor.view.column == 0);

    /* The module gives it back. */
    CHECK(editor_command(&editor, "mouse::start") == 0);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    CHECK(editor.view.column == 6);
    stop();
}


/* The text place of a drag, as the probe finds it from the last event. */
static void
test_view_at(void)
{
    char text[512];

    start(sample);
    CHECK(editor_command(&editor, "mt::by_view_at") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "2,40;") != NULL);
    stop();
}


static void
test_drag_text(void)
{
    char text[512];
    int x;
    int y;

    start(sample);
    cell_of(1, 3, &x, &y);
    send(MOUSE_PRESS, 1, x, y, 0, 1);
    CHECK(editor_command(&editor, "mt::by_drag_text") == 0);
    send(MOUSE_RELEASE, 1, x, y, 0, 1);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "2,4;") != NULL);
    stop();
}


/* The state of the click machine, as a macro reads it. */
static void
test_mouse_state(void)
{
    char text[512];
    char want[64];
    int x;
    int y;

    start(sample);
    editor_command(&editor, "mt::setup");

    /* Nothing was pressed yet. */
    CHECK(editor_command(&editor, "mt::state") == 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "s0:0,0,1,1,0,0;") != NULL);

    /* A double click with Shift is held: the cell is from one. */
    cell_of(1, 3, &x, &y);
    send(MOUSE_PRESS, 1, x, y, MOD_SHIFT, 2);
    CHECK(editor_command(&editor, "mt::state") == 0);
    buffer_text(text, sizeof text);
    snprintf(want, sizeof want, "s1:1,0,%d,%d,2,1;", x + 1, y + 1);
    CHECK(strstr(text, want) != NULL);

    /* Moving into another cell is a drag; the press stays. */
    send(MOUSE_MOVE, 0, x + 2, y, MOD_SHIFT, 1);
    CHECK(editor_command(&editor, "mt::state") == 0);
    buffer_text(text, sizeof text);
    snprintf(want, sizeof want, "s1:1,1,%d,%d,2,1;", x + 1, y + 1);
    CHECK(strstr(text, want) != NULL);

    /* After the release no button is held; the press is remembered. */
    send(MOUSE_RELEASE, 1, x + 2, y, MOD_SHIFT, 1);
    CHECK(editor_command(&editor, "mt::state") == 0);
    buffer_text(text, sizeof text);
    snprintf(want, sizeof want, "s0:0,0,%d,%d,2,1;", x + 1, y + 1);
    CHECK(strstr(text, want) != NULL);
    stop();
}


static void
test_status_and_disable(void)
{
    int x;
    int y;

    start(sample);
    editor.mouse.enabled = 0;
    cell_of(0, 3, &x, &y);
    CHECK(send(MOUSE_PRESS, 1, x, y, 0, 1) == 0);
    CHECK(editor.view.column == 0);
    editor.mouse.enabled = 1;

    /* The status row is an area of its own and moves nothing. */
    send(MOUSE_PRESS, 1, 5, editor.windows.rows, 0, 1);
    send(MOUSE_RELEASE, 1, 5, editor.windows.rows, 0, 1);
    CHECK(editor.mouse.area == MOUSE_AREA_STATUS);
    CHECK(editor.view.line == 0 && editor.view.column == 0);

    /* The areas of a window. */
    {
        struct mouse_place place;
        int width;
        int height;

        windows_text_rect(&editor.windows, editor.windows.current, &x, &y,
                          &width, &height);
        mouse_locate(&editor.macros, x + width, y + 1, &place);
        CHECK(place.area == MOUSE_AREA_BAR);
        mouse_locate(&editor.macros, x, y - 1, &place);
        CHECK(place.area == MOUSE_AREA_TITLE);
        mouse_locate(&editor.macros, x, y, &place);
        CHECK(place.area == MOUSE_AREA_TEXT);
        CHECK(place.line == 0 && place.column == 0);
        view_goto(&editor.view, 0, 20);
        editor.view.left = 5;
        mouse_locate(&editor.macros, x + 2, y, &place);
        CHECK(place.line == 0 && place.column == 7);
        editor.view.left = 0;
    }
    stop();
}


/* A key sequence of two keys runs when the mouse hook looks at each key
 * before the key is handled (worklist C147). */
static void
test_key_sequence(void)
{
    char text[512];

    start(sample);
    CHECK(editor_command(&editor, "mt::seq_setup") == 0);
    mouse_before_key(&editor, "Ctrl-Alt-F10");
    CHECK(editor_key(&editor, "Ctrl-Alt-F10", "", MOD_CTRL | MOD_ALT) == 0);
    mouse_before_key(&editor, "Ctrl-Alt-F11");
    CHECK(editor_key(&editor, "Ctrl-Alt-F11", "", MOD_CTRL | MOD_ALT) == 0);
    buffer_text(text, sizeof text);
    CHECK(strncmp(text, "SEQ;alpha", 9) == 0);
    stop();
}


/* A mouse key of the key map of the buffer runs its command, as a key of the
 * keyboard does (worklist C172: the buffer list takes the click). */
static void
test_buffer_map(void)
{
    char text[512];

    start(sample);
    press_at(2, 1, 1, 0, 1);
    release_at(2, 1, 1, 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "L") == NULL);
    CHECK(editor_command(&editor, "mt::local_setup") == 0);
    press_at(2, 1, 1, 0, 1);
    release_at(2, 1, 1, 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "L") != NULL);

    /* A quick second click on the same cell is a double click, which the
     * list buffer takes as a click too. */
    press_at(2, 1, 1, 0, 2);
    release_at(2, 1, 1, 0);
    buffer_text(text, sizeof text);
    CHECK(strstr(text, "L") != NULL && strchr(strchr(text, 'L') + 1, 'L') !=
          NULL);
    stop();
}


/* The wheel does not scroll while the mouse is off (worklist C152). */
static void
test_wheel_off(void)
{
    struct mouse_event wheel;

    start(sample);
    wheel = event_of(MOUSE_PRESS, 5, 5, 6, 0, 1);
    CHECK(mouse_wheel_off(&editor, &wheel) == 0);
    editor.mouse.enabled = 0;
    CHECK(mouse_wheel_off(&editor, &wheel) != 0);
    wheel.button = 4;
    CHECK(mouse_wheel_off(&editor, &wheel) != 0);
    wheel.button = 7;
    wheel.action = MOUSE_RELEASE;
    CHECK(mouse_wheel_off(&editor, &wheel) != 0);
    wheel.button = 1;
    CHECK(mouse_wheel_off(&editor, &wheel) == 0);
    stop();
}


int
main(void)
{
    test_clicks();
    test_wheel_lines();
    test_config_keys();
    test_names();
    test_machine();
    test_click_and_cursor();
    test_drag();
    test_column_blocks();
    test_word_and_line();
    test_blank_runs();
    test_shift_click();
    test_drag_beyond_window();
    test_paste_and_clipboard();
    test_windows();
    test_status_prompt();
    test_title_drag();
    test_edge_split();
    test_keys_and_primitives();
    test_mouse_state();
    test_mouse_defaults();
    test_drag_text();
    test_view_at();
    test_status_and_disable();
    test_key_sequence();
    test_wheel_off();
    test_buffer_map();
    if (failures != 0) {
        printf("test_mouse: %d checks failed\n", failures);

        return 1;
    }
    printf("test_mouse: all checks passed\n");

    return 0;
}
