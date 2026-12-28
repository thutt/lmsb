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

#define _POSIX_C_SOURCE 200809L

#include "macro_dialog.h"

#include "bufferlist.h"
#include "config.h"
#include "dialog.h"
#include "lang.h"
#include "macro_config.h"
#include "macro_core.h"
#include "macro_edit.h"
#include "macro_ui.h"
#include "macro_vm.h"
#include "menu.h"
#include "conv.h"
#include "unused.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEFAULT_COLUMNS 80
#define DEFAULT_ROWS 24
#define MESSAGE_LEVEL_ALL 3
#define PAUSE_CHOICES " \r\n"


/*
 * The services of the prompt: the history of the lines and the choices of
 * the completion come from macros (the modules prompt and complete), which
 * the prompt asks while a person types.  The engine is the one which the
 * primitives were registered with.
 */
static struct macro_engine *service_engine;


/* Run the command with the values as its arguments.  Returns zero and the
 * result, or nonzero after writing the message of the error. */
static int
service_run(const char *command, const struct macro_value *args, size_t count,
            struct macro_value *result)
{
    struct macro_error error;

    memset(result, 0, sizeof *result);
    if (service_engine == NULL) {
        return 1;
    }
    if (macro_execute_args(service_engine, NULL, command, args, count, result,
                           &error) != 0) {
        char text[sizeof error + 64];

        macro_error_format(&error, text, sizeof text);
        macro_engine_message(service_engine, 1, text);

        return 1;
    }

    return 0;
}


/* The handle (counting from 1) of a dialog of the state, or zero. */
static int64_t
handle_of(const struct macro_dialog *state, const struct dialog *dialog)
{
    int i;

    for (i = 0; i < MACRO_DIALOG_MAX; i++) {
        if (state->dialogs[i] == dialog) {
            return i + 1;
        }
    }

    return 0;
}


/* Run the command of a control type for a call of the engine.  The arguments
 * are the handle of the dialog and the name of the control, then: for a key,
 * the name of the key; for a click or a hover, the place in the control; for
 * a focus, the name of the control which has the focus and its kind.  The
 * result is true only for a key which the command took. */
static int
custom_call(void *context, const struct dialog *dialog, const char *command,
            enum dialog_call kind, const char *name, int x, int y,
            const char *key)
{
    const struct macro_dialog *state = context;
    struct macro_value args[4];
    struct macro_value result;
    size_t count = 2;
    int handled = 0;
    int rc;

    memset(args, 0, sizeof args);
    memset(&result, 0, sizeof result);
    macro_value_set_int(&args[0], handle_of(state, dialog));
    rc = macro_value_set_string(&args[1], name);
    if (rc == 0 && kind == DIALOG_CALL_KEY) {
        count = 3;
        rc = macro_value_set_string(&args[2], key);
    }
    if (rc == 0 && (kind == DIALOG_CALL_CLICK || kind == DIALOG_CALL_HOVER)) {
        count = 4;
        macro_value_set_int(&args[2], x);
        macro_value_set_int(&args[3], y);
    }
    if (rc == 0 && kind == DIALOG_CALL_FOCUS) {
        count = 4;
        rc = macro_value_set_string(&args[2], key);
        macro_value_set_int(&args[3], x);
    }
    if (rc == 0 && service_run(command, args, count, &result) == 0) {
        handled = result.i != 0;
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&args[2]);
    macro_value_clear(&args[3]);
    macro_value_clear(&result);

    return handled;
}


/* The strings of the list value as the items of the completion. */
static int
list_to_completion(const struct macro_value *list, struct completion *out)
{
    size_t i;

    if (list->type != MACRO_LIST) {
        return 0;
    }
    for (i = 0; i < list->list->count; i++) {
        const struct macro_value *item = &list->list->items[i];

        if (item->type == MACRO_STRING &&
            completion_add(out, item->s, "") != 0) {
            completion_free(out);

            return 1;
        }
    }

    return 0;
}


/* A list value of the strings of the array, which has "count" of them. */
static int
strings_to_list(struct macro_value *value, char *const *strings, size_t count)
{
    size_t i;

    macro_value_set_list(value);
    if (value->list == NULL) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, strings[i]) != 0 ||
            macro_list_append(value->list, &item) != 0) {
            macro_value_clear(&item);

            return 1;
        }
        macro_value_clear(&item);
    }

    return 0;
}


static int
service_history_load(void *context, const char *kind,
                     struct completion *lines)
{
    struct macro_value args[1];
    struct macro_value result;
    int rc;

    LMSB_UNUSED(context);
    memset(args, 0, sizeof args);
    if (macro_value_set_string(&args[0], kind) != 0) {
        return 1;
    }
    rc = service_run("prompt::history_lines", args, 1, &result);
    if (rc == 0) {
        rc = list_to_completion(&result, lines);
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&result);

    return rc;
}


static int
service_history_add(void *context, const char *kind, const char *text)
{
    struct macro_value args[2];
    struct macro_value result;
    int rc;

    LMSB_UNUSED(context);
    memset(args, 0, sizeof args);
    if (macro_value_set_string(&args[0], kind) != 0 ||
        macro_value_set_string(&args[1], text) != 0) {
        macro_value_clear(&args[0]);
        macro_value_clear(&args[1]);

        return 1;
    }
    rc = service_run("prompt::history_add", args, 2, &result);
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&result);

    return rc;
}


static int
service_complete(void *context, enum prompt_completion kind, const char *text,
                 int ignore_case, char *const *names, size_t name_count,
                 struct completion *out)
{
    struct macro_value args[3];
    struct macro_value result;
    int rc;

    LMSB_UNUSED(context);
    memset(args, 0, sizeof args);
    out->fold = ignore_case != 0;
    if (macro_value_set_string(&args[0], text) != 0) {
        return 1;
    }
    if (kind == PROMPT_COMPLETE_NAMES) {
        if (strings_to_list(&args[1], names, name_count) != 0) {
            macro_value_clear(&args[0]);
            macro_value_clear(&args[1]);

            return 1;
        }
        rc = service_run("complete::names", args, 2, &result);
    } else if (kind == PROMPT_COMPLETE_FILES || kind == PROMPT_COMPLETE_DIRS) {
        macro_value_set_int(&args[1], kind == PROMPT_COMPLETE_DIRS);
        macro_value_set_int(&args[2], ignore_case != 0);
        rc = service_run("complete::path", args, 3, &result);
    } else {
        macro_value_clear(&args[0]);

        return 0;
    }
    if (rc == 0) {
        rc = list_to_completion(&result, out);
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&result);

