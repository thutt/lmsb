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
 * The library of primitives which belong to the language itself: strings,
 * lists, formats, messages, arguments by number, events, key assignment,
 * autoload and execute_macro.  They need no buffer.  See
 * docs/MACRO-PRIMITIVES.txt.
 */

#include "macro_vm.h"
#include "conv.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FORMAT_NUMBER 70


/* Services of the engine. */

static void
command_free(struct macro_command *command)
{
    free(command->command);
    free(command->module);
    command->command = NULL;
    command->module = NULL;
}


/* Make a command: copies of the text and of the module name (or NULL). */
static int
command_make(struct macro_command *command, const char *text,
             const char *module)
{
    command->command = malloc(strlen(text) + 1);
    command->module = NULL;
    if (command->command == NULL) {
        return 1;
    }
    strcpy(command->command, text);
    if (module != NULL) {
        command->module = malloc(strlen(module) + 1);
        if (command->module == NULL) {
            free(command->command);
            command->command = NULL;
            return 1;
        }
        strcpy(command->module, module);
    }
    return 0;
}

void
macro_lib_cleanup(struct macro_engine *engine)
{
    size_t i;
    size_t k;

    for (i = 0; i < engine->key_count; i++) {
        free(engine->keys[i].key);
        command_free(&engine->keys[i].command);
    }
    free(engine->keys);
    for (i = 0; i < MACRO_EVENTS; i++) {
        for (k = 0; k < engine->registered_count[i]; k++) {
            command_free(&engine->registered[i][k]);
        }
    }
    for (i = 0; i < engine->message_count; i++) {
        free(engine->messages[i].text);
    }
}


int
macro_engine_message(struct macro_engine *engine, int is_error,
                     const char *text)
{
    size_t length = strlen(text);
    char *copy = malloc(length + 1);

    if (copy == NULL) {
        return 1;
    }
    memcpy(copy, text, length + 1);
    engine->refusal_last = engine->refusal_text != NULL &&
        strcmp(text, engine->refusal_text) == 0;
    if (engine->message_count == MAX_MESSAGES) {
        free(engine->messages[0].text);
        memmove(&engine->messages[0], &engine->messages[1],
                (MAX_MESSAGES - 1) * sizeof engine->messages[0]);
        engine->message_count--;
    }
    engine->messages[engine->message_count].text = copy;
    engine->messages[engine->message_count].is_error = is_error;
    engine->message_count++;
    if (engine->sink != NULL) {
        engine->sink(engine->sink_context, is_error, text);
    }
    return 0;
}


void
macro_call_message(struct macro_call *call, int is_error, const char *text)
{
    macro_engine_message(call->engine, is_error, text);
}


size_t
macro_message_count(const struct macro_engine *engine)
{
    return engine->message_count;
}


const char *
macro_message_text(const struct macro_engine *engine, size_t index,
                   int *is_error)
{
    if (index >= engine->message_count) {
        return NULL;
    }
    if (is_error != NULL) {
        *is_error = engine->messages[index].is_error;
    }
    return engine->messages[index].text;
}


void
macro_message_clear(struct macro_engine *engine)
{
    size_t i;

    for (i = 0; i < engine->message_count; i++) {
        free(engine->messages[i].text);
    }
    engine->message_count = 0;
}


int
macro_key_assign(struct macro_engine *engine, const char *key,
                 const char *command, const char *module)
{
    size_t i;
    struct macro_command made;

    if (command_make(&made, command, module) != 0) {
        return 1;
    }
    for (i = 0; i < engine->key_count; i++) {
        if (strcmp(engine->keys[i].key, key) == 0) {
            command_free(&engine->keys[i].command);
            engine->keys[i].command = made;
            return 0;
        }
    }
    if (engine->key_count == engine->key_capacity) {
        size_t capacity = engine->key_capacity == 0 ?
                          64 : engine->key_capacity * 2;
        struct macro_key *bigger = realloc(engine->keys,
                                           capacity * sizeof *bigger);

        if (bigger == NULL) {
            command_free(&made);
            return 1;
        }
        engine->keys = bigger;
        engine->key_capacity = capacity;
    }
    engine->keys[engine->key_count].key = malloc(strlen(key) + 1);
    if (engine->keys[engine->key_count].key == NULL) {
        command_free(&made);
        return 1;
    }
    strcpy(engine->keys[engine->key_count].key, key);
    engine->keys[engine->key_count].command = made;
    engine->key_count++;
    return 0;
}


const char *
macro_key_command(const struct macro_engine *engine, const char *key)
{
    size_t i;

    for (i = 0; i < engine->key_count; i++) {
        if (strcmp(engine->keys[i].key, key) == 0) {
            return engine->keys[i].command.command;
        }
    }
    return NULL;
}


