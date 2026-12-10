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
list_release(struct macro_list *list)
{
    size_t i;

    if (list == NULL) {
        return;
    }
    if (list->refs > 1) {
        list->refs--;
        return;
    }
    for (i = 0; i < list->count; i++) {
        macro_value_clear(&list->items[i]);
    }
    free(list->items);
    free(list);
}


static void
string_release(struct macro_strbuf *buf)
{
    if (buf->refs > 1) {
        buf->refs--;
        return;
    }
    if (buf->wipe != 0) {
        volatile char *p = buf->data;
        size_t i;

        for (i = 0; i < buf->capacity; i++) {
            p[i] = '\0';
        }
    }
    free(buf);
}


/* A new buffer with room for "capacity" bytes and a copy of the text. */
static struct macro_strbuf *
string_new(const char *text, size_t length, size_t capacity)
{
    struct macro_strbuf *buf;

    if (capacity < length) {
        capacity = length;
    }
    buf = malloc(sizeof *buf + capacity + 1);
    if (buf == NULL) {
        return NULL;
    }
    buf->refs = 1;
    buf->length = length;
    buf->capacity = capacity;
    buf->wipe = 0;
    memcpy(buf->data, text, length);
    buf->data[length] = '\0';
    return buf;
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
    if (value->buf != NULL) {
        string_release(value->buf);
    } else {
        free(value->s);
    }
    list_release(value->list);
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
macro_value_set_string_n(struct macro_value *value, const char *text,
                         size_t length)
{
    struct macro_strbuf *buf = string_new(text, length, length);

    if (buf == NULL) {
        return 1;
    }
    macro_value_clear(value);
    value->type = MACRO_STRING;
    value->buf = buf;
    value->s = buf->data;
    return 0;
}


void
macro_value_set_bool(struct macro_value *value, bool truth)
{
    macro_value_clear(value);
    value->type = MACRO_BOOL;
    value->i = truth ? 1 : 0;
}


int
macro_value_set_string(struct macro_value *value, const char *text)
{
    return macro_value_set_string_n(value, text, strlen(text));
}


size_t
macro_string_length(const struct macro_value *value)
{
    if (value->buf != NULL) {
        return value->buf->length;
    }

    return value->s == NULL ? 0 : strlen(value->s);
}


int
macro_string_append(struct macro_value *value, const char *text,
                    size_t length)
{
    struct macro_strbuf *buf = value->buf;
    size_t old = macro_string_length(value);

    if (buf != NULL && buf->refs == 1) {
        if (old + length > buf->capacity) {
            size_t capacity = buf->capacity * 2;
            struct macro_strbuf *bigger;

            if (capacity < old + length) {
                capacity = old + length;
            }
            bigger = realloc(buf, sizeof *buf + capacity + 1);
            if (bigger == NULL) {
                return 1;
            }
            bigger->capacity = capacity;
            buf = bigger;
        }
        memcpy(buf->data + old, text, length);
        buf->data[old + length] = '\0';
        buf->length = old + length;
        value->buf = buf;
        value->s = buf->data;
        return 0;
    }
    buf = string_new(value->s == NULL ? "" : value->s, old,
                     (old + length) * 2);
    if (buf == NULL) {
        return 1;
    }
    memcpy(buf->data + old, text, length);
    buf->data[old + length] = '\0';
    buf->length = old + length;
    if (value->buf != NULL) {
        buf->wipe = value->buf->wipe;
    }
    macro_value_clear(value);
    value->type = MACRO_STRING;
    value->buf = buf;
    value->s = buf->data;
    return 0;
}


void
macro_string_set_secret(struct macro_value *value)
{
    if (value->type == MACRO_STRING && value->buf != NULL) {
        value->buf->wipe = 1;
    }
}


int
macro_value_set_list(struct macro_value *value)
{
    struct macro_list *list = calloc(1, sizeof *list);

    if (list == NULL) {
        return 1;
    }
    macro_value_clear(value);
    list->refs = 1;
    value->type = MACRO_LIST;
    value->list = list;
    return 0;
}


int
macro_list_append(struct macro_list *list, const struct macro_value *value)
{
    struct macro_value copy;

    if (value->type != MACRO_INT && value->type != MACRO_STRING &&
        value->type != MACRO_BOOL) {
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

    memset(&result, 0, sizeof result);
    result.type = from->type;
    result.i = from->i;
    if (from->type == MACRO_STRING) {
        if (from->buf != NULL) {
            result.buf = from->buf;
            result.s = from->s;
            from->buf->refs++;
        } else {
            struct macro_strbuf *buf = string_new(from->s, strlen(from->s),
                                                  strlen(from->s));

            if (buf == NULL) {
                memset(to, 0, sizeof *to);
                return 1;
            }
            result.buf = buf;
            result.s = buf->data;
        }
    } else if (from->type == MACRO_LIST) {
        result.list = from->list;
        from->list->refs++;
    }
    *to = result;
    return 0;
}


int
macro_list_unshare(struct macro_value *value)
{
    struct macro_value fresh;
    size_t i;

    if (value->type != MACRO_LIST || value->list->refs <= 1) {
        return 0;
    }
    memset(&fresh, 0, sizeof fresh);
    if (macro_value_set_list(&fresh) != 0) {
        return 1;
    }
    if (value->list->count > 0) {
        fresh.list->items = malloc(value->list->count *
                                   sizeof *fresh.list->items);
        if (fresh.list->items == NULL) {
            macro_value_clear(&fresh);
            return 1;
        }
        fresh.list->capacity = value->list->count;
    }
    for (i = 0; i < value->list->count; i++) {
        if (macro_list_append(fresh.list, &value->list->items[i]) != 0) {
            macro_value_clear(&fresh);
            return 1;
        }
    }
    macro_value_clear(value);
    *value = fresh;
    return 0;
}


int
macro_value_list_append(struct macro_value *value,
                        const struct macro_value *item)
{
    if (value->type != MACRO_LIST || macro_list_unshare(value) != 0) {
        return 1;
    }
    return macro_list_append(value->list, item);
}