    return rc;
}


/* The names, the paths and the places in the order of use of the buffers as
 * three lists, for the macros; "orders" may be NULL. */
static int
buffer_lists(const struct complete_buffer *buffers, size_t count,
             struct macro_value *names, struct macro_value *paths,
             struct macro_value *orders, int64_t *current)
{
    size_t i;

    macro_value_set_list(names);
    macro_value_set_list(paths);
    if (orders != NULL) {
        macro_value_set_list(orders);
    }
    *current = 0;
    if (names->list == NULL || paths->list == NULL ||
        (orders != NULL && orders->list == NULL)) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        struct macro_value name;
        struct macro_value path;
        struct macro_value order;
        int bad;

        memset(&name, 0, sizeof name);
        memset(&path, 0, sizeof path);
        memset(&order, 0, sizeof order);
        macro_value_set_int(&order, conv_i64(buffers[i].order));
        bad = macro_value_set_string(&name, buffers[i].name) != 0 ||
            macro_value_set_string(&path, buffers[i].path != NULL ?
                                   buffers[i].path : "") != 0 ||
            macro_list_append(names->list, &name) != 0 ||
            macro_list_append(paths->list, &path) != 0 ||
            (orders != NULL && macro_list_append(orders->list, &order) != 0);
        macro_value_clear(&name);
        macro_value_clear(&path);
        if (bad != 0) {
            return 1;
        }
        if (buffers[i].current != 0) {
            *current = conv_i64(i) + 1;
        }
    }

    return 0;
}


static int
service_buffer_rank(void *context, const char *typed,
                    const struct complete_buffer *buffers, size_t count,
                    size_t *out, size_t *matches)
{
    struct macro_value args[5];
    struct macro_value result;
    int64_t current;
    size_t i;
    int rc = 1;

    LMSB_UNUSED(context);
    memset(args, 0, sizeof args);
    *matches = 0;
    if (macro_value_set_string(&args[0], typed) == 0 &&
        buffer_lists(buffers, count, &args[1], &args[2], &args[3],
                     &current) == 0) {
        macro_value_set_int(&args[4], current);
        rc = service_run("complete::buffer_rank", args, 5, &result);
    }
    if (rc == 0 && result.type == MACRO_LIST) {
        for (i = 0; i < result.list->count && i < count; i++) {
            const struct macro_value *item = &result.list->items[i];

            if (item->type == MACRO_INT && item->i >= 1 &&
                conv_size(item->i) <= count) {
                out[*matches] = conv_size(item->i) - 1;
                (*matches)++;
            }
        }
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&args[2]);
    macro_value_clear(&args[3]);
    if (rc == 0) {
        macro_value_clear(&result);
    }

    return rc;
}


static int
service_buffer_text(void *context, const char *typed,
                    const struct complete_buffer *buffers, size_t count,
                    const size_t *ranked, size_t matches, char *out,
                    size_t size)
{
    struct macro_value args[3];
    struct macro_value result;
    int64_t current;
    size_t i;
    int rc = 1;

    LMSB_UNUSED(context);
    if (size == 0) {
        return 1;
    }
    memset(args, 0, sizeof args);
    memset(&result, 0, sizeof result);
    out[0] = '\0';
    if (macro_value_set_string(&args[0], typed) == 0 &&
        buffer_lists(buffers, count, &args[1], &args[2], NULL,
                     &current) == 0) {
        macro_value_clear(&args[2]);
        macro_value_set_list(&args[2]);
        rc = args[2].list == NULL;
        for (i = 0; rc == 0 && i < matches; i++) {
            struct macro_value item;

            memset(&item, 0, sizeof item);
            macro_value_set_int(&item, conv_i64(ranked[i]) + 1);
            rc = macro_list_append(args[2].list, &item);
        }
        if (rc == 0) {
            rc = service_run("complete::buffer_text", args, 3, &result);
        }
    }
    if (rc == 0 && result.type == MACRO_STRING) {
        if (strlen(result.s) + 1 > size) {
            rc = 1;
        } else {
            snprintf(out, size, "%s", result.s);
        }
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&args[2]);
    macro_value_clear(&result);

    return rc;
}


static void
prompt_services_init(struct macro_dialog *state)
{
    state->services.context = state;
    state->services.history_load = service_history_load;
    state->services.history_add = service_history_add;
    state->services.complete = service_complete;
    state->services.buffer_rank = service_buffer_rank;
    state->services.buffer_text = service_buffer_text;
}


void
macro_dialog_init(struct macro_dialog *state, struct layer_host *host)
{
    memset(state, 0, sizeof *state);
    state->host = host;
    prompt_services_init(state);
    state->msg_level = MESSAGE_LEVEL_ALL;
}


static void
names_clear(struct macro_dialog *state)
{
    size_t i;

    for (i = 0; i < state->name_count; i++) {
        free(state->names[i]);
    }
    free(state->names);
    state->names = NULL;
    state->name_count = 0;
}


void
macro_dialog_free(struct macro_dialog *state)
{
    int i;

    for (i = 0; i < MACRO_DIALOG_MAX; i++) {
        dialog_free(state->dialogs[i]);
        state->dialogs[i] = NULL;
    }
    names_clear(state);
    dialog_set_hooks(NULL);
    if (prompt_default_services() == &state->services) {
        prompt_set_default_services(NULL);
    }
}


void
macro_dialog_install(struct macro_editor *editor, struct macro_dialog *state)
{
    struct dialog_hooks hooks;

    editor->dialogs = state;
    editor->hook_context = state;
    editor->ask = macro_dialog_ask;
    editor->prompt = macro_dialog_prompt;
    prompt_set_default_services(&state->services);
    memset(&hooks, 0, sizeof hooks);
    hooks.context = state;
    hooks.call = custom_call;
    dialog_set_hooks(&hooks);

    /* The layers which macros make (layer_push) go on the stack of the same
     * front end, and a macro which waits for one (layer_wait) uses its host. */
    if (editor->core != NULL && state->host != NULL) {
        macro_core_set_layers(editor->core, state->host->stack);
        macro_core_set_host(editor->core, state->host);
    }
}


