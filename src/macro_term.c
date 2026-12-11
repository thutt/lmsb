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
 * The primitives for terminals.  See macro_term.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_term.h"

#include "macro_build.h"
#include "macro_edit.h"
#include "macro_marks.h"
#include "remname.h"
#include "scrap.h"
#include "termwin.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>

#define ARGS_MAX 32


/* The terminals of the editor, or NULL. */
static struct terms *
terms_of(const struct macro_call *call)
{
    const struct macro_editor *editor = macro_call_user(call);

    return editor != NULL ? editor->terms : NULL;
}


/*
 * term_open (command, directory, error): the command is split at blanks
 * (there is no shell, no quote and no variable); an empty command runs the
 * shell of the person.  An empty directory is the current one.  The error is
 * the sentence which says why the terminal could not start.
 */
static int
prim_term_open(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    const char *command = macro_arg_string(call, 0);
    const char *directory = macro_arg_string(call, 1);
    const char *argv[ARGS_MAX + 1];
    char *copy;
    char *word;
    char *save = NULL;
    char error[200];
    size_t count = 0;
    int id;

    if (terms == NULL) {
        if (macro_out_string(call, 2, "There are no terminals.") != 0) {
            return 1;
        }

        return macro_return_int(call, 0);
    }
    if (remote_is_name(directory) != 0) {
        char *line = NULL;
        const char *shell[4];
        char host[HOST_MAX];
        char path[PATH_MAX];

        error[0] = '\0';
        if (remote_parse(directory, host, sizeof host, path, sizeof path,
                         error, sizeof error) != 0 ||
            macro_remote_line(call, host, path, command[0] != '\0' ? command :
                              "exec \"${SHELL:-/bin/sh}\"", 1, &line, error,
                              sizeof error) != 0) {
            if (macro_out_string(call, 2, error) != 0) {
                return 1;
            }

            return macro_return_int(call, 0);
        }
        shell[0] = "/bin/sh";
        shell[1] = "-c";
        shell[2] = line;
        shell[3] = NULL;
        id = terms_open(terms, shell, NULL, error, sizeof error);
        free(line);
        if (macro_out_string(call, 2, error) != 0) {
            return 1;
        }

        return macro_return_int(call, id);
    }
    copy = strdup(command);
    if (copy == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    for (word = strtok_r(copy, " \t", &save);
         word != NULL && count < ARGS_MAX;
         word = strtok_r(NULL, " \t", &save)) {
        argv[count] = word;
        count++;
    }
    argv[count] = NULL;
    error[0] = '\0';
    id = terms_open(terms, count > 0 ? argv : NULL,
                    directory[0] != '\0' ? directory : NULL, error,
                    sizeof error);
    free(copy);
    if (macro_out_string(call, 2, error) != 0) {
        return 1;
    }

    return macro_return_int(call, id);
}


static int
prim_term_send(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    const char *text = macro_arg_string(call, 1);

    if (terms == NULL ||
        terms_send(terms, conv_int(macro_arg_int(call, 0)), text,
                   strlen(text)) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static int
prim_term_paste(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    const char *text = macro_arg_string(call, 1);

    if (terms == NULL ||
        terms_paste(terms, conv_int(macro_arg_int(call, 0)), text,
                    strlen(text)) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static int
prim_term_close(struct macro_call *call)
{
    struct terms *terms = terms_of(call);

    if (terms == NULL || terms_close(terms, conv_int(macro_arg_int(call,
                                                                   0))) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static int
prim_term_list(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    struct macro_value list;
    int ids[TERMS_MAX];
    size_t count = 0;
    size_t i;
    int rc;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    if (terms != NULL) {
        count = terms_list(terms, ids, TERMS_MAX);
    }
    for (i = 0; i < count; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        macro_value_set_int(&item, ids[i]);
        if (macro_list_append(list.list, &item) != 0) {
            macro_value_clear(&list);

            return macro_fail(call, "Out of memory.");
        }
    }
    rc = macro_out_value(call, 0, &list);
    macro_value_clear(&list);
    if (rc != 0) {
        return rc;
    }

    return macro_return_int(call, conv_i64(count));
}


static int
prim_term_title(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    int id = conv_int(macro_arg_int(call, 0));

    if (terms == NULL || terms_find(terms, id) == NULL) {
        if (macro_out_string(call, 1, "") != 0) {
            return 1;
        }

        return macro_return_bool(call, false);
    }
    if (macro_out_string(call, 1, terms_title(terms, id)) != 0) {
        return 1;
    }

    return macro_return_bool(call, true);
}


static int
prim_term_id(struct macro_call *call)
{
    struct terms *terms = terms_of(call);

    return macro_return_int(call, terms != NULL ? terms_current(terms) : 0);
}


static int
prim_term_live(struct macro_call *call)
{
    struct terms *terms = terms_of(call);

    return macro_return_bool(call, terms != NULL &&
                             terms_live(terms, conv_int(macro_arg_int(call,
                                                                     0))));
}


static int
prim_term_scrollback(struct macro_call *call)
{
    struct terms *terms = terms_of(call);

    if (terms == NULL ||
        terms_scrollback(terms, conv_int(macro_arg_int(call, 0)),
                         macro_arg_int(call, 1) != 0) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static int
prim_term_state(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    const struct termwin *tw = terms != NULL ?
        terms_find(terms, conv_int(macro_arg_int(call, 0))) : NULL;

    if (tw == NULL) {
        if (macro_out_int(call, 1, 0) != 0) {
            return 1;
        }

        return macro_return_int(call, -1);
    }
    if (macro_out_int(call, 1, tw->exited != 0 ? tw->status : 0) != 0) {
        return 1;
    }

    return macro_return_int(call, tw->exited != 0 ? 0 : 1);
}


static int
prim_term_copy(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    int64_t what = macro_arg_int(call, 1);

    if (terms == NULL || what < 0 || what > 2 ||
        terms_copy(terms, conv_int(macro_arg_int(call, 0)),
                   conv_int(what)) != 0) {
        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


static int
prim_term_text(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    int64_t what = macro_arg_int(call, 1);
    size_t length = 0;
    char *text = NULL;
    int rc;

    if (terms != NULL && what >= 0 && what <= 2) {
        text = terms_text(terms, conv_int(macro_arg_int(call, 0)),
                          conv_int(what),
                          &length);
    }
    rc = macro_out_string(call, 2, text != NULL ? text : "");
    free(text);
    if (rc != 0) {
        return rc;
    }

    return macro_return_int(call, text != NULL ? conv_i64(length) : -1);
}


/* term_paste_marked (id): the marked text of the current buffer goes to the
 * terminal as a paste; the mark and the scrap are not touched. */
static int
prim_term_paste_marked(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    const struct macro_editor *editor = macro_call_user(call);
    struct mark_block block;
    char *bytes = NULL;
    size_t length = 0;
    size_t width = 0;
    int result;

    if (terms == NULL || editor == NULL || editor->marks == NULL ||
        marks_block(&editor->marks->marks, editor->marks->view->line,
                    editor->marks->view->column, &block) != 0 ||
        block.empty != 0) {
        return macro_return_bool(call, false);
    }
    if (scrap_extract(editor->marks->buffer, &block, &bytes, &length,
                      &width) != 0) {
        return macro_fail(call, "Out of memory.");
    }
    result = terms_paste(terms, conv_int(macro_arg_int(call, 0)), bytes,
                         length) == 0;
    free(bytes);

    return macro_return_bool(call, length > 0 && result != 0);
}


static int
prim_term_set_prefix(struct macro_call *call)
{
    struct terms *terms = terms_of(call);
    const char *name = macro_arg_string(call, 0);

    if (terms == NULL || name[0] == '\0') {
        return macro_return_bool(call, false);
    }
    terms_set_prefix(terms, name);

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "term_open", "ssS", prim_term_open },
    { "term_send", "is", prim_term_send },
    { "term_paste", "is", prim_term_paste },
    { "term_close", "i", prim_term_close },
    { "term_list", "L", prim_term_list },
    { "term_title", "iS", prim_term_title },
    { "term_id", "", prim_term_id },
    { "term_live", "i", prim_term_live },
    { "term_scrollback", "ii", prim_term_scrollback },
    { "term_state", "iI", prim_term_state },
    { "term_copy", "ii", prim_term_copy },
    { "term_text", "iiS", prim_term_text },
    { "term_paste_marked", "i", prim_term_paste_marked },
    { "term_set_prefix", "s", prim_term_set_prefix }
};


int
macro_term_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