int
macro_event_register(struct macro_engine *engine, size_t event,
                     const char *name, const char *module)
{
    size_t i;

    for (i = 0; i < engine->registered_count[event]; i++) {
        if (strcmp(engine->registered[event][i].command, name) == 0) {
            return 0;
        }
    }
    if (engine->registered_count[event] == MAX_REGISTERED) {
        return 1;
    }
    if (command_make(&engine->registered[event]
                                        [engine->registered_count[event]],
                     name, module) != 0) {
        return 1;
    }
    engine->registered_count[event]++;
    return 0;
}


int
macro_event_unregister(struct macro_engine *engine, size_t event,
                       const char *name)
{
    size_t i;

    for (i = 0; i < engine->registered_count[event]; i++) {
        if (strcmp(engine->registered[event][i].command, name) == 0) {
            command_free(&engine->registered[event][i]);
            memmove(&engine->registered[event][i],
                    &engine->registered[event][i + 1],
                    (engine->registered_count[event] - i - 1) *
                    sizeof engine->registered[event][0]);
            engine->registered_count[event]--;
            return 0;
        }
    }
    return 1;
}


/* Formats. */

struct sbuf {
    char *data;
    size_t length;
    size_t capacity;
    int failed;
};


static void
sb_add(struct sbuf *sb, const char *text, size_t length)
{
    if (sb->failed) {
        return;
    }
    if (sb->length + length + 1 > sb->capacity) {
        size_t capacity = sb->capacity == 0 ? 64 : sb->capacity;
        char *bigger;

        while (sb->length + length + 1 > capacity) {
            capacity *= 2;
        }
        bigger = realloc(sb->data, capacity);
        if (bigger == NULL) {
            sb->failed = 1;
            return;
        }
        sb->data = bigger;
        sb->capacity = capacity;
    }
    memcpy(sb->data + sb->length, text, length);
    sb->length += length;
    sb->data[sb->length] = '\0';
}


static void
sb_pad(struct sbuf *sb, char c, size_t count)
{
    while (count > 0 && !sb->failed) {
        sb_add(sb, &c, 1);
        count--;
    }
}


/* Write a number in a base with a sign, into the end of a small buffer. */
static size_t
number_digits(uint64_t value, unsigned base, int upper, char *buf, size_t size)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    size_t used = 0;

    do {
        buf[size - 1 - used] = digits[value % base];
        used++;
        value /= base;
    } while (value != 0 && used < size);
    return used;
}


struct spec {
    int minus;
    int zero;
    int plus;
    int space;
    size_t width;
    int has_precision;
    size_t precision;
    char conv;
};


static void
format_number(struct sbuf *sb, const struct spec *sp, int64_t value)
{
    char buf[MAX_FORMAT_NUMBER];
    size_t used;
    const char *sign = "";
    unsigned base = 10;
    size_t zeros = 0;
    size_t total;
    uint64_t magnitude = macro_int_bits(value);

    if (sp->conv == 'd' || sp->conv == 'i') {
        if (value < 0) {
            sign = "-";
            magnitude = 0u - magnitude;
        } else if (sp->plus) {
            sign = "+";
        } else if (sp->space) {
            sign = " ";
        }
    } else if (sp->conv == 'x' || sp->conv == 'X') {
        base = 16;
    } else if (sp->conv == 'o') {
        base = 8;
    }
    used = number_digits(magnitude, base, sp->conv == 'X', buf, sizeof buf);
    if (sp->has_precision && sp->precision > used) {
        zeros = sp->precision - used;
    }
    total = strlen(sign) + zeros + used;
    if (!sp->minus && sp->zero && !sp->has_precision && sp->width > total) {
        zeros += sp->width - total;
        total = sp->width;
    }
    if (!sp->minus && sp->width > total) {
        sb_pad(sb, ' ', sp->width - total);
    }
    sb_add(sb, sign, strlen(sign));
    sb_pad(sb, '0', zeros);
    sb_add(sb, buf + sizeof buf - used, used);
    if (sp->minus && sp->width > total) {
        sb_pad(sb, ' ', sp->width - total);
    }
}


static void
format_string(struct sbuf *sb, const struct spec *sp, const char *text,
              size_t length)
{
    if (sp->has_precision && sp->precision < length) {
        length = sp->precision;
    }
    if (!sp->minus && sp->width > length) {
        sb_pad(sb, ' ', sp->width - length);
    }
    sb_add(sb, text, length);
    if (sp->minus && sp->width > length) {
        sb_pad(sb, ' ', sp->width - length);
    }
}


