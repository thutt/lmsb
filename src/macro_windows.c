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
 * The primitives for buffers, windows and bookmarks.  See macro_windows.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_windows.h"

#include "bufferlist.h"
#include "macro_core.h"
#include "remname.h"
#include "macro_config.h"
#include "macro_lang.h"
#include "macro_ui.h"
#include "session_prims.h"
#include "window.h"
#include "conv.h"
#include "unused.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ASK_WRITE_BUFFER "Buffer %s has changes.  Write them? (y/n/Esc)"
#define ASK_READ_ONLY "The file is read only on the disk.  Write it anyway? " \
    "(y/n/Esc)"
#define ASK_OVERWRITE "The file was changed on the disk.  Overwrite? (y/n/Esc)"
#define SECTION_WINDOWS "windows"
#define SECTION_LINES 132u
#define SECTION_LINE 4400u

static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* The one conversion from a number of the language to an int: a number out of
 * the range of an int is -1, which is no id. */
static int
to_int(int64_t value)
{
    return value > INT_MAX || value < 0 ? -1 : conv_int(value);
}


/* A number which was checked to be between -1000 and 1000. */
static int
to_small(int64_t value)
{
    return conv_int(value);
}


static int64_t
from_size(size_t value)
{
    return value > INT64_MAX ? INT64_MAX : conv_i64(value);
}


static size_t
to_size(int64_t value)
{
    return value < 1 ? 0 : conv_size(value) - 1;
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/* Whether the editor has the table and the windows (it always has, except in
 * a test which builds a macro_editor by hand). */
static int
have(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (ed->buffers == NULL || ed->windows == NULL) {
        complain(call, "There are no buffers in this editor.");

        return 0;
    }
    bufferlist_sync_name(ed->buffers);

    return 1;
}


static int
ask(const struct macro_editor *ed, const char *question, const char *choices)
{
    if (ed->ask == NULL) {
        return 0;
    }

    return ed->ask(ed->hook_context, question, choices);
}


/* The functions which read a file into a buffer and write it. */

/*
 * Show an entry in the current window and read a file into it.  The entry
 * stays shown.  Returns the status of file_open, and the message in "text".
 */
static enum files_status
load_into(struct macro_editor *ed, struct bufent *entry, const char *path,
          char *text, size_t size)
{
    enum files_status status;

    windows_attach(ed->windows, ed->windows->current, entry);
    view_other_command(ed->view);
    status = file_open(ed->file, path, text, size);
    view_validate(ed->view);
    view_goto(ed->view, 0, 0);
    if (status == FILES_OK || status == FILES_NEW) {
        macro_ui_file_opened(ed);
        entry->titled = 0;
        bufferlist_sync_name(ed->buffers);
        bufferlist_bookmark_claim(ed->buffers, entry);
        macro_config_file_opened(path, ed->view);
        if (ed->core != NULL) {
            macro_core_fire(ed->core, EV_FILE_OPENED, "is",
                            conv_long(macro_core_buffer_id(ed)), path);
        }
    }

    return status;
}


/*
 * Make a buffer for a file and read it, without leaving the buffer which the
 * current window shows.  Returns the entry, or NULL (the message says why).
 */
static struct bufent *
make_buffer_for(struct macro_editor *ed, const char *path, int *is_new,
                char *text, size_t size)
{
    struct bufent *old = ed->buffers->active;
    struct bufent *entry = bufferlist_add(ed->buffers, "", 0);
    enum files_status status;

    if (entry == NULL) {
        snprintf(text, size, "Out of memory, or too many buffers.");

        return NULL;
    }
    status = load_into(ed, entry, path, text, size);
    windows_attach(ed->windows, ed->windows->current, old);
    if (status == FILES_ERROR) {
        bufferlist_remove(ed->buffers, entry);

        return NULL;
    }
    *is_new = status == FILES_NEW;

    return entry;
}


/* Write the file of an entry.  Returns 1 if it was written. */
static int
save_entry(struct macro_call *call, struct macro_editor *ed,
           struct bufent *entry)
{
    struct file *file = bufferlist_file(ed->buffers, entry);
    char message[PATH_MAX + 128];
    enum files_status status;
    int anyway = 0;

    macro_lang_before_save(ed, file);
    status = file_save(file, 0, message, sizeof message);

    if (status == FILES_READ_ONLY) {
        if (ask(ed, ASK_READ_ONLY, "yn") != 'y') {
            complain(call, "Not written.");

            return 0;
        }
        anyway = 1;
        status = file_save_as_allowed(file, 0, anyway, message,
                                      sizeof message);
    }
    if (status == FILES_CHANGED) {
        if (ask(ed, ASK_OVERWRITE, "yn") != 'y') {
            complain(call, "Not written.");

            return 0;
        }
        status = file_save_as_allowed(file, 1, anyway, message,
                                      sizeof message);
    }
    if (status == FILES_NO_PATH) {
        snprintf(message, sizeof message, "Buffer %s has no file name; use "
                 "output_file.", entry->name);
        complain(call, message);

        return 0;
    }
    if (status != FILES_OK) {
        complain(call, message);

        return 0;
    }
    if (entry == ed->buffers->active && ed->marks != NULL) {
        macro_marks_saved(ed->marks);
    } else {
        undo_sync(bufferlist_undo(ed->buffers, entry));
    }
    macro_config_file_saved(file->path, entry == ed->buffers->active ?
                            ed->view : &entry->last);

    return 1;
}


const char *
macro_windows_buffer_name(const struct macro_editor *ed)
{
    return ed->buffers->active->name;
}


int
macro_windows_may_exit(struct macro_call *call, struct macro_editor *ed)
{
    size_t i;

    if (ed->buffers == NULL) {
        return 1;
    }
    for (i = 0; i < bufferlist_count(ed->buffers); i++) {
        struct bufent *entry = bufferlist_at(ed->buffers, i);
        char question[BUFFERLIST_NAME + 80];
        int answer;

        if (entry == ed->buffers->active || entry->scratch != 0 ||
            bufferlist_modified(ed->buffers, entry) == 0) {
            continue;
        }
        snprintf(question, sizeof question, ASK_WRITE_BUFFER, entry->name);
        answer = ask(ed, question, "yn");
        if (answer == 'y') {
            if (save_entry(call, ed, entry) == 0) {
                return 0;
            }
        } else if (answer != 'n') {
            complain(call, "Cancelled.");

            return 0;
        }
    }

    return 1;
}


size_t
macro_windows_modified_others(const struct macro_editor *ed)
{
    size_t found = 0;
    size_t i;

    if (ed->buffers == NULL) {
        return 0;
    }
    for (i = 0; i < bufferlist_count(ed->buffers); i++) {
        struct bufent *entry = bufferlist_at(ed->buffers, i);

        if (entry != ed->buffers->active && entry->scratch == 0 &&
            bufferlist_modified(ed->buffers, entry) != 0) {
            found++;
        }
    }

    return found;
}


int
macro_windows_save_others(struct macro_call *call, struct macro_editor *ed)
{
    size_t i;

    if (ed->buffers == NULL) {
        return 1;
    }
    for (i = 0; i < bufferlist_count(ed->buffers); i++) {
        struct bufent *entry = bufferlist_at(ed->buffers, i);

        if (entry != ed->buffers->active && entry->scratch == 0 &&
            bufferlist_modified(ed->buffers, entry) != 0 &&
            save_entry(call, ed, entry) == 0) {
            return 0;
        }
    }

    return 1;
}


/* The primitives of the table of buffers. */

static struct bufent *
entry_arg(struct macro_call *call, size_t n)
{
    struct macro_editor *ed = editor_of(call);

    return bufferlist_find_id(ed->buffers, to_int(macro_arg_int(call, n)));
}


static int
no_buffer(struct macro_call *call)
{
    complain(call, "There is no such buffer.");

    return macro_return_int(call, 0);
}


/* The primitive create_buffer (title, file, system) works as follows.  Make
 * a buffer and return its number, or 0.  The title is the name of the
 * buffer; with none the name of the file is used, and with neither the name
 * is "untitled".  A file which is not empty is read into the buffer (a file
 * which does not exist is a new file); a nonzero "system" makes a scratch
 * buffer, which is never asked about when it is left with changes.  The
 * buffer is not made current. */
static int
prim_create_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    const char *title = macro_arg_string(call, 0);
    const char *path = macro_arg_string(call, 1);
    struct bufent *entry;
    char text[PATH_MAX + 128];
    int is_new = 0;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (path[0] != '\0') {
        entry = make_buffer_for(ed, path, &is_new, text, sizeof text);
        if (entry == NULL) {
            complain(call, text);

            return macro_return_int(call, 0);
        }
        if (title[0] != '\0') {
            entry->titled = 1;
            bufferlist_rename(ed->buffers, entry, title);
        }
    } else {
        entry = bufferlist_add(ed->buffers, title, 0);
        if (entry == NULL) {
            complain(call, "Out of memory, or too many buffers.");

            return macro_return_int(call, 0);
        }
    }
    entry->scratch = macro_arg_int(call, 2) != 0;

    return macro_return_int(call, entry->id);
}