static void
screen_size(const struct macro_dialog *state, int *columns, int *rows)
{
    *columns = DEFAULT_COLUMNS;
    *rows = DEFAULT_ROWS;
    if (state->host != NULL) {
        layer_host_size(state->host, columns, rows);
    }
}


int
macro_dialog_ask(void *context, const char *question, const char *choices)
{
    struct macro_dialog *state = context;
    struct prompt_widget *widget;
    int columns;
    int rows;
    int answer;

    if (state == NULL || state->host == NULL) {
        return 0;
    }
    screen_size(state, &columns, &rows);
    widget = prompt_widget_choice(question, choices, columns, rows);
    if (widget == NULL) {
        return 0;
    }
    if (layer_host_run(state->host, prompt_widget_layer(widget)) != 0) {
        prompt_widget_free(widget);

        return 0;
    }
    answer = prompt_widget_state(widget) == PROMPT_DONE ?
        prompt_widget_answer(widget) : 0;
    prompt_widget_free(widget);

    return answer;
}


/* Run a line prompt.  Returns zero if the person gave a line (it is in the
 * session), and nonzero if not. */
static int
run_line(struct macro_dialog *state, struct prompt_session *session,
         const char *question)
{
    struct prompt_widget *widget;
    int columns;
    int rows;
    int rc = 1;

    if (state->host == NULL) {
        return 1;
    }
    screen_size(state, &columns, &rows);
    widget = prompt_widget_line(session, question, columns, rows);
    if (widget == NULL) {
        return 1;
    }
    if (layer_host_run(state->host, prompt_widget_layer(widget)) == 0 &&
        prompt_widget_state(widget) == PROMPT_DONE) {
        rc = 0;
    }
    prompt_widget_free(widget);

    return rc;
}


/* The name of the history of a prompt: its text without the colon and the
 * blanks at the end. */
static void
kind_of(const char *prompt, char *kind, size_t size)
{
    size_t length;

    snprintf(kind, size, "%s", prompt);
    length = strlen(kind);
    while (length > 0 && (kind[length - 1] == ' ' || kind[length - 1] == ':')) {
        length--;
        kind[length] = '\0';
    }
}


/* Whether the text has the word in it, in any case. */
static int
has_word(const char *text, const char *word)
{
    size_t length = strlen(text);
    size_t size = strlen(word);
    size_t i;

    for (i = 0; i + size <= length; i++) {
        size_t j = 0;

        while (j < size && (text[i + j] | 0x20) == word[j]) {
            j++;
        }
        if (j == size) {
            return 1;
        }
    }

    return 0;
}


/* What a prompt asks for: a directory if the word "directory" is in it, a
 * file if the word "file" is. */
static enum prompt_completion
completion_of_prompt(const char *prompt)
{
    if (has_word(prompt, "directory") != 0) {
        return PROMPT_COMPLETE_DIRS;
    }
    if (has_word(prompt, "file") != 0) {
        return PROMPT_COMPLETE_FILES;
    }

    return PROMPT_COMPLETE_NONE;
}


/* Whether the case of the letters of names is ignored (the key
 * prompt::ignore_case of the configuration). */
static int
ignores_case(void)
{
    const struct session_env *env = macro_config_attached();

    return env != NULL && config_bool(&env->config, "prompt::ignore_case", 0);
}


/* Start a session for a prompt which asks for a file or a directory.  An
 * empty initial text becomes the current directory with a slash (a default
 * which the first key may replace, see prompt_session_default_text). */
static void
start_path_session(struct prompt_session *session, const char *initial,
                   const struct prompt_services *services, const char *kind,
                   enum prompt_completion completion, int with_default)
{
    char directory[PROMPT_MAX];
    char start[PROMPT_MAX];
    int is_default = 0;

    snprintf(start, sizeof start, "%s", initial);
    if (initial[0] == '\0' && with_default != 0 &&
        completion != PROMPT_COMPLETE_NONE &&
        completion != PROMPT_COMPLETE_NAMES &&
        getcwd(directory, sizeof directory) != NULL &&
        strlen(directory) + 2 < sizeof directory) {
        size_t length = strlen(directory);

        memcpy(start, directory, length + 1);
        if (strcmp(directory, "/") != 0) {
            start[length] = '/';
            start[length + 1] = '\0';
        }
        is_default = 1;
    }
    prompt_session_start(session, start, services, kind, completion, NULL, 0);
    session->ignore_case = ignores_case();
    if (is_default != 0) {
        prompt_session_default_text(session);
    }
}


int
macro_dialog_prompt(void *context, const char *prompt, const char *initial,
                    char *answer, size_t size)
{
    struct macro_dialog *state = context;
    struct prompt_session session;
    char kind[HISTORY_NAME * 4];
    int rc;

    if (state == NULL) {
        return 1;
    }
    kind_of(prompt, kind, sizeof kind);
    start_path_session(&session, initial, &state->services, kind,
                       completion_of_prompt(prompt), 1);
    rc = run_line(state, &session, prompt);
    if (rc == 0) {
        snprintf(answer, size, "%s", session.line.text);
    }
    prompt_session_free(&session);

    return rc;
}


int
macro_dialog_message(struct macro_dialog *state, int is_error,
                     const char *text)
{
    char question[PROMPT_MESSAGE + 32];

    if (state == NULL) {
        return 0;
    }
    if (state->msg_level == 0 && is_error == 0) {
        return 1;
    }
    snprintf(state->last_message, sizeof state->last_message, "%s", text);
    if (is_error != 0 && state->pause_on_error != 0) {
        snprintf(question, sizeof question, "%s -- press a key", text);
        macro_dialog_ask(state, question, PAUSE_CHOICES);
    }

    return 0;
}


/* The primitives. */

static struct macro_dialog *
state_of(struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);

    if (editor == NULL || editor->dialogs == NULL) {
        macro_fail(call, "There is no dialog support in this editor.");

        return NULL;
    }

    return editor->dialogs;
}