int
macro_format(struct macro_call *call, size_t fmt, char **text)
{
    const char *f = macro_arg_string(call, fmt);
    size_t next = fmt + 1;
    struct sbuf sb;
    size_t max = call->engine->limits.max_string;

    memset(&sb, 0, sizeof sb);
    sb_add(&sb, "", 0);
    while (*f != '\0' && !sb.failed) {
        struct spec sp;
        const struct macro_value *arg;
        size_t digit;

        if (*f != '%') {
            sb_add(&sb, f, 1);
            f++;
            continue;
        }
        f++;
        if (*f == '%') {
            sb_add(&sb, "%", 1);
            f++;
            continue;
        }
        memset(&sp, 0, sizeof sp);
        for (;; f++) {
            if (*f == '-') {
                sp.minus = 1;
            } else if (*f == '0') {
                sp.zero = 1;
            } else if (*f == '+') {
                sp.plus = 1;
            } else if (*f == ' ') {
                sp.space = 1;
            } else {
                break;
            }
        }
        while (isdigit(conv_uchar(*f))) {
            digit = conv_size(*f - '0');
            sp.width = sp.width * 10 + digit;
            if (sp.width > max) {
                free(sb.data);
                return macro_fail(call, "format width is too big");
            }
            f++;
        }
        if (*f == '.') {
            sp.has_precision = 1;
            f++;
            while (isdigit(conv_uchar(*f))) {
                digit = conv_size(*f - '0');
                sp.precision = sp.precision * 10 + digit;
                if (sp.precision > max) {
                    free(sb.data);
                    return macro_fail(call, "format precision is too big");
                }
                f++;
            }
        }
        sp.conv = *f;
        if (strchr("diuxXocs", sp.conv) == NULL || sp.conv == '\0') {
            free(sb.data);
            return macro_fail(call, "bad conversion in format (%%%c)",
                              sp.conv == '\0' ? '?' : sp.conv);
        }
        f++;
        arg = macro_arg_value(call, next);
        if (arg == NULL) {
            free(sb.data);
            return macro_fail(call, "the format needs more arguments");
        }
        next++;
        if (sp.conv == 's' && arg->type == MACRO_BOOL) {
            const char *word = arg->i != 0 ? "true" : "false";

            format_string(&sb, &sp, word, strlen(word));
        } else if (sp.conv == 's') {
            if (arg->type != MACRO_STRING) {
                free(sb.data);
                return macro_fail(call, "%%s needs a string or a bool "
                                  "argument");
            }
            format_string(&sb, &sp, arg->s, strlen(arg->s));
        } else if (arg->type != MACRO_INT) {
            free(sb.data);
            return macro_fail(call, "%%%c needs an int argument", sp.conv);
        } else if (sp.conv == 'c') {
            char c = conv_char(arg->i);

            if (arg->i <= 0 || arg->i > 255) {
                free(sb.data);
                return macro_fail(call, "%%c needs a character from 1 to "
                                  "255");
            }
            format_string(&sb, &sp, &c, 1);
        } else {
            format_number(&sb, &sp, arg->i);
        }
        if (sb.length > max) {
            free(sb.data);
            return macro_fail(call, "string longer than %zu bytes",
                              max);
        }
    }
    if (sb.failed) {
        free(sb.data);
        return macro_fail(call, "out of memory");
    }
    *text = sb.data;
    return 0;
}


/* Messages. */

static int
write_message(struct macro_call *call, int is_error)
{
    char *text;
    int rc;

    if (macro_format(call, 0, &text) != 0) {
        return 1;
    }
    rc = macro_engine_message(call->engine, is_error, text);
    free(text);
    if (rc != 0) {
        return macro_fail(call, "out of memory");
    }
    return 0;
}


static int
prim_message(struct macro_call *call)
{
    return write_message(call, 0);
}


static int
prim_error(struct macro_call *call)
{
    return write_message(call, 1);
}


static int
prim_sprintf(struct macro_call *call)
{
    char *text;
    int rc;

    if (macro_format(call, 1, &text) != 0) {
        return 1;
    }
    rc = macro_out_string(call, 0, text);
    free(text);
    return rc;
}


static int
prim_nothing(struct macro_call *call)
{
    return call == NULL;
}


/* Strings. */

/* The conversions between a bool and an int are explicit: a bool is not a
 * number.  true is 1 and false is 0; any int but 0 is true. */
static int
prim_bool_to_int(struct macro_call *call)
{
    return macro_return_int(call, macro_arg_bool(call, 0) ? 1 : 0);
}


static int
prim_int_to_bool(struct macro_call *call)
{
    return macro_return_bool(call, macro_arg_int(call, 0) != 0);
}


static int
prim_strlen(struct macro_call *call)
{
    return macro_return_int(call, conv_i64(strlen(macro_arg_string(call, 0))));
}


/* The primitive substr takes a string, a start and a length; the start
 * counts from one. */
static int
prim_substr(struct macro_call *call)
{
    const char *s = macro_arg_string(call, 0);
    size_t length = strlen(s);
    int64_t start = macro_arg_int(call, 1);
    int64_t wanted = macro_arg_int(call, 2);
    size_t from;
    size_t count;
    size_t limit;
    char *copy;
    int rc;

    if (start < 1) {
        return macro_fail(call, "substr starts at 1, not %" PRId64, start);
    }
    if (wanted < 0) {
        return macro_fail(call, "substr length %" PRId64 " is negative",
                          wanted);
    }
    from = conv_size(start - 1);
    if (from > length) {
        from = length;
    }
    count = length - from;
    limit = conv_size(wanted);
    if (limit < count) {
        count = limit;
    }
    copy = malloc(count + 1);
    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    memcpy(copy, s + from, count);
    copy[count] = '\0';
    rc = macro_return_string(call, copy);
    free(copy);
    return rc;
}


