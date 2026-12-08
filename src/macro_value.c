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
 * Values of the macro language: ints, strings and lists.  See macro.h.
 */

#include "macro.h"
#include "conv.h"

#include <stdlib.h>
#include <string.h>


static void
list_free(struct macro_list *list)
{
    size_t i;

    if (list == NULL) {
        return;
    }
    for (i = 0; i < list->count; i++) {
        macro_value_clear(&list->items[i]);
    }
    free(list->items);
    free(list);
}


int64_t
macro_int_from_bits(uint64_t bits)
{
    int64_t inverted;

    if (bits <= INT64_MAX) {
        return conv_bits_to_i64(bits);
    }
    inverted = conv_bits_to_i64(~bits);
    return -inverted - 1;
}


uint64_t
macro_int_bits(int64_t number)
{
    uint64_t bits = conv_i64_to_bits(number);

    return bits;
}


void
macro_value_clear(struct macro_value *value)
{
    free(value->s);
    list_free(value->list);
    memset(value, 0, sizeof *value);
}


void
macro_value_set_int(struct macro_value *value, int64_t number)
{
    macro_value_clear(value);
    value->type = MACRO_INT;
    value->i = number;
}


int
macro_value_set_string(struct macro_value *value, const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy == NULL) {
        return 1;
    }
    memcpy(copy, text, length + 1);
    macro_value_clear(value);
    value->type = MACRO_STRING;
    value->s = copy;
    return 0;
}


int
macro_value_set_list(struct macro_value *value)
{
    struct macro_list *list = calloc(1, sizeof *list);

    if (list == NULL) {
        return 1;
    }
    macro_value_clear(value);
    value->type = MACRO_LIST;
    value->list = list;
    return 0;
}


int
macro_list_append(struct macro_list *list, const struct macro_value *value)
{
    struct macro_value copy;

    if (value->type != MACRO_INT && value->type != MACRO_STRING) {
        return 1;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 8 : list->capacity * 2;
        struct macro_value *items = realloc(list->items,
                                            capacity * sizeof *items);

        if (items == NULL) {
            return 1;
        }
        list->items = items;
        list->capacity = capacity;
    }
    memset(&copy, 0, sizeof copy);
    if (macro_value_copy(&copy, value) != 0) {
        return 1;
    }
    list->items[list->count] = copy;
    list->count++;
    return 0;
}


int
macro_value_copy(struct macro_value *to, const struct macro_value *from)
{
    struct macro_value result;
    size_t i;

    memset(&result, 0, sizeof result);
    result.type = from->type;
    result.i = from->i;
    if (from->type == MACRO_STRING) {
        result.s = malloc(strlen(from->s) + 1);
        if (result.s == NULL) {
            memset(to, 0, sizeof *to);
            return 1;
        }
        strcpy(result.s, from->s);
    } else if (from->type == MACRO_LIST) {
        result.list = calloc(1, sizeof *result.list);
        if (result.list == NULL) {
            memset(to, 0, sizeof *to);
            return 1;
        }
        for (i = 0; i < from->list->count; i++) {
            if (macro_list_append(result.list, &from->list->items[i]) != 0) {
                macro_value_clear(&result);
                memset(to, 0, sizeof *to);
                return 1;
            }
        }
    }
    *to = result;
    return 0;
}