/* The primitive delete_buffer (id) works as follows.  Remove a buffer, with
 * no question.  A window which shows it shows the next buffer; the last
 * buffer is replaced by an empty one.  Returns 1, or 0 for a number which is
 * no buffer. */
static int
prim_delete_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = entry_arg(call, 0);
    if (entry == NULL) {
        return no_buffer(call);
    }
    if (windows_delete_buffer(ed->windows, entry) == NULL) {
        complain(call, "Out of memory.");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* Remove a buffer; when it has changes (and is not a scratch buffer) ask
 * first: "y" writes it, "n" drops the changes, Esc cancels.  Returns 1 if it
 * was removed. */
static int
delete_asking(struct macro_call *call, struct macro_editor *ed,
              struct bufent *entry)
{
    char question[BUFFERLIST_NAME + 80];

    if (entry->scratch == 0 && bufferlist_modified(ed->buffers, entry) != 0) {
        int answer;

        snprintf(question, sizeof question, ASK_WRITE_BUFFER, entry->name);
        answer = ask(ed, question, "yn");
        if (answer == 'y') {
            if (save_entry(call, ed, entry) == 0) {
                return macro_return_int(call, 0);
            }
        } else if (answer != 'n') {
            complain(call, "Cancelled.");

            return macro_return_int(call, 0);
        }
    }
    if (entry->scratch == 0) {
        macro_config_file_left(bufferlist_file(ed->buffers, entry)->path,
                               entry == ed->buffers->active ?
                               ed->view : &entry->last);
    }
    if (windows_delete_buffer(ed->windows, entry) == NULL) {
        complain(call, "Out of memory.");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* The primitive delete_curr_buffer () works as follows.  Remove the current
 * buffer, asking first as delete_asking says.  Returns 1 if it was
 * removed. */
static int
prim_delete_curr_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }

    return delete_asking(call, ed, ed->buffers->active);
}


/* The primitive delete_buffer_ask (id) works as follows.  Like
 * delete_curr_buffer, for the buffer with the number.  Returns 1 if it was
 * removed, 0 if not or for a number which is no buffer. */
static int
prim_delete_buffer_ask(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = entry_arg(call, 0);
    if (entry == NULL) {
        return no_buffer(call);
    }

    return delete_asking(call, ed, entry);
}


/* The primitive set_buffer (id) and attach_buffer (id) works as follows.
 * Show the buffer in the current window, which makes it the buffer of the
 * primitives.  The place where the cursor was in that buffer last comes
 * back.  Returns 1, or 0 for a number which is no buffer.  The two are the
 * same. */
static int
prim_set_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = entry_arg(call, 0);
    if (entry == NULL) {
        return no_buffer(call);
    }
    if (entry != ed->buffers->active) {
        windows_attach(ed->windows, ed->windows->current, entry);
    }

    return macro_return_int(call, 1);
}


/* The primitive next_buffer () and prev_buffer () works as follows.  Show
 * the next (the previous) buffer of the table in the current window.
 * Returns its number. */
static int
step_buffer(struct macro_call *call, int forward)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = forward != 0 ? bufferlist_next(ed->buffers, ed->buffers->active) :
        bufferlist_prev(ed->buffers, ed->buffers->active);
    if (entry != ed->buffers->active) {
        windows_attach(ed->windows, ed->windows->current, entry);
    }

    return macro_return_int(call, entry->id);
}


static int
prim_next_buffer(struct macro_call *call)
{
    return step_buffer(call, 1);
}


static int
prim_prev_buffer(struct macro_call *call)
{
    return step_buffer(call, 0);
}


/* The primitive inq_buffer () works as follows.  The number of the current
 * buffer. */
static int
prim_inq_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, ed->buffers->active->id);
}


/* The number of windows which show an entry. */
static size_t
views_of(const struct macro_editor *ed, const struct bufent *entry)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < windows_count(ed->windows); i++) {
        if (windows_at(ed->windows, i)->entry == entry) {
            count++;
        }
    }

    return count;
}


/* The primitive inq_views (id) works as follows.  How many windows show the
 * buffer. */
static int
prim_inq_views(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = entry_arg(call, 0);
    if (entry == NULL) {
        return no_buffer(call);
    }

    return macro_return_int(call, from_size(views_of(ed, entry)));
}


/* The primitive inq_buffer_info (id, name, file, modified, scratch, views)
 * works as follows.  The name of the buffer, the whole name of its file (""
 * if none), whether it has changes (1 or 0), whether it is a scratch buffer
 * and in how many windows it is shown.  Returns 1, or 0 for a number which
 * is no buffer. */