/* The position, from one, of the first (or last) place a string occurs. */
static int
find_in(struct macro_call *call, int last)
{
    const char *s = macro_arg_string(call, 0);
    const char *t = macro_arg_string(call, 1);
    size_t ls = strlen(s);
    size_t lt = strlen(t);
    size_t i;

    if (lt == 0 || lt > ls) {
        return macro_return_int(call, 0);
    }
    for (i = 0; i + lt <= ls; i++) {
        size_t at = last ? ls - lt - i : i;

        if (memcmp(s + at, t, lt) == 0) {
            return macro_return_int(call, conv_i64(at + 1));
        }
    }
    return macro_return_int(call, 0);
}


static int
prim_index(struct macro_call *call)
{
    return find_in(call, 0);
}


static int
prim_rindex(struct macro_call *call)
{
    return find_in(call, 1);
}


static int
is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
           c == '\v';
}


/* The primitive trim removes blanks at the end, ltrim at the start, and
 * strip at both. */
static int
trim_string(struct macro_call *call, int left, int right)
{
    const char *s = macro_arg_string(call, 0);
    size_t length = strlen(s);
    char *copy;
    int rc;

    if (left != 0) {
        while (*s != '\0' && is_blank(*s)) {
            s++;
            length--;
        }
    }
    if (right != 0) {
        while (length > 0 && is_blank(s[length - 1])) {
            length--;
        }
    }
    copy = malloc(length + 1);
    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    memcpy(copy, s, length);
    copy[length] = '\0';
    rc = macro_return_string(call, copy);
    free(copy);
    return rc;
}


static int
prim_trim(struct macro_call *call)
{
    return trim_string(call, 0, 1);
}


static int
prim_ltrim(struct macro_call *call)
{
    return trim_string(call, 1, 0);
}


static int
prim_strip(struct macro_call *call)
{
    return trim_string(call, 1, 1);
}


/*
 * compress (s): every run of blanks (spaces and tabs) in s is cut to its
 * last character, and the blanks at the end are taken away.  So "a \t b" is
 * "a b" and "a\t b" is "a b" with the space, and a string of blanks only is
 * empty (the probe notes, probe 54).
 */
static int
prim_compress(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 0);
    size_t length = strlen(text);
    char *copy = malloc(length + 1);
    size_t used = 0;
    size_t i = 0;
    int rc;

    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    while (i < length) {
        if (text[i] == ' ' || text[i] == '\t') {
            size_t end = i;

            while (end < length && (text[end] == ' ' || text[end] == '\t')) {
                end++;
            }
            if (end < length) {
                copy[used] = text[end - 1];
                used++;
            }
            i = end;
        } else {
            copy[used] = text[i];
            used++;
            i++;
        }
    }
    copy[used] = '\0';
    rc = macro_return_string(call, copy);
    free(copy);

    return rc;
}


static int
change_case(struct macro_call *call, int upper)
{
    char *copy = malloc(strlen(macro_arg_string(call, 0)) + 1);
    size_t i;
    int rc;

    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    strcpy(copy, macro_arg_string(call, 0));
    for (i = 0; copy[i] != '\0'; i++) {
        unsigned char c = conv_uchar(copy[i]);

        if (upper && c >= 'a' && c <= 'z') {
            copy[i] = conv_char(c - 'a' + 'A');
        } else if (!upper && c >= 'A' && c <= 'Z') {
            copy[i] = conv_char(c - 'A' + 'a');
        }
    }
    rc = macro_return_string(call, copy);
    free(copy);
    return rc;
}


static int
prim_upper(struct macro_call *call)
{
    return change_case(call, 1);
}


static int
prim_lower(struct macro_call *call)
{
    return change_case(call, 0);
}


/* The value of a digit in bases up to 36, or -1. */
static int
digit_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 10;
    }
    return -1;
}


/* The primitive atoi skips blanks, reads a sign and digits, and gives zero
 * if there are no digits.  A number which does not fit is the nearest int.
 * Base zero takes 0x for hex and a leading zero for octal; base 16 also
 * takes 0x. */
static int
prim_atoi(struct macro_call *call)
{
    const char *s = macro_arg_string(call, 0);
    int64_t base = macro_arg_int(call, 1);
    uint64_t value = 0;
    uint64_t limit = INT64_MAX;
    int negative = 0;

    if (base != 0 && (base < 2 || base > 36)) {
        return macro_fail(call, "atoi base %" PRId64 " is not 0 or from 2 "
                          "to 36", base);
    }
    while (is_blank(*s)) {
        s++;
    }
    if (*s == '-' || *s == '+') {
        negative = *s == '-';
        s++;
    }
    if ((base == 0 || base == 16) && s[0] == '0' &&
        (s[1] == 'x' || s[1] == 'X') && digit_value(s[2]) >= 0 &&
        digit_value(s[2]) < 16) {
        s += 2;
        base = 16;
    } else if (base == 0) {
        base = s[0] == '0' ? 8 : 10;
    }
    if (negative != 0) {
        limit++;
    }
    for (; digit_value(*s) >= 0 && digit_value(*s) < base; s++) {
        uint64_t digit = conv_u64(digit_value(*s));
        uint64_t radix = conv_u64(base);

        if (value > (limit - digit) / radix) {
            value = limit;
        } else if (value != limit) {
            value = value * radix + digit;
        }
    }
    return macro_return_int(call, negative != 0 ?
                            macro_int_from_bits(0u - value) :
                            macro_int_from_bits(value));
}


