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
 * The editor: the part of lmsb which is neither the screen nor the window
 * system. It owns the buffer, the view, the file, the macro engine and the last
 * message, loads the start-up file lmsb.cb, and handles one key at a time.  It
 * needs no display, so that the keys of lmsb.cb, the saving and the leaving can
 * be tested alone (tests/test_editor.c); main.c draws it and feeds it keys.
 *
 * Keys.  A key is given by its name (keynames.h: Left, Alt-x, Ctrl-Home,
 * Keypad-Enter) and the text which it makes.  The command of the key is the
 * one which a macro gave to assign_to_key under the name in angle brackets,
 * as the manual writes it: assign_to_key ("<Alt-x>", "exit").  A macro is
 * named in full in a command, as in "lmsb::end_key"; a primitive by its name.
 * A key which has no assignment and makes text runs the macro
 * lmsb::_invalid_key if the start-up file defines it, and otherwise
 * self_insert: this is the action of a typed character, as in the original.  A
 * key with neither does nothing.
 *
 * Messages.  The last message of the engine (a message, an error, "Wrote N
 * bytes ...") is kept in "message" until the next key; an error of a macro is
 * the text "file:line:column: message (in macro)" and never closes the
 * editor.
 *
 * Start-up.  The start-up file lmsb.cb, which defines the module lmsb, is found
 * in a list of directories: the directories of the environment variable
 * LMSB_MACRO_PATH (a list separated by colons, searched in order, the first
 * file found wins; empty entries and directories which do not exist are
 * skipped), then the directory macros beside the program, and
 * ../share/lmsb/macros relative to the program (macro_dirs).  The loader of
 * the engine uses the same list for every other file, so that a module is
 * found by its name in the path: NAME.cb.
 * If no file is found, or it does not load, the editor uses a built-in table of
 * the keys (the cursor and editing keys, Alt-w, Alt-x, Alt-e) so that it stays
 * usable, and says so.
 */

#ifndef EDITOR_H
#define EDITOR_H

#include "buffer.h"
#include "bufferlist.h"
#include "build.h"
#include "cursor.h"
#include "files.h"
#include "filewatch.h"
#include "highlight.h"
#include "idle.h"
#include "ide.h"
#include "macro.h"
#include "macro_core.h"
#include "macro_edit.h"
#include "macro_keys.h"
#include "macro_marks.h"
#include "mouse.h"
#include "window.h"
#include "termwin.h"

#include <limits.h>
#include <stddef.h>

#define EDITOR_DIRS 16
#define EDITOR_MESSAGE 512

struct editor {
    struct buffer *buffer;
    struct view view;
    struct file file;
    struct macro_editor macros;
    struct build build;
    struct ide ide;
    struct file_buffers filehooks;  /* How the file handlers reach buffers. */
    struct macro_marks marks;
    struct macro_keys keys;
    struct bufferlist buffers;  /* The table: the slot is the fields above. */
    struct windows windows;     /* The tiling; its live view is "view". */
    struct highlight highlight; /* The roles of the text (highlight.h). */
    struct terms terms;         /* The terminals (termwin.h). */
    struct mouse mouse;         /* The state of the mouse (mouse.h). */
    struct filewatch watch;     /* Files changed on disk (filewatch.h). */
    struct idle idle;           /* Tasks done in the idle time (idle.h). */
    struct macro_core core;     /* Events and jobs of the macros. */
    struct macro_engine *engine;
    char message[EDITOR_MESSAGE];
    int message_is_error;
    int builtin_keys;
    int quit;
    char dirs[EDITOR_DIRS][PATH_MAX];
    size_t dir_count;
    char user_macro[PATH_MAX];  /* The macro file of the user, or empty. */
    char user_error[400];       /* Why it failed to load, or empty. */
};


/* Make an editor with an empty buffer and a view of the given size, and an
 * engine with the language, editor and file primitives.  Returns nonzero if
 * memory is short. */
int
editor_init(struct editor *editor, size_t width, size_t height);


void
editor_free(struct editor *editor);


/* Where questions and prompts go (macro_edit.h); the context is given to
 * them.  With none, a question is answered by Esc. */
void
editor_set_hooks(struct editor *editor, void *context, macro_edit_ask ask,
                 macro_edit_prompt prompt);


/*
 * The directories where macro files are looked for, in order: "env" (the value
 * of LMSB_MACRO_PATH, or NULL: directories separated by colons, of which the
 * empty entries and the ones which are no directory are left out), the
 * directory macros in the directory of the program "exe_path" and the
 * directory ../share/lmsb/macros relative to that directory of the program.
 * The two defaults are always last; if there is not room
 * for all, the entries of the path give way.  Returns how many were written
 * (at most "max").
 */
size_t
macro_dirs(const char *exe_path, const char *env, char dirs[][PATH_MAX],
           size_t max);


/* Set the directories for macro files (a copy). */
void
editor_set_dirs(struct editor *editor, char dirs[][PATH_MAX], size_t count);


/*
 * Load the start-up file lmsb.cb from the directories and run its _init.
 * Returns zero if it was loaded.  Otherwise the editor uses the built-in
 * keys, a sentence is written to "text" (what was wrong, for the standard
 * error), and the result is 1 if there was no file and 2 if the file failed to
 * load.  The message of the editor is a shorter sentence that ends with
 * "using the built-in keys.", so that the status row says so.
 */
int
editor_startup(struct editor *editor, char *text, size_t size);


/*
 * Set the macro file of the user: the whole path of user.cb, which lmsb runs
 * at the start after lmsb.cb.  An empty path (the default) means there is
 * none.  main.c puts the file next to the configuration file.
 */
void
editor_set_user_macro(struct editor *editor, const char *path);


/*
 * Load the macro file of the user, if there is one, and run its _init.  Call
 * it after editor_startup.  Returns zero when there is no such file or it was
 * loaded, and nonzero when the file exists and failed (it cannot be read or
 * has an error); then a sentence with the file, the line and the column is
 * written to "text" and set as the message of the editor, and the editor
 * works as it does without the file.
 */
int
editor_user_startup(struct editor *editor, char *text, size_t size);


/* Read the file into the buffer (the command line argument); the result is
 * that of file_open and the message is in "text". */
enum files_status
editor_open(struct editor *editor, const char *path, char *text, size_t size);


/* Set the message line (and say whether it is an error). */
void
editor_message(struct editor *editor, int is_error, const char *text);


/* Run a command (a macro or primitive name and arguments, as assign_to_key
 * takes them).  An error of the macro becomes the message; the editor goes
 * on.  Returns zero, or nonzero if the command failed. */
int
editor_command(struct editor *editor, const char *command);


/* Do what the idle loop owes the build, the control server and the network
 * jobs: read what came in, answer and deliver.  Never blocks. */
void
editor_poll(struct editor *editor);


/* The time which the main loop may wait for an event: the shortest of the
 * waits of the build, the control server and the network, or -1 for ever.  It
 * is 0 while an idle task has work. */
int
editor_wait_ms(const struct editor *editor);


/*
 * Run one slice of one idle task (idle.h): the next task in turn, with the
 * budget in milliseconds (the budget IDLE_BUDGET_MS in the loop of the
 * editor).  The buffer of the task is the current buffer during the slice
 * and the buffer which was current is current again afterwards.  A task ends
 * when its command returns 0 (or anything but a number), when it fails (the
 * message is shown) and when its buffer is gone.  Does nothing when a slice
 * runs already or a macro waits for events in process ().  The main loop
 * calls it only when no event waits.  Returns 1 if a slice ran or a task
 * ended, else 0.
 */
int
editor_idle_run(struct editor *editor, int budget_ms);


/* The hook of the table of buffers for every change of a buffer (the other
 * windows, and the event buffer_changed of the macros). */
void
editor_changed(void *context, struct bufent *entry,
               const struct change *change);


/* Deliver the events which wait for the macros (jobs, timers, the events of
 * the core), within "budget_ms".  Returns how many were delivered. */
size_t
editor_events_run(struct editor *editor, int budget_ms);


/* The bits of statusrow_draw for the current buffer and the typing mode. */
int
editor_status_state(struct editor *editor);


/* Handle a key.  Returns zero, or nonzero if the key had no command. */
int
editor_key(struct editor *editor, const char *name, const char *text,
           int mods);


/* Handle the keys which a macro pushed back (push_back, push_keys), in the
 * order in which they were pushed, as if they had been typed. */
void
editor_keys_pushed(struct editor *editor);

#endif
