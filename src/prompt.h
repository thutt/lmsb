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
 * The prompt of lmsb: the command line row where a person types a line of text
 * (a file name, a search pattern, a command), the one key answers of a
 * question such as "Write changes? (y/n/Esc)", the history of what was typed
 * (one list for each kind of prompt), the completion of file names and of
 * command names, and the message line.  It is the module of the items M05
 * and C08.  The interface of the first, simple version (prompt_start,
 * prompt_key, prompt_keys and prompt_choice) is kept; the functions which
 * macro_edit.h names (macro_edit_ask and macro_edit_prompt) are filled by
 * macro_dialog.c with the widgets of this module.
 *
 * The editing of a line.  Enter ends the line, Esc and Ctrl-G give it up.
 * Backspace and Del remove a character, Left and Right move by a character,
 * Home and End go to the ends, Ctrl-Left and Ctrl-Right move by a word, and
 * Ctrl-U removes everything before the cursor.  A character is always a whole
 * UTF-8 sequence.  A key which makes a printable character inserts it at the
 * cursor if it fits; any other key is ignored.
 *
 * A session is a line with a history and a completion.  Up and Down walk the
 * history of the kind of the prompt (Up to older lines); Down after the
 * newest line gives back what was typed.  Tab completes the text before the
 * cursor: the choices are the file names or the command names which start
 * with it; one choice is completed, several are completed as far as they are
 * the same, and a second Tab in a row, or a Tab which can add nothing, asks
 * for a menu of the choices (see want_menu).  The names of files and of
 * directories are completed with complete_path (complete.h).  A line which
 * ends with Enter is added to its history.  A prompt for buffers shows the
 * matches live (prompt_session_buffers).
 *
 * The module needs no display, so that it can be tested alone.  The caller
 * feeds it the keys as the front end reports them: a name (see keynames.h)
 * and the text of the key.  The widgets at the end show a session or a
 * question in a layer (layer.h) on the bottom row.
 */

#ifndef PROMPT_H
#define PROMPT_H

#include "complete.h"
#include "layer.h"
#include "menu.h"

#include <stddef.h>

#define PROMPT_MAX 256
#define PROMPT_MESSAGE 512
#define HISTORY_KINDS 32
#define HISTORY_NAME 32
#define HISTORY_LIMIT 50

enum prompt_state {
    PROMPT_EDITING,
    PROMPT_DONE,
    PROMPT_CANCELLED
};

struct prompt_line {
    char text[PROMPT_MAX];
    size_t length;
    size_t cursor;          /* A byte offset, at the start of a character. */
};


/* Start with the given text in the line (it is cut if too long).  The cursor
 * is at the end. */
void
prompt_start(struct prompt_line *line, const char *initial);


/* Put the cursor before the character which covers the given column of the
 * text (counting from zero); a column past the end puts it at the end. */
void
prompt_line_place(struct prompt_line *line, int column);


/*
 * Handle one key.  Enter and Keypad-Enter end the line (PROMPT_DONE), Esc
 * gives it up (PROMPT_CANCELLED); the other keys edit the line as the
 * description at the top says.
 */
enum prompt_state
prompt_key(struct prompt_line *line, const char *name, const char *text);


/*
 * For tests: type a string of keys.  A newline is Enter, a backspace
 * character is Backspace, the escape character is Esc, a space is the key
 * named "space", and every other character (or UTF-8 sequence) is a key
 * which makes it.  Stops at Enter or Esc, and returns the state then;
 * PROMPT_EDITING if the keys ran out.
 */
enum prompt_state
prompt_keys(struct prompt_line *line, const char *keys);


/*
 * The answer to a question of one key.  "choices" are the letters which
 * answer it, in lower case.  Returns the letter (a capital letter gives the
 * lower case one) if the key is one of them, zero for Esc, and -1 for any
 * other key, which is ignored.
 */
int
prompt_choice(const char *choices, const char *name, const char *text);


/* The history. */

struct history_list {
    char name[HISTORY_NAME];
    char **entries;
    size_t count;
};

struct history {
    struct history_list lists[HISTORY_KINDS];
    size_t count;
    size_t limit;
};


/* Make an empty history which keeps "limit" lines of each kind. */
void
history_init(struct history *history, size_t limit);


void
history_free(struct history *history);