/* Lists. */

/* The size of a list, or anything else which counts, as an int. */
static int64_t
list_limit(size_t count)
{
    return conv_i64(count);
}


/* Item "n" of a list, counting from one, or an error. */
static const struct macro_value *
list_item(struct macro_call *call, const struct macro_list *list, int64_t n)
{
    if (n < 1 || n > list_limit(list->count)) {
        macro_fail(call, "list index %" PRId64 " is not from 1 to %zu", n,
                   list->count);
        return NULL;
    }
    return &list->items[n - 1];
}


static int
prim_list_count(struct macro_call *call)
{
    return macro_return_int(call, list_limit(macro_arg_list(call, 0)->count));
}


static int
prim_list_get(struct macro_call *call)
{
    const struct macro_value *item = list_item(call, macro_arg_list(call, 0),
                                               macro_arg_int(call, 1));

    if (item == NULL) {
        return 1;
    }
    return macro_return_value(call, item);
}


static int
check_item(struct macro_call *call, size_t n)
{
    const struct macro_value *v = macro_arg_value(call, n);

    if (v->type != MACRO_INT && v->type != MACRO_STRING &&
        v->type != MACRO_BOOL) {
        return macro_fail(call, "a list holds ints, strings and bools");
    }
    return 0;
}


static int
prim_list_append(struct macro_call *call)
{
    if (check_item(call, 1) != 0) {
        return 1;
    }
    return macro_out_list_append(call, 0, macro_arg_value(call, 1));
}


static int
prim_list_insert(struct macro_call *call)
{
    struct macro_list *list;
    struct macro_value item;
    size_t count = macro_arg_list(call, 0)->count;
    int64_t at = macro_arg_int(call, 1);
    size_t pos;

    if (check_item(call, 2) != 0) {
        return 1;
    }
    if (at < 1 || at > list_limit(count + 1)) {
        return macro_fail(call, "list index %" PRId64 " is not from 1 to "
                          "%zu", at, count + 1);
    }
    if (count + 1 > call->engine->limits.max_list) {
        return macro_fail(call, "list longer than %zu items",
                          call->engine->limits.max_list);
    }
    memset(&item, 0, sizeof item);
    if (macro_value_copy(&item, macro_arg_value(call, 2)) != 0) {
        return macro_fail(call, "out of memory");
    }
    if (macro_out_list_open(call, 0, &list) != 0 || list == NULL) {
        macro_value_clear(&item);
        return list == NULL ? 0 : 1;
    }
    pos = conv_size(at) - 1;
    if (macro_list_append(list, &item) != 0) {
        macro_value_clear(&item);
        return macro_fail(call, "out of memory");
    }
    macro_value_clear(&item);
    if (pos + 1 < list->count) {
        struct macro_value last = list->items[list->count - 1];

        memmove(&list->items[pos + 1], &list->items[pos],
                (list->count - 1 - pos) * sizeof list->items[0]);
        list->items[pos] = last;
    }
    return 0;
}


static int
prim_list_remove(struct macro_call *call)
{
    struct macro_list *list;
    const struct macro_list *old = macro_arg_list(call, 0);
    size_t pos;

    if (list_item(call, old, macro_arg_int(call, 1)) == NULL) {
        return 1;
    }
    pos = conv_size(macro_arg_int(call, 1)) - 1;
    if (macro_out_list_open(call, 0, &list) != 0 || list == NULL) {
        return list == NULL ? 0 : 1;
    }
    macro_value_clear(&list->items[pos]);
    memmove(&list->items[pos], &list->items[pos + 1],
            (list->count - 1 - pos) * sizeof list->items[0]);
    list->count--;
    memset(&list->items[list->count], 0, sizeof list->items[0]);
    return 0;
}


static int
prim_list_set(struct macro_call *call)
{
    struct macro_list *list;
    struct macro_value item;
    const struct macro_list *old = macro_arg_list(call, 0);
    int64_t at = macro_arg_int(call, 1);
    size_t pos;

    if (check_item(call, 2) != 0 || list_item(call, old, at) == NULL) {
        return 1;
    }
    pos = conv_size(at) - 1;
    memset(&item, 0, sizeof item);
    if (macro_value_copy(&item, macro_arg_value(call, 2)) != 0) {
        return macro_fail(call, "out of memory");
    }
    if (macro_out_list_open(call, 0, &list) != 0 || list == NULL) {
        macro_value_clear(&item);
        return list == NULL ? 0 : 1;
    }
    macro_value_clear(&list->items[pos]);
    list->items[pos] = item;
    return 0;
}


