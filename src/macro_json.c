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
 * JSON text for the macros (primitive P16 of docs/ARCHITECTURE-MACROS.txt).
 * A value of the macro language is an int, a string or a list of those, so
 * a document with objects in lists cannot be one value.  A parsed document is
 * therefore a tree which the core keeps, and a macro names a place in it with
 * a path: a list whose strings are the keys of objects and whose ints are the
 * places in arrays (counted from one, like the items of a list).  The same
 * tree is built with json_set and written as text with json_text.
 *
 * Limits: JSON_MAX trees at a time, JSON_NODES values in one tree, a depth
 * which the macro gives (at most JSON_DEPTH), and text of at most
 * JSON_TEXT_MAX bytes (the size of a string of the language).
 *
 * Text.  A string may hold any bytes.  A byte which is not part of a valid
 * UTF-8 character is written as U+FFFD, so that the text which is written is
 * always valid JSON in UTF-8.  A string of the language holds no zero byte,
 * so a zero in a parsed string (\u0000) is given as a question mark by
 * json_get and is written again as \u0000 by json_text.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "buffer.h"
#include "conv.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum jkind {
    JK_NULL,
    JK_FALSE,
    JK_TRUE,
    JK_NUMBER,
    JK_STRING,
    JK_ARRAY,
    JK_OBJECT
};

struct jnode {
    enum jkind kind;
    int is_int;                 /* A number which is an int. */
    int64_t number;
    char *text;                 /* The bytes of a string or a number. */
    size_t length;
    char *key;                  /* The key of a member of an object. */
    size_t key_length;
    struct jnode *child;
    size_t count;
    size_t capacity;
};

struct jtree {
    int used;
    struct jnode root;
    size_t nodes;
};

struct core_jsons {
    struct jtree tree[JSON_MAX];
};


static void
node_clear(struct jnode *node)
{
    size_t i;

    for (i = 0; i < node->count; i++) {
        node_clear(&node->child[i]);
    }
    free(node->child);
    free(node->text);
    free(node->key);
    memset(node, 0, sizeof *node);
}


/* Make "node" empty (a null) but keep its key. */
static void
node_reset(struct jnode *node)
{
    char *key = node->key;
    size_t key_length = node->key_length;

    node->key = NULL;
    node_clear(node);
    node->key = key;
    node->key_length = key_length;
}


void
macro_json_free(struct macro_core *core)
{
    size_t i;

    if (core->json == NULL) {
        return;
    }
    for (i = 0; i < JSON_MAX; i++) {
        node_clear(&core->json->tree[i].root);
    }
    free(core->json);
    core->json = NULL;
}


/* The growing text of a document which is written. */
struct sb {
    char *data;
    size_t length;
    size_t capacity;
    int failed;                 /* Too long, or memory is short. */
};


static void
sb_add(struct sb *sb, const char *bytes, size_t length)
{
    if (sb->failed != 0) {
        return;
    }
    if (sb->length + length > JSON_TEXT_MAX) {
        sb->failed = 1;

        return;
    }
    if (sb->length + length + 1 > sb->capacity) {
        size_t capacity = (sb->length + length + 1) * 2;
        char *bigger = realloc(sb->data, capacity);

        if (bigger == NULL) {
            sb->failed = 1;

            return;
        }
        sb->data = bigger;
        sb->capacity = capacity;
    }
    memcpy(sb->data + sb->length, bytes, length);
    sb->length += length;
    sb->data[sb->length] = '\0';
}


static void
sb_puts(struct sb *sb, const char *text)
{
    sb_add(sb, text, strlen(text));
}


/* Write bytes as a JSON string with its quotes.  A byte which is not part of
 * a valid UTF-8 character becomes U+FFFD. */
static void
sb_string(struct sb *sb, const char *bytes, size_t length)
{
    size_t offset = 0;

    sb_puts(sb, "\"");
    while (offset < length && sb->failed == 0) {
        uint32_t code = 0;
        size_t n = buffer_decode(bytes, length, offset, &code);

        if (n == 0) {
            break;
        }
        if (n == 1 && code >= 0x80) {
            sb_puts(sb, "\xef\xbf\xbd");
        } else if (n == 1 && code == '"') {
            sb_puts(sb, "\\\"");
        } else if (n == 1 && code == '\\') {
            sb_puts(sb, "\\\\");
        } else if (n == 1 && code == '\n') {
            sb_puts(sb, "\\n");
        } else if (n == 1 && code == '\r') {
            sb_puts(sb, "\\r");
        } else if (n == 1 && code == '\t') {
            sb_puts(sb, "\\t");
        } else if (n == 1 && code < 0x20) {
            char escape[8];

            snprintf(escape, sizeof escape, "\\u%04x", conv_uint(code));
            sb_puts(sb, escape);
        } else {
            sb_add(sb, bytes + offset, n);
        }
        offset += n;
    }
    sb_puts(sb, "\"");
}


