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
 * Questions to the person and the question service of ssh, as primitives.
 * ask_user shows a dialog (the front end does that, through struct
 * core_asker) and gives the answer to a macro command; askpass_start and its
 * companions run the service of askpass.h and give the questions of the
 * programs which ssh runs to a macro command.  An answer is never stored by
 * the core: the string which holds it is wiped when it is freed.  See
 * docs/MACRO-REDESIGN.txt section 5.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static char *
copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }

    return copy;
}


void
macro_core_set_asker(struct macro_core *core, const struct core_asker *asker)
{
    if (asker == NULL) {
        memset(&core->asker, 0, sizeof core->asker);

        return;
    }
    core->asker = *asker;
}


void
macro_core_set_helper(struct macro_core *core, const char *path)
{
    snprintf(core->helper, sizeof core->helper, "%s", path);
}


static void
question_clear(struct core_question *q)
{
    free(q->command);
    free(q->module);
    free(q->tag);
    memset(q, 0, sizeof *q);
}


static struct core_question *
question_find(struct macro_core *core, int id)
{
    size_t i;

    for (i = 0; i < ASK_MAX; i++) {
        if (core->question[i].id != 0 && core->question[i].id == id) {
            return &core->question[i];
        }
    }

    return NULL;
}


void
macro_core_answer(struct macro_core *core, int id, const char *answer)
{
    struct core_question *q = question_find(core, id);
    struct macro_value args[4];

    if (q == NULL) {
        return;
    }
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], id);
    if (macro_value_set_string(&args[1], q->tag) == 0) {
        macro_value_set_int(&args[2], answer != NULL);
        if (macro_value_set_string(&args[3], answer != NULL ? answer : "") ==
            0) {
            macro_string_set_secret(&args[3]);
            if (q->command[0] != '\0') {
                macro_core_queue(core, q->module, q->command, args, 4);
            }
        }
    }
    macro_value_clear(&args[1]);
    macro_value_clear(&args[3]);
    question_clear(q);
}


/* ask_user (kind, prompt, command, tag) */
static int
prim_ask_user(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *kind_text = macro_arg_string(call, 0);
    const char *module = macro_core_module(call);
    enum ask_kind kind;
    struct core_question *q = NULL;
    size_t i;
    int id;

    if (core == NULL) {
        return 1;
    }
    if (strcmp(kind_text, "secret") == 0) {
        kind = ASK_KIND_SECRET;
    } else if (strcmp(kind_text, "yesno") == 0) {
        kind = ASK_KIND_YESNO;
    } else if (strcmp(kind_text, "info") == 0) {
        kind = ASK_KIND_INFO;
    } else {
        return macro_fail(call, "ask_user: the kind is secret, yesno or "
                          "info, not %s", kind_text);
    }
    if (core->asker.ask == NULL) {
        macro_core_set_error(core, "There is no way to ask the person.");

        return macro_return_int(call, 0);
    }
    for (i = 0; i < ASK_MAX && q == NULL; i++) {
        if (core->question[i].id == 0) {
            q = &core->question[i];
        }
    }
    if (q == NULL) {
        macro_core_set_error(core, "Too many questions are open.");

        return macro_return_int(call, 0);
    }
    id = ASK_ID_BASE + core->next_question;
    core->next_question = (core->next_question + 1) % 1000000;
    q->id = id;
    q->command = copy_text(macro_arg_string(call, 2));
    q->module = module != NULL ? copy_text(module) : NULL;
    q->tag = copy_text(macro_arg_string(call, 3));
    if (q->command == NULL || q->tag == NULL ||
        (module != NULL && q->module == NULL)) {
        question_clear(q);

        return macro_fail(call, "out of memory");
    }
    if (core->asker.ask(core->asker.context, id, kind,
                        macro_arg_string(call, 1)) != 0) {
        question_clear(q);
        macro_core_set_error(core, "The question could not be shown.");

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, id);
}


static int
prim_ask_cancel(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    int id;

    if (core == NULL) {
        return 1;
    }
    id = conv_int(macro_arg_int(call, 0));
    if (question_find(core, id) == NULL) {
        return macro_return_bool(call, false);
    }
    if (core->asker.cancel != NULL) {
        core->asker.cancel(core->asker.context, id);
    }
    macro_core_answer(core, id, NULL);

    return macro_return_bool(call, true);
}


/* The service of ssh. */

static void
service_ask(void *context, const struct askpass_question *question)
{
    struct macro_core *core = context;
    struct macro_value args[4];
    const char *kind = question->kind == ASKPASS_SECRET ? "secret" :
        question->kind == ASKPASS_YESNO ? "yesno" : "info";

    if (core->service_command == NULL) {
        askpass_answer(&core->service, question->id, NULL);

        return;
    }
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], question->id);
    if (macro_value_set_string(&args[1], question->tag) == 0 &&
        macro_value_set_string(&args[2], kind) == 0 &&
        macro_value_set_string(&args[3], question->prompt) == 0) {
        if (macro_core_queue(core, core->service_module,
                             core->service_command, args, 4) != 0) {
            askpass_answer(&core->service, question->id, NULL);
        }
    } else {
        askpass_answer(&core->service, question->id, NULL);
    }
    macro_value_clear(&args[1]);
    macro_value_clear(&args[2]);
    macro_value_clear(&args[3]);
}