/* The position from one of the first item equal to a value, or zero. */
static int
prim_list_find(struct macro_call *call)
{
    const struct macro_list *list = macro_arg_list(call, 0);
    const struct macro_value *want = macro_arg_value(call, 1);
    size_t i;

    for (i = 0; i < list->count; i++) {
        const struct macro_value *item = &list->items[i];

        if (item->type == want->type &&
            (((item->type == MACRO_INT || item->type == MACRO_BOOL) &&
              item->i == want->i) ||
             (item->type == MACRO_STRING && strcmp(item->s, want->s) == 0))) {
            return macro_return_int(call, list_limit(i + 1));
        }
    }
    return macro_return_int(call, 0);
}


static int
prim_list_join(struct macro_call *call)
{
    const struct macro_list *list = macro_arg_list(call, 0);
    const char *sep = macro_arg_string(call, 1);
    struct sbuf sb;
    size_t i;
    int rc;

    memset(&sb, 0, sizeof sb);
    sb_add(&sb, "", 0);
    for (i = 0; i < list->count; i++) {
        const struct macro_value *item = &list->items[i];
        char number[MAX_FORMAT_NUMBER];
        struct spec sp;

        if (i > 0) {
            sb_add(&sb, sep, strlen(sep));
        }
        if (item->type == MACRO_STRING) {
            sb_add(&sb, item->s, strlen(item->s));
        } else if (item->type == MACRO_BOOL) {
            sb_add(&sb, item->i != 0 ? "true" : "false",
                   item->i != 0 ? 4 : 5);
        } else {
            struct sbuf one;

            memset(&sp, 0, sizeof sp);
            sp.conv = 'd';
            memset(&one, 0, sizeof one);
            format_number(&one, &sp, item->i);
            if (one.failed) {
                free(one.data);
                free(sb.data);
                return macro_fail(call, "out of memory");
            }
            snprintf(number, sizeof number, "%s", one.data);
            free(one.data);
            sb_add(&sb, number, strlen(number));
        }
        if (sb.length > call->engine->limits.max_string) {
            free(sb.data);
            return macro_fail(call, "string longer than %zu bytes",
                              call->engine->limits.max_string);
        }
    }
    if (sb.failed) {
        free(sb.data);
        return macro_fail(call, "out of memory");
    }
    rc = macro_return_string(call, sb.data);
    free(sb.data);
    return rc;
}


/* The primitive list_split gives the pieces between separators.  A separator
 * is a whole string, and an empty one splits nothing. */
/* The first copy of the separator in the bytes from "s" up to "end", or NULL.
 * The search never reads past "end" and never measures the rest of a long
 * text again (strstr does, in the checking builds). */
static const char *
find_separator(const char *s, const char *end, const char *sep, size_t ls)
{
    while (ls > 0 && s < end && conv_size(end - s) >= ls) {
        const char *at = memchr(s, sep[0], conv_size(end - s) - ls + 1);

        if (at == NULL) {
            return NULL;
        }
        if (memcmp(at, sep, ls) == 0) {
            return at;
        }
        s = at + 1;
    }

    return NULL;
}


static int
prim_list_split(struct macro_call *call)
{
    const char *s = macro_arg_string(call, 0);
    const char *end = s + strlen(s);
    const char *sep = macro_arg_string(call, 1);
    size_t ls = strlen(sep);
    struct macro_value result;
    struct macro_value piece;

    memset(&result, 0, sizeof result);
    memset(&piece, 0, sizeof piece);
    if (macro_value_set_list(&result) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (;;) {
        const char *hit = find_separator(s, end, sep, ls);
        size_t length = hit == NULL ? conv_size(end - s) : conv_size(hit - s);

        if (macro_value_set_string_n(&piece, s, length) != 0 ||
            result.list->count >= call->engine->limits.max_list ||
            macro_list_append(result.list, &piece) != 0) {
            macro_value_clear(&piece);
            macro_value_clear(&result);
            return macro_fail(call, "out of memory or list too long");
        }
        macro_value_clear(&piece);
        if (hit == NULL) {
            break;
        }
        s = hit + ls;
    }
    macro_value_clear(&call->result);
    call->result = result;
    return 0;
}


/* Arguments by number. */

static int
prim_get_parm(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);
    int64_t n = macro_arg_int(call, 0);

    if (frame == NULL || frame->func == NULL) {
        return macro_fail(call, "get_parm is used outside of a macro");
    }
    if (n < 0) {
        return macro_fail(call, "get_parm number %" PRId64 " is negative", n);
    }
    if (n < list_limit(frame->arg_count)) {
        if (macro_out_value(call, 1, &frame->args[n].value) != 0) {
            return 1;
        }
        return macro_return_bool(call, true);
    }
    return macro_return_bool(call, false);
}


