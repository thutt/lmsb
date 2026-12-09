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

#include "layer.h"

#include "buffer.h"
#include "conv.h"
#include "rolepick.h"

#include <stdlib.h>
#include <string.h>

#define LAYER_FG LAYER_TEXT_FG
#define LAYER_BG LAYER_TEXT_BG


int
layer_text_width(const char *text)
{
    size_t length = strlen(text);
    size_t at = 0;
    int width = 0;

    while (at < length) {
        width += conv_uint_to_int(buffer_char_columns(text, length, at));
        at += buffer_char_length(text, length, at);
    }

    return width;
}


int
layer_key_is(const char *name, const char *plain)
{
    if (strncmp(name, "Keypad-", 7) == 0) {
        name += 7;
    }

    return strcmp(name, plain) == 0;
}


static const struct rgb *highlight_palette;

#define HIGHLIGHT_MIN_RATIO 1.5


void
layer_set_palette(const struct rgb *palette)
{
    highlight_palette = palette;
}


const struct rgb *
layer_palette(void)
{
    return highlight_palette;
}


static const struct rgb *selector_table;


void
layer_set_table(const struct rgb *table)
{
    selector_table = table;
}


const struct rgb *
layer_table(void)
{
    return selector_table;
}


void
layer_highlight(uint8_t selected_fg, uint8_t selected_bg, uint8_t plain_fg,
                uint8_t plain_bg, uint8_t *fg, uint8_t *bg)
{
    int alike = selected_bg == plain_bg;

    if (alike == 0 && highlight_palette != NULL) {
        alike = rolepick_ratio(&highlight_palette[selected_bg],
                               &highlight_palette[plain_bg]) <
                HIGHLIGHT_MIN_RATIO;
    }
    if (alike != 0) {
        *fg = plain_bg;
        *bg = plain_fg;
    } else {
        *fg = selected_fg;
        *bg = selected_bg;
    }
}


uint32_t
layer_fold(uint32_t code)
{
    if (code >= 'A' && code <= 'Z') {
        return code - 'A' + 'a';
    }

    return code;
}


int
layer_parse_label(const char *text, char *label, size_t size, int *hot_offset,
                  uint32_t *hot)
{
    size_t length = strlen(text);
    size_t at = 0;
    size_t used = 0;
    int characters = 0;

    *hot = 0;
    *hot_offset = -1;
    while (at < length) {
        size_t step = buffer_char_length(text, length, at);

        if (text[at] == '&' && at + 1 < length && text[at + 1] != ' ') {
            at++;
            if (text[at] != '&') {
                uint32_t code;

                buffer_decode(text, length, at, &code);
                if (*hot == 0) {
                    *hot = layer_fold(code);
                    *hot_offset = characters;
                }
            }
            step = buffer_char_length(text, length, at);
        }
        if (used + step >= size) {
            return 1;
        }
        memcpy(label + used, text + at, step);
        characters += conv_uint_to_int(
            buffer_char_columns(label, used + step, used));
        used += step;
        at += step;
    }
    label[used] = '\0';

    return used == 0;
}


struct layer *
layer_new(int x, int y, int width, int height, const struct layer_ops *ops,
          void *data)
{
    struct layer *layer;

    if (width < 1 || height < 1) {
        return NULL;
    }
    layer = malloc(sizeof *layer);
    if (layer == NULL) {
        return NULL;
    }
    layer->surface = screen_new(width, height);
    if (layer->surface == NULL) {
        free(layer);

        return NULL;
    }
    screen_fill(layer->surface, 0, 0, width, height, ' ', LAYER_FG, LAYER_BG);
    layer->x = x;
    layer->y = y;
    layer->ops = ops;
    layer->data = data;
    layer->stack = NULL;
    layer->finished = 0;
    layer->hover = 0;

    return layer;
}


void
layer_free(struct layer *layer)
{
    if (layer == NULL) {
        return;
    }
    if (layer->stack != NULL) {
        layer_stack_remove(layer->stack, layer);
    }
    if (layer->ops != NULL && layer->ops->release != NULL) {
        layer->ops->release(layer);
    }
    screen_free(layer->surface);
    free(layer);
}


void
layer_move(struct layer *layer, int x, int y)
{
    layer->x = x;
    layer->y = y;
}


int
layer_contains(const struct layer *layer, int column, int row)
{
    return column >= layer->x && column < layer->x + layer->surface->columns &&
           row >= layer->y && row < layer->y + layer->surface->rows;
}


void
layer_make_transparent(struct layer *layer)
{
    screen_fill(layer->surface, 0, 0, layer->surface->columns,
                layer->surface->rows, LAYER_TRANSPARENT, LAYER_FG, LAYER_BG);
}


void
layer_stack_init(struct layer_stack *stack)
{
    int i;

    stack->count = 0;
    for (i = 0; i < LAYER_STACK_MAX; i++) {
        stack->layers[i] = NULL;
    }
}


