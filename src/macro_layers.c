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
 * Modal layers written in macros: layer_push makes a rectangle on the stack
 * of layers of the front end which takes every key; a macro command is
 * given each key and draws the layer with layer_text and layer_fill.  This
 * is the base of widgets written in macros (a search prompt, a pop up menu).
 * See docs/MACRO-REDESIGN.txt section 9.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"
#include "macro_vm.h"
#include "mouse.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* The roles of layer_text and layer_fill. */
static const uint8_t roles[] = {
    LAYER_TEXT, LAYER_SELECT, LAYER_ERROR, LAYER_PROMPT, LAYER_HOT,
    LAYER_DISABLED, LAYER_MENU, LAYER_FIELD
};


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
macro_core_set_layers(struct macro_core *core, struct layer_stack *stack)
{
    core->layers = stack;
}


static void
ml_clear(struct core_layer *ml)
{
    free(ml->module);
    free(ml->command[0]);
    free(ml->command[1]);
    free(ml->command[2]);
    free(ml->mouse);
    memset(ml, 0, sizeof *ml);
}


/* Run a command of a layer with the values as arguments, with a budget.
 * Returns the int result (0 if none), and sets *failed. */
static int64_t
run(struct core_layer *ml, const char *command, const struct macro_value *args,
    size_t count, int *failed)
{
    struct macro_core *core = ml->core;
    struct macro_value result;
    struct macro_error error;
    int64_t value = 0;

    *failed = 0;
    if (command == NULL) {
        return 0;
    }
    memset(&result, 0, sizeof result);
    macro_set_run_budget(core->engine, CORE_SLICE_MS);
    if (macro_execute_args(core->engine, ml->module, command, args, count,
                           &result, &error) != 0) {
        char text[sizeof error + 64];

        macro_error_format(&error, text, sizeof text);
        macro_engine_message(core->engine, 1, text);
        *failed = 1;
    } else if (result.type == MACRO_INT || result.type == MACRO_BOOL) {
        value = result.i;
    }
    macro_set_run_budget(core->engine, 0);
    macro_value_clear(&result);

    return value;
}


/* Draw the layer: clear it and run the draw command. */
static void
draw(struct core_layer *ml)
{
    struct macro_value args[3];
    int failed;

    if (ml->layer == NULL || ml->command[1] == NULL) {
        return;
    }
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], ml->height);
    macro_value_set_int(&args[1], ml->width);
    macro_value_set_int(&args[2], ml->id);
    run(ml, ml->command[1], args, 3, &failed);
}


/* Close the layer once: run the close command, finish the layer. */
static void
close_layer(struct core_layer *ml)
{
    struct macro_value arg;
    int failed;

    if (ml->closed != 0) {
        return;
    }
    ml->closed = 1;
    memset(&arg, 0, sizeof arg);
    macro_value_set_int(&arg, ml->id);
    run(ml, ml->command[2], &arg, 1, &failed);
    if (ml->layer != NULL) {
        ml->layer->finished = 1;
    }
}


static void
op_key(struct layer *layer, const struct layer_event *event)
{
    struct core_layer *ml = layer->data;
    struct macro_value args[3];
    int failed;
    int64_t keep;

    memset(args, 0, sizeof args);
    if (macro_value_set_string(&args[0], event->name) != 0 ||
        macro_value_set_string(&args[1], event->text) != 0) {
        macro_value_clear(&args[0]);
        macro_value_clear(&args[1]);

        return;
    }
    macro_value_set_int(&args[2], ml->id);
    keep = run(ml, ml->command[0], args, 3, &failed);
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    if (failed != 0 || keep == 0) {
        close_layer(ml);

        return;
    }
    draw(ml);
}


/* A press or a wheel step on the layer: the mouse command gets ACTION BUTTON
 * ROW COLUMN CLICKS ID with the place relative to the layer (from 0).  A
 * wheel step is dropped when the wheel is turned off. */
static void
op_mouse(struct layer *layer, const struct layer_event *event)
{
    struct core_layer *ml = layer->data;
    struct macro_value args[6];
    int failed;
    int64_t keep;

    if (ml->mouse == NULL || event->action != LAYER_PRESS) {
        return;
    }
    if ((event->button == 4 || event->button == 5) &&
        mouse_wheel_enabled() == 0) {
        return;
    }
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], event->action);
    macro_value_set_int(&args[1], event->button);
    macro_value_set_int(&args[2], event->row - layer->y);
    macro_value_set_int(&args[3], event->column - layer->x);
    macro_value_set_int(&args[4], event->clicks);
    macro_value_set_int(&args[5], ml->id);
    keep = run(ml, ml->mouse, args, 6, &failed);
    if (failed != 0 || keep == 0) {
        close_layer(ml);

        return;
    }
    draw(ml);
}


