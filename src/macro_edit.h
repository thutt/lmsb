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
 * The primitives of the macro language which act on a buffer and a view:
 * insert, delete_char, up, down, left, right, beginning_of_line, end_of_line,
 * inq_position, move_abs and others (the list is in docs/MACRO-PRIMITIVES.txt).
 * They use only buffer.h and cursor.h, so the engine runs without a screen.
 *
 * Numbering.  The macro language counts lines and columns from ONE, as BRIEF
 * does; buffer.h and cursor.h count from zero.  These primitives convert.
 */

#ifndef MACRO_EDIT_H
#define MACRO_EDIT_H

#include "cursor.h"
#include "macro.h"
#include "matchmark.h"

#include <limits.h>
#include <stddef.h>
#include <time.h>

struct idle;

#define MACRO_EDIT_SAVED 64
#define MACRO_EDIT_TYPED 16
#define MACRO_EDIT_COMMAND 400

struct file;
struct macro_dialog;
struct macro_marks;
struct mouse;
struct macro_lang;
struct macro_keys;
struct bufferlist;
struct windows;
struct ide;
struct editor;
struct bufnum;
struct macro_search;
struct macro_core;
struct highlight;
struct macro_ui;
struct terms;

/*
 * Asks the person a question which is answered with one key.  "choices" are
 * the keys which answer it (for example "yn"; Esc always cancels).  Returns
 * the key which was chosen, or zero for Esc.
 */
typedef int (*macro_edit_ask)(void *context, const char *question,
                              const char *choices);

/* Asks for a line of text (same as macro_prompter of macro.h). */
typedef int (*macro_edit_prompt)(void *context, const char *prompt,
                                 const char *initial, char *answer,
                                 size_t size);

/*
 * What the editor primitives act on.  The editor makes one and keeps it.
 *
 * "file" is the file of the buffer which the view shows (src/files.h); the
 * primitives of macro_files.c need it.  "ask" and "prompt" are the questions
 * of the placeholder prompts (the later command line replaces them); with
 * none, a question is answered by Esc, so nothing is lost.  "typed" is the
 * text of the key which is being handled (UTF-8, or "\n" for Enter and
 * "\t" for Tab), which self_insert puts into the text.  "quit" is set by the
 * primitive exit when the editor is to leave.
 */
struct macro_editor {
    struct view *view;
    size_t saved_line[MACRO_EDIT_SAVED];
    size_t saved_column[MACRO_EDIT_SAVED];
    size_t saved_count;
    struct file *file;
    struct macro_marks *marks;  /* Marks, scrap and undo (macro_marks.h). */
    struct macro_lang *lang;    /* The state of macro_lang.c. */
    struct macro_keys *keys;    /* The key maps (macro_keys.h). */
    struct bufferlist *buffers; /* The table of buffers, or NULL. */
    struct windows *windows;    /* The windows, or NULL. */
    struct ide *ide;        /* The control server (ide.h), or NULL. */
    struct editor *host;    /* The editor, for the primitives by number. */
    struct bufnum *bufnum;  /* The watches of buffers (macro_bufnum.c). */
    int restore;            /* The read of restore_path keeps a place. */
    char restore_path[PATH_MAX];    /* The name of that file. */
    size_t restore_line;    /* The line (from zero) of that place. */
    size_t restore_column;  /* The column (from zero) of that place. */
    struct macro_core *core;    /* The core of the macros, or NULL. */
    struct macro_search *search;    /* The state of macro_search.c. */
    struct highlight *highlight;    /* Syntax highlighting, or NULL. */
    const struct macro_ui *ui;  /* The font hooks of macro_ui.c, or NULL. */
    struct terms *terms;        /* The terminals (termwin.h), or NULL. */
    struct idle *idle;          /* The idle tasks (idle.h), or NULL. */
    struct mouse *mouse;        /* The mouse (mouse.h), or NULL. */
    struct matchmark match;     /* The match of the last search. */
    void *hook_context;
    macro_edit_ask ask;
    macro_edit_prompt prompt;
    struct macro_dialog *dialogs;   /* The dialogs and prompts, or NULL. */
    char typed[MACRO_EDIT_TYPED];
    int overwrite;          /* Typing replaces text (insert_mode). */
    char last_command[MACRO_EDIT_COMMAND];  /* The command of the last key. */
    unsigned int repeat;    /* Times that command ran in a row. */
    int quit;
    /* For the primitives of macro_system.c and macro_build.c. */
    struct macro_system *system;    /* The state of file_pattern, or NULL. */
    const time_t *clock;    /* A fixed time for date and time, or NULL. */
    void (*bell)(void *context);    /* Rings the bell, or NULL. */
    void *bell_context;
    char *const *program_args;  /* The arguments of the program. */
    size_t program_arg_count;   /* How many, without the program name. */
    /* Waits for one event of the window and handles it, for the primitive
     * process; returns zero when there will be no more.  May be NULL. */
    int (*process)(void *context);
    void *process_context;
    unsigned int process_depth; /* Runs of process which are active. */
    int leave_process;          /* exit ended the innermost one. */
};


void
macro_editor_init(struct macro_editor *editor, struct view *view);


/* The cursor of a file which a handler reads (the session, the error list
 * and the reload of a changed file ask for it) goes to a line and a column,
 * counted from zero, when the text has arrived.  It is for the next read of
 * that file name only; the file layer clears it after the open, whether a
 * read was started or not. */
void
macro_editor_restore_view(struct macro_editor *editor, const char *path,
                          size_t line, size_t column);


/* Register the primitives and make the editor the user pointer of the
 * engine.  Returns nonzero on an error (a name already registered). */
int
macro_edit_register(struct macro_engine *engine, struct macro_editor *editor);

#endif