static void
node_write(struct sb *sb, const struct jnode *node)
{
    size_t i;

    switch (node->kind) {
    case JK_NULL:
        sb_puts(sb, "null");
        break;
    case JK_FALSE:
        sb_puts(sb, "false");
        break;
    case JK_TRUE:
        sb_puts(sb, "true");
        break;
    case JK_NUMBER:
        if (node->is_int != 0) {
            char digits[32];

            snprintf(digits, sizeof digits, "%" PRId64, node->number);
            sb_puts(sb, digits);
        } else {
            sb_add(sb, node->text, node->length);
        }
        break;
    case JK_STRING:
        sb_string(sb, node->text != NULL ? node->text : "", node->length);
        break;
    case JK_ARRAY:
        sb_puts(sb, "[");
        for (i = 0; i < node->count; i++) {
            if (i > 0) {
                sb_puts(sb, ",");
            }
            node_write(sb, &node->child[i]);
        }
        sb_puts(sb, "]");
        break;
    case JK_OBJECT:
        sb_puts(sb, "{");
        for (i = 0; i < node->count; i++) {
            if (i > 0) {
                sb_puts(sb, ",");
            }
            sb_string(sb, node->child[i].key != NULL ?
                      node->child[i].key : "", node->child[i].key_length);
            sb_puts(sb, ":");
            node_write(sb, &node->child[i]);
        }
        sb_puts(sb, "}");
        break;
    default:
        break;
    }
}


/* The parser. */

struct parser {
    const char *start;
    const char *p;
    const char *end;
    size_t depth_max;
    size_t *nodes;
    int strict;                 /* A lone surrogate is an error. */
    const char *reason;
};


static int
parse_fail(struct parser *parser, const char *reason)
{
    if (parser->reason == NULL) {
        parser->reason = reason;
    }

    return 1;
}


static void
skip_blanks(struct parser *parser)
{
    while (parser->p < parser->end &&
           (*parser->p == ' ' || *parser->p == '\t' || *parser->p == '\n' ||
            *parser->p == '\r')) {
        parser->p++;
    }
}


static int
hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}


/* Four hexadecimal digits after \u; returns the value or -1. */
static long
hex4(struct parser *parser)
{
    long value = 0;
    int i;

    if (parser->end - parser->p < 4) {
        return -1;
    }
    for (i = 0; i < 4; i++) {
        int d = hex_digit(parser->p[i]);

        if (d < 0) {
            return -1;
        }
        value = value * 16 + d;
    }
    parser->p += 4;

    return value;
}


/* The bytes of a code point in UTF-8; returns how many. */
static size_t
encode_utf8(uint32_t code, char *out)
{
    if (code < 0x80) {
        out[0] = conv_char(code);

        return 1;
    }
    if (code < 0x800) {
        out[0] = conv_char(0xc0 | (code >> 6));
        out[1] = conv_char(0x80 | (code & 0x3f));

        return 2;
    }
    if (code < 0x10000) {
        out[0] = conv_char(0xe0 | (code >> 12));
        out[1] = conv_char(0x80 | ((code >> 6) & 0x3f));
        out[2] = conv_char(0x80 | (code & 0x3f));

        return 3;
    }
    out[0] = conv_char(0xf0 | (code >> 18));
    out[1] = conv_char(0x80 | ((code >> 12) & 0x3f));
    out[2] = conv_char(0x80 | ((code >> 6) & 0x3f));
    out[3] = conv_char(0x80 | (code & 0x3f));

    return 4;
}


/* Read a string; the opening quote has been read.  The bytes come back from
 * malloc (always with one NUL after them). */
