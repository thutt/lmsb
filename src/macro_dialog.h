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
 * The primitives of the macro language for dialogs, menus, prompts and
 * messages: dialog_create, dialog_run, dialog_get, dialog_get_int,
 * dialog_set, dialog_set_int, dialog_set_items, dialog_free, menu_run,
 * choice_list, prompt_read, ask_key, prompt_names, and the message primitives
 * inq_message, inq_msg_level, set_msg_level and pause_on_error.  The history
 * of the prompts and the choices of their completion are not here: the
 * modules prompt and complete (macros/prompt.cb, macros/complete.cb) make
 * them, and the state holds the services which ask them.  What each takes and
 * returns is in docs/MACRO-PRIMITIVES.txt.
 *
 * The state is a struct macro_dialog, which the program makes and installs
 * in the struct macro_editor of macro_edit.h.  It holds the front end of the
 * layers (layer.h), the services of the prompts, the dialogs which a macro has
 * made, and the settings of the messages.  Installing it also fills the two
 * hooks of the macro editor (ask and prompt) with the widgets of prompt.h, so
 * that edit_file, exit and the other primitives which ask a question use the
 * command line, the history and the completion without a change.
 *
 * A failure of the person (Esc) is never an error of the macro: the
 * primitive returns zero.  A mistake of the macro (a handle which is not a
 * dialog, a description with an error, a field which does not exist) is an
 * error of the macro with a message.
 */

#ifndef MACRO_DIALOG_H
#define MACRO_DIALOG_H

#include "askpass.h"
#include "layer.h"
#include "macro.h"
#include "prompt.h"

#include <stddef.h>

#define MACRO_DIALOG_MAX 16

struct dialog;
struct macro_editor;

struct macro_dialog {
    struct layer_host *host;            /* NULL when there is no display. */
    struct prompt_services services;    /* The history and the completion. */
    struct dialog *dialogs[MACRO_DIALOG_MAX];
    char **names;                       /* The names for completion. */
    size_t name_count;
    int msg_level;
    int pause_on_error;
    char last_message[PROMPT_MESSAGE];
};


/* Make the state.  "host" may be NULL; the dialogs then do not run. */
void
macro_dialog_init(struct macro_dialog *state, struct layer_host *host);


void
macro_dialog_free(struct macro_dialog *state);


/*
 * Put the state into the editor: the primitives find it there, and the hooks
 * "ask" and "prompt" of the editor become macro_dialog_ask and
 * macro_dialog_prompt with the state as their context.
 */
void
macro_dialog_install(struct macro_editor *editor, struct macro_dialog *state);


/* Register the primitives.  Returns nonzero on an error (a name already
 * registered). */
int
macro_dialog_register(struct macro_engine *engine);


/* Describe the dialog of a question of ssh or of a macro (askdialog.h) by the
 * macro command askdialog::describe.  Returns zero and the text of the dialog
 * in "text", or nonzero if the description cannot be made. */
int
macro_describe_question(enum askpass_kind kind, int from_macro,
                        const char *prompt, char *text, size_t size);


/* The hooks of macro_edit.h.  The prompt keeps the history of what was typed
 * under the text of the prompt, and completes file names when the text of the
 * prompt has the word "file" in it. */
int
macro_dialog_ask(void *context, const char *question, const char *choices);


int
macro_dialog_prompt(void *context, const char *prompt, const char *initial,
                    char *answer, size_t size);


/*
 * For the sink of messages: called for every message before it is shown.
 * With the message level zero only errors are shown, and with a level above
 * zero every message is.  The text of a message which is shown is kept for
 * inq_message.  An error waits for a key (space, Enter or Esc) when
 * pause_on_error is on.  Returns nonzero if the message is not to be shown.
 * The state may be NULL.
 */
int
macro_dialog_message(struct macro_dialog *state, int is_error,
                     const char *text);

#endif