/* The dialog of the handle (counting from 1), or NULL after an error. */
static struct dialog *
dialog_of(struct macro_call *call, struct macro_dialog *state, int64_t handle)
{
    int i;

    for (i = 0; i < MACRO_DIALOG_MAX; i++) {
        if (i + 1 == handle && state->dialogs[i] != NULL) {
            return state->dialogs[i];
        }
    }
    macro_fail(call, "There is no dialog with the handle %" PRId64 ".",
               handle);

    return NULL;
}


static int
prim_dialog_create(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char error[256];
    int i;

    if (state == NULL) {
        return 1;
    }
    for (i = 0; i < MACRO_DIALOG_MAX; i++) {
        if (state->dialogs[i] == NULL) {
            break;
        }
    }
    if (i == MACRO_DIALOG_MAX) {
        return macro_fail(call, "Too many dialogs are open; use "
                          "dialog_free.");
    }
    if (dialog_parse(macro_arg_string(call, 0), &dialog, error,
                     sizeof error) != 0) {
        return macro_fail(call, "Dialog description: %s", error);
    }
    state->dialogs[i] = dialog;

    return macro_return_int(call, i + 1);
}


/* dialog_focus (handle, out name): the name of the control which has the
 * focus, or which had it when the dialog ended. */
static int
prim_dialog_focus(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char name[DIALOG_LABEL];

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    dialog_focus_name(dialog, name, sizeof name);
    if (macro_out_string(call, 1, name) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* dialog_set_focus (handle, name): the control which has the focus when the
 * dialog runs next (or now, if it is open).  Returns true, or false if there
 * is no such control or it cannot have the focus. */
static int
prim_dialog_set_focus(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }

    return macro_return_bool(call, dialog_set_focus(
                                 dialog, macro_arg_string(call, 1)) == 0);
}


/* Run a layer to its end; the dialog or the menu has the result. */
static int
prim_dialog_run(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    struct layer *layer;
    int columns;
    int rows;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (state->host == NULL) {
        macro_call_message(call, 1, "There is no display for the dialog.");
        if (macro_out_string(call, 1, "") != 0) {
            return 1;
        }

        return macro_return_bool(call, false);
    }
    screen_size(state, &columns, &rows);
    layer = dialog_open(dialog, columns, rows);
    if (layer == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    layer_host_run(state->host, layer);
    if (macro_out_string(call, 1, dialog_button(dialog)) != 0) {
        return 1;
    }

    return macro_return_bool(call, dialog_done(dialog) != 0 &&
                             dialog_accepted(dialog) != 0);
}


static int
prim_dialog_get(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char text[PROMPT_MAX];

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_get_text(dialog, macro_arg_string(call, 1), text,
                        sizeof text) != 0) {
        return macro_fail(call, "The dialog has no field %s with a value.",
                          macro_arg_string(call, 1));
    }
    if (macro_out_string(call, 2, text) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


static int
prim_dialog_get_int(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    int64_t value;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_get_int(dialog, macro_arg_string(call, 1), &value) != 0) {
        return macro_fail(call, "The dialog has no field %s with a value.",
                          macro_arg_string(call, 1));
    }

    return macro_return_int(call, value);
}


/* Set a field.  Returns true if it was set, and false if the value does not
 * suit the field (a list field takes only one of its items, an integer field
 * only a number); a field which does not exist is an error. */
static int
prim_dialog_set(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char probe[PROMPT_MAX];
    const char *name = macro_arg_string(call, 1);

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_get_text(dialog, name, probe, sizeof probe) != 0) {
        return macro_fail(call, "The dialog has no field %s with a value.",
                          name);
    }

    return macro_return_bool(call, dialog_set_text(dialog, name,
                                                   macro_arg_string(call, 2))
                             == 0);
}


static int
prim_dialog_set_int(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char probe[PROMPT_MAX];
    const char *name = macro_arg_string(call, 1);

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_get_text(dialog, name, probe, sizeof probe) != 0) {
        return macro_fail(call, "The dialog has no field %s with a value.",
                          name);
    }

    return macro_return_bool(call, dialog_set_int(dialog, name,
                                                  macro_arg_int(call, 2))
                             == 0);
}


/* The strings of a list (an int is written as a number), as an array which
 * the caller frees with free_strings.  Returns nonzero after an error. */
static int
list_strings(struct macro_call *call, const struct macro_list *list,
             char ***strings)
{
    size_t i;
    char **items = calloc(list->count + 1, sizeof *items);

    *strings = NULL;
    if (items == NULL) {
        macro_fail(call, "Out of memory.");

        return 1;
    }
    for (i = 0; i < list->count; i++) {
        const struct macro_value *item = &list->items[i];
        char number[32];
        const char *text = item->s;

        if (item->type == MACRO_INT) {
            snprintf(number, sizeof number, "%" PRId64, item->i);
            text = number;
        } else if (item->type == MACRO_BOOL) {
            text = item->i != 0 ? "true" : "false";
        }
        items[i] = malloc(strlen(text) + 1);
        if (items[i] == NULL) {
            size_t j;

            for (j = 0; j < i; j++) {
                free(items[j]);
            }
            free(items);

            macro_fail(call, "Out of memory.");

            return 1;
        }
        strcpy(items[i], text);
    }
    *strings = items;

    return 0;
}


static void
free_strings(char **strings, size_t count)
{
    size_t i;

    if (strings == NULL) {
        return;
    }
    for (i = 0; i < count; i++) {
        free(strings[i]);
    }
    free(strings);
}


/* dialog_control_size (handle, name, width, height): the size of a control in
 * cells.  Returns true, or an error if there is no such control. */
static int
prim_dialog_control_size(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    int width = 0;
    int height = 0;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_control_size(dialog, macro_arg_string(call, 1), &width,
                            &height) != 0) {
        return macro_fail(call, "The dialog has no control %s.",
                          macro_arg_string(call, 1));
    }
    if (macro_out_int(call, 2, width) != 0 ||
        macro_out_int(call, 3, height) != 0) {
        return 1;
    }

    return macro_return_bool(call, 1);
}


/* dialog_items (handle, name, out): the items of a control, in the list out.
 * Returns how many there are; a control with no items, or no control of that
 * name, has none. */
