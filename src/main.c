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
 * lmsb.  The program: a window with the text of a file and the status row, and
 * the loop which gives the keys to the editor (editor.h).  The keys, the
 * saving, the leaving and the font menu (F10, macros/font.cb) are macros over
 * the primitives; this file draws, shows the layers (the command line, menus
 * and dialogs of layer.h) over the window, gives them the events while a
 * primitive waits for the person, and gives the font primitives of
 * macro_ui.h their functions.
 */

#define _POSIX_C_SOURCE 200809L

#include "args.h"
#include "dircache.h"
#include "session_prims.h"
#include "buffer.h"
#include "askdialog.h"
#include "remname.h"
#include "buildtype.h"
#include "mouse_text.h"
#include "colordraw.h"
#include "colors.h"
#include "complete.h"
#include "cursor.h"
#include "editor.h"
#include "filebuf.h"
#include "frontend.h"
#include "layer.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "macro_ui.h"
#include "scrollbar.h"
#include "statusrow.h"
#include "windraw.h"
#include "conv.h"
#include "unused.h"

#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The engine which a SIGINT asks to stop the macro which runs (the person
 * who started the editor from a terminal presses Ctrl-C). */
static struct macro_engine *volatile stop_target;

/* Set by a SIGTERM when a debug build counts the statements of the macros
 * which run (the variable LMSB_COVERAGE_OUT): the program then leaves its loop
 * and writes the count, which a script cannot ask for after a kill. */
static volatile sig_atomic_t terminate_requested;


static void
stop_handler(int number)
{
    LMSB_UNUSED(number);
    if (stop_target != NULL) {
        macro_request_stop(stop_target);
    }
}


static void
terminate_handler(int number)
{
    LMSB_UNUSED(number);
    terminate_requested = 1;
}


/* A debug build with the variable LMSB_COVERAGE_OUT counts the statements of
 * the macros which run and writes the count when the engine is freed (worklist
 * item C212; scripts/lmsb-window-coverage merges the files of the window
 * scripts into the report of the unit tests).  A release build never does.
 * The result is nonzero if the count is on. */
static int
coverage_wanted(void)
{
    const char *path = getenv("LMSB_COVERAGE_OUT");

    return lmsb_debug && path != NULL && path[0] != '\0';
}


/* The time which the handlers of the event shutdown have, and the quiet time
 * after which the event idle is fired, in milliseconds. */
#define SHUTDOWN_BUDGET_MS 200
#define IDLE_EVENT_MS 1000

#define START_COLUMNS 80
#define START_ROWS 50
#define START_SIZE 12.0
#define MINIMUM_SIZE 6.0
#define MAXIMUM_SIZE 48.0

/* The fonts to try, in order, when lmsb starts. */
static const char *const first_choices[] = {
    "Liberation Mono", "Cousine", "Nimbus Mono PS", "DejaVu Sans Mono",
    "FreeMono", "Noto Sans Mono", "Courier Prime", NULL
};

struct state {
    struct frontend *fe;
    struct macro_ui ui;
    struct editor editor;
    struct layer_stack layers;
    struct layer_host host;
    struct macro_dialog dialogs;
    struct askdialog askdialog; /* The questions of the macros. */
    long long quiet_since;      /* When the editor had nothing to do. */
    int idle_told;              /* The event idle was fired for this rest. */
    struct session_env *session;
    struct scrollctl scroll;    /* The button held on a scroll bar. */
    unsigned long palette_seen;
    int quit;
    int close_pending;      /* Closed while a macro ran process. */
};


/* The bell of the macro primitive beep. */
static void
ring_bell(void *context)
{
    struct state *state = context;

    fe_bell(state->fe);
}


/* The status row: the file name with a star when it has changes or a percent
 * sign before it when it is read only, the last message with its error mark,
 * and the position (statusrow.h). */
static void
draw_status(struct state *state, struct screen *screen)
{
    struct editor *editor = &state->editor;
    struct view *view = &state->editor.view;
    struct message_line message;
    char directory[PATH_MAX];
    char name[PATH_MAX * 3];
    int shown = editor_status_state(editor);

    snprintf(name, sizeof name, "%s", editor->buffers.active->name);
    if (config_bool(&state->session->config, "window::show_dir", 0) != 0 &&
        getcwd(directory, sizeof directory) != NULL) {
        complete_status_name(editor->buffers.active->name, editor->file.path,
                             directory, name, sizeof name);
    }
    message_line_set(&message, editor->message_is_error, editor->message);
    statusrow_draw(screen, screen->rows - 1, name, shown, view->line + 1,
                   view->column + 1, &message);
}


