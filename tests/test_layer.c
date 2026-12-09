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
 * Unit test of the layers: the cells of a layer, the composition over a
 * screen (the place, the clipping, the cells which are see-through), the stack
 * (the order, the limit, the routing of events to the top layer, the layers
 * which are finished), the host which waits for a layer, and the helpers for
 * labels and key names.  No display is needed.
 */

#include "check.h"
#include "events.h"
#include "layer.h"
#include "unused.h"

#include <stdint.h>
#include <string.h>

static int key_count;
static int mouse_count;
static int close_count;
static int release_count;
static char last_key[48];


static void
count_key(struct layer *layer, const struct layer_event *event)
{
    key_count++;
    snprintf(last_key, sizeof last_key, "%s", event->name);
    if (strcmp(event->name, "Enter") == 0) {
        layer->finished = 1;
    }
}


static void
count_mouse(struct layer *layer, const struct layer_event *event)
{
    LMSB_UNUSED(layer);
    mouse_count++;
    CHECK(event->type == LAYER_EVENT_MOUSE);
}


static void
count_close(struct layer *layer)
{
    close_count++;
    layer->finished = 1;
}


static void
count_release(struct layer *layer)
{
    LMSB_UNUSED(layer);
    release_count++;
}


static const struct layer_ops counting = {
    count_key,
    count_mouse,
    count_close,
    count_release
};

static const struct layer_ops quiet_ops = {
    NULL,
    NULL,
    NULL,
    NULL
};


static void
fill_screen(struct screen *screen, uint32_t ch)
{
    screen_fill(screen, 0, 0, screen->columns, screen->rows, ch, ROLE_TEXT);
}


static char
at(const struct screen *screen, int column, int row)
{
    const struct cell *cell = screen_cell(screen, column, row);

    return cell != NULL ? cell->ch & 0x7f : '?';
}


static void
test_layer_cells(void)
{
    struct layer *layer = layer_new(3, 2, 5, 4, &quiet_ops, NULL);
    const struct cell *cell;

    CHECK(layer != NULL);
    CHECK(layer->x == 3 && layer->y == 2);
    CHECK(layer->surface->columns == 5 && layer->surface->rows == 4);
    CHECK(layer->finished == 0 && layer->stack == NULL);
    cell = screen_cell(layer->surface, 4, 3);
    CHECK(cell != NULL && cell->ch == ' ' && cell->role == LAYER_TEXT &&
          cell->role == LAYER_TEXT);
    CHECK(screen_cell(layer->surface, 5, 0) == NULL);
    CHECK(layer_contains(layer, 3, 2));
    CHECK(layer_contains(layer, 7, 5));
    CHECK(layer_contains(layer, 2, 2) == 0);
    CHECK(layer_contains(layer, 8, 2) == 0);
    CHECK(layer_contains(layer, 3, 1) == 0);
    CHECK(layer_contains(layer, 3, 6) == 0);
    layer_move(layer, 10, 11);
    CHECK(layer->x == 10 && layer->y == 11);
    CHECK(layer_contains(layer, 10, 11));
    CHECK(layer_contains(layer, 3, 2) == 0);
    layer_free(layer);

    CHECK(layer_new(0, 0, 0, 3, &quiet_ops, NULL) == NULL);
    CHECK(layer_new(0, 0, 3, 0, &quiet_ops, NULL) == NULL);
    CHECK(layer_new(0, 0, -1, 3, &quiet_ops, NULL) == NULL);
    layer_free(NULL);
}