static void
op_close(struct layer *layer)
{
    close_layer(layer->data);
}


static const struct layer_ops ops = {
    op_key,
    op_mouse,
    op_close,
    NULL
};


/* Free the layers which were finished, and take the ones which went off the
 * stack out of the table. */
void
macro_layers_poll(struct macro_core *core)
{
    size_t i;

    for (i = 0; i < MLAYER_MAX; i++) {
        struct core_layer *ml = &core->mlayer[i];

        if (ml->id != 0 && ml->layer != NULL &&
            (ml->layer->finished != 0 || ml->layer->stack == NULL)) {
            close_layer(ml);
            if (ml->layer->stack != NULL && core->layers != NULL) {
                layer_stack_remove(core->layers, ml->layer);
            }
            layer_free(ml->layer);
            ml_clear(ml);
        }
    }
}


void
macro_layers_free(struct macro_core *core)
{
    size_t i;

    for (i = 0; i < MLAYER_MAX; i++) {
        struct core_layer *ml = &core->mlayer[i];

        if (ml->id != 0) {
            close_layer(ml);
            if (ml->layer != NULL) {
                if (ml->layer->stack != NULL && core->layers != NULL) {
                    layer_stack_remove(core->layers, ml->layer);
                }
                layer_free(ml->layer);
            }
            ml_clear(ml);
        }
    }
}


/* The layer of a macro which is on top (the last one made), or NULL. */
static struct core_layer *
top_layer(struct macro_core *core)
{
    struct core_layer *best = NULL;
    size_t i;

    for (i = 0; i < MLAYER_MAX; i++) {
        if (core->mlayer[i].id != 0 && core->mlayer[i].closed == 0 &&
            (best == NULL || core->mlayer[i].id > best->id)) {
            best = &core->mlayer[i];
        }
    }

    return best;
}


/* layer_push (key, draw, close, x, y, width, height) */
static int
prim_layer_push(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *module = macro_core_module(call);
    int64_t x = macro_arg_int(call, 3);
    int64_t y = macro_arg_int(call, 4);
    int64_t width = macro_arg_int(call, 5);
    int64_t height = macro_arg_int(call, 6);
    struct core_layer *ml = NULL;
    size_t i;

    if (core == NULL) {
        return 1;
    }
    if (x < 0 || y < 0 || width < 1 || height < 1 || width > 1000 ||
        height > 1000) {
        return macro_fail(call, "layer_push: the place is from 0, the size "
                          "from 1 to 1000");
    }
    if (core->layers == NULL) {
        macro_core_set_error(core, "There is no stack of layers.");

        return macro_return_int(call, 0);
    }
    for (i = 0; i < MLAYER_MAX && ml == NULL; i++) {
        if (core->mlayer[i].id == 0) {
            ml = &core->mlayer[i];
        }
    }
    if (ml == NULL) {
        macro_core_set_error(core, "Too many layers.");

        return macro_return_int(call, 0);
    }
    memset(ml, 0, sizeof *ml);
    ml->core = core;
    ml->module = module != NULL ? copy_text(module) : NULL;
    for (i = 0; i < 3; i++) {
        if (macro_arg_string(call, i)[0] != '\0') {
            ml->command[i] = copy_text(macro_arg_string(call, i));
        }
    }
    ml->width = conv_int(width);
    ml->height = conv_int(height);
    ml->layer = layer_new(conv_int(x), conv_int(y), ml->width, ml->height,
                          &ops, ml);
    if (ml->layer == NULL || layer_stack_push(core->layers, ml->layer) != 0) {
        if (ml->layer != NULL) {
            layer_free(ml->layer);
        }
        ml_clear(ml);
        macro_core_set_error(core, "The layer could not be opened.");

        return macro_return_int(call, 0);
    }
    core->next_mlayer++;
    ml->id = core->next_mlayer;
    draw(ml);

    return macro_return_int(call, ml->id);
}