static void
draw_main(struct state *state)
{
    struct screen *screen = fe_screen(state->fe);
    struct editor *editor = &state->editor;
    int rows = screen->rows > 2 ? screen->rows - 1 : 1;
    char note[HL_NOTICE];

    if (editor->windows.columns != screen->columns ||
        editor->windows.rows != rows) {
        windows_resize(&editor->windows, screen->columns, rows);
    }
    editor->windows.scheme = &state->session->scheme;
    windraw_draw(&editor->windows, screen);
    if (highlight_take_notice(&editor->highlight, note, sizeof note) != 0) {
        editor_message(editor, 0, note);
    }
    colordraw_marks(editor, screen);
    draw_status(state, screen);
}


/* Write the UTF-8 form of a code point; returns the number of bytes. */
static size_t
encode_utf8(uint32_t code, unsigned char *out)
{
    if (code < 0x80) {
        out[0] = code & 0x7f;

        return 1;
    }
    if (code < 0x800) {
        out[0] = 0xc0 | ((code >> 6) & 0x1f);
        out[1] = 0x80 | (code & 0x3f);

        return 2;
    }
    if (code < 0x10000) {
        out[0] = 0xe0 | ((code >> 12) & 0x0f);
        out[1] = 0x80 | ((code >> 6) & 0x3f);
        out[2] = 0x80 | (code & 0x3f);

        return 3;
    }
    out[0] = 0xf0 | ((code >> 18) & 0x07);
    out[1] = 0x80 | ((code >> 12) & 0x3f);
    out[2] = 0x80 | ((code >> 6) & 0x3f);
    out[3] = 0x80 | (code & 0x3f);

    return 4;
}


/* Write the controls of the screen (screen.h) to the file of the screen dump
 * with ".controls" added: one line for each, "control KIND COLUMN ROW WIDTH
 * HEIGHT FLAGS START LENGTH" with numbers.  A script reads them to find a
 * button or a bar. */
static void
dump_controls(const struct screen *screen, const char *path)
{
    char name[PATH_MAX + 16];
    FILE *stream;
    int i;

    snprintf(name, sizeof name, "%s.controls", path);
    stream = fopen(name, "w");
    if (stream == NULL) {
        return;
    }
    for (i = 0; i < screen->control_count; i++) {
        const struct screen_control *control = &screen->controls[i];

        fprintf(stream, "control %u %d %d %d %d %u %d %d\n", control->kind,
                control->column, control->row, control->width,
                control->height, control->flags, control->start,
                control->length);
    }
    fclose(stream);
}


/* A debug build writes the text of the screen to the file named by the
 * environment variable LMSB_SCREEN_DUMP after every draw, so that a script can
 * check what the person would see (docs/BUILD.txt).  A release build never
 * does. */
static void
dump_screen(const struct screen *screen)
{
    const char *path = getenv("LMSB_SCREEN_DUMP");
    FILE *stream;
    int row;
    int column;

    if (path == NULL || path[0] == '\0') {
        return;
    }
    stream = fopen(path, "w");
    if (stream == NULL) {
        return;
    }
    for (row = 0; row < screen->rows; row++) {
        for (column = 0; column < screen->columns; column++) {
            unsigned char bytes[4];
            size_t length;

            const struct cell *cell = screen_cell(screen, column, row);
            int i;

            if ((cell->ch & SCREEN_TAIL) != 0) {
                continue;
            }
            length = encode_utf8(cell->ch, bytes);
            fwrite(bytes, 1, length, stream);
            for (i = 0; i < SCREEN_MARKS && cell->mark[i] != 0; i++) {
                length = encode_utf8(cell->mark[i], bytes);
                fwrite(bytes, 1, length, stream);
            }
        }
        fputc('\n', stream);
    }
    fclose(stream);
    dump_controls(screen, path);
}


/* The time in milliseconds, from a clock which does not go back. */
static long long
now_ms(void)
{
    struct timespec now;
    long long seconds;

    clock_gettime(CLOCK_MONOTONIC, &now);
    seconds = now.tv_sec;

    return seconds * 1000 + now.tv_nsec / 1000000;
}


static void
draw(struct state *state)
{
    windows_set_scrollbar(&state->editor.windows,
                          config_bool(&state->session->config,
                                      "window::scrollbar", 1));
    screen_controls_clear(fe_screen(state->fe));
    draw_main(state);
    layer_stack_compose(&state->layers, fe_screen(state->fe));
    colordraw_fix_roles(&state->session->scheme, fe_screen(state->fe));
    colors_style_screen(&state->session->scheme, fe_screen(state->fe));
    fe_refresh(state->fe);
    if (lmsb_debug) {
        dump_screen(fe_screen(state->fe));
    }
}


/* Write the configuration if a value changed; a failure is shown on the
 * status row. */
static void
save_config(struct state *state)
{
    struct session_env *session = state->session;
    char message[PATH_MAX + 200];

    if (session->config.modified != 0 &&
        config_save(&session->config, message, sizeof message) !=
        CONFIG_OK) {
        editor_message(&state->editor, 1, message);
    }
}