static int
prim_put_parm(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);
    int64_t n = macro_arg_int(call, 0);
    struct macro_arg *arg;

    if (frame == NULL || frame->func == NULL) {
        return macro_fail(call, "put_parm is used outside of a macro");
    }
    if (n < 0 || n >= list_limit(frame->arg_count)) {
        return macro_fail(call, "put_parm: the macro has no argument %"
                          PRId64, n);
    }
    arg = &frame->args[n];
    if (arg->ref != NULL &&
        macro_var_assign(call->engine, call->node, arg->ref,
                         macro_arg_value(call, 1)) != 0) {
        return 1;
    }
    macro_value_clear(&arg->value);
    if (macro_value_copy(&arg->value, macro_arg_value(call, 1)) != 0) {
        return macro_fail(call, "out of memory");
    }
    arg->present = 1;
    return 0;
}


static int
prim_first_time(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);

    if (frame == NULL || frame->func == NULL) {
        return macro_return_bool(call, false);
    }
    return macro_return_bool(call, frame->first != 0);
}


/* Macros, events and keys. */

static int
prim_execute_macro(struct macro_call *call)
{
    struct macro_value result;

    memset(&result, 0, sizeof result);
    struct macro_frame *frame = macro_current_frame(call->engine);

    if (macro_run_command(call->engine, call->node,
                          frame != NULL ? frame->module : NULL,
                          macro_arg_string(call, 0), call->args + 1,
                          call->count - 1, &result) != 0) {
        return 1;
    }
    macro_value_clear(&call->result);
    call->result = result;
    return 0;
}


/* command_problem (line): "" when the arguments of the command line fit what
 * the command takes, else a sentence for the person who typed it. */
static int
prim_command_problem(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);
    char text[256];

    macro_command_problem(call->engine,
                          frame != NULL ? frame->module : NULL,
                          macro_arg_string(call, 0), text, sizeof text);

    return macro_return_string(call, text);
}


static int
prim_autoload(struct macro_call *call)
{
    size_t i;

    for (i = 1; i < call->count; i++) {
        if (macro_arg_value(call, i)->type != MACRO_STRING) {
            return macro_fail(call, "autoload names are strings");
        }
        if (strstr(macro_arg_string(call, i), "::") == NULL) {
            return macro_fail(call, "autoload names are full names, "
                              "module::name, not '%s'",
                              macro_arg_string(call, i));
        }
        if (macro_define_autoload(call->engine, macro_arg_string(call, i),
                                  macro_arg_string(call, 0)) != 0) {
            return macro_fail(call, "out of memory");
        }
    }
    return 0;
}


static int
prim_load_macro(struct macro_call *call)
{
    struct macro_error error;

    if (macro_load_file(call->engine, macro_arg_string(call, 0), &error) !=
        0) {
        char text[sizeof error + 16];
        const char *name = macro_arg_string(call, 0);

        /* A file which cannot be read is said in a sentence; the name of a
         * macro file ends in .cb, which a person may forget. */
        if (error.line == 0 && error.column == 0 &&
            strncmp(error.message, "cannot open macro file", 22) == 0) {
            if (strrchr(name, '.') == NULL) {
                return macro_fail(call, "load_macro: there is no macro file "
                                  "'%s'.  The name of a macro file ends in "
                                  ".cb: load_macro %s.cb.", name, name);
            }

            return macro_fail(call, "load_macro: there is no macro file '%s'.",
                              name);
        }
        macro_error_format(&error, text, sizeof text);
        return macro_fail(call, "load_macro: %s", text);
    }
    return 0;
}


/*
 * delete_macro (file): take a loaded module out of the engine.  The argument
 * is the name of the module or of its file; a directory and an extension are
 * ignored.  Returns true, or false with a message if no such module is loaded.
 */