static int
prim_dialog_items(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    const char *name = macro_arg_string(call, 1);
    struct macro_value list;
    size_t count;
    size_t i;
    int rc;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    count = dialog_item_count(dialog, name);
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    for (i = 0; i < count; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, dialog_item_text(dialog, name, i)) !=
            0 || macro_list_append(list.list, &item) != 0) {
            macro_value_clear(&item);
            macro_value_clear(&list);

            return macro_fail(call, "Out of memory.");
        }
        macro_value_clear(&item);
    }
    rc = macro_out_value(call, 2, &list);
    macro_value_clear(&list);
    if (rc != 0) {
        return rc;
    }

    return macro_return_int(call, conv_uint_to_int(count));
}


/* lang_brace_lines (style, lines, out): the lines, each with the brace style
 * of the name given (default, knr, allman or whitesmiths) applied, in the list
 * out.  Returns how many lines there are, or an error for a style which is not
 * known.  The lines are those of a template, as the template primitives
 * give them. */
static int
prim_lang_brace_lines(struct macro_call *call)
{
    const char *name = macro_arg_string(call, 0);
    const struct macro_list *list = macro_arg_list(call, 1);
    struct lang_brace_lines braced;
    struct macro_value result;
    char **strings;
    int style = -1;
    size_t k;
    int rc;
    int i;

    for (i = 0; i < LANG_BRACE_STYLE_COUNT && style < 0; i++) {
        if (strcmp(name, lang_brace_style_names[i]) == 0) {
            style = i;
        }
    }
    if (style < 0) {
        return macro_fail(call, "The brace style %s is not known.", name);
    }
    if (list_strings(call, list, &strings) != 0) {
        return 1;
    }
    lang_brace_apply(style, strings, list->count, &braced);
    memset(&result, 0, sizeof result);
    if (macro_value_set_list(&result) != 0) {
        free_strings(strings, list->count);

        return macro_fail(call, "Out of memory.");
    }
    for (k = 0; k < braced.count; k++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (macro_value_set_string(&item, braced.line[k]) != 0 ||
            macro_list_append(result.list, &item) != 0) {
            macro_value_clear(&item);
            macro_value_clear(&result);
            free_strings(strings, list->count);

            return macro_fail(call, "Out of memory.");
        }
        macro_value_clear(&item);
    }
    free_strings(strings, list->count);
    rc = macro_out_value(call, 2, &result);
    macro_value_clear(&result);
    if (rc != 0) {
        return rc;
    }

    return macro_return_int(call, conv_uint_to_int(braced.count));
}


static int
prim_dialog_set_items(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    const struct macro_list *list = macro_arg_list(call, 2);
    char **strings;
    int rc;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL || list_strings(call, list, &strings) != 0) {
        return 1;
    }
    rc = dialog_set_items(dialog, macro_arg_string(call, 1), strings,
                          list->count);
    free_strings(strings, list->count);
    if (rc != 0) {
        return macro_fail(call, "The field %s has no items to set.",
                          macro_arg_string(call, 1));
    }

    return macro_return_int(call, 1);
}


static int
prim_dialog_free(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    int64_t handle = macro_arg_int(call, 0);

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, handle);
    if (dialog == NULL) {
        return 1;
    }
    dialog_free(dialog);
    state->dialogs[handle - 1] = NULL;

    return macro_return_int(call, 1);
}


/* A string of the strings of the list (all are strings) joined with line
 * breaks. */
static char *
join_lines(const struct macro_list *list)
{
    size_t total = 1;
    size_t i;
    char *text;
    size_t used = 0;

    for (i = 0; i < list->count; i++) {
        total += strlen(list->items[i].s) + 1;
    }
    text = malloc(total);
    if (text == NULL) {
        return NULL;
    }
    for (i = 0; i < list->count; i++) {
        size_t length = strlen(list->items[i].s);

        memcpy(text + used, list->items[i].s, length);
        used += length;
        text[used] = '\n';
        used++;
    }
    text[used] = '\0';

    return text;
}