/* Keep the font and its size as the choice of the person. */
static void
remember_font(struct state *state)
{
    struct session_env *session = state->session;
    char text[64];

    config_set(&session->config, "font::family", fe_font_family(state->fe));
    snprintf(text, sizeof text, "%g", fe_font_size(state->fe));
    config_set(&session->config, "font::size", text);
    save_config(state);
}


/* Keep the size of the window, in columns and rows of cells. */
static void
remember_size(struct state *state)
{
    const struct screen *screen = fe_screen(state->fe);

    config_set_window_size(&state->session->config, screen->columns,
                           screen->rows);
}


/* The font primitives (macro_ui.h): the installed families, the font in
 * use, and the change of the font, which the configuration keeps. */
static int
ui_font_names(void *context, macro_ui_name_function add, void *add_context)
{
    struct font_list fonts;
    int i;

    LMSB_UNUSED(context);
    if (fe_font_families(&fonts, 0) != 0) {
        return 1;
    }
    for (i = 0; i < fonts.count; i++) {
        add(add_context, fonts.names[i]);
    }
    fe_free_font_list(&fonts);

    return 0;
}


static const char *
ui_font_family(void *context)
{
    struct state *state = context;

    return fe_font_family(state->fe);
}


static double
ui_font_size(void *context)
{
    struct state *state = context;

    return fe_font_size(state->fe);
}


static int
ui_set_font(void *context, const char *family, double size)
{
    struct state *state = context;

    if (size < MINIMUM_SIZE || size > MAXIMUM_SIZE ||
        fe_set_font(state->fe, family, size) != 0) {
        return 1;
    }
    remember_font(state);

    return 0;
}


/* An event of the window in the form of layer.h.  Returns zero for an event
 * which no layer wants. */
static int
layer_event_of(const struct event *event, struct layer_event *out)
{
    memset(out, 0, sizeof *out);
    switch (event->type) {
    case EVENT_KEY:
        if (event->key.pressed == 0) {
            return 0;
        }
        out->type = LAYER_EVENT_KEY;
        snprintf(out->name, sizeof out->name, "%s", event->key.name);
        snprintf(out->text, sizeof out->text, "%s", event->key.text);
        out->mods = event->key.mods;
        out->clicks = 0;

        return 1;
    case EVENT_MOUSE:
        out->type = LAYER_EVENT_MOUSE;
        out->action = event->mouse.action == MOUSE_PRESS ? LAYER_PRESS :
            event->mouse.action == MOUSE_RELEASE ? LAYER_RELEASE :
            event->mouse.action == MOUSE_HOVER ? LAYER_HOVER : LAYER_MOVE;
        out->button = event->mouse.button;
        out->column = event->mouse.column;
        out->row = event->mouse.row;
        out->mods = event->mouse.mods;
        out->clicks = event->mouse.clicks;

        return 1;
    case EVENT_CLOSE:
        out->type = LAYER_EVENT_CLOSE;

        return 1;
    case EVENT_RESIZE:
    case EVENT_SELECTION_LOST:
    default:
        break;
    }

    return 0;
}


/*
 * The events for the layers (menus, dialogs and the prompt, which a primitive
 * opens and waits for): draw, wait for the next event of the window, and
 * give it in the form of layer.h.  Returns zero when the window has no more
 * events.
 */
static int
layer_next_event(void *context, struct layer_event *out)
{
    struct state *state = context;
    struct event event;

    memset(out, 0, sizeof *out);

    /* While a prompt or a dialog waits, the terminals wait too: a wake up
     * for their descriptors would look like the end of the events. */
    fe_set_wait_fds(state->fe, NULL, 0);
    for (;;) {
        int wait;

        draw(state);
        wait = editor_wait_ms(&state->editor);
        if (fe_wait_event(state->fe, &event, wait) != 0) {
            if (layer_event_of(&event, out) != 0) {
                return 1;
            }
            continue;
        }
        if (wait < 0) {
            return 0;
        }

        /* A timeout: the jobs and the events of the macros go on while the
         * prompt waits (a remote directory which the completion asked for
         * is read, a question of ssh is shown), and a person who waits for
         * a completion gets it as soon as the directory is there. */
        editor_poll(&state->editor);
        state->editor.core.modal = 1;
        editor_events_run(&state->editor, CORE_BUDGET_MS);
        state->editor.core.modal = 0;
        {
            const struct screen *screen = fe_screen(state->fe);

            askdialog_step(&state->askdialog, screen->columns, screen->rows);
        }
        if (dircache_take_ready() != 0) {
            out->type = LAYER_EVENT_KEY;
            snprintf(out->name, sizeof out->name, "Complete-Again");
            out->text[0] = '\0';

            return 1;
        }
    }
}


