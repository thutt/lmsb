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
 * The primitives for the help system; see macro_help.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_help.h"

#include "help.h"
#include "macro_edit.h"
#include "macro_vm.h"
#include "conv.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MANIFEST "help/files.txt"
#define PRIOR_SIZE 400

static struct help topics;
static int topics_ready;
static char prior[PRIOR_SIZE];


void
macro_help_set_prior(const char *command)
{
    snprintf(prior, sizeof prior, "%s", command);
}


static struct help *
table(void)
{
    if (topics_ready == 0) {
        help_init(&topics);
        topics_ready = 1;
    }

    return &topics;
}


/* The topic of a number which the macro gives (from one); fails the macro
 * for a number which is no topic.  Returns nonzero on the failure. */
static int
topic_arg(struct macro_call *call, size_t n, size_t *number)
{
    int64_t given = macro_arg_int(call, n);

    if (given < 1) {
        return macro_fail(call, "there is no help topic %" PRId64, given);
    }
    *number = conv_size(given - 1);
    if (*number >= help_count(table())) {
        return macro_fail(call, "there is no help topic %" PRId64, given);
    }

    return 0;
}


/* Put the numbers (from one) into the list argument. */
static int
out_numbers(struct macro_call *call, size_t n, const size_t *numbers,
            size_t count)
{
    struct macro_value list;
    size_t i;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < count; i++) {
        struct macro_value piece;

        memset(&piece, 0, sizeof piece);
        macro_value_set_int(&piece, conv_i64(numbers[i]) + 1);
        if (macro_list_append(list.list, &piece) != 0) {
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
    }
    if (macro_out_value(call, n, &list) != 0) {
        macro_value_clear(&list);

        return 1;
    }
    macro_value_clear(&list);

    return 0;
}