static int
prim_inq_buffer_info(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;
    struct file *file;
    char whole[PATH_MAX * 2];

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = entry_arg(call, 0);
    if (entry == NULL) {
        return macro_return_int(call, 0);
    }
    file = bufferlist_file(ed->buffers, entry);
    whole[0] = '\0';
    if (file->path != NULL) {
        char directory[PATH_MAX];

        if (file->path[0] == '/' ||
            getcwd(directory, sizeof directory) == NULL) {
            snprintf(whole, sizeof whole, "%s", file->path);
        } else {
            snprintf(whole, sizeof whole, "%s/%s", directory, file->path);
        }
    }
    if (macro_out_string(call, 1, entry->name) != 0 ||
        macro_out_string(call, 2, whole) != 0 ||
        macro_out_int(call, 3, bufferlist_modified(ed->buffers, entry) != 0) !=
        0 ||
        macro_out_int(call, 4, entry->scratch) != 0 ||
        macro_out_int(call, 5, from_size(views_of(ed, entry))) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive inq_buffer_size (id) gives the size in bytes of the text of
 * the buffer with that number, or -1 if there is no such buffer. */
static int
prim_inq_buffer_size(struct macro_call *call)
{
    struct bufent *entry = entry_arg(call, 0);

    if (entry == NULL) {
        return macro_return_int(call, -1);
    }

    return macro_return_int(call, conv_i64(buffer_size(entry->buffer)));
}


/* The primitive inq_buffer_changes (id) gives the number of changes which
 * the text of the buffer with that number had since it was made (an edit
 * which restores the text counts), or -1 if there is no such buffer. */
static int
prim_inq_buffer_changes(struct macro_call *call)
{
    struct bufent *entry = entry_arg(call, 0);

    if (entry == NULL) {
        return macro_return_int(call, -1);
    }

    return macro_return_int(call, conv_i64(buffer_change_count(
                                               entry->buffer)));
}


/* The primitive inq_buffer_read_only (id) gives the read only flag of the
 * buffer with that number, or -1 if there is no such buffer. */
static int
prim_inq_buffer_read_only(struct macro_call *call)
{
    struct bufent *entry = entry_arg(call, 0);

    if (entry == NULL) {
        return macro_return_int(call, -1);
    }

    return macro_return_int(call, buffer_read_only(entry->buffer));
}


/* The primitive inq_buffer_count () works as follows.  How many buffers
 * there are. */
static int
prim_inq_buffer_count(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    size_t i;
    size_t listed = 0;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    for (i = 0; i < bufferlist_count(ed->buffers); i++) {
        if (bufferlist_at(ed->buffers, i)->unlisted == 0) {
            listed++;
        }
    }

    return macro_return_int(call, from_size(listed));
}


/* The primitive inq_buffer_at (index) works as follows.  The number of the
 * buffer in the order of use, from 1 (the one used last); 0 when there is
 * none. */
static int
prim_inq_buffer_at(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *order[BUFFERLIST_MAX];
    size_t count;
    int64_t index = macro_arg_int(call, 0);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    count = bufferlist_order(ed->buffers, order, BUFFERLIST_MAX);
    {
        size_t i;
        size_t kept = 0;

        for (i = 0; i < count; i++) {
            if (order[i]->unlisted == 0) {
                order[kept] = order[i];
                kept++;
            }
        }
        count = kept;
    }
    if (index < 1 || from_size(count) < index) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, order[to_size(index)]->id);
}


/* The primitive buffer_set_listed (id, listed) makes a buffer appear in
 * the list of buffers (inq_buffer_count, inq_buffer_at) or not.  A new buffer
 * is listed.  A job which fills a buffer which the person should not see in
 * the list gives it 0.  Returns 1, or 0 if there is no such buffer. */
static int
prim_buffer_set_listed(struct macro_call *call)
{
    struct bufent *entry = entry_arg(call, 0);

    if (entry == NULL) {
        return macro_return_int(call, 0);
    }
    entry->unlisted = macro_arg_int(call, 1) == 0;

    return macro_return_int(call, 1);
}


/* The primitive find_buffer (name) works as follows.  The number of the
 * buffer with this name, or whose file has this name (as a whole path); 0 if
 * there is none. */
static int
prim_find_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    const char *name = macro_arg_string(call, 0);
    struct bufent *entry;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = bufferlist_find_name(ed->buffers, name);
    if (entry == NULL && name[0] != '\0') {
        entry = bufferlist_find_path(ed->buffers, name);
    }

    return macro_return_int(call, entry != NULL ? entry->id : 0);
}


/* The primitive set_buffer_name (name) works as follows.  Give the current
 * buffer a name.  A name which another buffer has gets "<2>" and so on.
 * Returns 1. */
static int
prim_set_buffer_name(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    const char *name = macro_arg_string(call, 0);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (name[0] == '\0') {
        complain(call, "There is no buffer name.");

        return macro_return_int(call, 0);
    }
    ed->buffers->active->titled = 1;
    bufferlist_rename(ed->buffers, ed->buffers->active, name);

    return macro_return_int(call, 1);
}


/* The primitive open_buffer (name) works as follows.  Edit a file in a
 * buffer of its own, which the current window shows; the buffer which was
 * shown stays as it is, with its changes. A file which a buffer has already
 * is shown in that buffer.  Returns 1 if the buffer is shown (a file which
 * does not exist is a new file), and 0 if the file cannot be read. */
static int
prim_open_buffer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    const char *name = macro_arg_string(call, 0);
    struct bufent *entry;
    char text[PATH_MAX + 128];
    char line[PATH_MAX + 160];
    int is_new = 0;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (name[0] == '\0') {
        complain(call, "There is no file name.");

        return macro_return_int(call, 0);
    }
    entry = bufferlist_find_path(ed->buffers, name);
    if (entry != NULL) {
        windows_attach(ed->windows, ed->windows->current, entry);
        snprintf(line, sizeof line, "%s is in buffer %s.", name, entry->name);
        macro_call_message(call, 0, line);

        return macro_return_int(call, 1);
    }
    entry = make_buffer_for(ed, name, &is_new, text, sizeof text);
    if (entry == NULL) {
        complain(call, text);

        return macro_return_int(call, 0);
    }
    windows_attach(ed->windows, ed->windows->current, entry);
    if (is_new != 0) {
        macro_call_message(call, 0, "New file.");
    } else {
        snprintf(line, sizeof line, "Read %zu bytes from %s.",
                 buffer_size(entry->buffer), name);
        macro_call_message(call, 0, line);
    }

    return macro_return_int(call, 1);
}


/* The primitives of the windows. */

static struct window *
window_arg(struct macro_call *call, size_t n)
{
    struct macro_editor *ed = editor_of(call);
    int id = to_int(macro_arg_int(call, n));

    return id == 0 ? ed->windows->current : windows_find(ed->windows, id);
}


static int
no_window(struct macro_call *call)
{
    complain(call, "There is no such window.");

    return macro_return_int(call, 0);
}


/* Split the current window; the new window becomes current.  Returns its
 * number, or 0 when there is no room (the message says so). */
static int
split_current(struct macro_call *call, enum window_orientation how)
{
    struct macro_editor *ed = editor_of(call);
    struct window *fresh;

    fresh = windows_split(ed->windows, ed->windows->current, how);
    if (fresh == NULL) {
        complain(call, "There is no room for another window.");

        return macro_return_int(call, 0);
    }
    windows_focus(ed->windows, fresh);

    return macro_return_int(call, fresh->id);
}


/* The primitive split_window (how) works as follows.  Split the current
 * window in two, side by side (0, a vertical edge between them) or one above
 * the other (1).  The new window shows the same buffer with a copy of the
 * view, is to the right or below, and becomes the current window.  Returns
 * its number, or 0. */
static int
prim_split_window(struct macro_call *call)
{
    int64_t how = macro_arg_int(call, 0);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (how != 0 && how != 1) {
        complain(call, "The split is 0 (side by side) or 1 (stacked).");

        return macro_return_int(call, 0);
    }

    return split_current(call, how == 0 ? WINDOW_SIDE_BY_SIDE :
                         WINDOW_STACKED);
}


/* The primitive create_edge (direction) works as follows.  Make a new window
 * on one side of the current one (0 left, 1 right, 2 above, 3 below); it
 * becomes the current window.  Returns its number, or 0. */
static int
prim_create_edge(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t direction = macro_arg_int(call, 0);
    struct window *old;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (direction < 0 || direction > 3) {
        complain(call, "The direction is 0 (left), 1 (right), 2 (up) or 3 "
                 "(down).");

        return macro_return_int(call, 0);
    }
    old = ed->windows->current;
    split_current(call, direction < 2 ? WINDOW_SIDE_BY_SIDE : WINDOW_STACKED);
    if (ed->windows->current == old) {
        return 0;
    }
    if (direction == 0 || direction == 2) {
        struct window *parent = old->parent;
        struct window *swap = parent->first;

        parent->first = parent->second;
        parent->second = swap;
        windows_layout(ed->windows);
    }

    return macro_return_int(call, ed->windows->current->id);
}