static int
prim_menu_run(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    const struct macro_list *list = macro_arg_list(call, 1);
    struct menu_def def;
    struct menu *menu;
    char error[256];
    char *text;
    int columns;
    int rows;
    int result = 0;
    size_t i;

    if (state == NULL) {
        return 1;
    }
    for (i = 0; i < list->count; i++) {
        if (list->items[i].type != MACRO_STRING) {
            return macro_fail(call, "The entries of a menu are strings.");
        }
    }
    text = join_lines(list);
    if (text == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (menu_parse(text, &def, error, sizeof error) != 0) {
        free(text);

        return macro_fail(call, "Menu entries: %s", error);
    }
    free(text);
    if (state->host != NULL) {
        screen_size(state, &columns, &rows);
        menu = menu_new(&def, macro_arg_string(call, 0), columns, rows, -1,
                        -1);
        if (menu != NULL) {
            layer_host_run(state->host, menu_layer(menu));
            result = menu_result(menu);
            menu_free(menu);
        }
    }
    menu_def_free(&def);

    return macro_return_int(call, result);
}


/* Write the text in double quotes, with a backslash before a quote or a
 * backslash, and cut it to fit. */
static void
quote(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    for (i = 0; text[i] != '\0' && used + 3 < size && i < 100; i++) {
        if (text[i] == '"' || text[i] == '\\') {
            out[used] = '\\';
            used++;
        }
        if (text[i] != '\n') {
            out[used] = text[i];
            used++;
        }
    }
    out[used] = '\0';
}


/* A dialog with a list box and the buttons OK and Cancel. */
static int
prim_choice_list(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    const struct macro_list *list = macro_arg_list(call, 1);
    struct dialog *dialog;
    char **strings;
    char title[256];
    char text[1024];
    char error[256];
    int columns;
    int rows;
    int list_width = 8;
    int list_height;
    int width;
    int64_t result = 0;
    size_t i;

    if (state == NULL || list_strings(call, list, &strings) != 0) {
        return 1;
    }
    screen_size(state, &columns, &rows);
    for (i = 0; i < list->count; i++) {
        int w = layer_text_width(strings[i]) + 2;

        if (w > list_width) {
            list_width = w;
        }
    }
    if (list_width > columns - 12) {
        list_width = columns - 12;
    }
    list_height = 0;
    for (i = 0; i < list->count && list_height < rows - 10; i++) {
        list_height++;
    }
    if (list_height < 3) {
        list_height = 3;
    }
    width = list_width;
    if (width < 18) {
        width = 18;
    }
    quote(macro_arg_string(call, 0), title, sizeof title);
    snprintf(text, sizeof text,
             "dialog %d %d \"%s\"\n"
             "list items 0 0 %d %d\n"
             "button ok %d %d \"OK\" default\n"
             "button cancel %d %d \"Cancel\" cancel\n",
             width, list_height + 2, title, width, list_height,
             (width - 18) / 2, list_height + 1,
             (width - 18) / 2 + 8, list_height + 1);
    if (dialog_parse(text, &dialog, error, sizeof error) != 0) {
        free_strings(strings, list->count);

        return macro_fail(call, "Choice list: %s", error);
    }
    dialog_set_items(dialog, "items", strings, list->count);
    free_strings(strings, list->count);
    if (macro_arg_int(call, 2) > 0) {
        dialog_set_int(dialog, "items", macro_arg_int(call, 2));
    }
    if (state->host != NULL) {
        struct layer *layer = dialog_open(dialog, columns, rows);

        if (layer != NULL) {
            layer_host_run(state->host, layer);
            if (dialog_done(dialog) != 0 && dialog_accepted(dialog) != 0) {
                dialog_get_int(dialog, "items", &result);
            }
        }
    }
    dialog_free(dialog);

    return macro_return_int(call, result);
}


/* The buffers of the editor for a buffer prompt: the name, the path of the
 * file, the place in the order of use and whether it is the current one.
 * Returns the array (free it), or NULL when there is no memory; "count" is
 * zero when there are no buffers. */
static struct complete_buffer *
buffers_of(struct macro_call *call, size_t *count)
{
    struct macro_editor *editor = macro_call_user(call);
    struct bufent *order[BUFFERLIST_MAX];
    struct complete_buffer *buffers;
    size_t found = 0;
    size_t i;

    *count = 0;
    if (editor != NULL && editor->buffers != NULL) {
        found = bufferlist_order(editor->buffers, order, BUFFERLIST_MAX);
    }
    buffers = calloc(found + 1, sizeof *buffers);
    if (buffers == NULL) {
        return NULL;
    }
    for (i = 0; i < found; i++) {
        buffers[i].name = order[i]->name;
        buffers[i].path = bufferlist_file(editor->buffers, order[i])->path;
        buffers[i].order = i;
        buffers[i].current = order[i] == editor->buffers->active;
    }
    *count = found;

    return buffers;
}


/*
 * prompt_read (question, history, completion, initial, answer).  The
 * completion is "none", "file", "relative" (like "file", but the line does
 * not start with the current directory: for a name which is relative to
 * something else), "dir" (directories only), "name" (the names
 * of prompt_names) or "buffer" (the names of the open buffers, with the live
 * list of prompt_session_buffers).  A question which has the word
 * "directory" in it asks for directories even when the completion is "file".
 */
static int
prim_prompt_read(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    const char *completion = macro_arg_string(call, 2);
    enum prompt_completion kind = PROMPT_COMPLETE_NONE;
    struct prompt_session session;
    struct complete_buffer *buffers = NULL;
    size_t buffer_count = 0;
    char **engine_names = NULL;
    size_t engine_count = 0;
    int with_default = 1;
    int rc;

    if (state == NULL) {
        return 1;
    }
    if (strcmp(completion, "relative") == 0) {
        kind = completion_of_prompt(macro_arg_string(call, 0)) ==
            PROMPT_COMPLETE_DIRS ? PROMPT_COMPLETE_DIRS : PROMPT_COMPLETE_FILES;
        with_default = 0;
    } else if (strcmp(completion, "file") == 0) {
        kind = completion_of_prompt(macro_arg_string(call, 0)) ==
            PROMPT_COMPLETE_DIRS ? PROMPT_COMPLETE_DIRS : PROMPT_COMPLETE_FILES;
    } else if (strcmp(completion, "dir") == 0) {
        kind = PROMPT_COMPLETE_DIRS;
    } else if (strcmp(completion, "name") == 0) {
        kind = PROMPT_COMPLETE_NAMES;
    } else if (strcmp(completion, "buffer") == 0) {
        kind = PROMPT_COMPLETE_BUFFERS;
    } else if (strcmp(completion, "none") != 0) {
        return macro_fail(call, "The completion %s is not known (none, file, "
                          "dir, relative, name or buffer).", completion);
    }
    if (kind == PROMPT_COMPLETE_NAMES && state->name_count == 0 &&
        macro_ui_call_names(call, &engine_names, &engine_count) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    if (kind == PROMPT_COMPLETE_BUFFERS) {
        buffers = buffers_of(call, &buffer_count);
        if (buffers == NULL) {
            return macro_fail(call, "Out of memory.");
        }
        prompt_session_start(&session, macro_arg_string(call, 3),
                             &state->services, macro_arg_string(call, 1),
                             PROMPT_COMPLETE_NONE, NULL, 0);
        if (prompt_session_buffers(&session, buffers, buffer_count) != 0) {
            prompt_session_free(&session);
            free(buffers);

            return macro_fail(call, "Out of memory.");
        }
    } else if (kind == PROMPT_COMPLETE_FILES ||
               kind == PROMPT_COMPLETE_DIRS) {
        start_path_session(&session, macro_arg_string(call, 3),
                           &state->services, macro_arg_string(call, 1), kind,
                           with_default);
    } else {
        prompt_session_start(&session, macro_arg_string(call, 3),
                             &state->services, macro_arg_string(call, 1), kind,
                             engine_names != NULL ? engine_names :
                             state->names,
                             engine_names != NULL ? engine_count :
                             state->name_count);
    }
    rc = run_line(state, &session, macro_arg_string(call, 0));
    if (rc == 0 && macro_out_string(call, 4, session.line.text) != 0) {
        prompt_session_free(&session);
        macro_ui_free_names(engine_names, engine_count);
        free(buffers);

        return 1;
    }
    prompt_session_free(&session);
    macro_ui_free_names(engine_names, engine_count);
    free(buffers);

    return macro_return_bool(call, rc == 0);
}


static int
prim_ask_key(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);

    if (state == NULL) {
        return 1;
    }

    return macro_return_int(call, macro_dialog_ask(state,
                                                   macro_arg_string(call, 0),
                                                   macro_arg_string(call, 1)));
}


static int
prim_prompt_names(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    const struct macro_list *list = macro_arg_list(call, 0);
    char **strings;

    if (state == NULL || list_strings(call, list, &strings) != 0) {
        return 1;
    }
    names_clear(state);
    state->names = strings;
    state->name_count = list->count;

    return macro_return_int(call, 1);
}


static int
prim_inq_message(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);

    if (state == NULL) {
        return 1;
    }
    if (macro_out_string(call, 0, state->last_message) != 0) {
        return 1;
    }

    return macro_return_bool(call, state->last_message[0] != '\0');
}


