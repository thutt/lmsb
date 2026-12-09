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

/* The dialog of a question of ssh.  See askdialog.h. */

#define _POSIX_C_SOURCE 200809L

#include "askdialog.h"
#include "conv.h"
#include "prompt.h"

#include <stdio.h>
#include <string.h>

#define WIDTH 68
#define LINE_MAX_TEXT 64
#define LINES_MAX 10


void
askdialog_init(struct askdialog *ad, struct askpass *askpass,
               struct layer_stack *stack)
{
    memset(ad, 0, sizeof *ad);
    ad->askpass = askpass;
    ad->stack = stack;
}


void
askdialog_ask(void *context, const struct askpass_question *question)
{
    struct askdialog *ad = context;

    if (ad->count >= ASKDIALOG_QUEUE) {
        askpass_answer(ad->askpass, question->id, NULL);

        return;
    }
    ad->queue[ad->count] = *question;
    ad->count++;
}


/* Append a piece of the question to the text of the dialog as a static text
 * line.  The text of ssh may hold anything; what the description of a dialog
 * cannot take is replaced. */
static void
add_line(char *text, size_t size, int row, const char *piece, size_t length)
{
    char clean[LINE_MAX_TEXT + 1];
    size_t used = strlen(text);
    size_t i;

    if (length > LINE_MAX_TEXT) {
        length = LINE_MAX_TEXT;
    }
    for (i = 0; i < length; i++) {
        unsigned char c = conv_uchar(piece[i]);

        if (c < 0x20 || c >= 0x7f) {
            clean[i] = '?';
        } else if (c == '"') {
            clean[i] = '\'';
        } else if (c == '\\') {
            clean[i] = '/';
        } else {
            clean[i] = piece[i];
        }
    }
    clean[length] = '\0';
    snprintf(text + used, size - used, "text 1 %d \"%s\"\n", row, clean);
}


/* Make the description of the dialog of a question.  Returns the number of
 * rows which the text takes. */
static int
describe(const struct askpass_question *question, char *text, size_t size)
{
    const char *at = question->prompt;
    int row = 0;
    int rows;

    while (*at != '\0' && row < LINES_MAX) {
        const char *end = strchr(at, '\n');
        size_t length = end != NULL ? conv_size(end - at) : strlen(at);

        while (length > LINE_MAX_TEXT && row < LINES_MAX) {
            add_line(text, size, row, at, LINE_MAX_TEXT);
            at += LINE_MAX_TEXT;
            length -= LINE_MAX_TEXT;
            row++;
        }
        if (row < LINES_MAX && (length > 0 || end != NULL)) {
            add_line(text, size, row, at, length);
            row++;
        }
        at += length;
        if (*at == '\n') {
            at++;
        }
    }
    if (row == 0) {
        add_line(text, size, 0, "ssh asks.", 9);
        row = 1;
    }
    rows = row;

    return rows;
}


static void
open_question(struct askdialog *ad, int columns, int rows)
{
    const struct askpass_question *question = &ad->current;
    char text[ASKPASS_TEXT * 2];
    char head[128];
    char body[1024];
    char error[128];
    int lines;
    int below;
    int mid = WIDTH / 2;

    body[0] = '\0';
    lines = describe(question, body, sizeof body);
    below = lines + 1;
    snprintf(head, sizeof head, "dialog %d %d \"%s\"\n", WIDTH,
             lines + (question->kind == ASKPASS_SECRET ? 5 : 3),
             question->kind == ASKPASS_SECRET ? "Password" :
             question->kind == ASKPASS_YESNO ? "Question of ssh" :
             "Message of ssh");
    if (question->kind == ASKPASS_SECRET) {
        snprintf(text, sizeof text, "%s%sedit answer 1 %d %d password \"\"\n"
                 "button ok %d %d \"OK\" default\n"
                 "button cancel %d %d \"Cancel\" cancel\n", head, body,
                 below, WIDTH - 2, mid - 12, below + 2, mid + 2, below + 2);
    } else if (question->kind == ASKPASS_YESNO) {
        snprintf(text, sizeof text, "%s%sbutton yes %d %d \"&Yes\" default\n"
                 "button no %d %d \"&No\" cancel\n", head, body, mid - 10,
                 below, mid + 2, below);
    } else {
        snprintf(text, sizeof text, "%s%sbutton ok %d %d \"OK\" default "
                 "cancel\n", head, body, mid - 4, below);
    }
    ad->dialog = NULL;
    ad->layer = NULL;
    if (dialog_parse(text, &ad->dialog, error, sizeof error) != 0) {
        askpass_answer(ad->askpass, question->id, NULL);
        ad->active = 0;

        return;
    }
    ad->layer = dialog_open(ad->dialog, columns, rows);
    if (ad->layer == NULL || layer_stack_push(ad->stack, ad->layer) != 0) {
        dialog_free(ad->dialog);
        ad->dialog = NULL;
        ad->layer = NULL;
        askpass_answer(ad->askpass, question->id, NULL);
        ad->active = 0;
    }
}


/* The dialog ended: give the answer to the job and free the dialog. */
static void
finish_question(struct askdialog *ad)
{
    char answer[PROMPT_MAX];
    int ok = dialog_done(ad->dialog) != 0 && dialog_accepted(ad->dialog) != 0;
    const char *button = dialog_button(ad->dialog);

    answer[0] = '\0';
    if (ad->layer->stack != NULL) {
        layer_stack_remove(ad->stack, ad->layer);
    }
    if (ad->current.kind == ASKPASS_SECRET) {
        if (ok != 0 && dialog_get_text(ad->dialog, "answer", answer,
                                       sizeof answer) == 0) {
            askpass_answer(ad->askpass, ad->current.id, answer);
        } else {
            askpass_answer(ad->askpass, ad->current.id, NULL);
        }
    } else if (ad->current.kind == ASKPASS_YESNO) {
        if (ok != 0 && strcmp(button, "yes") == 0) {
            askpass_answer(ad->askpass, ad->current.id, "yes");
        } else if (strcmp(button, "no") == 0) {
            askpass_answer(ad->askpass, ad->current.id, "no");
        } else {
            askpass_answer(ad->askpass, ad->current.id, NULL);
        }
    } else {
        askpass_answer(ad->askpass, ad->current.id, "");
    }
    memset(answer, 0, sizeof answer);
    dialog_free(ad->dialog);
    ad->dialog = NULL;
    ad->layer = NULL;
    ad->active = 0;
}


int
askdialog_step(struct askdialog *ad, int columns, int rows)
{
    int changed = 0;

    if (ad->active != 0 && dialog_done(ad->dialog) != 0) {
        finish_question(ad);
        changed = 1;
    }
    if (ad->active == 0 && ad->count > 0) {
        ad->current = ad->queue[0];
        memmove(&ad->queue[0], &ad->queue[1],
                (ad->count - 1) * sizeof ad->queue[0]);
        ad->count--;
        ad->active = 1;
        open_question(ad, columns, rows);
        changed = 1;
    }

    return changed;
}


void
askdialog_free(struct askdialog *ad)
{
    size_t i;

    if (ad->active != 0) {
        if (ad->layer != NULL && ad->layer->stack != NULL) {
            layer_stack_remove(ad->stack, ad->layer);
        }
        dialog_free(ad->dialog);
        askpass_answer(ad->askpass, ad->current.id, NULL);
        ad->dialog = NULL;
        ad->layer = NULL;
        ad->active = 0;
    }
    for (i = 0; i < ad->count; i++) {
        askpass_answer(ad->askpass, ad->queue[i].id, NULL);
    }
    ad->count = 0;
}