static void
test_text_helpers(void)
{
    char label[16];
    int offset;
    uint32_t hot;

    CHECK(layer_text_width("") == 0);
    CHECK(layer_text_width("abc") == 3);
    CHECK(layer_text_width("a\xc3\xa9\xe2\x82\xac") == 3);
    CHECK(layer_text_width("\xf0\x9f\x98\x80x") == 3);
    CHECK(layer_text_width("e\xcc\x81\xe4\xb8\x96") == 3);

    CHECK(layer_fold('A') == 'a');
    CHECK(layer_fold('Z') == 'z');
    CHECK(layer_fold('a') == 'a');
    CHECK(layer_fold('@') == '@');
    CHECK(layer_fold('[') == '[');
    CHECK(layer_fold(0xc9) == 0xc9);

    CHECK(layer_key_is("Left", "Left"));
    CHECK(layer_key_is("Keypad-Left", "Left"));
    CHECK(layer_key_is("Right", "Left") == 0);
    CHECK(layer_key_is("Ctrl-Left", "Left") == 0);
    CHECK(layer_key_is("Keypad-Enter", "Enter"));

    CHECK(layer_parse_label("&Open", label, sizeof label, &offset, &hot) ==
          0);
    CHECK_TEXT(label, "Open");
    CHECK(offset == 0 && hot == 'o');
    CHECK(layer_parse_label("Sa&ve as", label, sizeof label, &offset, &hot) ==
          0);
    CHECK_TEXT(label, "Save as");
    CHECK(offset == 2 && hot == 'v');
    CHECK(layer_parse_label("Plain", label, sizeof label, &offset, &hot) ==
          0);
    CHECK_TEXT(label, "Plain");
    CHECK(offset == -1 && hot == 0);
    CHECK(layer_parse_label("A&&B", label, sizeof label, &offset, &hot) == 0);
    CHECK_TEXT(label, "A&B");
    CHECK(offset == -1 && hot == 0);
    CHECK(layer_parse_label("Tom & Jerry", label, sizeof label, &offset,
                            &hot) == 0);
    CHECK_TEXT(label, "Tom & Jerry");
    CHECK(offset == -1);
    CHECK(layer_parse_label("end&", label, sizeof label, &offset, &hot) == 0);
    CHECK_TEXT(label, "end&");
    CHECK(layer_parse_label("x&Y&z", label, sizeof label, &offset, &hot) ==
          0);
    CHECK_TEXT(label, "xYz");
    CHECK(offset == 1 && hot == 'y');
    CHECK(layer_parse_label("\xc3\xa9t&\xc3\xa9", label, sizeof label,
                            &offset, &hot) == 0);
    CHECK_TEXT(label, "\xc3\xa9t\xc3\xa9");
    CHECK(offset == 2 && hot == 0xe9);
    CHECK(layer_parse_label("", label, sizeof label, &offset, &hot) != 0);
    CHECK(layer_parse_label("0123456789abcdef", label, sizeof label, &offset,
                            &hot) != 0);
    CHECK(layer_parse_label("0123456789abcde", label, sizeof label, &offset,
                            &hot) == 0);
}


/* The controls of the layers are copied to the screen, moved by the place of
 * the layer, and a layer drops the controls below it which it touches. */
static void
test_compose_controls(void)
{
    struct screen *screen = screen_new(30, 10);
    struct layer_stack stack;
    struct layer *low = layer_new(2, 1, 12, 4, &quiet_ops, NULL);
    struct layer *high = layer_new(8, 2, 10, 3, &quiet_ops, NULL);
    struct screen_control control;

    layer_stack_init(&stack);
    CHECK(screen != NULL && low != NULL && high != NULL);
    memset(&control, 0, sizeof control);
    control.kind = SCREEN_CTL_BUTTON;
    control.width = 4;
    control.height = 1;
    control.column = 1;
    control.row = 1;
    CHECK(screen_control_add(low->surface, &control) == 0);
    control.column = 8;
    control.row = 2;
    CHECK(screen_control_add(low->surface, &control) == 0);
    control.kind = SCREEN_CTL_CHECK;
    control.column = 1;
    control.row = 0;
    CHECK(screen_control_add(high->surface, &control) == 0);
    CHECK(layer_stack_push(&stack, low) == 0);
    layer_stack_compose(&stack, screen);
    CHECK(screen->control_count == 2);
    CHECK(screen->controls[0].column == 3 && screen->controls[0].row == 2);
    CHECK(screen->controls[1].column == 10 && screen->controls[1].row == 3);

    /* The upper layer covers the second button (columns 10 to 13 of row 3)
     * and not the first; its own control is added, moved by its place. */
    screen_controls_clear(screen);
    CHECK(layer_stack_push(&stack, high) == 0);
    layer_stack_compose(&stack, screen);
    CHECK(screen->control_count == 2);
    CHECK(screen->controls[0].column == 3 && screen->controls[0].row == 2);
    CHECK(screen->controls[0].kind == SCREEN_CTL_BUTTON);
    CHECK(screen->controls[1].kind == SCREEN_CTL_CHECK);
    CHECK(screen->controls[1].column == 9 && screen->controls[1].row == 2);
    layer_free(low);
    layer_free(high);
    screen_free(screen);
}