static int
prim_inq_msg_level(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);

    if (state == NULL) {
        return 1;
    }

    return macro_return_int(call, state->msg_level);
}


static int
prim_set_msg_level(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    int64_t old;
    int64_t level = macro_arg_int(call, 0);

    if (state == NULL) {
        return 1;
    }
    if (level < 0 || level > MESSAGE_LEVEL_ALL) {
        return macro_fail(call, "The message level is from 0 to %d.",
                          MESSAGE_LEVEL_ALL);
    }
    old = state->msg_level;
    state->msg_level = 0;
    while (level > 0) {
        state->msg_level++;
        level--;
    }

    return macro_return_int(call, old);
}


static int
prim_pause_on_error(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    int old;

    if (state == NULL) {
        return 1;
    }
    old = state->pause_on_error;
    state->pause_on_error = macro_arg_int(call, 0) != 0;

    return macro_return_int(call, old);
}


/* control_type_define (name, draw, key, click, hover, focus): defines a
 * control type by name, or replaces the commands of a type of that name.
 * Returns true, or false if the name is not valid, a command is too long, or
 * there is no room for another type. */
static int
prim_control_type_define(struct macro_call *call)
{
    return macro_return_bool(call, dialog_type_define(
                                 macro_arg_string(call, 0),
                                 macro_arg_string(call, 1),
                                 macro_arg_string(call, 2),
                                 macro_arg_string(call, 3),
                                 macro_arg_string(call, 4),
                                 macro_arg_string(call, 5)) == 0);
}


/* The roles in which a command paints a text, by their numbers: 0 text, 1
 * focus, 2 hot key, 3 error, 4 mark.  Returns nonzero for any other number. */
#define PAINT_ROLES 5

static int
role_of(int64_t number, enum dialog_role *role)
{
    static const enum dialog_role roles[PAINT_ROLES] = {
        DIALOG_ROLE_TEXT,
        DIALOG_ROLE_FOCUS,
        DIALOG_ROLE_HOT,
        DIALOG_ROLE_ERROR,
        DIALOG_ROLE_MARK
    };

    if (number < 0 || number >= PAINT_ROLES) {
        return 1;
    }
    *role = roles[number];

    return 0;
}


/* dialog_paint (handle, name, column, row, text, role): paints a text in a
 * control of a defined type, from the place (counted from the top left of the
 * control).  Returns true, or an error if there is no such control or the
 * role is not one of the numbers. */
static int
prim_dialog_paint(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    enum dialog_role role;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (role_of(macro_arg_int(call, 5), &role) != 0) {
        return macro_fail(call, "The role of a text is 0 to 4, not %"
                          PRId64 ".", macro_arg_int(call, 5));
    }
    if (dialog_paint(dialog, macro_arg_string(call, 1),
                     conv_int(macro_arg_int(call, 2)),
                     conv_int(macro_arg_int(call, 3)),
                     macro_arg_string(call, 4), role) != 0) {
        return macro_fail(call, "The dialog has no control %s with the place "
                          "%" PRId64 ",%" PRId64 ".", macro_arg_string(call, 1),
                          macro_arg_int(call, 2), macro_arg_int(call, 3));
    }

    return macro_return_bool(call, 1);
}


/* dialog_paint_colors (handle, name, x, y, text, foreground, background):
 * paints a text in the colors of two entries of the color table (0 to 255),
 * a negative entry being the color of the dialog.  Returns true, or an error
 * if there is no such control or the place is not in it. */
static int
prim_dialog_paint_colors(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_paint_colors(dialog, macro_arg_string(call, 1),
                            conv_int(macro_arg_int(call, 2)),
                            conv_int(macro_arg_int(call, 3)),
                            macro_arg_string(call, 4),
                            conv_int(macro_arg_int(call, 5)),
                            conv_int(macro_arg_int(call, 6))) != 0) {
        return macro_fail(call, "The dialog has no control %s with the place "
                          "%" PRId64 ",%" PRId64 ".", macro_arg_string(call, 1),
                          macro_arg_int(call, 2), macro_arg_int(call, 3));
    }

    return macro_return_bool(call, true);
}


/* dialog_state_get (handle, name): the int state of a control of a defined
 * type, which is zero when the control is made.  An error if there is no
 * such control. */
static int
prim_dialog_state_get(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    int64_t value;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_state_get(dialog, macro_arg_string(call, 1), &value) != 0) {
        return macro_fail(call, "The dialog has no control %s.",
                          macro_arg_string(call, 1));
    }

    return macro_return_int(call, value);
}


/* dialog_state_set (handle, name, value): sets the int state of a control of
 * a defined type.  Returns true, or an error if there is no such control. */
static int
prim_dialog_state_set(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_state_set(dialog, macro_arg_string(call, 1),
                         macro_arg_int(call, 2)) != 0) {
        return macro_fail(call, "The dialog has no control %s.",
                          macro_arg_string(call, 1));
    }

    return macro_return_bool(call, 1);
}


/* dialog_palette (handle, name, cursor, left, top): draws the palette of the
 * 256 colors in a control of a defined type, with the cursor on the number
 * given, from the place counted from the top left of the control.  Returns
 * true, or an error if there is no such control or the place does not fit. */