/* The primitives create_window (left, bottom, right, top, title) and
 * create_tiled_window (the same) work as follows.  Make a tiled window.  The
 * rectangle (columns and rows from one) is a hint: the window which holds
 * the cell (left, top) is split, side by side when the rectangle is narrower
 * than that window, one above the other otherwise.  The title is not kept
 * (the title row shows the buffer).  The new window becomes the current
 * window.  Returns its number, or 0. */
static int
prim_create_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t left = macro_arg_int(call, 0);
    int64_t bottom = macro_arg_int(call, 1);
    int64_t right = macro_arg_int(call, 2);
    int64_t top = macro_arg_int(call, 3);
    struct window *target;

    LMSB_UNUSED(bottom);
    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    target = windows_window_at(ed->windows, to_int(left - 1),
                               to_int(top - 1));
    if (target == NULL) {
        target = ed->windows->current;
    }
    windows_focus(ed->windows, target);

    return split_current(call, right - left + 1 < target->width ?
                         WINDOW_SIDE_BY_SIDE : WINDOW_STACKED);
}


/* The primitive delete_window (id) works as follows.  Close a window (0 is
 * the current one); its neighbour takes the space.  The only window is not
 * closed.  Returns 1 if closed. */
static int
prim_delete_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct window *window;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    window = window_arg(call, 0);
    if (window == NULL) {
        return no_window(call);
    }
    if (windows_close(ed->windows, window) == NULL) {
        complain(call, "This is the only window.");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


/* The primitive change_window (direction) works as follows.  Go to the
 * window next to this one: 0 left, 1 right, 2 above, 3 below.  Returns the
 * number of the window, or 0 when there is none in that direction. */
static int
prim_change_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t direction = macro_arg_int(call, 0);
    struct window *next;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (direction < 0 || direction > 3) {
        complain(call, "The direction is 0 (left), 1 (right), 2 (up) or 3 "
                 "(down).");

        return macro_return_int(call, 0);
    }
    next = windows_neighbor(ed->windows, ed->windows->current,
                            direction == 0 ? WINDOW_LEFT :
                            direction == 1 ? WINDOW_RIGHT :
                            direction == 2 ? WINDOW_UP : WINDOW_DOWN);
    if (next == NULL) {
        return macro_return_int(call, 0);
    }
    windows_focus(ed->windows, next);

    return macro_return_int(call, next->id);
}


/* The primitive next_window () and prev_window () works as follows.  Go to
 * the next (previous) window in the order of the screen, round the end.
 * Returns its number. */
static int
step_window(struct macro_call *call, int forward)
{
    struct macro_editor *ed = editor_of(call);
    struct window *next;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    next = forward != 0 ? windows_next(ed->windows, ed->windows->current) :
        windows_prev(ed->windows, ed->windows->current);
    windows_focus(ed->windows, next);

    return macro_return_int(call, next->id);
}


static int
prim_next_window(struct macro_call *call)
{
    return step_window(call, 1);
}


static int
prim_prev_window(struct macro_call *call)
{
    return step_window(call, 0);
}


/* The primitive set_window (id) works as follows.  Make the window the
 * current one.  Returns 1, or 0 for a number which is no window. */
static int
prim_set_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct window *window;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    window = window_arg(call, 0);
    if (window == NULL) {
        return no_window(call);
    }
    windows_focus(ed->windows, window);

    return macro_return_int(call, 1);
}


/* The primitive inq_window () works as follows.  The number of the current
 * window. */
static int
prim_inq_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, ed->windows->current->id);
}


/* The primitive inq_window_count () works as follows.  How many windows
 * there are. */
static int
prim_inq_window_count(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, from_size(windows_count(ed->windows)));
}


/* The primitive inq_window_id (index) works as follows.  The number of the
 * window which is the index-th on the screen (from 1, left to right and top
 * to bottom); 0 if none. */
static int
prim_inq_window_id(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t index = macro_arg_int(call, 0);
    struct window *window;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    window = index < 1 ? NULL : windows_at(ed->windows, to_size(index));

    return macro_return_int(call, window != NULL ? window->id : 0);
}


/* The primitive neighbor_window (id, direction) works as follows.  The
 * number of the window next to this one in a direction (0 left, 1 right, 2
 * above, 3 below), or 0. */
static int
prim_neighbor_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t direction = macro_arg_int(call, 1);
    struct window *window;
    struct window *next;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    window = window_arg(call, 0);
    if (window == NULL) {
        return no_window(call);
    }
    if (direction < 0 || direction > 3) {
        return macro_return_int(call, 0);
    }
    next = windows_neighbor(ed->windows, window,
                            direction == 0 ? WINDOW_LEFT :
                            direction == 1 ? WINDOW_RIGHT :
                            direction == 2 ? WINDOW_UP : WINDOW_DOWN);

    return macro_return_int(call, next != NULL ? next->id : 0);
}


/* The primitive inq_window_size (width, height) works as follows.  The size
 * of the text area of the current window in columns and lines.  Returns 1. */
static int
prim_inq_window_size(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 0, from_size(ed->view->width)) != 0 ||
        macro_out_int(call, 1, from_size(ed->view->height)) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive inq_window_info (id, left, top, width, height) works as
 * follows.  The rectangle of a window on the screen, with its title row and
 * border, counting from one.  Returns 1, or 0 for a number which is no
 * window or a window which a zoom hides. */
static int
prim_inq_window_info(struct macro_call *call)
{
    struct window *window;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    window = window_arg(call, 0);
    if (window == NULL) {
        return no_window(call);
    }
    if (window->width == 0 || window->height == 0) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 1, window->x + 1) != 0 ||
        macro_out_int(call, 2, window->y + 1) != 0 ||
        macro_out_int(call, 3, window->width) != 0 ||
        macro_out_int(call, 4, window->height) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive inq_screen_size (rows, columns) works as follows.  The size
 * of the screen: the windows and the row of the messages under them.
 * Returns 1. */
static int
prim_inq_screen_size(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 0, ed->windows->rows + 1) != 0 ||
        macro_out_int(call, 1, ed->windows->columns) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive inq_top_left (top, left) works as follows.  The line and the
 * column (from one) shown at the top left of the current window.  Returns 1. */
