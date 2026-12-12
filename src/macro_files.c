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
 * The primitives which read and write files.  See macro_files.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_files.h"

#include "bufferlist.h"
#include "buffer.h"
#include "files.h"
#include "conv.h"
#include "macro_config.h"
#include "macro_core.h"
#include "macro_lang.h"
#include "macro_marks.h"
#include "macro_ui.h"
#include "macro_windows.h"
#include "filebuf.h"
#include "remname.h"
#include "session_prims.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ASK_WRITE "Write changes? (y/n/Esc)"
#define ASK_ALL "%zu files have changes: save all, discard all, review " \
    "(a/d/r/Esc)"
#define ASK_READ_ONLY "The file is read only on the disk.  Write it anyway? " \
    "(y/n/Esc)"
#define ASK_OVERWRITE "The file was changed on the disk.  Overwrite? (y/n/Esc)"


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* Ask a question; zero (Esc) when the editor has no way to ask. */
static int
ask(const struct macro_editor *ed, const char *question, const char *choices)
{
    if (ed->ask == NULL) {
        return 0;
    }

    return ed->ask(ed->hook_context, question, choices);
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/*
 * Write the file; asks first if the disk has another file than the one which
 * was read.  Returns 1 if it was written, and 0 if not (the message says
 * why).
 */
static int
save(struct macro_call *call, struct macro_editor *ed)
{
    char message[PATH_MAX + 128];
    char line[PATH_MAX + 160];
    enum files_status status;
    int anyway = 0;

    if (ed->file == NULL) {
        complain(call, "There is no file.");

        return 0;
    }
    view_other_command(ed->view);
    macro_lang_before_save(ed, ed->file);
    status = file_save(ed->file, 0, message, sizeof message);
    if (status == FILES_READ_ONLY) {
        if (ask(ed, ASK_READ_ONLY, "yn") != 'y') {
            complain(call, "Not written.");

            return 0;
        }
        anyway = 1;
        status = file_save_as_allowed(ed->file, 0, anyway, message,
                                      sizeof message);
    }
    if (status == FILES_CHANGED) {
        if (ask(ed, ASK_OVERWRITE, "yn") != 'y') {
            complain(call, "Not written.");

            return 0;
        }
        status = file_save_as_allowed(ed->file, 1, anyway, message,
                                      sizeof message);
    }
    if (status == FILES_NO_PATH) {
        complain(call, "There is no file name; use output_file.");

        return 0;
    }
    if (status == FILES_PENDING) {
        macro_call_message(call, 0, message);

        return 1;
    }
    if (status != FILES_OK) {
        complain(call, message);

        return 0;
    }
    snprintf(line, sizeof line, "Wrote %zu bytes to %s.",
             buffer_size(ed->file->buffer), ed->file->path);
    macro_call_message(call, 0, line);
    macro_config_file_saved(ed->file->path, ed->view);
    if (ed->core != NULL) {
        macro_core_fire(ed->core, EV_FILE_SAVED, "is",
                        conv_long(macro_core_buffer_id(ed)), ed->file->path);
    }

    /* The undo point of the save. */
    if (ed->marks != NULL) {
        macro_marks_saved(ed->marks);
    }

    return 1;
}


/* write_buffer: write the file.  Returns true if it was written, else false. */
static int
prim_write_buffer(struct macro_call *call)
{
    return macro_return_bool(call, save(call, editor_of(call)) != 0);
}


/*
 * A file which is modified must not be left without a question.  Returns 1
 * if the caller may go on (nothing is modified, the changes were written, or
 * the person chose to drop them), and 0 if not.
 */
static int
may_leave(struct macro_call *call, struct macro_editor *ed)
{
    int answer;

    /* A scratch buffer (the key bindings, for one) is not a file: leaving
     * while it is shown asks nothing. */
    if (ed->buffers != NULL && ed->buffers->active != NULL &&
        ed->buffers->active->scratch != 0) {
        return 1;
    }
    if (ed->file == NULL || file_is_modified(ed->file) == 0) {
        return 1;
    }
    answer = ask(ed, ASK_WRITE, "yn");
    if (answer == 'y') {
        return save(call, ed);
    }
    if (answer == 'n') {
        return 1;
    }
    complain(call, "Cancelled.");

    return 0;
}


/*
 * file_place_cursor (name, line, column): the cursor of the file with that
 * name goes to the line and the column (from 1) when its text has arrived
 * (the read by a file handler goes on in the background).  It is for the
 * next read of that name by edit_file: when no read follows, it is
 * forgotten.  Returns 1.
 */
static int
prim_file_place_cursor(struct macro_call *call)
{
    int64_t line = macro_arg_int(call, 1);
    int64_t column = macro_arg_int(call, 2);

    macro_editor_restore_view(editor_of(call), macro_arg_string(call, 0),
                              line > 0 ? conv_size(line - 1) : 0,
                              column > 0 ? conv_size(column - 1) : 0);

    return macro_return_int(call, 1);
}


/* edit_file: read the named file into the buffer.  Returns true if it was read
 * (or is a new file), else false.  A macro which wants the name from the person
 * asks first (read_string). */
static int
prim_edit_file(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char message[PATH_MAX + 128];
    char name[PATH_MAX];
    enum files_status status;

    if (ed->file == NULL) {
        complain(call, "There is no file.");

        return macro_return_bool(call, false);
    }
    snprintf(name, sizeof name, "%s", macro_arg_string(call, 0));
    if (name[0] == '\0') {
        complain(call, "There is no file name.");

        return macro_return_bool(call, false);
    }
    if (remote_is_name(name) != 0 && ed->buffers != NULL &&
        ed->windows != NULL) {
        /* A remote file gets a buffer of its own: the buffer of the window
         * keeps its text and is not asked about. */
        struct bufent *entry = NULL;
        int existing = 0;

        status = filebuf_open(ed->buffers, ed->windows, ed, name, 1, &entry,
                              &existing, message, sizeof message);
        if (status == FILES_ERROR) {
            complain(call, message);

            return macro_return_bool(call, false);
        }
        macro_call_message(call, 0, message);

        return macro_return_bool(call, true);
    }
    if (may_leave(call, ed) == 0) {
        return macro_return_bool(call, false);
    }
    view_other_command(ed->view);
    macro_config_file_left(ed->file->path, ed->view);
    status = file_open(ed->file, name, message, sizeof message);
    ed->restore = 0;
    if (status == FILES_ERROR) {
        complain(call, message);

        return macro_return_bool(call, false);
    }
    view_validate(ed->view);
    view_goto(ed->view, 0, 0);
    if (status == FILES_OK || status == FILES_NEW) {
        macro_config_file_opened(name, ed->view);
        if (ed->core != NULL) {
            macro_core_fire(ed->core, EV_FILE_OPENED, "is",
                            conv_long(macro_core_buffer_id(ed)), name);
        }
    }
    macro_ui_file_opened(ed);
    if (status == FILES_PENDING) {
        macro_call_message(call, 0, message);
    } else if (status == FILES_NEW) {
        macro_call_message(call, 0, "New file.");
    } else {
        char line[PATH_MAX + 64];

        snprintf(line, sizeof line, "Read %zu bytes from %s.",
                 buffer_size(ed->file->buffer), name);
        macro_call_message(call, 0, line);
    }

    return macro_return_bool(call, true);
}


/* Whether the buffer of the window has changes which leaving would lose. */
static int
current_modified(const struct macro_editor *ed)
{
    if (ed->buffers != NULL && ed->buffers->active != NULL &&
        ed->buffers->active->scratch != 0) {
        return 0;
    }

    return ed->file != NULL && file_is_modified(ed->file) != 0;
}


/*
 * Several buffers with changes: one question for all of them.  "a" writes
 * every one, "d" drops every change, "r" goes on to ask about each buffer in
 * turn (the questions of one buffer), and Esc cancels.  Returns 1 when the
 * editor may leave without more questions, 0 when it may not, and 2 for
 * "review".
 */
static int
ask_all(struct macro_call *call, struct macro_editor *ed, size_t count)
{
    char question[160];
    int answer;

    snprintf(question, sizeof question, ASK_ALL, count);
    answer = ask(ed, question, "adr");
    if (answer == 'd') {
        return 1;
    }
    if (answer == 'r') {
        return 2;
    }
    if (answer == 'a') {
        if (current_modified(ed) != 0 && save(call, ed) == 0) {
            return 0;
        }

        return macro_windows_save_others(call, ed);
    }
    complain(call, "Cancelled.");

    return 0;
}


/* exit: leave the editor.  With changes in one buffer it asks; "y" writes
 * them first, and a file which cannot be written is not left.  With changes
 * in several buffers it asks once: save all, discard all or review one by
 * one.  Returns true if the editor is to leave, else false.
 *
 * Inside process, exit only ends the innermost process: nothing is asked or
 * written, and arguments (the original gives "y") are ignored. */
static int
prim_exit(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    size_t count;

    if (ed->process_depth > 0) {
        ed->leave_process = 1;

        return macro_return_bool(call, true);
    }
    if (macro_call_count(call) > 0) {
        return macro_fail(call, "exit takes arguments only inside process");
    }
    count = macro_windows_modified_others(ed) +
        (current_modified(ed) != 0 ? 1 : 0);
    if (count > 1) {
        int result = ask_all(call, ed, count);

        if (result == 0) {
            return macro_return_bool(call, false);
        }
        if (result == 1) {
            ed->quit = 1;

            return macro_return_bool(call, true);
        }
    }
    if (may_leave(call, ed) == 0 || macro_windows_may_exit(call, ed) == 0) {
        return macro_return_bool(call, false);
    }
    ed->quit = 1;

    return macro_return_bool(call, true);
}


/* set_backup: set the policy of the backup: 0 none, 1 once for each session
 * (any other number than 2 and 3 as well), 2 at every save, 3 numbered
 * copies.  Returns the old policy, 0 to 3. */
static int
prim_set_backup(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int policy = FILE_BACKUP_ONCE;
    int old;

    if (ed->file == NULL) {
        complain(call, "There is no file.");

        return macro_return_int(call, 0);
    }
    switch (macro_arg_int(call, 0)) {
    case 0:
        policy = FILE_BACKUP_NONE;
        break;
    case 2:
        policy = FILE_BACKUP_EVERY;
        break;
    case 3:
        policy = FILE_BACKUP_NUMBERED;
        break;
    default:
        break;
    }
    old = file_set_backup(ed->file, policy);

    return macro_return_int(call, old);
}


/* A name which is not absolute, made absolute with the working directory. */
static void
full_name(const char *path, char *name, size_t size)
{
    char directory[PATH_MAX];

    if (path[0] == '/' || getcwd(directory, sizeof directory) == NULL) {
        snprintf(name, size, "%s", path);
    } else {
        snprintf(name, size, "%s/%s", directory, path);
    }
}


/*
 * inq_names (full_name, extension, buffer_name): the whole name of the file,
 * its extension (the text after the last dot of the name, with no dot), and
 * the name of the buffer (the name of the file without its directory).  All
 * three are variables and all are required.  All are empty when the file has
 * no name.  Returns
 * 1.  The order and the meaning of the arguments are a guess: the manual does
 * not describe this primitive.
 */
static int
prim_inq_names(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char whole[PATH_MAX * 2];
    const char *base = "";
    const char *dot;
    const char *extension = "";
    const char *slash;

    whole[0] = '\0';
    if (ed->file != NULL && ed->file->path != NULL) {
        full_name(ed->file->path, whole, sizeof whole);
        slash = strrchr(whole, '/');
        base = slash != NULL ? slash + 1 : whole;
        dot = strrchr(base, '.');
        if (dot != NULL) {
            extension = dot + 1;
        }
    }
    if (ed->buffers != NULL) {
        base = macro_windows_buffer_name(ed);
    }
    if (macro_out_string(call, 0, whole) != 0 ||
        macro_out_string(call, 1, extension) != 0 ||
        macro_out_string(call, 2, base) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/*
 * output_file: change the name which the next write uses to the given name.
 * A macro which wants the name from the person asks first (read_string).  A
 * name which is a file already is refused,
 * as in the original ("You cannot enter an existing file name").  Returns true
 * if the name was changed, else false.
 */
static int
prim_output_file(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char message[PATH_MAX + 128];
    char name[PATH_MAX];

    if (ed->file == NULL) {
        complain(call, "There is no file.");

        return macro_return_bool(call, false);
    }
    snprintf(name, sizeof name, "%s", macro_arg_string(call, 0));
    if (name[0] == '\0') {
        complain(call, "There is no file name.");

        return macro_return_bool(call, false);
    }
    if (access(name, F_OK) == 0) {
        snprintf(message, sizeof message,
                 "Invalid output file name: %s exists.", name);
        complain(call, message);

        return macro_return_bool(call, false);
    }
    if (file_set_path(ed->file, name, message, sizeof message) != FILES_OK) {
        complain(call, message);

        return macro_return_bool(call, false);
    }
    snprintf(message, sizeof message, "Output file is %s.", name);
    macro_call_message(call, 0, message);

    return macro_return_bool(call, true);
}


/*
 * read_string (prompt, variable): ask the person for a line of text with the
 * prompt of the editor, and put the answer into the variable.  Returns true if
 * the person gave an answer (it may be empty), and false if the person
 * cancelled or the editor has no way to ask (the variable is then not
 * changed).
 */
static int
prim_read_string(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    char name[PATH_MAX];

    name[0] = '\0';
    if (ed->prompt == NULL ||
        ed->prompt(ed->hook_context, macro_arg_string(call, 0), "", name,
                   sizeof name) != 0) {
        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 1, name) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "write_buffer", "", prim_write_buffer },
    { "edit_file", "s", prim_edit_file },
    { "file_place_cursor", "sii", prim_file_place_cursor },
    { "exit", "*", prim_exit },
    { "set_backup", "i", prim_set_backup },
    { "inq_names", "SSS", prim_inq_names },
    { "output_file", "s", prim_output_file },
    { "read_string", "sS", prim_read_string }
};


int
macro_files_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