static int
parse_string(struct parser *parser, char **text, size_t *length)
{
    char *out = malloc(conv_size(parser->end - parser->p) + 1);
    size_t used = 0;

    if (out == NULL) {
        return parse_fail(parser, "out of memory");
    }
    for (;;) {
        char c;

        if (parser->p >= parser->end) {
            free(out);

            return parse_fail(parser, "the string has no end");
        }
        c = *parser->p;
        parser->p++;
        if (c == '"') {
            break;
        }
        if (conv_uchar(c) < 0x20) {
            free(out);

            return parse_fail(parser, "a control character in a string");
        }
        if (c != '\\') {
            out[used] = c;
            used++;
            continue;
        }
        if (parser->p >= parser->end) {
            free(out);

            return parse_fail(parser, "the string has no end");
        }
        c = *parser->p;
        parser->p++;
        switch (c) {
        case '"':
        case '\\':
        case '/':
            out[used] = c;
            used++;
            break;
        case 'b':
            out[used] = '\b';
            used++;
            break;
        case 'f':
            out[used] = '\f';
            used++;
            break;
        case 'n':
            out[used] = '\n';
            used++;
            break;
        case 'r':
            out[used] = '\r';
            used++;
            break;
        case 't':
            out[used] = '\t';
            used++;
            break;
        case 'u': {
            long high = hex4(parser);
            uint32_t code;

            if (high < 0) {
                free(out);

                return parse_fail(parser, "a bad \\u escape");
            }
            code = conv_uint(high);
            if (high >= 0xd800 && high <= 0xdbff) {
                if (parser->end - parser->p >= 6 && parser->p[0] == '\\' &&
                    parser->p[1] == 'u') {
                    const char *save = parser->p;
                    long low;

                    parser->p += 2;
                    low = hex4(parser);
                    if (low >= 0xdc00 && low <= 0xdfff) {
                        code = 0x10000 + ((conv_uint(high) - 0xd800) << 10) +
                            (conv_uint(low) - 0xdc00);
                    } else {
                        parser->p = save;
                        code = 0xfffd;
                    }
                } else {
                    code = 0xfffd;
                }
            } else if (high >= 0xdc00 && high <= 0xdfff) {
                code = 0xfffd;
            }
            if (code == 0xfffd && high != 0xfffd && parser->strict != 0) {
                free(out);

                return parse_fail(parser, "a surrogate without its pair");
            }
            used += encode_utf8(code, out + used);
            break;
        }
        default:
            free(out);

            return parse_fail(parser, "a bad escape in a string");
        }
    }
    out[used] = '\0';
    *text = out;
    *length = used;

    return 0;
}


/* A new child at the end of a container.  The pointer is good until the next
 * append to the same container. */
static struct jnode *
node_append(struct jnode *parent, size_t *nodes)
{
    if (*nodes >= JSON_NODES) {
        return NULL;
    }
    if (parent->count >= parent->capacity) {
        size_t capacity = parent->capacity == 0 ? 4 : parent->capacity * 2;
        struct jnode *bigger = realloc(parent->child,
                                       capacity * sizeof *bigger);

        if (bigger == NULL) {
            return NULL;
        }
        parent->child = bigger;
        parent->capacity = capacity;
    }
    memset(&parent->child[parent->count], 0, sizeof parent->child[0]);
    parent->count++;
    (*nodes)++;

    return &parent->child[parent->count - 1];
}


static int
parse_number(struct parser *parser, struct jnode *node)
{
    const char *start = parser->p;
    const char *p = parser->p;
    int integer = 1;

    if (p < parser->end && *p == '-') {
        p++;
    }
    if (p >= parser->end || *p < '0' || *p > '9') {
        return parse_fail(parser, "a bad number");
    }
    if (*p == '0') {
        p++;
    } else {
        while (p < parser->end && *p >= '0' && *p <= '9') {
            p++;
        }
    }
    if (p < parser->end && *p == '.') {
        integer = 0;
        p++;
        if (p >= parser->end || *p < '0' || *p > '9') {
            return parse_fail(parser, "a bad number");
        }
        while (p < parser->end && *p >= '0' && *p <= '9') {
            p++;
        }
    }
    if (p < parser->end && (*p == 'e' || *p == 'E')) {
        integer = 0;
        p++;
        if (p < parser->end && (*p == '+' || *p == '-')) {
            p++;
        }
        if (p >= parser->end || *p < '0' || *p > '9') {
            return parse_fail(parser, "a bad number");
        }
        while (p < parser->end && *p >= '0' && *p <= '9') {
            p++;
        }
    }
    node->kind = JK_NUMBER;
    node->length = conv_size(p - start);
    node->text = malloc(node->length + 1);
    if (node->text == NULL) {
        return parse_fail(parser, "out of memory");
    }
    memcpy(node->text, start, node->length);
    node->text[node->length] = '\0';
    if (integer != 0 && node->length <= 18) {
        node->is_int = 1;
        node->number = strtoll(node->text, NULL, 10);
    }
    parser->p = p;

    return 0;
}