static void
test_compose(void)
{
    struct screen *screen = screen_new(10, 5);
    struct layer_stack stack;
    struct layer *first = layer_new(2, 1, 3, 2, &quiet_ops, NULL);
    struct layer *second = layer_new(3, 2, 3, 2, &quiet_ops, NULL);
    struct layer *edge = layer_new(8, 4, 4, 3, &quiet_ops, NULL);
    const struct cell *cell;

    layer_stack_init(&stack);
    CHECK(screen != NULL && first != NULL && second != NULL && edge != NULL);
    fill_screen(screen, '.');
    layer_stack_compose(&stack, screen);
    CHECK(at(screen, 2, 1) == '.');

    screen_fill(first->surface, 0, 0, 3, 2, 'A', ROLE_CURSOR);
    screen_fill(second->surface, 0, 0, 3, 2, 'B', ROLE_TITLE);
    CHECK(layer_stack_push(&stack, first) == 0);
    CHECK(first->stack == &stack);
    layer_stack_compose(&stack, screen);
    CHECK(at(screen, 2, 1) == 'A' && at(screen, 4, 2) == 'A');
    CHECK(at(screen, 1, 1) == '.' && at(screen, 5, 1) == '.');
    CHECK(at(screen, 2, 0) == '.' && at(screen, 2, 3) == '.');
    cell = screen_cell(screen, 3, 1);
    CHECK(cell->role == ROLE_CURSOR);

    /* The second layer is on top where they overlap. */
    fill_screen(screen, '.');
    CHECK(layer_stack_push(&stack, second) == 0);
    layer_stack_compose(&stack, screen);
    CHECK(at(screen, 2, 1) == 'A' && at(screen, 3, 1) == 'A');
    CHECK(at(screen, 3, 2) == 'B' && at(screen, 4, 2) == 'B');
    CHECK(at(screen, 5, 3) == 'B' && at(screen, 3, 3) == 'B');
    CHECK(at(screen, 2, 2) == 'A');
    cell = screen_cell(screen, 3, 2);
    CHECK(cell->role == ROLE_TITLE);
    CHECK(layer_stack_top(&stack) == second);

    /* Cells which are outside the screen are cut. */
    screen_fill(edge->surface, 0, 0, 4, 3, 'E', ROLE_TEXT);
    CHECK(layer_stack_push(&stack, edge) == 0);
    fill_screen(screen, '.');
    layer_stack_compose(&stack, screen);
    CHECK(at(screen, 8, 4) == 'E' && at(screen, 9, 4) == 'E');
    CHECK(at(screen, 7, 4) == '.');

    /* A see-through cell shows the screen. */
    layer_make_transparent(first);
    screen_put(first->surface, 1, 1, 'T', ROLE_TEXT);
    fill_screen(screen, '.');
    layer_stack_compose(&stack, screen);
    CHECK(at(screen, 3, 2) == 'B');
    CHECK(at(screen, 2, 1) == '.');
    CHECK(at(screen, 4, 1) == '.');
    layer_stack_remove(&stack, second);
    fill_screen(screen, '.');
    layer_stack_compose(&stack, screen);
    CHECK(at(screen, 3, 2) == 'T');
    CHECK(at(screen, 2, 2) == '.');

    layer_free(first);
    layer_free(second);
    layer_free(edge);
    screen_free(screen);
}