void
macro_askpass_poll(struct macro_core *core)
{
    if (core->service_on != 0) {
        askpass_poll(&core->service);
    }
}


static void
service_stop(struct macro_core *core)
{
    if (core->service_on != 0) {
        askpass_stop(&core->service);
        core->service_on = 0;
    }
    free(core->service_command);
    free(core->service_module);
    core->service_command = NULL;
    core->service_module = NULL;
}


void
macro_askpass_free(struct macro_core *core)
{
    size_t i;

    for (i = 0; i < ASK_MAX; i++) {
        if (core->question[i].id != 0) {
            if (core->asker.cancel != NULL) {
                core->asker.cancel(core->asker.context,
                                   core->question[i].id);
            }
            question_clear(&core->question[i]);
        }
    }
    service_stop(core);
}


/* askpass_start (command) */
static int
prim_askpass_start(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *module = macro_core_module(call);
    char message[300];
    char *command;
    char *copy_module;

    if (core == NULL) {
        return 1;
    }
    command = copy_text(macro_arg_string(call, 0));
    copy_module = module != NULL ? copy_text(module) : NULL;
    if (command == NULL || (module != NULL && copy_module == NULL)) {
        free(command);
        free(copy_module);

        return macro_fail(call, "out of memory");
    }
    free(core->service_command);
    free(core->service_module);
    core->service_command = command;
    core->service_module = copy_module;
    if (core->service_on != 0) {
        return macro_return_bool(call, true);
    }
    if (askpass_start(&core->service, NULL, service_ask, core, message,
                      sizeof message) != 0) {
        macro_core_set_error(core, "%s", message);

        return macro_return_bool(call, false);
    }
    core->service_on = 1;

    return macro_return_bool(call, true);
}


static int
prim_askpass_stop(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);

    if (core == NULL) {
        return 1;
    }
    service_stop(core);

    return macro_return_int(call, 1);
}


/* askpass_env (tag): the environment which makes ssh ask through the
 * service. */
static int
prim_askpass_env(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct macro_value list;
    const char *tag = macro_arg_string(call, 0);
    size_t i;
    int rc = 0;

    if (core == NULL) {
        return 1;
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    if (core->service_on != 0 && core->helper[0] != '\0' &&
        strlen(tag) < ASKPASS_TAG) {
        char entries[4][PATH_MAX + 64];

        snprintf(entries[0], sizeof entries[0], "SSH_ASKPASS=%s",
                 core->helper);
        snprintf(entries[1], sizeof entries[1], "SSH_ASKPASS_REQUIRE=force");
        snprintf(entries[2], sizeof entries[2], "LMSB_ASKPASS_SOCKET=%s",
                 askpass_socket(&core->service));
        snprintf(entries[3], sizeof entries[3], "LMSB_ASKPASS_TAG=%s", tag);
        for (i = 0; i < 4 && rc == 0; i++) {
            struct macro_value item;

            memset(&item, 0, sizeof item);
            rc = macro_value_set_string(&item, entries[i]) != 0 ||
                macro_list_append(list.list, &item) != 0;
            macro_value_clear(&item);
        }
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    }
    macro_value_clear(&list);

    return rc;
}


static int
prim_askpass_directory(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);

    if (core == NULL) {
        return 1;
    }

    return macro_return_string(call, core->service_on != 0 ?
                               askpass_directory(&core->service) : "");
}


/* askpass_answer (qid, answer) and askpass_cancel (qid) */
static int
give(struct macro_call *call, const char *answer)
{
    struct macro_core *core = macro_core_of(call);
    int64_t id = macro_arg_int(call, 0);
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (core->service_on == 0) {
        return macro_return_int(call, 0);
    }
    for (i = 0; i < ASKPASS_CLIENTS; i++) {
        if (core->service.client[i].fd >= 0 &&
            core->service.client[i].id == id &&
            core->service.client[i].asked != 0) {
            askpass_answer(&core->service, conv_int(id), answer);

            return macro_return_int(call, 1);
        }
    }

    return macro_return_int(call, 0);
}


static int
prim_askpass_answer(struct macro_call *call)
{
    return give(call, macro_arg_string(call, 1));
}


static int
prim_askpass_cancel(struct macro_call *call)
{
    return give(call, NULL);
}


static int
prim_askpass_was_cancelled(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);

    if (core == NULL) {
        return 1;
    }

    return macro_return_bool(call, core->service_on != 0 &&
                             askpass_was_cancelled(&core->service,
                                                   macro_arg_string(call, 0)) !=
                             0);
}


static const struct macro_primitive primitives[] = {
    { "ask_user", "ssss", prim_ask_user },
    { "ask_cancel", "i", prim_ask_cancel },
    { "askpass_start", "s", prim_askpass_start },
    { "askpass_stop", "", prim_askpass_stop },
    { "askpass_env", "s", prim_askpass_env },
    { "askpass_directory", "", prim_askpass_directory },
    { "askpass_answer", "is", prim_askpass_answer },
    { "askpass_cancel", "i", prim_askpass_cancel },
    { "askpass_was_cancelled", "s", prim_askpass_was_cancelled }
};


int
macro_askpass_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
