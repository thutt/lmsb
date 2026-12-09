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
 * The fixture of the tests of the mail module (macros/mail.cb): an editor
 * with the module loaded, and the main loop run by hand, because the answer
 * of a job reaches the module as an event of the core.  Used by test_mail.c
 * and test_mailserver.c.
 */

#ifndef MAIL_FIXTURE_H
#define MAIL_FIXTURE_H

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "macro.h"
#include "macro_core.h"

#include <limits.h>
#include <stdio.h>
#include <time.h>


/* The last message which a macro or a handler wrote since the messages were
 * cleared.  The text is empty when there is none. */
static inline void
mail_take_message(struct editor *editor, char *text, size_t size,
                  int *is_error)
{
    size_t count = macro_message_count(editor->engine);

    text[0] = '\0';
    *is_error = 0;
    if (count > 0) {
        const char *last = macro_message_text(editor->engine, count - 1,
                                              is_error);

        snprintf(text, size, "%s", last);
    }
}


/* Whether a job of the macros waits, runs, or has an event queued, or an
 * idle task has work. */
static inline int
mail_jobs_busy(const struct editor *editor)
{
    size_t i;

    if (editor->core.queue_count != 0 || editor->idle.count != 0) {
        return 1;
    }
    for (i = 0; i < sizeof editor->core.job / sizeof editor->core.job[0];
         i++) {
        if (editor->core.job[i].id != 0 &&
            (editor->core.job[i].state == MJOB_WAITING ||
             editor->core.job[i].state == MJOB_RUNNING_NOW)) {
            return 1;
        }
    }

    return 0;
}


/* Run the main loop until the jobs and the idle tasks of the macros have
 * ended, at most 20 s. */
static inline void
mail_run_loop(struct editor *editor)
{
    int turn;

    for (turn = 0; turn < 4000; turn++) {
        struct timespec pause = { 0, 5000000 };

        macro_core_poll(&editor->core);
        editor_events_run(editor, 20);
        editor_idle_run(editor, 20);
        if (mail_jobs_busy(editor) == 0) {
            return;
        }
        nanosleep(&pause, NULL);
    }
    CHECK(0);
}


/* Load the module mail from the source tree into the editor. */
static inline void
mail_load_module(struct editor *editor)
{
    char dirs[EDITOR_DIRS][PATH_MAX];
    struct macro_error error;

    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(editor, dirs, 1);
    if (macro_load_file(editor->engine, "mail.cb", &error) != 0) {
        char detail[300];

        macro_error_format(&error, detail, sizeof detail);
        printf("FAILED: mail.cb: %s\n", detail);
        failures++;
    }
}

#endif