static int
prim_layer_pop(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_layer *ml;

    if (core == NULL) {
        return 1;
    }
    ml = top_layer(core);
    if (ml == NULL) {
        return macro_return_bool(call, false);
    }
    close_layer(ml);
    if (ml->layer->stack != NULL && core->layers != NULL) {
        layer_stack_remove(core->layers, ml->layer);
    }
    layer_free(ml->layer);
    ml_clear(ml);

    return macro_return_bool(call, true);
}


static int
role_of(struct macro_call *call, int64_t number, uint8_t *role)
{
    if (number < 0 || conv_size(number) >= sizeof roles / sizeof roles[0]) {
        return macro_fail(call, "the role of a layer is from 0 to %zu",
                          sizeof roles / sizeof roles[0] - 1);
    }
    *role = roles[number];

    return 0;
}


/* layer_text (row, column, text, role) */
static int
prim_layer_text(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_layer *ml;
    uint8_t role = 0;

    if (core == NULL || role_of(call, macro_arg_int(call, 3), &role) != 0) {
        return 1;
    }
    ml = top_layer(core);
    if (ml == NULL || ml->layer == NULL) {
        return macro_return_bool(call, false);
    }
    screen_text(ml->layer->surface, conv_int(macro_arg_int(call, 1)),
                conv_int(macro_arg_int(call, 0)), macro_arg_string(call, 2),
                role);

    return macro_return_bool(call, true);
}


/* layer_fill (row, column, width, height, role) */
static int
prim_layer_fill(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_layer *ml;
    uint8_t role = 0;

    if (core == NULL || role_of(call, macro_arg_int(call, 4), &role) != 0) {
        return 1;
    }
    ml = top_layer(core);
    if (ml == NULL || ml->layer == NULL) {
        return macro_return_bool(call, false);
    }
    screen_fill(ml->layer->surface, conv_int(macro_arg_int(call, 1)),
                conv_int(macro_arg_int(call, 0)),
                conv_int(macro_arg_int(call, 2)),
                conv_int(macro_arg_int(call, 3)), ' ', role);

    return macro_return_bool(call, true);
}


/* layer_mouse (command): the command which gets the mouse presses and wheel
 * steps of the layer on top, as ACTION BUTTON ROW COLUMN CLICKS ID, with the
 * place relative to the layer.  It gives 1 to keep the layer and 0 to close
 * it.  An empty command takes it away.  Returns 1, or 0 if there is no
 * layer. */
static int
prim_layer_mouse(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_layer *ml;

    if (core == NULL) {
        return 1;
    }
    ml = top_layer(core);
    if (ml == NULL) {
        return macro_return_bool(call, false);
    }
    free(ml->mouse);
    ml->mouse = NULL;
    if (macro_arg_string(call, 0)[0] != '\0') {
        ml->mouse = copy_text(macro_arg_string(call, 0));
    }

    return macro_return_bool(call, true);
}


void
macro_core_set_host(struct macro_core *core, const struct layer_host *host)
{
    core->host = host;
}


/* layer_wait (): give the keys to the layer on top until it is closed, as a
 * modal dialog does, and return when it is closed.  Returns 1, or 0 with the
 * reason in inq_core_error when there is no layer or no front end. */
static int
prim_layer_wait(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct core_layer *ml;
    struct layer *layer;
    struct layer_event event;

    if (core == NULL) {
        return 1;
    }
    ml = top_layer(core);
    if (ml == NULL || ml->layer == NULL) {
        macro_core_set_error(core, "There is no layer to wait for.");

        return macro_return_bool(call, false);
    }
    if (core->host == NULL) {
        macro_core_set_error(core, "There is no front end to wait with.");

        return macro_return_bool(call, false);
    }
    layer = ml->layer;
    while (layer->stack != NULL && layer->finished == 0) {
        memset(&event, 0, sizeof event);
        if (core->host->next_event(core->host->context, &event) == 0) {
            layer->finished = 1;
            break;
        }
        layer_stack_event(core->host->stack, &event);
    }
    close_layer(ml);
    if (layer->stack != NULL) {
        layer_stack_remove(core->host->stack, layer);
    }
    layer_free(layer);
    ml_clear(ml);

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "layer_push", "sssiiii", prim_layer_push },
    { "layer_mouse", "s", prim_layer_mouse },
    { "layer_wait", "", prim_layer_wait },
    { "layer_pop", "", prim_layer_pop },
    { "layer_text", "iisi", prim_layer_text },
    { "layer_fill", "iiiii", prim_layer_fill }
};


int
macro_layers_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
