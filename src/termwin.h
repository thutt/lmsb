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
 * Terminals in windows: the glue between the emulator (term.h), the pseudo
 * terminal (pty.h), the buffers and the windows.
 *
 * A terminal has a buffer of its own in the table of buffers (the name is
 * "*term:PROGRAM*"), which holds the scrollback as text when it is asked for.
 * A window shows the terminal LIVE when its field "term" is the number of the
 * terminal: then it draws the cell grid of the emulator instead of the text
 * of the buffer, and the keys which are typed in it go to the program.  With
 * the field zero the same window shows the buffer, which is the text of the
 * scrollback and of the screen, read only in the sense that nothing writes
 * to it but the terminal: there the normal commands (search, marks, copy)
 * work.  term_scrollback switches a window between the two.
 *
 * The size of the terminal is the size of the text rectangle of the window
 * which shows it (the smallest one if there are several), and follows every
 * change of the layout.
 *
 * Keys.  In a live window every key is turned into the bytes a terminal
 * expects (term_key_bytes) and sent, except: the prefix key (default
 * Ctrl-]), after which the next key is a command of the editor, or the prefix
 * key again, which sends it to the program; Shift-PgUp and Shift-PgDn, which
 * scroll through the scrollback; Shift-Ins, which pastes the scrap.  The
 * mouse wheel scrolls, and a drag of the left button selects text which goes
 * to the scrap when the button is released.  When the process has ended the
 * window shows "[Process exited with status N]" and the next key closes it.
 *
 * Nothing blocks: terms_poll reads what the programs wrote (at most a bounded
 * amount for each call) and writes what is queued for them.  The main loop
 * waits for the descriptors with terms_fds.  The design is in
 * docs/TERMINAL-DESIGN.txt.
 */

#ifndef TERMWIN_H
#define TERMWIN_H

#include "bufferlist.h"
#include "pty.h"
#include "scrap.h"
#include "screen.h"
#include "term.h"
#include "window.h"

#include <stddef.h>

#define TERMS_MAX 16
#define TERMS_PREFIX_DEFAULT "Ctrl-bracketright"
#define TERMS_NAME 64
#define TERMS_QUEUE_MAX 1048576
#define TERMS_READ_ROUNDS 16
#define TERMS_READ_SIZE 16384
#define TERMS_WAIT_MS 250
#define TERMS_WHEEL_LINES 3
#define TERMS_COLUMNS 80
#define TERMS_ROWS 24

struct termwin {
    int id;                 /* From one, never used again. */
    int buffer_id;          /* The buffer of the terminal. */
    struct term *term;
    struct pty pty;
    int eof;                /* The program closed its side. */
    int exited;             /* The process ended and the line was shown. */
    int status;             /* The exit status shown in the line. */
    int offset;             /* Lines which the live view is scrolled back. */
    int text_window;        /* The window which shows the text, or zero. */
    int prefix_pending;     /* The prefix key was pressed. */
    int selecting;          /* The mouse button is down. */
    int has_selection;
    long select_line[2];    /* Anchor and head, in lines of the scrollback
                             * followed by the screen. */
    int select_column[2];
    char *queue;            /* Bytes for the program which are not written. */
    size_t queue_length;
    size_t queue_capacity;
};

typedef void (*terms_message_fn)(void *context, int is_error,
                                 const char *text);

/* The default of the key terminal::min_contrast. */
#define TERMS_MIN_CONTRAST 3

struct terms {
    struct termwin *table[TERMS_MAX];
    int next_id;
    char prefix[48];
    size_t limit;           /* The lines of scrollback of a new terminal. */
    struct windows *windows;
    struct bufferlist *buffers;
    struct scrap *scrap;
    terms_message_fn message;
    void *message_context;
    const struct color_scheme *scheme;  /* The scheme, or NULL. */
    long min_contrast;          /* terminal::min_contrast: 0 is off. */
};


/* Prepare the table.  The windows, the table of buffers, the scrap and the
 * message function are those of the editor; the message function may be
 * NULL. */
void
terms_init(struct terms *terms, struct windows *windows,
           struct bufferlist *buffers, struct scrap *scrap,
           terms_message_fn message, void *message_context);


/* End every terminal (see pty_close) and free the table. */
void
terms_free(struct terms *terms);


struct termwin *
terms_find(const struct terms *terms, int id);


/* The number of terminals. */
size_t
terms_count(const struct terms *terms);