static int
parse_value(struct parser *parser, struct jnode *node, size_t depth);


/* A member of an object or an item of an array. */
static int
parse_members(struct parser *parser, struct jnode *node, size_t depth,
              int object)
{
    char close = object != 0 ? '}' : ']';

    skip_blanks(parser);
    if (parser->p < parser->end && *parser->p == close) {
        parser->p++;

        return 0;
    }
    for (;;) {
        struct jnode *child = node_append(node, parser->nodes);

        if (child == NULL) {
            return parse_fail(parser, "too many values");
        }
        if (object != 0) {
            skip_blanks(parser);
            if (parser->p >= parser->end || *parser->p != '"') {
                return parse_fail(parser, "a key is expected");
            }
            parser->p++;
            if (parse_string(parser, &child->key, &child->key_length) != 0) {
                return 1;
            }
            skip_blanks(parser);
            if (parser->p >= parser->end || *parser->p != ':') {
                return parse_fail(parser, "a colon is expected");
            }
            parser->p++;
        }
        if (parse_value(parser, child, depth) != 0) {
            return 1;
        }
        skip_blanks(parser);
        if (parser->p >= parser->end) {
            return parse_fail(parser, "the text ends too early");
        }
        if (*parser->p == ',') {
            parser->p++;
        } else if (*parser->p == close) {
            parser->p++;

            return 0;
        } else {
            return parse_fail(parser, "a comma is expected");
        }
    }
}


static int
parse_word(struct parser *parser, struct jnode *node, const char *word,
           enum jkind kind)
{
    size_t length = strlen(word);

    if (conv_size(parser->end - parser->p) < length ||
        memcmp(parser->p, word, length) != 0) {
        return parse_fail(parser, "an unknown word");
    }
    parser->p += length;
    node->kind = kind;

    return 0;
}


static int
parse_value(struct parser *parser, struct jnode *node, size_t depth)
{
    skip_blanks(parser);
    if (parser->p >= parser->end) {
        return parse_fail(parser, "a value is expected");
    }
    switch (*parser->p) {
    case '{':
    case '[': {
        int object = *parser->p == '{';

        if (depth + 1 > parser->depth_max) {
            return parse_fail(parser, "the nesting is too deep");
        }
        parser->p++;
        node->kind = object != 0 ? JK_OBJECT : JK_ARRAY;

        return parse_members(parser, node, depth + 1, object);
    }
    case '"':
        parser->p++;
        node->kind = JK_STRING;

        return parse_string(parser, &node->text, &node->length);
    case 't':
        return parse_word(parser, node, "true", JK_TRUE);
    case 'f':
        return parse_word(parser, node, "false", JK_FALSE);
    case 'n':
        return parse_word(parser, node, "null", JK_NULL);
    default:
        return parse_number(parser, node);
    }
}


/* The trees. */

static struct core_jsons *
jsons_of(struct macro_core *core)
{
    if (core->json == NULL) {
        core->json = calloc(1, sizeof *core->json);
    }

    return core->json;
}


/* A free tree, or NULL after setting the error of the core. */
static struct jtree *
tree_new(struct macro_core *core, int *id)
{
    struct core_jsons *jsons = jsons_of(core);
    size_t i;

    for (i = 0; jsons != NULL && i < JSON_MAX; i++) {
        if (jsons->tree[i].used == 0) {
            memset(&jsons->tree[i], 0, sizeof jsons->tree[i]);
            jsons->tree[i].used = 1;
            jsons->tree[i].nodes = 1;
            *id = conv_int(conv_i64(i + 1));

            return &jsons->tree[i];
        }
    }
    macro_core_set_error(core, "Too many JSON trees.");

    return NULL;
}


static struct jtree *
tree_find(struct macro_core *core, int64_t id)
{
    if (core->json == NULL || id < 1 || id > JSON_MAX ||
        core->json->tree[id - 1].used == 0) {
        return NULL;
    }

    return &core->json->tree[id - 1];
}


/* The place which a path names, or NULL.  Returns 1 for a path which is not
 * a list of strings and ints (the caller fails the call). */