int
layer_stack_push(struct layer_stack *stack, struct layer *layer)
{
    int i;

    if (stack->count >= LAYER_STACK_MAX) {
        return 1;
    }
    for (i = 0; i < stack->count; i++) {
        if (stack->layers[i] == layer) {
            return 1;
        }
    }
    stack->layers[stack->count] = layer;
    stack->count++;
    layer->stack = stack;

    return 0;
}


void
layer_stack_remove(struct layer_stack *stack, const struct layer *layer)
{
    int i;

    if (layer == NULL) {
        return;
    }
    for (i = 0; i < stack->count; i++) {
        struct layer *entry = stack->layers[i];

        if (entry != NULL && entry == layer) {
            int j;

            entry->stack = NULL;
            for (j = i; j + 1 < stack->count; j++) {
                stack->layers[j] = stack->layers[j + 1];
            }
            stack->count--;
            stack->layers[stack->count] = NULL;

            return;
        }
    }
}


struct layer *
layer_stack_top(const struct layer_stack *stack)
{
    if (stack->count == 0) {
        return NULL;
    }

    return stack->layers[stack->count - 1];
}


void
layer_stack_compose(const struct layer_stack *stack, struct screen *screen)
{
    int i;

    for (i = 0; i < stack->count; i++) {
        const struct layer *layer = stack->layers[i];
        int column;
        int row;
        int k;
        int kept = 0;

        /* A control below this layer which the layer touches would be drawn
         * over it: it is dropped, and its cells (its label) show instead. */
        for (k = 0; k < screen->control_count; k++) {
            const struct screen_control *below = &screen->controls[k];

            if (below->column + below->width <= layer->x ||
                below->column >= layer->x + layer->surface->columns ||
                below->row + below->height <= layer->y ||
                below->row >= layer->y + layer->surface->rows) {
                screen->controls[kept] = *below;
                kept++;
            }
        }
        screen->control_count = kept;
        if (layer->surface->grid_table != NULL) {
            screen->grid_table = layer->surface->grid_table;
        }
        for (k = 0; k < layer->surface->control_count; k++) {
            struct screen_control moved = layer->surface->controls[k];

            moved.column += layer->x;
            moved.row += layer->y;
            screen_control_add(screen, &moved);
        }
        for (row = 0; row < layer->surface->rows; row++) {
            for (column = 0; column < layer->surface->columns; column++) {
                const struct cell *from = screen_cell(layer->surface, column,
                                                      row);
                struct cell *to = screen_cell(screen, layer->x + column,
                                              layer->y + row);

                if (to != NULL && from->ch != LAYER_TRANSPARENT) {
                    *to = *from;
                }
            }
        }
    }
    if (stack->count > 0) {
        screen_repair_wide(screen);
    }
}


void
layer_stack_reap(struct layer_stack *stack)
{
    int i = 0;

    while (i < stack->count) {
        if (stack->layers[i]->finished != 0) {
            layer_stack_remove(stack, stack->layers[i]);
        } else {
            i++;
        }
    }
}


int
layer_stack_event(struct layer_stack *stack, const struct layer_event *event)
{
    struct layer *top = layer_stack_top(stack);

    if (top == NULL) {
        return 0;
    }
    switch (event->type) {
    case LAYER_EVENT_KEY:
        if (top->ops != NULL && top->ops->key != NULL) {
            top->ops->key(top, event);
        }
        break;
    case LAYER_EVENT_MOUSE:
        if (event->action == LAYER_HOVER && top->hover == 0) {
            break;
        }
        if (top->ops != NULL && top->ops->mouse != NULL) {
            top->ops->mouse(top, event);
        }
        break;
    case LAYER_EVENT_CLOSE:
        if (top->ops != NULL && top->ops->close != NULL) {
            top->ops->close(top);
        } else {
            top->finished = 1;
        }
        break;
    default:
        break;
    }
    layer_stack_reap(stack);

    return 1;
}


/* Finish every layer above the given one, and remove it from the stack. */
static void
finish_above(struct layer_stack *stack, const struct layer *layer)
{
    while (layer_stack_top(stack) != layer) {
        struct layer *top = layer_stack_top(stack);

        if (top == NULL) {
            break;
        }
        top->finished = 1;
        layer_stack_remove(stack, top);
    }
}


int
layer_host_run(const struct layer_host *host, struct layer *layer)
{
    struct layer_event event;

    layer->finished = 0;
    if (layer_stack_push(host->stack, layer) != 0) {
        return 1;
    }
    while (layer->stack != NULL && layer->finished == 0) {
        if (host->next_event(host->context, &event) == 0) {
            layer->finished = 1;
            break;
        }
        layer_stack_event(host->stack, &event);
    }
    if (layer->stack != NULL) {
        finish_above(host->stack, layer);
    }
    layer_stack_remove(host->stack, layer);

    return 0;
}


void
layer_host_size(const struct layer_host *host, int *columns, int *rows)
{
    host->size(host->context, columns, rows);
}