static void
test_stack(void)
{
    struct layer_stack stack;
    struct layer *layers[LAYER_STACK_MAX + 1];
    struct layer *extra;
    int i;

    layer_stack_init(&stack);
    CHECK(stack.count == 0);
    CHECK(layer_stack_top(&stack) == NULL);
    for (i = 0; i < LAYER_STACK_MAX; i++) {
        layers[i] = layer_new(0, 0, 1, 1, &quiet_ops, NULL);
        CHECK(layers[i] != NULL);
        CHECK(layer_stack_push(&stack, layers[i]) == 0);
        CHECK(layer_stack_top(&stack) == layers[i]);
    }
    CHECK(stack.count == LAYER_STACK_MAX);
    extra = layer_new(0, 0, 1, 1, &quiet_ops, NULL);
    CHECK(layer_stack_push(&stack, extra) != 0);
    CHECK(extra->stack == NULL);
    CHECK(stack.count == LAYER_STACK_MAX);

    /* A layer cannot be put on twice. */
    layer_stack_remove(&stack, layers[LAYER_STACK_MAX - 1]);
    CHECK(layer_stack_push(&stack, layers[0]) != 0);
    CHECK(stack.count == LAYER_STACK_MAX - 1);
    CHECK(layers[LAYER_STACK_MAX - 1]->stack == NULL);

    /* A layer in the middle goes, the order of the others stays. */
    layer_stack_remove(&stack, layers[3]);
    CHECK(stack.layers[3] == layers[4]);
    CHECK(stack.layers[2] == layers[2]);
    CHECK(stack.count == LAYER_STACK_MAX - 2);
    layer_stack_remove(&stack, layers[3]);
    CHECK(stack.count == LAYER_STACK_MAX - 2);

    /* Freeing a layer takes it off the stack. */
    layer_free(layers[0]);
    CHECK(stack.layers[0] == layers[1]);
    CHECK(stack.count == LAYER_STACK_MAX - 3);
    for (i = 1; i < LAYER_STACK_MAX; i++) {
        if (i != 3) {
            layer_free(layers[i]);
        }
    }
    CHECK(stack.count == 0);
    layer_free(layers[3]);
    layer_free(extra);
}


static void
test_events(void)
{
    struct layer_stack stack;
    struct layer_event event;
    struct layer *bottom;
    struct layer *top;
    struct layer *plain;

    layer_stack_init(&stack);
    memset(&event, 0, sizeof event);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "x");
    CHECK(layer_stack_event(&stack, &event) == 0);
    event.type = LAYER_EVENT_MOUSE;
    CHECK(layer_stack_event(&stack, &event) == 0);
    event.type = LAYER_EVENT_CLOSE;
    CHECK(layer_stack_event(&stack, &event) == 0);

    key_count = 0;
    mouse_count = 0;
    close_count = 0;
    release_count = 0;
    bottom = layer_new(0, 0, 2, 2, &counting, NULL);
    top = layer_new(0, 0, 2, 2, &quiet_ops, NULL);
    CHECK(layer_stack_push(&stack, bottom) == 0);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "F3");
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(key_count == 1 && mouse_count == 0);
    CHECK_TEXT(last_key, "F3");
    event.type = LAYER_EVENT_MOUSE;
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(mouse_count == 1);

    /* A hover is heard only by a layer which asks for it. */
    event.action = LAYER_HOVER;
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(mouse_count == 1);
    bottom->hover = 1;
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(mouse_count == 2);
    bottom->hover = 0;
    event.action = LAYER_PRESS;
    mouse_count = 1;

    /* A layer on top takes every event: a layer with no functions ignores
     * it, and the one below sees nothing. */
    CHECK(layer_stack_push(&stack, top) == 0);
    event.type = LAYER_EVENT_KEY;
    CHECK(layer_stack_event(&stack, &event) == 1);
    event.type = LAYER_EVENT_MOUSE;
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(key_count == 1 && mouse_count == 1);
    event.type = LAYER_EVENT_CLOSE;
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(close_count == 0);
    CHECK(top->finished == 1);
    CHECK(stack.count == 1 && layer_stack_top(&stack) == bottom);
    CHECK(top->stack == NULL);

    /* The close of the program goes to the function of the layer. */
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(close_count == 1 && stack.count == 0);

    /* A layer which finishes in its key function goes at once. */
    bottom->finished = 0;
    layer_stack_push(&stack, bottom);
    event.type = LAYER_EVENT_KEY;
    snprintf(event.name, sizeof event.name, "Enter");
    CHECK(layer_stack_event(&stack, &event) == 1);
    CHECK(stack.count == 0 && bottom->stack == NULL);

    /* The layers which are finished are taken off wherever they are. */
    plain = layer_new(0, 0, 1, 1, &quiet_ops, NULL);
    bottom->finished = 0;
    top->finished = 0;
    layer_stack_push(&stack, bottom);
    layer_stack_push(&stack, plain);
    layer_stack_push(&stack, top);
    bottom->finished = 1;
    top->finished = 1;
    layer_stack_reap(&stack);
    CHECK(stack.count == 1 && layer_stack_top(&stack) == plain);
    layer_stack_remove(&stack, plain);

    layer_free(plain);
    layer_free(top);
    CHECK(release_count == 0);
    layer_free(bottom);
    CHECK(release_count == 1);
}