static int
prim_delete_macro(struct macro_call *call)
{
    char name[96];

    macro_base_name(macro_arg_string(call, 0), name, sizeof name);
    if (macro_delete_module(call->engine, name) != 0) {
        macro_call_message(call, 1, "delete_macro: macro isn't loaded.");

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/*
 * inq_called (): the full name of the macro which called the one which runs
 * (or the name which it chose with set_calling_name), "" when a key, an event
 * or the editor called it.
 */
static int
prim_inq_called(struct macro_call *call)
{
    const struct macro_frame *frame = macro_current_frame(call->engine);
    const struct macro_frame *caller = frame != NULL ? frame->caller : NULL;

    if (caller == NULL) {
        return macro_return_string(call, "");
    }

    return macro_return_string(call, caller->called_as != NULL ?
                               caller->called_as : caller->func->full);
}


/*
 * set_calling_name (name): the macros which the running macro calls from now
 * on get this name from inq_called, until the running macro returns.  "" says
 * that no macro called them.  Returns true, or false outside of a macro.
 */
static int
prim_set_calling_name(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);
    const char *name = macro_arg_string(call, 0);
    size_t size = strlen(name) + 1;
    char *copy;

    if (frame == NULL) {
        return macro_return_bool(call, false);
    }
    copy = malloc(size);
    if (copy == NULL) {
        return macro_fail(call, "out of memory");
    }
    memcpy(copy, name, size);
    free(frame->called_as);
    frame->called_as = copy;

    return macro_return_bool(call, true);
}


static int
prim_inq_macro(struct macro_call *call)
{
    return macro_return_int(call, macro_exists(call->engine,
                                               macro_arg_string(call, 0)));
}


/* The number of the event in the first argument; an error if it is not an
 * event. */
static int
check_event(struct macro_call *call, size_t *event)
{
    int64_t number = macro_arg_int(call, 0);

    if (number < 0 || number >= MACRO_EVENTS) {
        return macro_fail(call, "event %" PRId64 " is not from 0 to %d",
                          number, MACRO_EVENTS - 1);
    }
    *event = conv_size(number);
    return 0;
}


/* The name of the module which runs the primitive, or NULL. */
static const char *
current_module(struct macro_call *call)
{
    struct macro_frame *frame = macro_current_frame(call->engine);

    if (frame == NULL || frame->module == NULL) {
        return NULL;
    }
    return frame->module->name;
}


static int
prim_register_macro(struct macro_call *call)
{
    size_t event = 0;

    if (check_event(call, &event) != 0) {
        return 1;
    }
    if (macro_event_register(call->engine, event, macro_arg_string(call, 1),
                             current_module(call)) != 0) {
        return macro_fail(call, "cannot register the macro (too many?)");
    }
    return 0;
}


static int
prim_unregister_macro(struct macro_call *call)
{
    size_t event = 0;

    if (check_event(call, &event) != 0) {
        return 1;
    }
    macro_event_unregister(call->engine, event, macro_arg_string(call, 1));
    return 0;
}


static int
prim_call_registered_macro(struct macro_call *call)
{
    size_t event = 0;
    size_t i;

    if (check_event(call, &event) != 0) {
        return 1;
    }
    for (i = call->engine->registered_count[event]; i > 0; i--) {
        struct macro_value result;
        const struct macro_command *registered =
            &call->engine->registered[event][i - 1];
        int rc;

        memset(&result, 0, sizeof result);
        rc = macro_run_command(call->engine, call->node,
                               registered->module != NULL ?
                               macro_find_module(call->engine,
                                                 registered->module) : NULL,
                               registered->command, NULL, 0, &result);
        macro_value_clear(&result);
        if (rc != 0) {
            return 1;
        }
    }
    return 0;
}


static int
prim_assign_to_key(struct macro_call *call)
{
    if (macro_key_assign(call->engine, macro_arg_string(call, 0),
                         macro_arg_string(call, 1),
                         current_module(call)) != 0) {
        return macro_fail(call, "out of memory");
    }
    return 0;
}


static const struct macro_primitive library[] = {
    { "message", "s*", prim_message },
    { "error", "s*", prim_error },
    { "sprintf", "Ss*", prim_sprintf },
    { "nothing", "", prim_nothing },
    { "strlen", "s", prim_strlen },
    { "bool_to_int", "t", prim_bool_to_int },
    { "int_to_bool", "i", prim_int_to_bool },
    { "substr", "sii", prim_substr },
    { "index", "ss", prim_index },
    { "rindex", "ss", prim_rindex },
    { "trim", "s", prim_trim },
    { "ltrim", "s", prim_ltrim },
    { "strip", "s", prim_strip },
    { "compress", "s", prim_compress },
    { "upper", "s", prim_upper },
    { "lower", "s", prim_lower },
    { "atoi", "si", prim_atoi },
    { "list_count", "l", prim_list_count },
    { "list_get", "li", prim_list_get },
    { "list_set", "Liv", prim_list_set },
    { "list_append", "Lv", prim_list_append },
    { "list_insert", "Liv", prim_list_insert },
    { "list_remove", "Li", prim_list_remove },
    { "list_find", "lv", prim_list_find },
    { "list_join", "ls", prim_list_join },
    { "list_split", "ss", prim_list_split },
    { "get_parm", "iV", prim_get_parm },
    { "put_parm", "iv", prim_put_parm },
    { "first_time", "", prim_first_time },
    { "execute_macro", "s*", prim_execute_macro },
    { "autoload", "ss*", prim_autoload },
    { "load_macro", "s", prim_load_macro },
    { "inq_macro", "s", prim_inq_macro },
    { "command_problem", "s", prim_command_problem },
    { "delete_macro", "s", prim_delete_macro },
    { "inq_called", "", prim_inq_called },
    { "set_calling_name", "s", prim_set_calling_name },
    { "register_macro", "is", prim_register_macro },
    { "unregister_macro", "is", prim_unregister_macro },
    { "call_registered_macro", "i", prim_call_registered_macro },
    { "assign_to_key", "ss", prim_assign_to_key }
};


int
macro_lib_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, library,
                                     sizeof library / sizeof library[0]);
}