static int
prim_inq_top_left(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (macro_out_int(call, 0, from_size(ed->view->top) + 1) != 0 ||
        macro_out_int(call, 1, from_size(ed->view->left) + 1) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive set_top_left (top, left) works as follows.  Scroll the
 * current window so that this line and column are at its top left.  The
 * cursor stays where it is when it is still in the window, and is moved into
 * the window if not.  Returns 1. */
static int
prim_set_top_left(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct view *view = ed->view;
    size_t top = to_size(macro_arg_int(call, 0));
    size_t left = to_size(macro_arg_int(call, 1));
    size_t lines = buffer_line_count(view->buffer);
    size_t line = view->line;
    size_t column = view->column;

    if (lines > 0 && top >= lines) {
        top = lines - 1;
    }
    if (line < top) {
        line = top;
    } else if (view->height > 0 && line >= top + view->height) {
        line = top + view->height - 1;
    }
    if (column < left) {
        column = left;
    } else if (view->width > 0 && column >= left + view->width) {
        column = left + view->width - 1;
    }
    view->top = top;
    view->left = left;
    view->line = line;
    view->column = column;
    view->wanted = column;
    view_other_command(view);

    return macro_return_int(call, 1);
}


/* The primitive above (a, b) works as follows.  Whether window a is entirely
 * above window b (its last row is above the first row of b).  above_eq: a
 * begins at the row of b or above it. below and below_eq are the same the
 * other way round.  A number which is no window gives 0. */
static int
prim_compare(struct macro_call *call, int what)
{
    struct window *a;
    struct window *b;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    a = window_arg(call, 0);
    b = window_arg(call, 1);
    if (a == NULL || b == NULL) {
        return macro_return_int(call, 0);
    }
    switch (what) {
    case 0:
        return macro_return_int(call, a->y + a->height <= b->y);
    case 1:
        return macro_return_int(call, a->y <= b->y);
    case 2:
        return macro_return_int(call, b->y + b->height <= a->y);
    default:
        return macro_return_int(call, a->y >= b->y);
    }
}


static int
prim_above(struct macro_call *call)
{
    return prim_compare(call, 0);
}


static int
prim_above_eq(struct macro_call *call)
{
    return prim_compare(call, 1);
}


static int
prim_below(struct macro_call *call)
{
    return prim_compare(call, 2);
}


static int
prim_below_eq(struct macro_call *call)
{
    return prim_compare(call, 3);
}


/* The primitive zoom_window () works as follows.  Zoom the current window to
 * the whole screen, or end the zoom.  Returns 1 if the window is zoomed now,
 * else 0.  With one window there is nothing to zoom and the result is 0. */
static int
prim_zoom_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (ed->windows->zoomed != NULL) {
        windows_zoom(ed->windows, 0);
    } else {
        windows_zoom(ed->windows, 1);
    }

    return macro_return_int(call, ed->windows->zoomed != NULL);
}


/* The primitive move_edge (direction, cells) works as follows.  Move the
 * edge of the current window on one side (0 left, 1 right, 2 top, 3 bottom)
 * by this many cells in that direction (a negative number moves it back).
 * Returns the cells moved. */
static int
prim_move_edge(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t direction = macro_arg_int(call, 0);
    int64_t cells = macro_arg_int(call, 1);

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (direction < 0 || direction > 3 || cells < -1000 || cells > 1000) {
        complain(call, "The direction is 0 (left), 1 (right), 2 (up) or 3 "
                 "(down).");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, windows_move_edge(
        ed->windows, ed->windows->current,
        direction == 0 ? WINDOW_LEFT : direction == 1 ? WINDOW_RIGHT :
        direction == 2 ? WINDOW_UP : WINDOW_DOWN, to_small(cells)));
}


/* The signed movement of one edge to grow a window by "cells". */
static int
grow(struct windows *windows, enum window_direction first,
     enum window_direction second, int cells)
{
    int moved = windows_move_edge(windows, windows->current, first, cells);

    if (moved == 0) {
        moved = windows_move_edge(windows, windows->current, second, cells);
    }

    return moved;
}


/* The primitive resize_window (wider, taller) works as follows.  Change the
 * size of the current window by this many columns and lines (negative:
 * smaller).  The right edge moves, or the left one if the window touches the
 * right side of the screen; likewise the bottom or the top edge.  Returns
 * the number of cells moved. */
static int
prim_resize_window(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int64_t wider = macro_arg_int(call, 0);
    int64_t taller = macro_arg_int(call, 1);
    int moved = 0;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (wider < -1000 || wider > 1000 || taller < -1000 || taller > 1000) {
        return macro_return_int(call, 0);
    }
    if (wider != 0) {
        moved += grow(ed->windows, WINDOW_RIGHT, WINDOW_LEFT, to_small(wider));
    }
    if (taller != 0) {
        moved += grow(ed->windows, WINDOW_DOWN, WINDOW_UP, to_small(taller));
    }

    return macro_return_int(call, moved);
}


/* The primitive display_windows (flag) works as follows.  Draw the windows
 * (1) or not (0).  Returns the previous setting. */
static int
prim_display_windows(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int old;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    old = ed->windows->display;
    ed->windows->display = macro_arg_int(call, 0) != 0;

    return macro_return_int(call, old);
}


/* The primitive refresh () works as follows.  The screen is drawn again
 * after every key and every dialog, so there is nothing to do.  Returns 1. */
static int
prim_refresh(struct macro_call *call)
{
    return macro_return_int(call, 1);
}


/* The primitive window_color (number) works as follows.  Give the current
 * window the background color 0 to 7 (the DOS colors, the palette numbers of
 * the same value); the text of the window is drawn on it (colordraw.c).  A
 * negative number takes the color away, so the window has the background of
 * the scheme; a number above 7 is refused with a message and changes nothing.
 * Returns the previous color (minus one for none).  inq_window_color ():
 * the color of the current window, minus one for none. */
static int
prim_window_color(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int old;
    int64_t number;

    if (have(call) == 0) {
        return macro_return_int(call, WINDOW_NO_COLOR);
    }
    old = ed->windows->current->color;
    number = macro_arg_int(call, 0);
    if (number > WINDOW_COLOR_MAX) {
        complain(call, "The color of a window is 0 to 7, or -1 for none.");

        return macro_return_int(call, old);
    }
    ed->windows->current->color = number < 0 ? WINDOW_NO_COLOR :
        to_int(number);

    return macro_return_int(call, old);
}


static int
prim_inq_window_color(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);

    if (have(call) == 0) {
        return macro_return_int(call, WINDOW_NO_COLOR);
    }

    return macro_return_int(call, ed->windows->current->color);
}


/* The primitives of the bookmarks. */

/* The primitive drop_bookmark (number) works as follows.  Put bookmark
 * number (0 to 99) at the cursor.  It moves from any other place; it follows
 * the changes of the text.  Returns 1, or 0 for a number out of range. */
static int
prim_drop_bookmark(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int number = to_int(macro_arg_int(call, 0));
    char text[64];

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (bufferlist_bookmark_drop(ed->buffers, ed->buffers->active, number,
                                 ed->view->line, ed->view->column) != 0) {
        complain(call, "A bookmark number is 0 to 99.");

        return macro_return_int(call, 0);
    }
    snprintf(text, sizeof text, "Bookmark %d dropped.", number);
    macro_call_message(call, 0, text);

    return macro_return_int(call, 1);
}


/* The primitive goto_bookmark (number) works as follows.  Go to the
 * bookmark, showing its buffer in the current window if it is another one (a
 * file of the session which is not open is opened).  Returns 1, or 0 when
 * there is no such bookmark. */
static int
prim_goto_bookmark(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int number = to_int(macro_arg_int(call, 0));
    const struct bookmark_pending *pending;
    struct bufent *entry;
    size_t line = 0;
    size_t column = 0;
    char text[PATH_MAX + 128];

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    pending = bufferlist_bookmark_pending(ed->buffers, number);
    if (pending != NULL) {
        char path[PATH_MAX];
        int is_new = 0;

        snprintf(path, sizeof path, "%s", pending->path);
        entry = bufferlist_find_path(ed->buffers, path);
        if (entry == NULL) {
            entry = make_buffer_for(ed, path, &is_new, text, sizeof text);
        }
        if (entry == NULL) {
            complain(call, text);

            return macro_return_int(call, 0);
        }
        bufferlist_bookmark_claim(ed->buffers, entry);
    }
    entry = bufferlist_bookmark_find(ed->buffers, number, &line, &column);
    if (entry == NULL) {
        snprintf(text, sizeof text, "There is no bookmark %d.", number);
        complain(call, text);

        return macro_return_int(call, 0);
    }
    if (entry != ed->buffers->active) {
        windows_attach(ed->windows, ed->windows->current, entry);
    }
    view_other_command(ed->view);
    view_goto(ed->view, line, column);

    return macro_return_int(call, 1);
}