/* Put the lines of a text (without line ends) into the list argument. */
static int
out_lines(struct macro_call *call, size_t n, const char *text, size_t *count)
{
    struct macro_value list;
    const char *at = text;

    memset(&list, 0, sizeof list);
    *count = 0;
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        char *line = malloc(length + 1);
        struct macro_value piece;
        int failed;

        if (line == NULL) {
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
        memcpy(line, at, length);
        line[length] = '\0';
        memset(&piece, 0, sizeof piece);
        failed = macro_value_set_string(&piece, line) != 0 ||
            macro_list_append(list.list, &piece) != 0;
        macro_value_clear(&piece);
        free(line);
        if (failed != 0) {
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
        (*count)++;
        at += length;
        if (*at == '\n') {
            at++;
        }
    }
    if (macro_out_value(call, n, &list) != 0) {
        macro_value_clear(&list);

        return 1;
    }
    macro_value_clear(&list);

    return 0;
}


/* Read one file of the help directory through the loader of the engine.
 * "optional" is nonzero for a file which may be missing.  Returns zero, or
 * nonzero after a message for a file which is wrong. */
static int
load_one(struct macro_call *call, const char *name, int optional)
{
    struct macro_engine *engine = call->engine;
    char path[200];
    char error[300];
    char *text = NULL;
    size_t length = 0;
    int bad;

    snprintf(path, sizeof path, "help/%s", name);
    if (engine->loader == NULL ||
        engine->loader(engine->loader_context, path, 0, &text,
                       &length) != 0) {
        if (optional == 0) {
            snprintf(error, sizeof error, "The help file %s was not found.",
                     path);
            macro_call_message(call, 1, error);
        }

        return optional == 0;
    }
    bad = help_load(table(), path, text, length, error, sizeof error);
    free(text);
    if (bad != 0) {
        macro_call_message(call, 1, error);
    }

    return bad;
}


/*
 * help_load (): read the help files named in help/files.txt of the macro
 * path (a line with a file name; a line which starts with a question mark
 * names a file which may be missing) and make the topics again.  Returns
 * the number of topics.  A file which is wrong is reported as an error
 * message, and the topics before the wrong line stay.
 */
static int
prim_help_load(struct macro_call *call)
{
    struct macro_engine *engine = call->engine;
    char *text = NULL;
    size_t length = 0;
    size_t at = 0;

    help_clear(table());
    if (engine->loader != NULL &&
        engine->loader(engine->loader_context, MANIFEST, 0, &text,
                       &length) == 0) {
        while (at < length) {
            size_t end = at;
            char name[120];
            int optional;
            size_t start;

            while (end < length && text[end] != '\n') {
                end++;
            }
            start = at;
            at = end < length ? end + 1 : end;
            if (end == start || text[start] == '#') {
                continue;
            }
            optional = text[start] == '?';
            if (optional != 0) {
                start++;
            }
            if (end - start >= sizeof name) {
                continue;
            }
            memcpy(name, text + start, end - start);
            name[end - start] = '\0';
            load_one(call, name, optional);
        }
        free(text);
    } else {
        macro_call_message(call, 1, "The help file list " MANIFEST
                           " was not found.");
    }
    help_finish(table());

    return macro_return_int(call, conv_i64(help_count(table())));
}


static int
prim_help_count(struct macro_call *call)
{
    return macro_return_int(call, conv_i64(help_count(table())));
}


static int
prim_help_name(struct macro_call *call)
{
    size_t number;

    if (topic_arg(call, 0, &number) != 0) {
        return 1;
    }

    return macro_return_string(call, help_topic(table(), number)->name);
}


static int
prim_help_title(struct macro_call *call)
{
    size_t number;

    if (topic_arg(call, 0, &number) != 0) {
        return 1;
    }

    return macro_return_string(call, help_topic(table(), number)->title);
}


static int
prim_help_group(struct macro_call *call)
{
    size_t number;

    if (topic_arg(call, 0, &number) != 0) {
        return 1;
    }

    return macro_return_string(call, help_topic(table(), number)->group);
}


static int
prim_help_find(struct macro_call *call)
{
    size_t number;

    if (help_find(table(), macro_arg_string(call, 0), &number) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(number + 1));
}


static int
prim_help_for_command(struct macro_call *call)
{
    size_t number;

    if (help_for_command(table(), macro_arg_string(call, 0), &number) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(number + 1));
}


static int
prim_help_commands(struct macro_call *call)
{
    struct macro_value list;
    size_t number;
    size_t index = 0;
    const char *command;

    if (topic_arg(call, 0, &number) != 0) {
        return 1;
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    while (help_command_of(table(), number, index, &command) == 0) {
        struct macro_value piece;
        int failed;

        memset(&piece, 0, sizeof piece);
        failed = macro_value_set_string(&piece, command) != 0 ||
            macro_list_append(list.list, &piece) != 0;
        macro_value_clear(&piece);
        if (failed != 0) {
            macro_value_clear(&list);

            return macro_fail(call, "out of memory");
        }
        index++;
    }
    if (macro_out_value(call, 1, &list) != 0) {
        macro_value_clear(&list);

        return 1;
    }
    macro_value_clear(&list);

    return macro_return_int(call, conv_i64(index));
}


static int
prim_help_page(struct macro_call *call)
{
    size_t number;
    size_t count;
    char *page;

    if (topic_arg(call, 0, &number) != 0) {
        return 1;
    }
    page = help_page(table(), number);
    if (page == NULL) {
        return macro_fail(call, "out of memory");
    }
    if (out_lines(call, 1, page, &count) != 0) {
        free(page);

        return 1;
    }
    free(page);

    return macro_return_int(call, conv_i64(count));
}


static int
prim_help_filter(struct macro_call *call)
{
    size_t total = help_count(table());
    size_t *numbers = malloc((total + 1) * sizeof *numbers);
    size_t count;
    int failed;

    if (numbers == NULL) {
        return macro_fail(call, "out of memory");
    }
    count = help_filter(table(), macro_arg_string(call, 0), numbers,
                        total);
    failed = out_numbers(call, 1, numbers, count);
    free(numbers);
    if (failed != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(count));
}


/* The common part of the three link primitives: "which" is 0 for the link
 * at the column, 1 for the first which starts after it, 2 for the last which
 * starts before it.  The column of the macro counts from one. */
static int
link_primitive(struct macro_call *call, int which)
{
    int64_t given = macro_arg_int(call, 1);
    size_t column = conv_size(given - 1);
    size_t after = conv_size(given);
    const char *line = macro_arg_string(call, 0);
    char name[HELP_NAME_MAX + 1];
    size_t start;
    int none;

    if (which == 0) {
        none = help_link_at(line, column, &start, name, sizeof name);
    } else if (which == 1) {
        none = help_link_next(line, after, &start, name, sizeof name);
    } else {
        none = help_link_prev(line, column, &start, name, sizeof name);
    }
    if (none != 0) {
        return macro_return_int(call, 0);
    }
    if (macro_out_string(call, 2, name) != 0) {
        return 1;
    }

    return macro_return_int(call, conv_i64(start + 1));
}


static int
prim_help_link(struct macro_call *call)
{
    return link_primitive(call, 0);
}


static int
prim_help_link_next(struct macro_call *call)
{
    return link_primitive(call, 1);
}


static int
prim_help_link_prev(struct macro_call *call)
{
    return link_primitive(call, 2);
}


static int
prim_help_visit(struct macro_call *call)
{
    size_t number;

    if (topic_arg(call, 0, &number) != 0) {
        return 1;
    }
    help_visit(table(), number);

    return 0;
}


static int
prim_help_back(struct macro_call *call)
{
    size_t number;

    if (help_back(table(), &number) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(number + 1));
}


static int
prim_help_forward(struct macro_call *call)
{
    size_t number;

    if (help_forward(table(), &number) != 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(number + 1));
}


static int
prim_help_history(struct macro_call *call)
{
    size_t count = help_history_count(table());
    size_t *numbers = malloc((count + 1) * sizeof *numbers);
    size_t i;
    int failed;

    if (numbers == NULL) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < count; i++) {
        help_history_get(table(), i, &numbers[i]);
    }
    failed = out_numbers(call, 0, numbers, count);
    free(numbers);
    if (failed != 0) {
        return 1;
    }
    if (count == 0) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(help_history_place(table()) + 1));
}


static int
prim_inq_prior_command(struct macro_call *call)
{
    return macro_return_string(call, prior);
}


static const struct macro_primitive primitives[] = {
    { "help_load", "", prim_help_load },
    { "help_count", "", prim_help_count },
    { "help_name", "i", prim_help_name },
    { "help_title", "i", prim_help_title },
    { "help_group", "i", prim_help_group },
    { "help_find", "s", prim_help_find },
    { "help_for_command", "s", prim_help_for_command },
    { "help_commands", "iL", prim_help_commands },
    { "help_page", "iL", prim_help_page },
    { "help_filter", "sL", prim_help_filter },
    { "help_link", "siS", prim_help_link },
    { "help_link_next", "siS", prim_help_link_next },
    { "help_link_prev", "siS", prim_help_link_prev },
    { "help_visit", "i", prim_help_visit },
    { "help_back", "", prim_help_back },
    { "help_forward", "", prim_help_forward },
    { "help_history", "L", prim_help_history },
    { "inq_prior_command", "", prim_inq_prior_command }
};


int
macro_help_register(struct macro_engine *engine)
{
    help_clear(table());
    prior[0] = '\0';

    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