/* A key for read_char: the next key event of the window. */
static int
read_key(void *context, struct ks_key *key)
{
    struct layer_event event;

    memset(key, 0, sizeof *key);
    while (layer_next_event(context, &event) != 0) {
        if (event.type == LAYER_EVENT_KEY) {
            snprintf(key->name, sizeof key->name, "%s", event.name);
            snprintf(key->text, sizeof key->text, "%s", event.text);
            key->mods = event.mods;

            return 1;
        }
        if (event.type == LAYER_EVENT_CLOSE) {
            return 0;
        }
    }

    return 0;
}


/* The keys: read_char reads from the window, and the key file of the user
 * is next to the configuration file. */
static void
keys_setup(struct state *state, const struct session_env *session)
{
    char path[PATH_MAX];
    char *slash;

    macro_keys_set_reader(&state->editor.keys, read_key, state);
    if (session->config.path[0] == '\0') {
        return;
    }
    snprintf(path, sizeof path, "%s", session->config.path);
    slash = strrchr(path, '/');
    if (slash != NULL && strlen(path) + strlen("keys.txt") < sizeof path) {
        strcpy(slash + 1, "keys.txt");
        macro_keys_set_user_path(&state->editor.keys, path);
        if (strlen(path) + strlen("user.cb") < sizeof path) {
            strcpy(slash + 1, "user.cb");
            editor_set_user_macro(&state->editor, path);
        }
    }
}


static void
layer_size(void *context, int *columns, int *rows)
{
    struct state *state = context;

    *columns = fe_screen(state->fe)->columns;
    *rows = fe_screen(state->fe)->rows;
}


/* The selections of the window system for the mouse (mouse.h). */
static void
selection_own(void *context, int which, const char *bytes, size_t length)
{
    struct state *state = context;

    fe_selection_own(state->fe, which, bytes, length);
}


static int
selection_fetch(void *context, int which, char **bytes, size_t *length)
{
    struct state *state = context;

    return fe_selection_fetch(state->fe, which, bytes, length);
}


/* The settings of the mouse, which may change while the editor runs. */
static void
mouse_settings(struct state *state)
{
    const struct config *config = &state->session->config;

    state->editor.mouse.enabled = config_bool(config, "mouse::enable", 1);
    mouse_set_wheel_enabled(state->editor.mouse.enabled);
    mouse_set_wheel_lines(conv_int(config_int(config, "mouse::wheel_lines",
                                           SCROLL_LINES_DEFAULT)));
    fe_set_double_click_ms(state->fe,
                           conv_ulong(config_int(
                               config, "mouse::double_click_ms",
                               MOUSE_DOUBLE_DEFAULT_MS)));
}


static void
handle_event(struct state *state, const struct event *event)
{
    struct editor *editor = &state->editor;

    /* A dialog which the editor opened by itself (the question of ssh) has
     * the events until it is finished. */
    if (state->layers.count > 0) {
        struct layer_event layer_event;

        if (layer_event_of(event, &layer_event) != 0) {
            layer_stack_event(&state->layers, &layer_event);
        }

        return;
    }
    switch (event->type) {
    case EVENT_KEY:
        if (event->key.pressed == 0) {
            break;
        }
        macro_core_fire(&editor->core, EV_KEY, "s", event->key.name);
        mouse_before_key(editor, event->key.name);
        editor_key(editor, event->key.name, event->key.text,
                   event->key.mods);
        break;
    case EVENT_MOUSE:
        if (event->mouse.action == MOUSE_HOVER) {
            break;
        }
        if (terms_mouse(&editor->terms,
                        event->mouse.action == MOUSE_PRESS ? TERMS_PRESS :
                        event->mouse.action == MOUSE_RELEASE ?
                        TERMS_RELEASE : TERMS_MOVE, event->mouse.button,
                        event->mouse.column, event->mouse.row) != 0) {
            break;
        }
        if (mouse_wheel_override(editor, &event->mouse) != 0) {
            break;
        }
        if (mouse_wheel_off(editor, &event->mouse) != 0) {
            break;
        }
        if (scrollctl_event(&state->scroll, &editor->windows,
                            event->mouse.action == MOUSE_PRESS ?
                            SCROLL_PRESS :
                            event->mouse.action == MOUSE_RELEASE ?
                            SCROLL_RELEASE : SCROLL_MOVE,
                            event->mouse.button, event->mouse.column,
                            event->mouse.row, event->mouse.mods,
                            config_int(&state->session->config,
                                       "mouse::wheel_lines",
                                       SCROLL_LINES_DEFAULT),
                            now_ms()) != 0) {
            break;
        }
        macro_core_fire(&editor->core, EV_MOUSE, "siii",
                        event->mouse.action == MOUSE_PRESS ? "press" :
                        event->mouse.action == MOUSE_RELEASE ? "release" :
                        "move", conv_long(event->mouse.row),
                        conv_long(event->mouse.column),
                        conv_long(event->mouse.button));
        mouse_handle(editor, &event->mouse);
        break;
    case EVENT_SELECTION_LOST:
        mouse_clipboard_taken(editor);
        break;
    case EVENT_RESIZE:
        if (macro_core_listens(&editor->core, EV_RESIZE) != 0) {
            const struct screen *screen = fe_screen(state->fe);

            macro_core_fire(&editor->core, EV_RESIZE, "ii",
                            conv_long(screen->rows),
                            conv_long(screen->columns));
        }
        break;
    case EVENT_CLOSE:
        if (editor->macros.process_depth > 0) {
            state->close_pending = 1;
        } else {
            editor_command(editor, "exit");
        }
        break;
    default:
        break;
    }
    if (editor->quit != 0) {
        state->quit = 1;
    }
}