static int
node_at(struct jtree *tree, const struct macro_list *path,
        struct jnode **found)
{
    struct jnode *node = &tree->root;
    size_t i;

    *found = NULL;
    for (i = 0; i < path->count; i++) {
        const struct macro_value *item = &path->items[i];

        if (item->type == MACRO_STRING) {
            size_t length = strlen(item->s);
            size_t k;
            struct jnode *match = NULL;

            if (node->kind != JK_OBJECT) {
                return 0;
            }
            for (k = 0; k < node->count; k++) {
                struct jnode *child = &node->child[k];

                if (child->key_length == length &&
                    memcmp(child->key, item->s, length) == 0) {
                    match = child;
                    break;
                }
            }
            if (match == NULL) {
                return 0;
            }
            node = match;
        } else if (item->type == MACRO_INT) {
            if (node->kind != JK_ARRAY || item->i < 1 ||
                conv_size(item->i) > node->count) {
                return 0;
            }
            node = &node->child[conv_size(item->i) - 1];
        } else {
            return 1;
        }
    }
    *found = node;

    return 0;
}


/* The reply of json_get for a node. */
static int
node_return(struct macro_call *call, const struct jnode *node)
{
    struct macro_value value;
    int rc;

    memset(&value, 0, sizeof value);
    switch (node->kind) {
    case JK_TRUE:
        macro_value_set_int(&value, 1);
        break;
    case JK_FALSE:
        macro_value_set_int(&value, 0);
        break;
    case JK_NUMBER:
        if (node->is_int != 0) {
            macro_value_set_int(&value, node->number);
        } else if (core_text_value(&value, node->text, node->length) != 0) {
            return macro_fail(call, "out of memory");
        }
        break;
    case JK_STRING:
        if (core_text_value(&value, node->text != NULL ? node->text : "",
                            node->length) != 0) {
            return macro_fail(call, "out of memory");
        }
        break;
    case JK_ARRAY:
    case JK_OBJECT: {
        struct sb sb;

        memset(&sb, 0, sizeof sb);
        node_write(&sb, node);
        if (sb.failed != 0 || core_text_value(&value, sb.data, sb.length) !=
            0) {
            free(sb.data);

            return macro_fail(call, "the JSON text is too long");
        }
        free(sb.data);
        break;
    }
    case JK_NULL:
    default:
        macro_value_set_string(&value, "");
        break;
    }
    rc = macro_return_value(call, &value);
    macro_value_clear(&value);

    return rc;
}


/* json_parse (text, depth, flags): a tree, or 0 with the reason in the error
 * of the core. */
static int
prim_json_parse(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *text = macro_arg_string(call, 0);
    int64_t depth = macro_arg_int(call, 1);
    int64_t flags = macro_arg_int(call, 2);
    struct jtree *tree;
    struct parser parser;
    int id = 0;

    if (core == NULL) {
        return 1;
    }
    if (depth < 1 || depth > JSON_DEPTH) {
        return macro_fail(call, "json_parse: the depth is from 1 to %d",
                          JSON_DEPTH);
    }
    if (flags < 0 || flags > JSON_STRICT) {
        return macro_fail(call, "json_parse: bad flags");
    }
    tree = tree_new(core, &id);
    if (tree == NULL) {
        return macro_return_int(call, 0);
    }
    memset(&parser, 0, sizeof parser);
    parser.strict = (flags & JSON_STRICT) != 0;
    parser.start = text;
    parser.p = text;
    parser.end = text + strlen(text);
    parser.depth_max = conv_size(depth);
    parser.nodes = &tree->nodes;
    if (parse_value(&parser, &tree->root, 0) == 0) {
        skip_blanks(&parser);
        if (parser.p < parser.end) {
            parse_fail(&parser, "there is text after the value");
        }
    }
    if (parser.reason != NULL) {
        macro_core_set_error(core, "JSON error at byte %ld: %s.",
                             conv_long(parser.p - parser.start),
                             parser.reason);
        node_clear(&tree->root);
        tree->used = 0;

        return macro_return_int(call, 0);
    }

    return macro_return_int(call, id);
}


static int
prim_json_new(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    int id = 0;

    if (core == NULL) {
        return 1;
    }
    if (tree_new(core, &id) == NULL) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, id);
}


static int
prim_json_free(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jtree *tree;

    if (core == NULL) {
        return 1;
    }
    tree = tree_find(core, macro_arg_int(call, 0));
    if (tree == NULL) {
        return macro_return_bool(call, false);
    }
    node_clear(&tree->root);
    tree->used = 0;

    return macro_return_bool(call, true);
}