/* The primitive inq_bookmark (number, line, column, buffer) works as
 * follows.  Where bookmark number is: the line and column (from one) and the
 * number of the buffer.  Returns 1, or 0 when there is no such bookmark. */
static int
prim_inq_bookmark(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int number = to_int(macro_arg_int(call, 0));
    struct bufent *entry;
    size_t line = 0;
    size_t column = 0;

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    entry = bufferlist_bookmark_find(ed->buffers, number, &line, &column);
    if (entry == NULL) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 1, from_size(line) + 1) != 0 ||
        macro_out_int(call, 2, from_size(column) + 1) != 0 ||
        macro_out_int(call, 3, entry->id) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive clear_bookmark (number) works as follows.  Remove the
 * bookmark.  Returns 1, or 0 for a number out of range. */
static int
prim_clear_bookmark(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    int number = to_int(macro_arg_int(call, 0));

    if (have(call) == 0) {
        return macro_return_int(call, 0);
    }
    if (number < 0 || number >= BUFFERLIST_BOOKMARKS) {
        return macro_return_int(call, 0);
    }
    bufferlist_bookmark_clear(ed->buffers, number);

    return macro_return_int(call, 1);
}


/* The primitive column_offset (buffer, line, column, offset, extra) works as
 * follows.  Where screen column "column" (from 1) of line "line" (from 1) of
 * the buffer lies in bytes: the offset (from 1) of the character which
 * covers the column (the length of the line plus one past its end), and the
 * number of columns of "column" after the start of that character (inside a
 * tab, or the columns beyond the end of the line).  Returns 1, or 0 when
 * there is no such buffer or line. */