/* Give the front end the color table and the roles of the scheme of the
 * session, and make the scheme the one which the core draws with. */
static void
set_front_end_colors(struct frontend *fe, struct session_env *session)
{
    struct screen_colors colors;

    colors_activate(&session->scheme);
    colors.table = session->scheme.table;
    colors.role_fg = session->scheme.role_fg;
    colors.role_bg = session->scheme.role_bg;
    fe_set_colors(fe, &colors);
}


/* What is done when the program is idle, and after every event: draw again
 * with the colors if the scheme changed. */
static void
idle_work(struct state *state)
{
    struct session_env *session = state->session;

    terms_set_contrast(&state->editor.terms, &session->scheme,
                       config_int(&session->config, "terminal::min_contrast",
                                  TERMS_MIN_CONTRAST));
    if (session->palette_serial != state->palette_seen) {
        set_front_end_colors(state->fe, session);
        state->palette_seen = session->palette_serial;
    }
}


/* One turn of the loop of the editor: draw, wait for an event or for the time
 * of the next piece of work, and handle it. */
static void
loop_step(struct state *state)
{
    struct editor *editor = &state->editor;
    struct event event;
    int wait;
    int scroll_wait;

    draw(state);
    wait = editor_wait_ms(editor);
    scroll_wait = scrollctl_wait(&state->scroll, now_ms());
    if (scroll_wait >= 0 && (wait < 0 || scroll_wait < wait)) {
        wait = scroll_wait;
    }
    {
        int fds[FE_WAIT_MAX];

        fe_set_wait_fds(state->fe, fds,
                        terms_fds(&editor->terms, fds, FE_WAIT_MAX));
    }
    mouse_settings(state);
    if (fe_wait_event(state->fe, &event, wait) != 0) {
        handle_event(state, &event);
        state->quiet_since = 0;
        state->idle_told = 0;
    } else {
        /* No key and no mouse event waits: one slice of an idle task. */
        editor_idle_run(editor, IDLE_BUDGET_MS);
        if (state->idle_told == 0 &&
            macro_core_listens(&editor->core, EV_IDLE) != 0) {
            long long now = now_ms();

            if (state->quiet_since == 0) {
                state->quiet_since = now;
            } else if (now - state->quiet_since >= IDLE_EVENT_MS) {
                macro_core_fire(&editor->core, EV_IDLE, "");
                state->idle_told = 1;
            }
        }
    }
    editor_events_run(editor, CORE_BUDGET_MS);
    mouse_sync_clipboard(editor);
    scrollctl_tick(&state->scroll, &editor->windows, now_ms());
    editor_poll(editor);
    {
        const struct screen *screen = fe_screen(state->fe);

        askdialog_step(&state->askdialog, screen->columns, screen->rows);
    }
    if (editor->quit != 0) {
        state->quit = 1;
    }
    idle_work(state);
}


/* One turn of the loop for the primitive process.  Returns zero when the
 * editor is about to end, so that process ends too. */
static int
process_step(void *context)
{
    struct state *state = context;

    if (state->quit != 0 || state->close_pending != 0) {
        return 0;
    }
    loop_step(state);

    return state->quit == 0 && state->close_pending == 0;
}


/* The name of the running program, for the directory of the macros. */
static void
program_path(const char *argv0, char *path, size_t size)
{
    ssize_t length = readlink("/proc/self/exe", path, size - 1);

    if (length <= 0) {
        snprintf(path, size, "%s", argv0);

        return;
    }
    path[length] = '\0';
}


/* The program which ssh runs to ask a question: LMSB_ASKPASS_HELPER, or
 * lmsb-askpass in the directory of the editor. */