/*
 * Add a line to the history of the kind (a name; a name which is longer than
 * HISTORY_NAME - 1 bytes is cut).  An empty line is not added; a line which
 * is in the list already moves to the end; the oldest line goes when there
 * are more than the limit.  Returns nonzero if memory is short or there are
 * too many kinds.
 */
int
history_add(struct history *history, const char *kind, const char *text);


/* The number of lines of the kind (zero if it has none). */
size_t
history_count(const struct history *history, const char *kind);


/* A line of the kind: index 0 is the oldest.  NULL if there is none. */
const char *
history_entry(const struct history *history, const char *kind, size_t index);


/* The kinds which have lines, for saving the history. */
size_t
history_kind_count(const struct history *history);


const char *
history_kind_name(const struct history *history, size_t index);


/* A session. */

#define PROMPT_LIVE_LINES 8

enum prompt_completion {
    PROMPT_COMPLETE_NONE,
    PROMPT_COMPLETE_FILES,
    PROMPT_COMPLETE_NAMES,
    PROMPT_COMPLETE_DIRS,           /* Like files, directories only. */
    PROMPT_COMPLETE_BUFFERS         /* See prompt_session_buffers. */
};

/*
 * What the prompt asks of its surroundings, so that the history and the
 * completion are not part of it: the editor fills these functions with macros
 * (macro_dialog.c; the modules prompt and complete).  Any of them may be NULL,
 * which means there is no history, or no choices.  Each returns nonzero if
 * memory is short or the macro failed.
 *
 *   history_load  The lines of the history of the kind, the oldest first.
 *   history_add   Give a line, which ended with Enter, to the history.
 *   complete      The choices which complete the text (see below) for a
 *                 prompt of the kind (files, directories or the names which
 *                 the session has), each the whole text with the last word
 *                 completed.  Case is ignored when ignore_case is not zero.
 *   buffer_rank   The numbers (from 0) of the buffers which match the typed
 *                 text, best first, in "out" (room for "count"); "matches" is
 *                 how many.
 *   buffer_text   The text which Tab puts into the line of a buffer prompt,
 *                 given the ranked buffers; empty when there is nothing to
 *                 add.
 */
struct prompt_services {
    void *context;
    int (*history_load)(void *context, const char *kind,
                        struct completion *lines);
    int (*history_add)(void *context, const char *kind, const char *text);
    int (*complete)(void *context, enum prompt_completion kind,
                    const char *text, int ignore_case, char *const *names,
                    size_t name_count, struct completion *out);
    int (*buffer_rank)(void *context, const char *typed,
                       const struct complete_buffer *buffers, size_t count,
                       size_t *out, size_t *matches);
    int (*buffer_text)(void *context, const char *typed,
                       const struct complete_buffer *buffers, size_t count,
                       const size_t *ranked, size_t matches, char *out,
                       size_t size);
};


/*
 * The services of a part of the program which starts a session and does not
 * know the editor (the dialogs): the program gives them with
 * prompt_set_default_services (macro_dialog_install does it), and
 * prompt_default_services returns them, or NULL when there are none.
 */
void
prompt_set_default_services(const struct prompt_services *services);


const struct prompt_services *
prompt_default_services(void);


struct prompt_session {
    struct prompt_line line;
    const struct prompt_services *services;     /* Or NULL for none. */
    char kind[HISTORY_NAME];
    struct completion lines;            /* The history, oldest first. */
    int loaded;                         /* "lines" has been asked for. */
    size_t walk;                        /* A line, counting from newest. */
    int walking;                        /* The history is being walked. */
    char typed[PROMPT_MAX];             /* The text before the walk began. */
    enum prompt_completion completion;
    char *const *names;                 /* For PROMPT_COMPLETE_NAMES. */
    size_t name_count;
    int tabbed;                         /* The last key was Tab. */
    struct completion choices;          /* Valid when want_menu is not 0. */
    int want_menu;
    int ignore_case;                    /* For the names of files. */
    int fresh;                          /* The text is a default prefix. */
    int select_all;                     /* The whole text is selected. */
    const struct complete_buffer *buffers;      /* For the buffer prompt. */
    size_t buffer_count;
    size_t *ranked;                     /* The matching buffers, best first. */
    size_t matches;
    size_t selected;                    /* An index into "ranked". */
    int moved;                          /* Up or Down chose a buffer. */
};