/* Find the node of a call (tree, path); returns 0 and sets "node" (NULL when
 * the place is not there), or nonzero after failing the call. */
static int
lookup(struct macro_call *call, struct macro_core *core, struct jnode **node)
{
    struct jtree *tree = tree_find(core, macro_arg_int(call, 0));

    *node = NULL;
    if (tree == NULL) {
        return macro_fail(call, "there is no such JSON tree");
    }
    if (node_at(tree, macro_arg_list(call, 1), node) != 0) {
        return macro_fail(call, "a JSON path holds keys and numbers");
    }

    return 0;
}


static int
prim_json_kind(struct macro_call *call)
{
    static const char *const names[] = {
        "null", "false", "true", "number", "string", "array", "object"
    };
    struct macro_core *core = macro_core_of(call);
    struct jnode *node;

    if (core == NULL) {
        return 1;
    }
    if (lookup(call, core, &node) != 0) {
        return 1;
    }

    if (node != NULL && node->kind == JK_NUMBER && node->is_int != 0) {
        return macro_return_string(call, "integer");
    }

    return macro_return_string(call, node == NULL ? "" :
                               names[node->kind]);
}


static int
prim_json_get(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jnode *node;

    if (core == NULL) {
        return 1;
    }
    if (lookup(call, core, &node) != 0) {
        return 1;
    }
    if (node == NULL) {
        return macro_return_string(call, "");
    }

    return node_return(call, node);
}


static int
prim_json_count(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jnode *node;

    if (core == NULL) {
        return 1;
    }
    if (lookup(call, core, &node) != 0) {
        return 1;
    }
    if (node == NULL || (node->kind != JK_ARRAY && node->kind != JK_OBJECT)) {
        return macro_return_int(call, 0);
    }

    return macro_return_int(call, conv_i64(node->count));
}


static int
prim_json_keys(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jnode *node;
    struct macro_value list;
    size_t i;
    int rc = 0;

    if (core == NULL) {
        return 1;
    }
    if (lookup(call, core, &node) != 0) {
        return 1;
    }
    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; node != NULL && node->kind == JK_OBJECT &&
             i < node->count && rc == 0; i++) {
        struct macro_value item;

        memset(&item, 0, sizeof item);
        if (core_text_value(&item, node->child[i].key,
                            node->child[i].key_length) != 0 ||
            macro_list_append(list.list, &item) != 0) {
            rc = 1;
        }
        macro_value_clear(&item);
    }
    if (rc == 0) {
        rc = macro_return_value(call, &list);
    }
    macro_value_clear(&list);

    return rc;
}


static int
prim_json_text(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jnode *node;
    struct sb sb;
    int rc;

    if (core == NULL) {
        return 1;
    }
    if (lookup(call, core, &node) != 0) {
        return 1;
    }
    if (node == NULL) {
        return macro_return_string(call, "");
    }
    memset(&sb, 0, sizeof sb);
    node_write(&sb, node);
    if (sb.failed != 0) {
        free(sb.data);

        return macro_fail(call, "the JSON text is too long");
    }
    rc = macro_return_string(call, sb.data != NULL ? sb.data : "");
    free(sb.data);

    return rc;
}


/* json_get_hex (tree, path): the bytes of a string exactly, as hexadecimal
 * text (a zero byte too); for any other value the bytes of its JSON text. */
static int
prim_json_get_hex(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jnode *node;
    struct sb sb;
    char *hex;
    int rc;

    if (core == NULL) {
        return 1;
    }
    if (lookup(call, core, &node) != 0) {
        return 1;
    }
    if (node == NULL) {
        return macro_return_string(call, "");
    }
    memset(&sb, 0, sizeof sb);
    if (node->kind == JK_STRING) {
        sb_add(&sb, node->text != NULL ? node->text : "", node->length);
    } else {
        node_write(&sb, node);
    }
    if (sb.failed != 0) {
        free(sb.data);

        return macro_fail(call, "the JSON text is too long");
    }
    hex = core_hex_encode(sb.data != NULL ? sb.data : "", sb.length);
    free(sb.data);
    if (hex == NULL) {
        return macro_fail(call, "out of memory");
    }
    rc = macro_return_string(call, hex);
    free(hex);

    return rc;
}