static void
askpass_helper_path(const char *program, char *path, size_t size)
{
    const char *given = getenv("LMSB_ASKPASS_HELPER");
    const char *slash;

    if (given != NULL && given[0] != '\0') {
        snprintf(path, size, "%s", given);

        return;
    }
    slash = strrchr(program, '/');
    if (slash == NULL) {
        path[0] = '\0';

        return;
    }
    snprintf(path, size, "%.*s/lmsb-askpass", conv_int(slash - program),
             program);
}


/* The questions of macros (ask_user) are shown in the same dialog; the
 * answers go back to the core. */
static int
macro_ask(void *context, int id, enum ask_kind kind, const char *prompt)
{
    struct state *state = context;

    return askdialog_add(&state->askdialog, id,
                         kind == ASK_KIND_SECRET ? ASKPASS_SECRET :
                         kind == ASK_KIND_YESNO ? ASKPASS_YESNO :
                         ASKPASS_INFO, prompt);
}


static void
macro_ask_cancel(void *context, int id)
{
    struct state *state = context;

    askdialog_withdraw(&state->askdialog, id);
}


static void
macro_answer(void *context, int id, const char *answer)
{
    struct state *state = context;

    macro_core_answer(&state->editor.core, id, answer);
}


/* Let the questions of the macros (ask_user, the questions of ssh which the
 * module remote serves) be asked in a dialog (askdialog.h). */
static void
askpass_begin(struct state *state, const char *program)
{
    char helper[PATH_MAX];
    struct core_asker asker;

    askdialog_init(&state->askdialog, NULL, &state->layers);
    asker.ask = macro_ask;
    asker.cancel = macro_ask_cancel;
    asker.context = state;
    macro_core_set_asker(&state->editor.core, &asker);
    macro_core_set_layers(&state->editor.core, &state->layers);
    macro_core_set_host(&state->editor.core, &state->host);
    askdialog_set_answer(&state->askdialog, macro_answer, state);
    askpass_helper_path(program, helper, sizeof helper);
    macro_core_set_helper(&state->editor.core, helper);
}


/* The questions are answered with a cancel before the editor ends, and the
 * private directory goes after the shared connections are closed. */
static void
askpass_end_questions(struct state *state)
{
    askdialog_free(&state->askdialog);
}



/* Whether the name is a directory, which opens dired and not a file. */
static int
is_directory(const char *name)
{
    struct stat info;

    return stat(name, &info) == 0 && S_ISDIR(info.st_mode) != 0;
}


/* Open dired on the directory name.  When in_window is zero the window keeps
 * its buffer.  Returns zero when dired is open; otherwise the reason is copied
 * into text, and the editor has it as its message. */
static int
open_directory(struct editor *editor, const char *name, int in_window,
               char *text, size_t size)
{
    struct macro_value args[2];
    struct macro_value result;
    struct macro_error error;
    int failed = 0;

    memset(args, 0, sizeof args);
    memset(&result, 0, sizeof result);
    memset(&error, 0, sizeof error);
    editor->message[0] = '\0';
    editor->message_is_error = 0;
    if (macro_value_set_string(&args[0], name) != 0) {
        failed = 1;
    }
    macro_value_set_bool(&args[1], in_window != 0);
    if (failed == 0 &&
        macro_execute_args(editor->engine, NULL, "dired::open_named",
                           args, 2, &result, &error) != 0) {
        failed = 1;
    }
    if (editor->message_is_error != 0) {
        failed = 1;
    }
    snprintf(text, size, "%s", editor->message);
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&result);

    return failed;
}


/* Open the named files, in order.  The first name which can be opened is
 * shown in the window: a file is shown as its buffer, and a directory as
 * dired.  Each of the others gets a buffer of its own, which is not shown,
 * in the buffer list (a directory gets a dired buffer).  A name which cannot
 * be opened gives its message in the status row, and the others are still
 * opened.  The count of the failures is written to failures, and dir_shown
 * is set when the window shows dired.  Returns FILES_ERROR when no name was
 * opened, and otherwise the status of the file which is shown. */
static enum files_status
open_names(struct editor *editor, const struct args *args, char *text,
           size_t size, int *failures, int *dir_shown)
{
    enum files_status shown_status = FILES_ERROR;
    enum files_status status;
    int shown = 0;
    size_t i;

    *failures = 0;
    *dir_shown = 0;
    for (i = 0; i < args->file_count; i++) {
        const char *name = args->files[i];

        if (is_directory(name) != 0) {
            if (open_directory(editor, name, shown == 0, text, size) == 0) {
                if (shown == 0) {
                    shown = 1;
                    shown_status = FILES_OK;
                    *dir_shown = 1;
                }
            } else {
                *failures += 1;
                editor_message(editor, 1, text);
            }
        } else if (shown == 0) {
            status = editor_open(editor, name, text, size);
            if (status != FILES_ERROR) {
                shown = 1;
                shown_status = status;
            } else {
                *failures += 1;
                editor_message(editor, 1, text);
            }
        } else {
            struct bufent *entry = NULL;
            int existing = 0;

            status = filebuf_open(&editor->buffers, &editor->windows,
                                  &editor->macros, name, 0, &entry,
                                  &existing, text, size);
            if (status != FILES_ERROR) {
                if (args->read_only != 0) {
                    buffer_set_read_only(entry->buffer, 1);
                }
            } else {
                *failures += 1;
                editor_message(editor, 1, text);
            }
        }
    }

    return shown_status;
}