/*
 * Start a program in a new terminal which the current window shows live, in
 * a buffer of its own.  "argv" is NULL for the shell.  Returns the number of
 * the terminal, or zero with a sentence in "error".
 */
int
terms_open(struct terms *terms, const char *const *argv,
           const char *directory, char *error, size_t size);


/* End a terminal and take its buffer out of the table; the windows which
 * showed it show the next buffer.  Returns nonzero if there is no such
 * terminal. */
int
terms_close(struct terms *terms, int id);


/* Does the process of the terminal still run? */
int
terms_running(const struct terms *terms, int id);


/* The terminal of the buffer which the current window shows, or zero. */
int
terms_current(const struct terms *terms);


/* Is the terminal shown live by the current window? */
int
terms_live(const struct terms *terms, int id);


/* The title: what the program set, else the name of the buffer. */
const char *
terms_title(const struct terms *terms, int id);


/* The numbers of the terminals, in the order they were made.  Returns how
 * many were written (at most "max"). */
size_t
terms_list(const struct terms *terms, int *ids, size_t max);


/* Queue text for the program as it is.  Returns nonzero if there is no such
 * terminal or its process has ended. */
int
terms_send(struct terms *terms, int id, const char *text, size_t length);


/* Queue a paste: with the markers of bracketed paste when the program asked
 * for them, and line feeds as returns. */
int
terms_paste(struct terms *terms, int id, const char *text, size_t length);


/* Switch the current window to the scrollback as text (on not zero; the text
 * is made now) or back to the live terminal.  Returns nonzero on failure. */
int
terms_scrollback(struct terms *terms, int id, int on);


/*
 * The text of a terminal as UTF-8 in a block from malloc: what 0 is the
 * selection, 1 the screen, 2 the scrollback and the screen.  Returns NULL if
 * memory is short or (for the selection) nothing is selected; "length" gets
 * the length.
 */
char *
terms_text(const struct terms *terms, int id, int what, size_t *length);


/* Put terms_text of the kind into the scrap.  Returns nonzero if there is no
 * text. */
int
terms_copy(struct terms *terms, int id, int what);


/* Change the key which starts a command of the editor. */
void
terms_set_prefix(struct terms *terms, const char *name);


/* Read the output of the programs, write what is queued, show the end of a
 * process, make the sizes fit the windows, forget the terminals whose buffer
 * is gone.  Never blocks. */
void
terms_poll(struct terms *terms);


/* The milliseconds which the main loop may wait: TERMS_WAIT_MS while a
 * process runs (the descriptors wake the loop sooner), else minus one. */
int
terms_wait_ms(const struct terms *terms);


/* The descriptors to wait for, at most "max".  Returns how many. */
size_t
terms_fds(const struct terms *terms, int *fds, size_t max);


/* A key which was typed.  Returns nonzero if the terminal took it. */
int
terms_key(struct terms *terms, const char *name, const char *text, int mods);


/* The actions of terms_mouse. */
#define TERMS_PRESS 0
#define TERMS_RELEASE 1
#define TERMS_MOVE 2

/* A mouse event (button 1 left, 4 wheel up, 5 wheel down).  Returns nonzero
 * if the terminal took it. */
int
terms_mouse(struct terms *terms, int action, int button, int column, int row);


/* The drawing of a window which shows a terminal live (the function which
 * windraw.c calls through struct windows). */
void
terms_draw(void *context, const struct window *window, struct screen *screen,
           int x, int y, int width, int height, int current);

/*
 * The color a cell is drawn with.  The foreground "fg" of a cell on the
 * background "bg" (entries of the color table) is kept if its ratio of
 * contrast with the background (rolepick_ratio) is at least "min_contrast"; if not, the bright
 * form of the same color (the terminal palette numbers 0 to 7 have one, the
 * numbers 8 to 15) is taken if that is readable, else the text color of the
 * scheme, else the terminal colors 15 and 0, whichever contrasts more.  The
 * background is never changed.  With no scheme or a minimum of zero the
 * foreground is returned as it is.
 */
uint8_t
terms_readable_fg(const struct color_scheme *scheme, long min_contrast,
                  uint8_t fg, uint8_t bg);


/* Give the terminals the scheme and the least ratio of contrast (the
 * configuration key terminal::min_contrast) for the drawing. */
void
terms_set_contrast(struct terms *terms, const struct color_scheme *scheme,
                   long min_contrast);

#endif