/*
 * Start a session with the text in the line.  "services" (or NULL for none)
 * and "kind" say where the lines of the history go and where the choices
 * come from; "names" must stay as long as the session.
 */
void
prompt_session_start(struct prompt_session *session, const char *initial,
                     const struct prompt_services *services, const char *kind,
                     enum prompt_completion completion,
                     char *const *names, size_t name_count);


void
prompt_session_free(struct prompt_session *session);


/*
 * Handle one key of the session.  Besides what prompt_key does it walks the
 * history (Up, Down) and completes (Tab).  When a second Tab in a row finds
 * several choices, want_menu is set and the choices are in "choices": the
 * caller shows a menu and gives the one that was chosen to
 * prompt_session_choose.  The line is added to the history at Enter.
 */
enum prompt_state
prompt_session_key(struct prompt_session *session, const char *name,
                   const char *text);


/*
 * Mark the text of the line as a default which the person may keep: the
 * first key typed replaces all of it if it makes a slash, a tilde or a dollar
 * sign (the start of a whole name); any other key edits it as usual, so that
 * a name typed at once is appended to it ("Edit file: /home/me/src/" and then
 * "main.c").  Used for the current directory in the prompts for files.
 */
void
prompt_session_default_text(struct prompt_session *session);


/*
 * Select the whole text of the line, as a field does which shows an old value:
 * the first key typed replaces all of it if it makes a character, Backspace
 * and Del clear it, and any other key (a cursor key, Enter) takes the
 * selection away and acts on the text as usual.
 */
void
prompt_session_select_all(struct prompt_session *session);


/*
 * Make the session a buffer prompt (PROMPT_COMPLETE_BUFFERS) over the
 * buffers, which must stay as long as the session.  The matches of the text
 * typed are kept live (see the top of complete.h for the order): the first
 * PROMPT_LIVE_LINES of them are shown under the prompt by the widget, Up and
 * Down choose among all of them (the history is not walked), and Enter puts
 * the chosen buffer's name in the line.  An empty line which no key has
 * moved stays empty at Enter, so that the caller can switch to the previous
 * buffer.  Tab completes as complete_buffer_text says, and a Tab which can
 * add nothing asks for a menu of the names.  Returns nonzero if memory is
 * short.
 */
int
prompt_session_buffers(struct prompt_session *session,
                       const struct complete_buffer *buffers, size_t count);


/* The text of a line of the live list for the buffer: its name and its path.
 * It is cut to fit "size". */
void
prompt_live_label(const struct complete_buffer *buffer, char *out,
                  size_t size);


/* Replace the text before the cursor by the choice (the end of a menu). */
void
prompt_session_choose(struct prompt_session *session, const char *choice);


/* For tests: the keys of prompt_keys, and a tab character is Tab. */
enum prompt_state
prompt_session_keys(struct prompt_session *session, const char *keys);


/* The message line. */

struct message_line {
    char text[PROMPT_MESSAGE];
    int is_error;
};


void
message_line_set(struct message_line *line, int is_error, const char *text);


/* A key was pressed: a message stays until the next key.  Returns nonzero if
 * there was a message which is now gone. */
int
message_line_key(struct message_line *line);


/* Draw the message in the row of the screen with the given colours; an error
 * is marked by a bang in the first column and by its colour. */
void
message_line_draw(const struct message_line *line, struct screen *screen,
                  int row, uint8_t role);


/* The widgets. */

struct prompt_widget;


/*
 * A line of text on the bottom row of a screen of the given size, with the
 * question in front of it.  The session must stay as long as the widget.
 */
struct prompt_widget *
prompt_widget_line(struct prompt_session *session, const char *question,
                   int columns, int rows);


/* A question answered by one key of "choices" (or Esc). */
struct prompt_widget *
prompt_widget_choice(const char *question, const char *choices, int columns,
                     int rows);


void
prompt_widget_free(struct prompt_widget *widget);


struct layer *
prompt_widget_layer(const struct prompt_widget *widget);


/* PROMPT_EDITING until it is done; PROMPT_DONE or PROMPT_CANCELLED. */
enum prompt_state
prompt_widget_state(const struct prompt_widget *widget);


/* The letter of a question of one key, or zero for Esc. */
int
prompt_widget_answer(const struct prompt_widget *widget);

#endif