int
main(int argc, char **argv)
{
    struct state state;
    struct args args;
    struct session_places places;
    struct session_env *session;
    char error[200];
    char text[EDITOR_MESSAGE];
    char program[PATH_MAX];
    char directory[PATH_MAX];
    char dirs[EDITOR_DIRS][PATH_MAX];
    const char *macro_path;
    const char *families[8 + 1];
    int columns;
    int rows;
    size_t family_count = 0;
    size_t i;
    struct editor *editor = &state.editor;

    if (args_parse(argc, argv, &args, error, sizeof error) != 0) {
        fprintf(stderr, "%s\n%s", error, args_short_usage());

        return 2;
    }
    if (args.help != 0) {
        fputs(args_help_text(), stdout);

        return 0;
    }

    memset(&state, 0, sizeof state);
    setlocale(LC_ALL, "");
    session = malloc(sizeof *session);
    if (session == NULL) {
        return 1;
    }
    session_env_init(session);
    state.session = session;
    memset(&places, 0, sizeof places);
    places.config_override = getenv("LMSB_CONFIG");
    places.home = getenv("HOME");
    places.state_override = getenv("LMSB_STATE_DIR");
    places.directory = getcwd(directory, sizeof directory) != NULL ?
        directory : NULL;
    session_env_load_config(session, &places);

    if (editor_init(editor, START_COLUMNS, START_ROWS - 2) != 0) {
        return 1;
    }
    if (argc > 1) {
        editor->macros.program_args = argv + 1;
        editor->macros.program_arg_count = conv_size(argc - 1);
    }
    program_path(argv[0], program, sizeof program);
    macro_path = getenv("LMSB_MACRO_PATH");
    if (macro_path == NULL || macro_path[0] == '\0') {
        macro_path = config_string(&session->config, "macro::path", NULL);
    }
    editor_set_dirs(editor, dirs, macro_dirs(program, macro_path, dirs,
                                             EDITOR_DIRS));
    layer_stack_init(&state.layers);
    state.host.stack = &state.layers;
    state.host.next_event = layer_next_event;
    state.host.size = layer_size;
    state.host.context = &state;
    macro_dialog_init(&state.dialogs, &state.host);
    macro_dialog_install(&editor->macros, &state.dialogs);
    askpass_begin(&state, program);
    session_env_start(session, &places, editor->dirs, editor->dir_count);
    macro_config_attach(session);
    keys_setup(&state, session);
    bufferlist_set_hooks(&editor->buffers, editor_changed, editor);
    file_set_backup(&editor->file,
                    session_backup_policy(config_bool(&session->config,
                                                      "backup", 1),
                                          config_string(&session->config,
                                                        "backup::policy",
                                                        NULL)));
    file_set_backup_keep(config_int(&session->config, "backup::keep",
                                    FILE_BACKUP_KEEP));
    highlight_set_limit(&editor->highlight,
                        conv_size(config_int(&session->config,
                                             "highlight::limit",
                                             HL_LIMIT_DEFAULT)));
    file_set_backup_dir(config_string(&session->config, "backup::dir", ""));
    if (session->notes[0] != '\0') {
        fputs(session->notes, stderr);
    }
    if (editor_startup(editor, text, sizeof text) != 0) {
        fprintf(stderr, "lmsb: %s\n", text);
    } else if (editor_user_startup(editor, text, sizeof text) != 0) {
        fprintf(stderr, "lmsb: %s\n", text);
    }
    if (args.ide != 0) {
        struct macro_value name;
        struct macro_value result;
        struct macro_error ide_error;

        /* The control server is the module ide: it starts on the socket
         * which the option names, or on the default one. */
        memset(&name, 0, sizeof name);
        memset(&result, 0, sizeof result);
        editor->message[0] = '\0';
        editor->message_is_error = 0;
        if (macro_value_set_string(&name, args.ide_path != NULL ?
                                   args.ide_path : "") != 0 ||
            macro_execute_args(editor->engine, NULL, "ide::start_named",
                               &name, 1, &result, &ide_error) != 0) {
            fprintf(stderr, "lmsb: cannot start the control server\n");
        } else if (editor->message_is_error != 0) {
            fprintf(stderr, "lmsb: %s\n", editor->message);
        }
        macro_value_clear(&name);
        macro_value_clear(&result);
    }
    if (args.file_count > 0) {
        int failures = 0;
        int dir_shown = 0;
        enum files_status status = open_names(editor, &args, text,
                                              sizeof text, &failures,
                                              &dir_shown);

        if (status == FILES_ERROR && args.file_count == 1) {
            fprintf(stderr, "lmsb: cannot read %s\n", text);
            macro_dialog_free(&state.dialogs);
            askpass_end_questions(&state);
            editor_free(editor);
            session_env_free(session);
            free(session);

            return 1;
        }
        if (status == FILES_NEW && editor->builtin_keys == 0 &&
            failures == 0) {
            editor_message(editor, 0, "New file.");
        }
        if (status != FILES_ERROR && dir_shown == 0) {
            session_env_apply_file(session, &editor->file);
        }
    } else {
        editor_command(editor, editor->builtin_keys == 0 ? "session::restore" :
                       "state_restore");
    }
    if (args.read_only != 0) {
        buffer_set_read_only(editor->buffer, 1);
    }
    if (editor->builtin_keys == 0) {
        editor_command(editor, "search::restore_state");
    }

    /* The size of the window: the one saved in the configuration, unless the
     * option asks for the default or the saved one is missing or bad. */
    config_window_size(&session->config, START_COLUMNS, START_ROWS,
                       args.default_size, &columns, &rows);
    {
        const char *family = config_string(&session->config, "font::family",
                                           NULL);

        if (family != NULL) {
            families[family_count] = family;
            family_count++;
        }
    }
    for (i = 0; first_choices[i] != NULL && family_count < 8; i++) {
        families[family_count] = first_choices[i];
        family_count++;
    }
    families[family_count] = NULL;

    state.fe = fe_open(columns, rows, families,
                       config_number(&session->config, "font::size",
                                     START_SIZE));
    if (state.fe == NULL) {
        macro_dialog_free(&state.dialogs);
        askpass_end_questions(&state);
        editor_free(editor);
        session_env_free(session);
        free(session);

        return 1;
    }
    state.ui.context = &state;
    state.ui.font_names = ui_font_names;
    state.ui.font_family = ui_font_family;
    state.ui.font_size = ui_font_size;
    state.ui.set_font = ui_set_font;
    editor->macros.ui = &state.ui;
    editor->macros.bell = ring_bell;
    editor->macros.bell_context = &state;
    editor->mouse.hooks.context = &state;
    editor->mouse.hooks.own = selection_own;
    editor->mouse.hooks.fetch = selection_fetch;
    set_front_end_colors(state.fe, session);
    state.palette_seen = session->palette_serial;

    editor->macros.process = process_step;
    editor->macros.process_context = &state;
    {
        struct sigaction action;

        memset(&action, 0, sizeof action);
        action.sa_handler = stop_handler;
        sigemptyset(&action.sa_mask);
        stop_target = editor->engine;
        sigaction(SIGINT, &action, NULL);
        if (coverage_wanted()) {
            action.sa_handler = terminate_handler;
            sigaction(SIGTERM, &action, NULL);
        }
    }
    macro_core_fire(&editor->core, EV_STARTUP, "");
    while (state.quit == 0) {
        loop_step(&state);
        if (terminate_requested != 0) {
            state.quit = 1;
        }

        /* The window was closed while a macro ran process. */
        if (state.close_pending != 0) {
            state.close_pending = 0;
            editor_command(editor, "exit");
            if (editor->quit != 0) {
                state.quit = 1;
            }
        }
    }
    editor->macros.process = NULL;
    stop_target = NULL;

    /* A normal exit, by a key or by closing the window: keep the size and
     * the font, the session, and forget the recovery files. */
    remember_size(&state);
    remember_font(&state);
    save_config(&state);
    if (editor->builtin_keys == 0) {
        editor_command(editor, "search::save_state");
    }
    editor_command(editor, editor->builtin_keys == 0 ? "session::save_quiet" :
                   "state_save");
    if (editor->message_is_error != 0 && editor->message[0] != '\0') {
        fprintf(stderr, "lmsb: %s\n", editor->message);
    }
    macro_core_fire(&editor->core, EV_SHUTDOWN, "");
    macro_core_deliver(&editor->core, SHUTDOWN_BUDGET_MS);

    /* A script which stops the program also stops the display at once, and
     * the program ends when it loses the display: write the count first. */
    macro_coverage_flush(editor->engine);
    macro_config_attach(NULL);
    editor->macros.bell = NULL;
    fe_close(state.fe);
    macro_dialog_free(&state.dialogs);
    askpass_end_questions(&state);
    editor_free(editor);
    session_env_free(session);
    free(session);

    return 0;
}
