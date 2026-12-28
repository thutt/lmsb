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
 * The dialog of a question of ssh (C167).  The questions which askpass.h
 * delivers are shown one at a time in a dialog on the stack of layers of
 * the editor: a password or a passphrase in a field which never shows the
 * text, a host key question as a dialog with the buttons Yes and No, an
 * information as a dialog with OK.  The dialog is not waited for: the main
 * loop goes on (the jobs, the check of the files, the drawing), and
 * askdialog_step, called at every turn of the loop, opens the next question
 * and answers the one which was finished.  Esc is a cancel.  The answer is
 * given to the job and kept nowhere else; the dialog is freed at once.  The
 * text, the title, the buttons and the size of the dialog come from the macro
 * askdialog::describe (macros/askdialog.cb, C218b).
 */

#ifndef ASKDIALOG_H
#define ASKDIALOG_H

#include "askpass.h"
#include "dialog.h"
#include "layer.h"

#define ASKDIALOG_QUEUE 16

/* Where the answers of the questions of macros go (ids from
 * ASKPASS_MACRO_ID); a NULL answer is a cancel. */
typedef void (*askdialog_answer_fn)(void *context, int id, const char *answer);

/* Describes the dialog of a question as the text which dialog_parse reads, in
 * "text" of "size" bytes.  The kind is the kind of the question and
 * "from_macro" is nonzero for a question of a macro.  Returns nonzero if the
 * description cannot be made. */
typedef int (*askdialog_describe_fn)(enum askpass_kind kind, int from_macro,
                                     const char *prompt, char *text,
                                     size_t size);

struct askdialog {
    askdialog_answer_fn answer;
    void *answer_context;
    askdialog_describe_fn describe;
    struct askpass *askpass;
    struct layer_stack *stack;
    struct askpass_question queue[ASKDIALOG_QUEUE];
    size_t count;                   /* Questions which wait. */
    int active;                     /* A dialog is open. */
    struct askpass_question current;
    struct dialog *dialog;
    struct layer *layer;
};


/* Prepare the dialogs for the questions of "askpass" on the stack. */
void
askdialog_init(struct askdialog *ad, struct askpass *askpass,
               struct layer_stack *stack);


/* Give the answers of the questions of macros to a function. */
void
askdialog_set_answer(struct askdialog *ad, askdialog_answer_fn answer,
                     void *context);


/* Give the description of the dialogs to a function. */
void
askdialog_set_describe(struct askdialog *ad, askdialog_describe_fn describe);


/* Add a question of a macro; returns nonzero if the queue is full. */
int
askdialog_add(struct askdialog *ad, int id, enum askpass_kind kind,
              const char *prompt);


/* Withdraw a question of a macro, shown or waiting; no answer is given. */
void
askdialog_withdraw(struct askdialog *ad, int id);


/* The hook for askpass_start: keep the question for the next step. */
void
askdialog_ask(void *context, const struct askpass_question *question);


/* Open the next question, or answer the one which was finished.  "columns"
 * and "rows" are the size of the screen.  Returns nonzero when the dialog
 * changed (the screen must be drawn). */
int
askdialog_step(struct askdialog *ad, int columns, int rows);


/* Cancel every question and close the dialog. */
void
askdialog_free(struct askdialog *ad);

#endif