/* A layer which asks for a second layer when it gets the key "o". */
static struct layer *child_layer;


static void
parent_key(struct layer *layer, const struct layer_event *event)
{
    if (strcmp(event->name, "o") == 0 && child_layer == NULL) {
        child_layer = layer_new(0, 0, 2, 2, &counting, NULL);
        layer_stack_push(layer->stack, child_layer);
    } else if (strcmp(event->name, "q") == 0) {
        layer->finished = 1;
    }
}


static const struct layer_ops parent_ops = {
    parent_key,
    NULL,
    NULL,
    NULL
};


static void
test_host(void)
{
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct layer *layer;
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);

    /* The layer runs until it is finished; the events after are not read. */
    key_count = 0;
    script_reset(&script);
    script_key(&script, "a", "a", 0);
    script_key(&script, "b", "b", 0);
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "c", "c", 0);
    layer = layer_new(0, 0, 3, 1, &counting, NULL);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(key_count == 3 && script.next == 3);
    CHECK(stack.count == 0 && layer->stack == NULL);
    CHECK(layer->finished == 1);
    layer_free(layer);

    /* No more events: the layer is finished. */
    script_reset(&script);
    script_key(&script, "a", "a", 0);
    layer = layer_new(0, 0, 3, 1, &counting, NULL);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(layer->finished == 1 && stack.count == 0);
    layer_free(layer);

    /* The close of the window finishes the layer. */
    script_reset(&script);
    script_close(&script);
    script_key(&script, "a", "a", 0);
    close_count = 0;
    layer = layer_new(0, 0, 3, 1, &counting, NULL);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(close_count == 1 && script.next == 1);
    layer_free(layer);

    /* A layer which was finished before is run again. */
    script_reset(&script);
    script_key(&script, "Enter", "\r", 0);
    layer = layer_new(0, 0, 3, 1, &counting, NULL);
    layer->finished = 1;
    key_count = 0;
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(key_count == 1);
    layer_free(layer);

    /* A layer which is on the stack cannot be run. */
    layer = layer_new(0, 0, 3, 1, &counting, NULL);
    layer_stack_push(&stack, layer);
    CHECK(layer_host_run(&host, layer) != 0);
    layer_free(layer);

    /* A layer above the running layer gets the events first; it is taken off
     * when the events end before it is finished. */
    child_layer = NULL;
    script_reset(&script);
    script_key(&script, "o", "o", 0);
    script_key(&script, "x", "x", 0);
    layer = layer_new(0, 0, 3, 1, &parent_ops, NULL);
    key_count = 0;
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(child_layer != NULL && key_count == 1);
    CHECK(stack.count == 0);
    CHECK(child_layer->finished == 1 && child_layer->stack == NULL);
    layer_free(child_layer);
    layer_free(layer);

    /* The layer above finishes, then the parent. */
    child_layer = NULL;
    script_reset(&script);
    script_key(&script, "o", "o", 0);
    script_key(&script, "Enter", "\r", 0);
    script_key(&script, "q", "q", 0);
    layer = layer_new(0, 0, 3, 1, &parent_ops, NULL);
    CHECK(layer_host_run(&host, layer) == 0);
    CHECK(script.next == 3 && stack.count == 0);
    layer_free(child_layer);
    layer_free(layer);

    /* The size of the screen comes from the host. */
    {
        int columns = 0;
        int rows = 0;

        layer_host_size(&host, &columns, &rows);
        CHECK(columns == SCREEN_COLUMNS && rows == SCREEN_ROWS);
    }
}


int
main(void)
{
    test_layer_cells();
    test_text_helpers();
    test_compose();
    test_compose_controls();
    test_stack();
    test_events();
    test_host();
    if (failures != 0) {
        printf("test_layer: %d checks failed\n", failures);

        return 1;
    }
    printf("test_layer: all checks passed\n");

    return 0;
}