static int
prim_json_quote(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 0);
    struct sb sb;
    int rc;

    memset(&sb, 0, sizeof sb);
    sb_string(&sb, text, strlen(text));
    if (sb.failed != 0) {
        free(sb.data);

        return macro_fail(call, "the JSON text is too long");
    }
    rc = macro_return_string(call, sb.data != NULL ? sb.data : "");
    free(sb.data);

    return rc;
}


/* Walk a path for a change, making what is missing: a key makes an object of
 * a null and a number makes an array.  A number may be the place after the
 * last item.  Returns the node, or NULL with the reason in "reason". */
static struct jnode *
node_make(struct jtree *tree, const struct macro_list *path,
          const char **reason)
{
    struct jnode *node = &tree->root;
    size_t i;

    if (path->count > JSON_DEPTH) {
        *reason = "the path is too long";

        return NULL;
    }
    for (i = 0; i < path->count; i++) {
        const struct macro_value *item = &path->items[i];
        struct jnode *next = NULL;

        if (item->type == MACRO_STRING) {
            size_t length = strlen(item->s);
            size_t k;

            if (node->kind == JK_NULL) {
                node->kind = JK_OBJECT;
            }
            if (node->kind != JK_OBJECT) {
                *reason = "a key needs an object";

                return NULL;
            }
            for (k = 0; k < node->count; k++) {
                if (node->child[k].key_length == length &&
                    memcmp(node->child[k].key, item->s, length) == 0) {
                    next = &node->child[k];
                    break;
                }
            }
            if (next == NULL) {
                next = node_append(node, &tree->nodes);
                if (next == NULL) {
                    *reason = "too many values";

                    return NULL;
                }
                next->key = malloc(length + 1);
                if (next->key == NULL) {
                    *reason = "out of memory";

                    return NULL;
                }
                memcpy(next->key, item->s, length + 1);
                next->key_length = length;
            }
        } else if (item->type == MACRO_INT) {
            if (node->kind == JK_NULL) {
                node->kind = JK_ARRAY;
            }
            if (node->kind != JK_ARRAY || item->i < 1 ||
                conv_size(item->i) > node->count + 1) {
                *reason = "a number needs an array and a place in it";

                return NULL;
            }
            if (conv_size(item->i) == node->count + 1) {
                next = node_append(node, &tree->nodes);
                if (next == NULL) {
                    *reason = "too many values";

                    return NULL;
                }
            } else {
                next = &node->child[conv_size(item->i) - 1];
            }
        } else {
            *reason = "a JSON path holds keys and numbers";

            return NULL;
        }
        node = next;
    }

    return node;
}


/* Put a value of the language into a node: an int is a number, a string is
 * a string and a list is an array of those. */
static int
node_assign(struct jtree *tree, struct jnode *node,
            const struct macro_value *value, const char **reason)
{
    node_reset(node);
    if (value->type == MACRO_INT) {
        node->kind = JK_NUMBER;
        node->is_int = 1;
        node->number = value->i;
    } else if (value->type == MACRO_STRING) {
        size_t length = strlen(value->s);

        node->kind = JK_STRING;
        node->text = malloc(length + 1);
        if (node->text == NULL) {
            *reason = "out of memory";

            return 1;
        }
        memcpy(node->text, value->s, length + 1);
        node->length = length;
    } else if (value->type == MACRO_LIST) {
        size_t i;

        node->kind = JK_ARRAY;
        for (i = 0; i < value->list->count; i++) {
            struct jnode *item = node_append(node, &tree->nodes);

            if (item == NULL) {
                *reason = "too many values";

                return 1;
            }
            if (node_assign(tree, item, &value->list->items[i], reason) !=
                0) {
                return 1;
            }
        }
    } else {
        *reason = "the value is an int, a string or a list";

        return 1;
    }

    return 0;
}


static int
prim_json_set(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jtree *tree;
    struct jnode *node;
    const char *reason = NULL;

    if (core == NULL) {
        return 1;
    }
    tree = tree_find(core, macro_arg_int(call, 0));
    if (tree == NULL) {
        return macro_fail(call, "there is no such JSON tree");
    }
    node = node_make(tree, macro_arg_list(call, 1), &reason);
    if (node != NULL) {
        node_assign(tree, node, macro_arg_value(call, 2), &reason);
    }
    if (reason != NULL) {
        macro_core_set_error(core, "json_set: %s.", reason);

        return macro_return_bool(call, false);
    }

    return macro_return_bool(call, true);
}