static int
prim_dialog_palette(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_palette(dialog, macro_arg_string(call, 1),
                       conv_int(macro_arg_int(call, 2)),
                       conv_int(macro_arg_int(call, 3)),
                       conv_int(macro_arg_int(call, 4))) != 0) {
        return macro_fail(call, "The dialog has no control %s for a palette "
                          "at that place.", macro_arg_string(call, 1));
    }

    return macro_return_bool(call, 1);
}


/* dialog_target (handle, out name): the name of the field which a palette
 * sets, or the empty string if no field takes a color.  Returns 1. */
static int
prim_dialog_target(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char name[DIALOG_LABEL];

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    dialog_target_name(dialog, name, sizeof name);
    if (macro_out_string(call, 1, name) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* dialog_caption (handle, name, out text): the caption of a field, which is
 * the text of its label without the hot key and the colon.  Returns true, or
 * an error if there is no such field. */
static int
prim_dialog_caption(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    char text[DIALOG_LABEL];

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_caption_of(dialog, macro_arg_string(call, 1), text,
                          sizeof text) != 0) {
        return macro_fail(call, "The dialog has no field %s.",
                          macro_arg_string(call, 1));
    }
    if (macro_out_string(call, 2, text) != 0) {
        return 1;
    }

    return macro_return_bool(call, 1);
}


/* dialog_color_of (handle, name): the number which a color or an int field
 * holds, or minus one if it holds none or is no field.  An error if there is
 * no such control. */
static int
prim_dialog_color_of(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    int64_t value = -1;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    if (dialog_color_of(dialog, macro_arg_string(call, 1), &value) != 0) {
        return macro_fail(call, "The dialog has no control %s.",
                          macro_arg_string(call, 1));
    }

    return macro_return_int(call, value);
}


/* dialog_field_kind (handle, name): the kind of a control which may be a
 * field of a palette: 1 for a color field, 2 for an int field, 0 for any other
 * control.  An error if there is no such control. */
static int
prim_dialog_field_kind(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;
    int kind;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }
    kind = dialog_field_kind(dialog, macro_arg_string(call, 1));
    if (kind < 0) {
        return macro_fail(call, "The dialog has no control %s.",
                          macro_arg_string(call, 1));
    }

    return macro_return_int(call, kind);
}


/* dialog_has_control (handle, name): whether the dialog has a control of that
 * name.  Returns true or false. */
static int
prim_dialog_has_control(struct macro_call *call)
{
    struct macro_dialog *state = state_of(call);
    struct dialog *dialog;

    if (state == NULL) {
        return 1;
    }
    dialog = dialog_of(call, state, macro_arg_int(call, 0));
    if (dialog == NULL) {
        return 1;
    }

    return macro_return_bool(call, dialog_field_kind(dialog,
                                                     macro_arg_string(call, 1))
                             >= 0);
}


/* Describe the dialog of a question of ssh or of a macro (askdialog.c) by the
 * macro command askdialog::describe, which returns the text of the dialog as
 * dialog_parse reads it.  Returns zero and the text in "text", or nonzero if
 * the macro fails, gives no string, or the text does not fit in "size". */
int
macro_describe_question(enum askpass_kind kind, int from_macro,
                        const char *prompt, char *text, size_t size)
{
    struct macro_value args[3];
    struct macro_value result;
    const char *name = kind == ASKPASS_SECRET ? "secret" :
                       kind == ASKPASS_YESNO ? "yesno" : "info";
    int rc = 0;

    memset(args, 0, sizeof args);
    memset(&result, 0, sizeof result);
    macro_value_set_bool(&args[1], from_macro != 0);
    if (macro_value_set_string(&args[0], name) != 0 ||
        macro_value_set_string(&args[2], prompt) != 0) {
        rc = 1;
    } else if (service_run("askdialog::describe", args, 3, &result) != 0) {
        rc = 1;
    } else if (result.type != MACRO_STRING || strlen(result.s) >= size) {
        rc = 1;
    } else {
        snprintf(text, size, "%s", result.s);
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    macro_value_clear(&args[2]);
    macro_value_clear(&result);

    return rc;
}


static const struct macro_primitive primitives[] = {
    { "control_type_define", "ssssss", prim_control_type_define },
    { "dialog_paint", "isiisi", prim_dialog_paint },
    { "dialog_state_get", "is", prim_dialog_state_get },
    { "dialog_state_set", "isi", prim_dialog_state_set },
    { "dialog_paint_colors", "isiisii", prim_dialog_paint_colors },
    { "dialog_palette", "isiii", prim_dialog_palette },
    { "dialog_target", "iS", prim_dialog_target },
    { "dialog_caption", "isS", prim_dialog_caption },
    { "dialog_color_of", "is", prim_dialog_color_of },
    { "dialog_field_kind", "is", prim_dialog_field_kind },
    { "dialog_has_control", "is", prim_dialog_has_control },
    { "dialog_create", "s", prim_dialog_create },
    { "dialog_run", "iS", prim_dialog_run },
    { "dialog_get", "isS", prim_dialog_get },
    { "dialog_get_int", "is", prim_dialog_get_int },
    { "dialog_set", "iss", prim_dialog_set },
    { "dialog_set_int", "isi", prim_dialog_set_int },
    { "dialog_set_items", "isl", prim_dialog_set_items },
    { "dialog_items", "isL", prim_dialog_items },
    { "dialog_control_size", "isII", prim_dialog_control_size },
    { "lang_brace_lines", "slL", prim_lang_brace_lines },
    { "dialog_focus", "iS", prim_dialog_focus },
    { "dialog_set_focus", "is", prim_dialog_set_focus },
    { "dialog_free", "i", prim_dialog_free },
    { "menu_run", "sl", prim_menu_run },
    { "choice_list", "sli", prim_choice_list },
    { "prompt_read", "ssssS", prim_prompt_read },
    { "ask_key", "ss", prim_ask_key },
    { "prompt_names", "l", prim_prompt_names },
    { "inq_message", "S", prim_inq_message },
    { "inq_msg_level", "", prim_inq_msg_level },
    { "set_msg_level", "i", prim_set_msg_level },
    { "pause_on_error", "i", prim_pause_on_error }
};


int
macro_dialog_register(struct macro_engine *engine)
{
    service_engine = engine;

    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