static int
prim_column_offset(struct macro_call *call)
{
    struct bufent *entry = entry_arg(call, 0);
    int64_t line = macro_arg_int(call, 1);
    int64_t column = macro_arg_int(call, 2);
    struct column_info info;

    if (entry == NULL || line < 1 || column < 1 ||
        to_size(line) >= buffer_cursor_lines(entry->buffer)) {
        return macro_return_int(call, 0);
    }
    buffer_find_column(entry->buffer, to_size(line), to_size(column), &info);
    if (macro_out_int(call, 3, from_size(info.offset) + 1) != 0 ||
        macro_out_int(call, 4,
                      from_size(to_size(column) - info.start)) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* The primitive offset_column (buffer, line, offset) gives the screen column
 * (from 1) at which the byte offset (from 1) of line "line" (from 1) of the
 * buffer starts; an offset beyond the end of the line gives the column after
 * its last character.  Returns 0 when there is no such buffer or line. */
static int
prim_offset_column(struct macro_call *call)
{
    struct bufent *entry = entry_arg(call, 0);
    int64_t line = macro_arg_int(call, 1);
    int64_t offset = macro_arg_int(call, 2);
    size_t length = 0;

    if (entry == NULL || line < 1 || offset < 1 ||
        to_size(line) >= buffer_cursor_lines(entry->buffer) ||
        buffer_line_text(entry->buffer, to_size(line), &length) == NULL) {
        return macro_return_int(call, 0);
    }
    if (to_size(offset) > length) {
        return macro_return_int(call,
                                from_size(buffer_end_column(entry->buffer,
                                                            to_size(line))) +
                                1);
    }

    return macro_return_int(call,
                            from_size(buffer_column_of_offset(
                                          entry->buffer, to_size(line),
                                          to_size(offset))) + 1);
}


/*
 * inq_system (buffer): 1 if the buffer is a system buffer (one which a macro
 * made for its own use: no question is asked when its changes are left), else
 * 0.  With no argument it is the current buffer.  A buffer which does not
 * exist gives 0 with a message.
 */
static int
prim_inq_system(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;

    if (macro_call_count(call) > 1) {
        return macro_fail(call, "inq_system takes one argument");
    }
    if (ed->buffers == NULL) {
        return macro_return_int(call, 0);
    }
    entry = ed->buffers->active;
    if (macro_call_count(call) == 1) {
        if (macro_arg_value(call, 0)->type != MACRO_INT) {
            return macro_fail(call, "inq_system: the buffer is a number");
        }
        entry = bufferlist_find_id(ed->buffers,
                                   to_int(macro_arg_int(call, 0)));
        if (entry == NULL) {
            no_buffer(call);

            return macro_return_int(call, 0);
        }
    }

    return macro_return_int(call, entry != NULL && entry->scratch != 0);
}


/*
 * Add bytes to a block which grows.  Returns nonzero if memory is short, and
 * then the block is freed.
 */
static int
add_bytes(char **block, size_t *used, const char *bytes, size_t length)
{
    char *bigger = realloc(*block, *used + length + 1);

    if (bigger == NULL) {
        free(*block);
        *block = NULL;

        return 1;
    }
    memcpy(bigger + *used, bytes, length);
    *block = bigger;
    *used += length;

    return 0;
}


/*
 * transfer (buffer, start_line, start_column, end_line, end_column): copy the
 * text of a buffer from the first position to the last one, both included, to
 * the cursor of the current buffer.  Lines and columns count from one.  The
 * scrap and the mark are not used.  Returns 1, or 0 with a message.
 */
static int
prim_transfer(struct macro_call *call)
{
    struct macro_editor *ed = editor_of(call);
    struct bufent *entry;
    int64_t first_line = macro_arg_int(call, 1);
    int64_t first_column = macro_arg_int(call, 2);
    int64_t last_line = macro_arg_int(call, 3);
    int64_t last_column = macro_arg_int(call, 4);
    char *block = NULL;
    size_t used = 0;
    size_t line;
    size_t last;
    int rc = 0;

    if (ed->buffers == NULL) {
        return macro_return_int(call, 0);
    }
    entry = bufferlist_find_id(ed->buffers, to_int(macro_arg_int(call, 0)));
    if (entry == NULL) {
        no_buffer(call);

        return macro_return_int(call, 0);
    }
    if (first_line < 1 || first_column < 1 || last_column < 1 ||
        last_line < first_line ||
        (last_line == first_line && last_column < first_column)) {
        complain(call, "transfer: the positions are not a range of text.");

        return macro_return_int(call, 0);
    }
    last = conv_size(last_line - 1);
    for (line = conv_size(first_line - 1);
         line <= last && line < buffer_line_count(entry->buffer); line++) {
        size_t length = 0;
        const char *text = buffer_line_text(entry->buffer, line, &length);
        size_t from = 0;
        size_t to = length;
        size_t ignored = 0;

        if (line == conv_size(first_line - 1)) {
            buffer_columns_to_offsets(entry->buffer, line,
                                      conv_size(first_column - 1),
                                      conv_size(first_column - 1),
                                      &from, &ignored);
        }
        if (line == last) {
            buffer_columns_to_offsets(entry->buffer, line, 0,
                                      conv_size(last_column), &ignored, &to);
        }
        if ((to > from &&
             add_bytes(&block, &used, text + from, to - from) != 0) ||
            (line < last && add_bytes(&block, &used, "\n", 1) != 0)) {
            return macro_fail(call, "out of memory");
        }
    }
    if (used > 0) {
        view_other_command(ed->view);
        rc = view_insert(ed->view, block, used);
    }
    free(block);
    if (rc != 0) {
        complain(call, "transfer failed (position or memory).");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, 1);
}


static const struct macro_primitive primitives[] = {
    { "create_buffer", "ssi", prim_create_buffer },
    { "delete_buffer", "i", prim_delete_buffer },
    { "delete_curr_buffer", "", prim_delete_curr_buffer },
    { "delete_buffer_ask", "i", prim_delete_buffer_ask },
    { "set_buffer", "i", prim_set_buffer },
    { "attach_buffer", "i", prim_set_buffer },
    { "next_buffer", "", prim_next_buffer },
    { "prev_buffer", "", prim_prev_buffer },
    { "inq_buffer", "", prim_inq_buffer },
    { "inq_system", "*", prim_inq_system },
    { "transfer", "iiiii", prim_transfer },
    { "inq_views", "i", prim_inq_views },
    { "inq_buffer_info", "iSSIII", prim_inq_buffer_info },
    { "inq_buffer_read_only", "i", prim_inq_buffer_read_only },
    { "inq_buffer_size", "i", prim_inq_buffer_size },
    { "inq_buffer_changes", "i", prim_inq_buffer_changes },
    { "inq_buffer_count", "", prim_inq_buffer_count },
    { "inq_buffer_at", "i", prim_inq_buffer_at },
    { "buffer_set_listed", "ii", prim_buffer_set_listed },
    { "find_buffer", "s", prim_find_buffer },
    { "set_buffer_name", "s", prim_set_buffer_name },
    { "open_buffer", "s", prim_open_buffer },
    { "split_window", "i", prim_split_window },
    { "create_edge", "i", prim_create_edge },
    { "create_window", "iiiis", prim_create_window },
    { "create_tiled_window", "iiiis", prim_create_window },
    { "delete_window", "i", prim_delete_window },
    { "change_window", "i", prim_change_window },
    { "next_window", "", prim_next_window },
    { "prev_window", "", prim_prev_window },
    { "set_window", "i", prim_set_window },
    { "inq_window", "", prim_inq_window },
    { "inq_window_count", "", prim_inq_window_count },
    { "inq_window_id", "i", prim_inq_window_id },
    { "neighbor_window", "ii", prim_neighbor_window },
    { "inq_window_size", "II", prim_inq_window_size },
    { "inq_window_info", "iIIII", prim_inq_window_info },
    { "inq_screen_size", "II", prim_inq_screen_size },
    { "inq_top_left", "II", prim_inq_top_left },
    { "set_top_left", "ii", prim_set_top_left },
    { "above", "ii", prim_above },
    { "above_eq", "ii", prim_above_eq },
    { "below", "ii", prim_below },
    { "below_eq", "ii", prim_below_eq },
    { "zoom_window", "", prim_zoom_window },
    { "move_edge", "ii", prim_move_edge },
    { "resize_window", "ii", prim_resize_window },
    { "display_windows", "i", prim_display_windows },
    { "refresh", "", prim_refresh },
    { "window_color", "i", prim_window_color },
    { "inq_window_color", "", prim_inq_window_color },
    { "drop_bookmark", "i", prim_drop_bookmark },
    { "goto_bookmark", "i", prim_goto_bookmark },
    { "inq_bookmark", "iIII", prim_inq_bookmark },
    { "clear_bookmark", "i", prim_clear_bookmark },
    { "column_offset", "iiiII", prim_column_offset },
    { "offset_column", "iii", prim_offset_column }
};


int
macro_windows_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}


/* The saving and the restoring of the session state. */

/* The whole path of a file name: made absolute with the working directory. */
static void
whole_name(const char *path, char *out, size_t size)
{
    char directory[PATH_MAX];

    if (path[0] == '/' || getcwd(directory, sizeof directory) == NULL) {
        snprintf(out, size, "%s", path);
    } else {
        snprintf(out, size, "%s/%s", directory, path);
    }
}


/* Whether a path can be written to the state file: printable ASCII only. */
static int
plain_path(const char *path)
{
    size_t i;

    for (i = 0; path[i] != '\0'; i++) {
        unsigned char c = conv_byte(path[i]);

        if (c < ' ' || c > '~') {
            return 0;
        }
    }

    return path[0] != '\0';
}


/* Where the cursor of an entry is: in a window which shows it, else where it
 * was last. */
static const struct view *
place_of(const struct macro_editor *ed, struct bufent *entry)
{
    size_t i;

    for (i = 0; i < windows_count(ed->windows); i++) {
        struct window *window = windows_at(ed->windows, i);

        if (window->entry == entry) {
            return windows_view(ed->windows, window);
        }
    }

    return &entry->last;
}


/* Write the lines of the layout, depth first.  Returns the new count. */
static size_t
describe(const struct macro_editor *ed, struct window *node,
         char *lines, size_t count)
{
    if (count >= SECTION_LINES) {
        return count;
    }
    if (node->first != NULL) {
        snprintf(lines + count * SECTION_LINE, SECTION_LINE, "S %s %d",
                 node->split == WINDOW_SIDE_BY_SIDE ? "side" : "stacked",
                 node->ratio);
        count++;
        count = describe(ed, node->first, lines, count);

        return describe(ed, node->second, lines, count);
    }
    {
        const struct view *view = windows_view(ed->windows, node);
        const struct file *file = bufferlist_file(ed->buffers, node->entry);
        char whole[PATH_MAX];

        whole[0] = '\0';
        if (file->path != NULL) {
            whole_name(file->path, whole, sizeof whole);
        }
        snprintf(lines + count * SECTION_LINE, SECTION_LINE,
                 "W %d %zu %zu %zu %zu %s",
                 node == ed->windows->current,
                 view->line + 1, view->column + 1, view->top + 1,
                 view->left + 1, plain_path(whole) != 0 ? whole : "-");
        count++;
        if (node->color != WINDOW_NO_COLOR && count < SECTION_LINES) {
            snprintf(lines + count * SECTION_LINE, SECTION_LINE, "B %d",
                     node->color);
            count++;
        }
    }

    return count;
}


static void
state_windows(struct macro_editor *ed, struct session_state *state)
{
    char *block;
    const char *lines[SECTION_LINES];
    size_t count = 0;
    size_t i;

    if (windows_count(ed->windows) < 2 &&
        ed->windows->root->color == WINDOW_NO_COLOR) {
        state_section_set(state, SECTION_WINDOWS, NULL, 0);

        return;
    }
    block = malloc(SECTION_LINES * SECTION_LINE);
    if (block == NULL) {
        return;
    }
    snprintf(block, SECTION_LINE, "size %d %d", ed->windows->columns,
             ed->windows->rows);
    snprintf(block + SECTION_LINE, SECTION_LINE, "zoom %zu",
             ed->windows->zoomed != NULL ?
             windows_index(ed->windows, ed->windows->zoomed) + 1 : 0);
    count = describe(ed, ed->windows->root, block, 2);
    for (i = 0; i < count; i++) {
        lines[i] = block + i * SECTION_LINE;
    }
    state_section_set(state, SECTION_WINDOWS, lines, count);
    free(block);
}


void
macro_windows_state_save(struct macro_editor *ed, struct session_state *state)
{
    struct bufent *order[BUFFERLIST_MAX];
    size_t count;
    size_t i;
    int number;

    if (ed->buffers == NULL || ed->windows == NULL) {
        return;
    }
    bufferlist_sync_name(ed->buffers);
    count = bufferlist_order(ed->buffers, order, BUFFERLIST_MAX);
    for (i = count; i > 0; i--) {
        struct bufent *entry = order[i - 1];
        struct file *file = bufferlist_file(ed->buffers, entry);
        const struct view *view = place_of(ed, entry);
        char whole[PATH_MAX * 2];

        if (entry == ed->buffers->active || file->path == NULL) {
            continue;
        }
        whole_name(file->path, whole, sizeof whole);
        if (remote_present(whole) != 0) {
            state_file_note(state, whole, view->top + 1, view->left + 1,
                            view->line + 1, view->column + 1);
        }
    }
    for (number = 0; number < BUFFERLIST_BOOKMARKS; number++) {
        size_t line = 0;
        size_t column = 0;
        struct bufent *entry = bufferlist_bookmark_find(ed->buffers, number,
                                                        &line, &column);
        const struct bookmark_pending *pending =
            bufferlist_bookmark_pending(ed->buffers, number);

        if (entry != NULL) {
            struct file *file = bufferlist_file(ed->buffers, entry);
            char whole[PATH_MAX * 2];

            if (file->path != NULL) {
                whole_name(file->path, whole, sizeof whole);
                state_mark_set(state, number, whole, line + 1, column + 1);
            } else {
                state_mark_clear(state, number);
            }
        } else if (pending != NULL) {
            state_mark_set(state, number, pending->path, pending->line + 1,
                           pending->column + 1);
        } else if (ed->buffers->cleared[number] != 0) {
            state_mark_clear(state, number);
            ed->buffers->cleared[number] = 0;
        }
    }
    state_windows(ed, state);
}


/* Put a view where the state says, as far as the buffer allows. */
static void
place(struct view *view, unsigned long line, unsigned long column,
      unsigned long top, unsigned long left)
{
    view_goto(view, line > 0 ? line - 1 : 0, column > 0 ? column - 1 : 0);
    if (top > 0 && top - 1 <= view->line &&
        view->line < top - 1 + view->height) {
        view->top = top - 1;
    }
    if (left > 0 && left - 1 <= view->column &&
        view->column < left - 1 + view->width) {
        view->left = left - 1;
    }
}


struct parse {
    struct macro_editor *ed;
    const struct state_section *section;
    size_t at;
    struct window *current;
};


/* The line "B color" which may follow the line of a window: its background
 * color.  A file without it, or a bad number, leaves the window as it is. */
static void
restore_color(struct parse *parse, struct window *leaf)
{
    int color;

    if (parse->at < parse->section->lines.count &&
        sscanf(parse->section->lines.items[parse->at], "B %d", &color) == 1) {
        parse->at++;
        if (color >= 0 && color <= WINDOW_COLOR_MAX) {
            leaf->color = color;
        }
    }
}


/* A line "W current line column top left path" for a window. */
static void
restore_window(struct parse *parse, struct window *leaf, const char *text)
{
    struct macro_editor *ed = parse->ed;
    unsigned long line;
    unsigned long column;
    unsigned long top;
    unsigned long left;
    int current;
    int used = 0;
    const char *path;
    struct bufent *entry = leaf->entry;
    char message[PATH_MAX + 128];
    int is_new = 0;

    if (sscanf(text, "W %d %lu %lu %lu %lu %n", &current, &line, &column,
               &top, &left, &used) < 5 || used == 0) {
        return;
    }
    path = text + used;
    if (strcmp(path, "-") != 0 && path[0] != '\0') {
        entry = bufferlist_find_path(ed->buffers, path);
        if (entry == NULL && remote_present(path) != 0) {
            entry = make_buffer_for(ed, path, &is_new, message,
                                    sizeof message);
        }
        if (entry == NULL) {
            entry = leaf->entry;
        }
    }
    if (entry != leaf->entry) {
        windows_attach(ed->windows, leaf, entry);
    }
    place(windows_view(ed->windows, leaf), line, column, top, left);
    if (current != 0) {
        parse->current = leaf;
    }
    restore_color(parse, leaf);
}


static void
restore_node(struct parse *parse, struct window *leaf)
{
    const char *text;
    char kind[16];
    int ratio;

    if (parse->at >= parse->section->lines.count) {
        return;
    }
    text = parse->section->lines.items[parse->at];
    parse->at++;
    if (text[0] == 'S') {
        struct window *second = NULL;

        if (sscanf(text, "S %15s %d", kind, &ratio) != 2) {
            parse->at = parse->section->lines.count;

            return;
        }
        if (leaf != NULL) {
            second = windows_split(parse->ed->windows, leaf,
                                   strcmp(kind, "side") == 0 ?
                                   WINDOW_SIDE_BY_SIDE : WINDOW_STACKED);
        }
        if (second != NULL) {
            windows_set_ratio(parse->ed->windows, leaf->parent, ratio);
        }
        restore_node(parse, leaf);
        restore_node(parse, second);
    } else if (text[0] == 'W' && leaf != NULL) {
        restore_window(parse, leaf, text);
    }
}


size_t
macro_windows_state_restore(struct macro_editor *ed,
                            const struct session_state *state)
{
    size_t opened = 0;
    size_t i;
    int number;
    const struct state_section *section;

    if (ed->buffers == NULL || ed->windows == NULL) {
        return 0;
    }
    bufferlist_sync_name(ed->buffers);
    for (i = state->file_count; i > 1; i--) {
        const struct state_file *file = &state->files[i - 1];
        struct bufent *entry;
        char message[PATH_MAX + 128];
        int is_new = 0;

        if (remote_present(file->path) == 0 ||
            bufferlist_find_path(ed->buffers, file->path) != NULL) {
            continue;
        }
        if (remote_is_name(file->path) != 0) {
            macro_editor_restore_view(ed, file->path,
                                      file->line > 0 ? file->line - 1 : 0,
                                      file->column > 0 ? file->column - 1 :
                                      0);
        }
        entry = make_buffer_for(ed, file->path, &is_new, message,
                                sizeof message);
        ed->restore = 0;
        if (entry != NULL) {
            place(&entry->last, file->line, file->column, file->top_line,
                  file->top_column);
            opened++;
        }
    }
    for (number = 0; number < STATE_MAX_MARKS; number++) {
        const struct state_mark *mark = state_mark_get(state, number);
        struct bufent *entry;

        if (mark == NULL || number >= BUFFERLIST_BOOKMARKS) {
            continue;
        }
        entry = bufferlist_find_path(ed->buffers, mark->path);
        if (entry != NULL) {
            bufferlist_bookmark_drop(ed->buffers, entry, number,
                                     mark->line > 0 ? mark->line - 1 : 0,
                                     mark->column > 0 ? mark->column - 1 : 0);
        } else if (remote_present(mark->path) != 0) {
            bufferlist_bookmark_pend(ed->buffers, number, mark->path,
                                     mark->line > 0 ? mark->line - 1 : 0,
                                     mark->column > 0 ? mark->column - 1 : 0);
        }
    }
    section = state_section_get(state, SECTION_WINDOWS);
    if (section != NULL && windows_count(ed->windows) == 1) {
        struct parse parse;
        unsigned long zoom = 0;
        size_t k;

        memset(&parse, 0, sizeof parse);
        parse.ed = ed;
        parse.section = section;
        for (k = 0; k < section->lines.count; k++) {
            if (sscanf(section->lines.items[k], "zoom %lu", &zoom) == 1) {
                break;
            }
        }
        while (parse.at < section->lines.count &&
               section->lines.items[parse.at][0] != 'S' &&
               section->lines.items[parse.at][0] != 'W') {
            parse.at++;
        }
        restore_node(&parse, ed->windows->root);
        if (parse.current != NULL) {
            windows_focus(ed->windows, parse.current);
        }
        if (zoom > 0 && zoom <= windows_count(ed->windows)) {
            windows_focus(ed->windows, windows_at(ed->windows, zoom - 1));
            windows_zoom(ed->windows, 1);
        }
    }

    return opened;
}