/* json_set_kind (tree, path, kind): true, false, null, object or array. */
static int
prim_json_set_kind(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *name = macro_arg_string(call, 2);
    struct jtree *tree;
    struct jnode *node;
    const char *reason = NULL;
    enum jkind kind = JK_NULL;

    if (core == NULL) {
        return 1;
    }
    if (strcmp(name, "true") == 0) {
        kind = JK_TRUE;
    } else if (strcmp(name, "false") == 0) {
        kind = JK_FALSE;
    } else if (strcmp(name, "null") == 0) {
        kind = JK_NULL;
    } else if (strcmp(name, "object") == 0) {
        kind = JK_OBJECT;
    } else if (strcmp(name, "array") == 0) {
        kind = JK_ARRAY;
    } else {
        return macro_fail(call, "json_set_kind: true, false, null, object "
                          "or array");
    }
    tree = tree_find(core, macro_arg_int(call, 0));
    if (tree == NULL) {
        return macro_fail(call, "there is no such JSON tree");
    }
    node = node_make(tree, macro_arg_list(call, 1), &reason);
    if (node == NULL) {
        macro_core_set_error(core, "json_set_kind: %s.", reason);

        return macro_return_bool(call, false);
    }
    node_reset(node);
    node->kind = kind;

    return macro_return_bool(call, true);
}


/* json_remove (tree, path): remove a member or an item. */
static int
prim_json_remove(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jtree *tree;
    const struct macro_list *path = macro_arg_list(call, 1);
    struct macro_list parent_path;
    struct jnode *parent;
    struct jnode *node;
    size_t at;

    if (core == NULL) {
        return 1;
    }
    tree = tree_find(core, macro_arg_int(call, 0));
    if (tree == NULL) {
        return macro_fail(call, "there is no such JSON tree");
    }
    if (path->count == 0) {
        return macro_return_bool(call, false);
    }
    parent_path = *path;
    parent_path.count--;
    if (node_at(tree, &parent_path, &parent) != 0) {
        return macro_fail(call, "a JSON path holds keys and numbers");
    }
    if (parent == NULL) {
        return macro_return_bool(call, false);
    }
    if (node_at(tree, path, &node) != 0 || node == NULL) {
        return macro_return_bool(call, false);
    }
    at = conv_size(node - parent->child);
    node_clear(&parent->child[at]);
    memmove(&parent->child[at], &parent->child[at + 1],
            (parent->count - at - 1) * sizeof parent->child[0]);
    memset(&parent->child[parent->count - 1], 0, sizeof parent->child[0]);
    parent->count--;
    tree->nodes--;

    return macro_return_bool(call, true);
}


/* json_set_hex (tree, path, hex): set a string from bytes given as
 * hexadecimal text; a zero byte is kept. */
static int
prim_json_set_hex(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    struct jtree *tree;
    struct jnode *node;
    const char *reason = NULL;
    char *bytes;
    size_t length;

    if (core == NULL) {
        return 1;
    }
    tree = tree_find(core, macro_arg_int(call, 0));
    if (tree == NULL) {
        return macro_fail(call, "there is no such JSON tree");
    }
    if (core_hex_decode(macro_arg_string(call, 2), &bytes, &length) != 0) {
        return macro_fail(call, "json_set_hex: not hexadecimal text");
    }
    node = node_make(tree, macro_arg_list(call, 1), &reason);
    if (node == NULL) {
        free(bytes);
        macro_core_set_error(core, "json_set_hex: %s.", reason);

        return macro_return_bool(call, false);
    }
    node_reset(node);
    node->kind = JK_STRING;
    node->text = bytes;
    node->length = length;

    return macro_return_bool(call, true);
}


static const struct macro_primitive primitives[] = {
    { "json_parse", "sii", prim_json_parse },
    { "json_new", "", prim_json_new },
    { "json_free", "i", prim_json_free },
    { "json_kind", "il", prim_json_kind },
    { "json_get", "il", prim_json_get },
    { "json_count", "il", prim_json_count },
    { "json_keys", "il", prim_json_keys },
    { "json_text", "il", prim_json_text },
    { "json_get_hex", "il", prim_json_get_hex },
    { "json_set_hex", "ils", prim_json_set_hex },
    { "json_quote", "s", prim_json_quote },
    { "json_set", "ilv", prim_json_set },
    { "json_set_kind", "ils", prim_json_set_kind },
    { "json_remove", "il", prim_json_remove }
};


int
macro_json_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
