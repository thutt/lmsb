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
 * The pattern engine: the parsers of the three syntaxes, the compiler to a
 * small program, and the matcher.  See pattern.h for the rules and
 * docs/SEARCH-DESIGN.txt for the syntaxes.
 */

#include "pattern.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PATTERN 4096
#define MAX_PROGRAM 100000
#define MAX_DEPTH 200
#define MAX_REPEAT 255
#define MEMO_MAX (1ul << 22)
#define BITS_MAX (1ul << 28)
#define NONE SIZE_MAX
#define NEWLINE 10u
#define INVALID_BASE 0x110000u
#define SLOTS (2 * RE_TAGS + 1)
#define CURSOR_SLOT (2 * RE_TAGS)
#define STEPS_PER_BYTE 100ul

enum node_type {
    N_EMPTY,
    N_CHAR,
    N_ANY,
    N_SET,
    N_NL,
    N_BOL,
    N_EOL,
    N_CURSOR,
    N_CAT,
    N_ALT,
    N_REP,
    N_GROUP,
    N_WORDB,
    N_NWORDB
};

struct node {
    enum node_type type;
    uint32_t code;
    size_t a;
    size_t b;
    size_t min;
    size_t max;
    int greedy;
    size_t index;
};

struct re_range {
    uint32_t lo;
    uint32_t hi;
};

struct re_set {
    int negate;
    struct re_range *ranges;
    size_t count;
    size_t capacity;
};

enum op {
    OP_CHAR,
    OP_ANY,
    OP_SET,
    OP_NL,
    OP_BOL,
    OP_EOL,
    OP_SPLIT,
    OP_JMP,
    OP_SAVE,
    OP_CURSOR,
    OP_WORDB,
    OP_NWORDB,
    OP_WSTART,
    OP_WEND,
    OP_MATCH
};

struct re_inst {
    enum op op;
    uint32_t code;
    size_t x;
    size_t y;
    size_t ordinal;             /* The number of an OP_SPLIT. */
};

struct re_pattern {
    enum re_syntax syntax;
    struct re_options options;
    struct re_inst *program;
    size_t program_count;
    struct re_set *sets;
    size_t set_count;
    size_t tags;
    size_t split_count;         /* The number of OP_SPLIT instructions. */
    int single_line;            /* No match can leave the line it starts in. */
    int has_first;              /* Every match starts with first_code. */
    uint32_t first_code;
    int literal;                /* Not zero: the pattern is plain bytes. */
    char *bytes;
    size_t byte_count;
    size_t char_count;
    size_t *failure;
};

static unsigned long last_steps;


/* ---- Characters ---- */

uint32_t
re_lower(uint32_t code)
{
    if (code < 0x80) {
        if (code >= 'A' && code <= 'Z') {
            return code + 32;
        }

        return code;
    }
    if (code >= 0xC0 && code <= 0xDE && code != 0xD7) {
        return code + 32;
    }
    if (code >= 0x100 && code <= 0x137 && code != 0x130 && code != 0x131) {
        return code % 2 == 0 ? code + 1 : code;
    }
    if (code >= 0x139 && code <= 0x148) {
        return code % 2 == 1 ? code + 1 : code;
    }
    if (code >= 0x14A && code <= 0x177) {
        return code % 2 == 0 ? code + 1 : code;
    }
    if (code == 0x178) {
        return 0xFF;
    }
    if (code >= 0x179 && code <= 0x17E) {
        return code % 2 == 1 ? code + 1 : code;
    }

    return code;
}


uint32_t
re_upper(uint32_t code)
{
    if (code < 0x80) {
        if (code >= 'a' && code <= 'z') {
            return code - 32;
        }

        return code;
    }
    if (code >= 0xE0 && code <= 0xFE && code != 0xF7) {
        return code - 32;
    }
    if (code == 0xFF) {
        return 0x178;
    }
    if (code >= 0x100 && code <= 0x137 && code != 0x130 && code != 0x131) {
        return code % 2 == 1 ? code - 1 : code;
    }
    if (code >= 0x139 && code <= 0x148) {
        return code % 2 == 0 ? code - 1 : code;
    }
    if (code >= 0x14A && code <= 0x177) {
        return code % 2 == 1 ? code - 1 : code;
    }
    if (code >= 0x179 && code <= 0x17E) {
        return code % 2 == 0 ? code - 1 : code;
    }

    return code;
}


static int
is_continuation(unsigned char byte)
{
    return (byte & 0xC0) == 0x80;
}


size_t
re_decode(const char *text, size_t length, size_t offset, uint32_t *code)
{
    unsigned char b0 = conv_byte(text[offset]);
    size_t need;
    uint32_t value;
    size_t i;

    if (b0 < 0x80) {
        *code = b0;

        return 1;
    }
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        need = 1;
        value = b0 & 0x1Fu;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
        need = 2;
        value = b0 & 0x0Fu;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        need = 3;
        value = b0 & 0x07u;
    } else {
        *code = INVALID_BASE + b0;

        return 1;
    }
    if (offset + need >= length) {
        *code = INVALID_BASE + b0;

        return 1;
    }
    for (i = 1; i <= need; i++) {
        unsigned char b = conv_byte(text[offset + i]);

        if (is_continuation(b) == 0) {
            *code = INVALID_BASE + b0;

            return 1;
        }
        value = (value << 6) | (b & 0x3Fu);
    }
    if ((need == 2 && value < 0x800) || (need == 3 && value < 0x10000) ||
        (value >= 0xD800 && value <= 0xDFFF) || value > 0x10FFFF) {
        *code = INVALID_BASE + b0;

        return 1;
    }
    *code = value;

    return need + 1;
}


size_t
re_encode(uint32_t code, unsigned char *out)
{
    if (code >= INVALID_BASE) {
        out[0] = (code - INVALID_BASE) & 0xFF;

        return 1;
    }
    if (code < 0x80) {
        out[0] = code & 0x7F;

        return 1;
    }
    if (code < 0x800) {
        out[0] = 0xC0 | ((code >> 6) & 0x1F);
        out[1] = 0x80 | (code & 0x3F);

        return 2;
    }
    if (code < 0x10000) {
        out[0] = 0xE0 | ((code >> 12) & 0x0F);
        out[1] = 0x80 | ((code >> 6) & 0x3F);
        out[2] = 0x80 | (code & 0x3F);

        return 3;
    }
    out[0] = 0xF0 | ((code >> 18) & 0x07);
    out[1] = 0x80 | ((code >> 12) & 0x3F);
    out[2] = 0x80 | ((code >> 6) & 0x3F);
    out[3] = 0x80 | (code & 0x3F);

    return 4;
}


/* ---- The compiler ---- */

struct comp {
    const char *pattern;
    size_t length;
    size_t pos;
    struct re_options options;
    struct node *nodes;
    size_t node_count;
    size_t node_capacity;
    struct re_set *sets;
    size_t set_count;
    size_t set_capacity;
    size_t *scratch;
    size_t scratch_count;
    size_t scratch_capacity;
    size_t groups;
    size_t depth;
    struct re_inst *program;
    size_t program_count;
    size_t program_capacity;
    struct re_error *error;
    int failed;
};


/* Record the first error.  Always returns NONE, so that a parser can return
 * the result of this function. */
static size_t
fail(struct comp *c, size_t position, const char *message)
{
    if (c->failed == 0) {
        c->failed = 1;
        snprintf(c->error->message, sizeof c->error->message, "%s", message);
        c->error->position = position;
    }

    return NONE;
}


static size_t
add_node(struct comp *c, enum node_type type)
{
    struct node *node;

    if (c->node_count == c->node_capacity) {
        size_t capacity = c->node_capacity == 0 ? 64 : c->node_capacity * 2;
        struct node *grown = realloc(c->nodes, capacity * sizeof *grown);

        if (grown == NULL) {
            return fail(c, c->pos, "Out of memory.");
        }
        c->nodes = grown;
        c->node_capacity = capacity;
    }
    node = &c->nodes[c->node_count];
    memset(node, 0, sizeof *node);
    node->type = type;
    node->a = NONE;
    node->b = NONE;
    node->max = NONE;

    return c->node_count++;
}


static size_t
add_char(struct comp *c, uint32_t code)
{
    size_t n;

    if (code == NEWLINE) {
        return add_node(c, N_NL);
    }
    n = add_node(c, N_CHAR);

    if (n != NONE) {
        c->nodes[n].code = c->options.fold != 0 ? re_lower(code) : code;
    }

    return n;
}


static size_t
add_pair(struct comp *c, enum node_type type, size_t a, size_t b)
{
    size_t n;

    if (a == NONE || b == NONE) {
        return NONE;
    }
    n = add_node(c, type);
    if (n != NONE) {
        c->nodes[n].a = a;
        c->nodes[n].b = b;
    }

    return n;
}


static size_t
add_repeat(struct comp *c, size_t sub, size_t min, size_t max, int greedy)
{
    size_t n;

    if (sub == NONE) {
        return NONE;
    }
    n = add_node(c, N_REP);
    if (n != NONE) {
        c->nodes[n].a = sub;
        c->nodes[n].min = min;
        c->nodes[n].max = max;
        c->nodes[n].greedy = greedy;
    }

    return n;
}


static int
scratch_push(struct comp *c, size_t value)
{
    if (c->scratch_count == c->scratch_capacity) {
        size_t capacity = c->scratch_capacity == 0 ? 32 :
            c->scratch_capacity * 2;
        size_t *grown = realloc(c->scratch, capacity * sizeof *grown);

        if (grown == NULL) {
            fail(c, c->pos, "Out of memory.");

            return -1;
        }
        c->scratch = grown;
        c->scratch_capacity = capacity;
    }
    c->scratch[c->scratch_count++] = value;

    return 0;
}


/* Make the nodes items[0 .. count) one chain of concatenations. */
static size_t
make_chain(struct comp *c, size_t base, size_t count)
{
    size_t node;
    size_t i;

    if (count == 0) {
        return add_node(c, N_EMPTY);
    }
    node = c->scratch[base + count - 1];
    for (i = count - 1; i > 0 && node != NONE; i--) {
        node = add_pair(c, N_CAT, c->scratch[base + i - 1], node);
    }

    return node;
}


/* The value of a hexadecimal digit, or 16 if the character is none. */
static uint32_t
hex_value(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return conv_uint(ch - '0');
    }
    if (ch >= 'a' && ch <= 'f') {
        return conv_uint(ch - 'a' + 10);
    }
    if (ch >= 'A' && ch <= 'F') {
        return conv_uint(ch - 'A' + 10);
    }

    return 16;
}


/* After "\x": up to two hexadecimal digits.  Returns the number of digits
 * (zero if there is none) and the value. */
static size_t
parse_hex(const struct comp *c, uint32_t *value)
{
    size_t digits = 0;

    *value = 0;
    while (digits < 2 && c->pos + digits < c->length &&
           hex_value(c->pattern[c->pos + digits]) < 16) {
        *value = *value * 16 + hex_value(c->pattern[c->pos + digits]);
        digits++;
    }

    return digits;
}


/* ---- Sets ---- */

static int
set_add(struct comp *c, struct re_set *set, uint32_t lo, uint32_t hi)
{
    if (set->count == set->capacity) {
        size_t capacity = set->capacity == 0 ? 8 : set->capacity * 2;
        struct re_range *grown = realloc(set->ranges,
                                         capacity * sizeof *grown);

        if (grown == NULL) {
            fail(c, c->pos, "Out of memory.");

            return -1;
        }
        set->ranges = grown;
        set->capacity = capacity;
    }
    set->ranges[set->count].lo = lo;
    set->ranges[set->count].hi = hi;
    set->count++;

    return 0;
}


/* Keep a finished set; returns the node, or NONE (the ranges are freed). */
static size_t
set_finish(struct comp *c, struct re_set *set)
{
    size_t n;

    if (c->set_count == c->set_capacity) {
        size_t capacity = c->set_capacity == 0 ? 8 : c->set_capacity * 2;
        struct re_set *grown = realloc(c->sets, capacity * sizeof *grown);

        if (grown == NULL) {
            free(set->ranges);

            return fail(c, c->pos, "Out of memory.");
        }
        c->sets = grown;
        c->set_capacity = capacity;
    }
    n = add_node(c, N_SET);
    if (n == NONE) {
        free(set->ranges);

        return NONE;
    }
    c->nodes[n].index = c->set_count;
    c->sets[c->set_count++] = *set;

    return n;
}


enum class_id {
    CLASS_DIGIT,
    CLASS_WORD,
    CLASS_SPACE,
    CLASS_ALPHA,
    CLASS_ALNUM,
    CLASS_UPPER,
    CLASS_LOWER,
    CLASS_BLANK,
    CLASS_PUNCT,
    CLASS_XDIGIT,
    CLASS_CNTRL,
    CLASS_PRINT,
    CLASS_GRAPH,
    CLASS_COUNT
};

static const char *const class_names[CLASS_COUNT] = {
    "digit", "word", "space", "alpha", "alnum", "upper", "lower", "blank",
    "punct", "xdigit", "cntrl", "print", "graph"
};


static int
class_add(struct comp *c, struct re_set *set, enum class_id id)
{
    static const struct re_range letters[] = {
        { 'A', 'Z' }, { 'a', 'z' }, { 0xC0, 0xD6 }, { 0xD8, 0xF6 },
        { 0xF8, 0x24F }
    };
    static const struct re_range punct[] = {
        { '!', '/' }, { ':', '@' }, { '[', '`' }, { '{', '~' }
    };
    size_t i;
    int rc = 0;

    switch (id) {
    case CLASS_DIGIT:
        return set_add(c, set, '0', '9');
    case CLASS_WORD:
        rc = set_add(c, set, '0', '9') | set_add(c, set, '_', '_');
        break;
    case CLASS_SPACE:
        return set_add(c, set, 9, 13) | set_add(c, set, ' ', ' ');
    case CLASS_ALPHA:
    case CLASS_ALNUM:
        break;
    case CLASS_UPPER:
        return set_add(c, set, 'A', 'Z') | set_add(c, set, 0xC0, 0xD6) |
            set_add(c, set, 0xD8, 0xDE);
    case CLASS_LOWER:
        return set_add(c, set, 'a', 'z') | set_add(c, set, 0xDF, 0xF6) |
            set_add(c, set, 0xF8, 0xFF);
    case CLASS_BLANK:
        return set_add(c, set, 9, 9) | set_add(c, set, ' ', ' ');
    case CLASS_PUNCT:
        for (i = 0; i < sizeof punct / sizeof punct[0]; i++) {
            rc |= set_add(c, set, punct[i].lo, punct[i].hi);
        }

        return rc;
    case CLASS_XDIGIT:
        return set_add(c, set, '0', '9') | set_add(c, set, 'a', 'f') |
            set_add(c, set, 'A', 'F');
    case CLASS_CNTRL:
        return set_add(c, set, 0, 31) | set_add(c, set, 127, 159);
    case CLASS_PRINT:
        return set_add(c, set, ' ', '~') | set_add(c, set, 0xA0, 0x24F);
    case CLASS_GRAPH:
        return set_add(c, set, '!', '~') | set_add(c, set, 0xA1, 0x24F);
    case CLASS_COUNT:
        break;
    default:
        break;
    }
    if (id == CLASS_ALNUM) {
        rc |= set_add(c, set, '0', '9');
    }
    for (i = 0; i < sizeof letters / sizeof letters[0]; i++) {
        rc |= set_add(c, set, letters[i].lo, letters[i].hi);
    }

    return rc;
}


/* A set made of one class, for \d \w \s and their negations. */
static size_t
class_node(struct comp *c, enum class_id id, int negate)
{
    struct re_set set;

    memset(&set, 0, sizeof set);
    set.negate = negate;
    if (class_add(c, &set, id) != 0) {
        free(set.ranges);

        return NONE;
    }

    return set_finish(c, &set);
}


/* The class which a letter after a backslash names in the POSIX syntax, or
 * CLASS_COUNT. */
static enum class_id
class_letter(char letter, int *negate)
{
    *negate = letter == 'D' || letter == 'W' || letter == 'S';
    switch (letter) {
    case 'd':
    case 'D':
        return CLASS_DIGIT;
    case 'w':
    case 'W':
        return CLASS_WORD;
    case 's':
    case 'S':
        return CLASS_SPACE;
    default:
        break;
    }

    return CLASS_COUNT;
}


/* One character of a set, with the escapes of the syntax.  Returns 0 and
 * the code, or 1 if a class was added to the set, or -1 after an error. */
static int
set_element(struct comp *c, struct re_set *set, int posix, uint32_t *code)
{
    size_t start = c->pos;
    size_t n;

    if (c->pattern[c->pos] == '[') {
        if (posix != 0 && c->pos + 1 < c->length &&
            c->pattern[c->pos + 1] == ':') {
            size_t end = c->pos + 2;
            enum class_id k;

            while (end + 1 < c->length &&
                   !(c->pattern[end] == ':' && c->pattern[end + 1] == ']')) {
                end++;
            }
            if (end + 1 >= c->length) {
                fail(c, start, "Mismatched braces or brackets.");

                return -1;
            }
            for (k = CLASS_DIGIT; k < CLASS_COUNT; k++) {
                if (strlen(class_names[k]) == end - (c->pos + 2) &&
                    strncmp(class_names[k], c->pattern + c->pos + 2,
                            end - (c->pos + 2)) == 0) {
                    c->pos = end + 2;
                    if (class_add(c, set, k) != 0) {
                        return -1;
                    }

                    return 1;
                }
            }
            fail(c, start, "Unknown class name.");

            return -1;
        }
        fail(c, start, "Illegal character within [].");

        return -1;
    }
    if (c->pattern[c->pos] == '\\') {
        uint32_t value;

        c->pos++;
        if (c->pos >= c->length) {
            fail(c, start, "Invalid character after '\\'.");

            return -1;
        }
        if (c->pattern[c->pos] == 'n') {
            c->pos++;
            *code = NEWLINE;

            return 0;
        }
        if (c->pattern[c->pos] == 't') {
            c->pos++;
            *code = 9;

            return 0;
        }
        if (c->pattern[c->pos] == 'c' && !posix) {
            fail(c, start, "Illegal use of \\c within [].");

            return -1;
        }
        if (c->pattern[c->pos] == 'x') {
            c->pos++;
            n = parse_hex(c, &value);
            if (n == 0) {
                *code = 'x';
            } else {
                c->pos += n;
                *code = value;
            }

            return 0;
        }
        if (posix != 0) {
            int negate;
            enum class_id id = class_letter(c->pattern[c->pos], &negate);

            if (id != CLASS_COUNT) {
                if (negate != 0) {
                    fail(c, start, "Illegal character within [].");

                    return -1;
                }
                c->pos++;
                if (class_add(c, set, id) != 0) {
                    return -1;
                }

                return 1;
            }
        }
    }
    n = re_decode(c->pattern, c->length, c->pos, code);
    c->pos += n;

    return 0;
}


/* A set, after the opening bracket.  The BRIEF syntax negates with a tilde,
 * the POSIX syntax with a caret. */
static size_t
parse_set(struct comp *c, int posix)
{
    size_t start = c->pos - 1;
    struct re_set set;
    int first = 1;

    memset(&set, 0, sizeof set);
    if (c->pos < c->length && c->pattern[c->pos] == (posix != 0 ? '^' : '~')) {
        set.negate = 1;
        c->pos++;
    }
    for (;;) {
        uint32_t lo;
        int kind;

        if (c->pos >= c->length) {
            free(set.ranges);

            return fail(c, start, "Mismatched braces or brackets.");
        }
        if (c->pattern[c->pos] == ']' && (posix == 0 || first == 0)) {
            c->pos++;
            break;
        }
        first = 0;
        kind = set_element(c, &set, posix, &lo);
        if (kind < 0) {
            free(set.ranges);

            return NONE;
        }
        if (kind == 1) {
            continue;
        }
        if (c->pos + 1 < c->length && c->pattern[c->pos] == '-' &&
            c->pattern[c->pos + 1] != ']') {
            uint32_t hi;
            size_t range_at = c->pos;

            c->pos++;
            kind = set_element(c, &set, posix, &hi);
            if (kind != 0) {
                free(set.ranges);

                return kind < 0 ? NONE :
                    fail(c, range_at, "Invalid range.");
            }
            if (hi < lo) {
                free(set.ranges);

                return fail(c, range_at, "Invalid range.");
            }
            if (set_add(c, &set, lo, hi) != 0) {
                free(set.ranges);

                return NONE;
            }
        } else if (set_add(c, &set, lo, lo) != 0) {
            free(set.ranges);

            return NONE;
        }
    }
    if (set.count == 0) {
        free(set.ranges);

        return fail(c, start, "Null pattern or group.");
    }

    return set_finish(c, &set);
}


/* ---- The BRIEF syntax ---- */

static size_t
brief_seq(struct comp *c, int in_group);


/* An escape outside a set, after the backslash, for both syntaxes: the
 * characters which stand for themselves and \n \t \x.  Returns NONE after
 * an error. */
static size_t
parse_escape_char(struct comp *c, size_t start)
{
    uint32_t code;
    uint32_t value;
    size_t n;

    if (c->pos >= c->length) {
        return fail(c, start, "Invalid character after '\\'.");
    }
    if (c->pattern[c->pos] == 'n') {
        c->pos++;

        return add_node(c, N_NL);
    }
    if (c->pattern[c->pos] == 't') {
        c->pos++;

        return add_char(c, 9);
    }
    if (c->pattern[c->pos] == 'x') {
        c->pos++;
        n = parse_hex(c, &value);
        if (n == 0) {
            return add_char(c, 'x');
        }
        c->pos += n;

        return add_char(c, value);
    }
    n = re_decode(c->pattern, c->length, c->pos, &code);
    c->pos += n;

    return add_char(c, code);
}


/* One atom of the BRIEF syntax.  "closable" tells if a closure may follow. */
static size_t
brief_atom(struct comp *c, int *closable)
{
    size_t start = c->pos;
    char ch = c->pattern[c->pos];
    size_t n;
    uint32_t code;

    *closable = 1;
    switch (ch) {
    case '{':
        {
            size_t index;
            size_t inner;

            if (c->groups >= RE_TAGS) {
                return fail(c, start, "Too many groups.");
            }
            if (c->depth >= MAX_DEPTH) {
                return fail(c, start, "Pattern nested too deeply.");
            }
            index = c->groups++;
            c->pos++;
            c->depth++;
            inner = brief_seq(c, 1);
            c->depth--;
            if (inner == NONE) {
                return NONE;
            }
            n = add_node(c, N_GROUP);
            if (n != NONE) {
                c->nodes[n].a = inner;
                c->nodes[n].index = index;
            }

            return n;
        }
    case '[':
        c->pos++;

        return parse_set(c, 0);
    case '<':
    case '%':
        c->pos++;
        *closable = 0;

        return add_node(c, N_BOL);
    case '>':
    case '$':
        c->pos++;
        *closable = 0;

        return add_node(c, N_EOL);
    case '?':
        c->pos++;

        return add_node(c, N_ANY);
    case '*':
        c->pos++;
        n = add_node(c, N_ANY);

        return add_repeat(c, n, 0, NONE, c->options.maximal);
    case '\\':
        c->pos++;
        if (c->pos < c->length && c->pattern[c->pos] == 'c') {
            c->pos++;
            *closable = 0;

            return add_node(c, N_CURSOR);
        }
        if (c->pos < c->length && c->pattern[c->pos] >= '0' &&
            c->pattern[c->pos] <= '9') {
            return fail(c, start, "No substitution allowed in pattern.");
        }

        return parse_escape_char(c, start);
    default:
        break;
    }
    n = re_decode(c->pattern, c->length, c->pos, &code);
    c->pos += n;

    return add_char(c, code);
}


/* The items up to the end of the pattern or the closing brace of a group.
 * The operators | @ + take the item before them; | also the atom after. */
static size_t
brief_seq(struct comp *c, int in_group)
{
    size_t base = c->scratch_count;
    int closable = 0;
    size_t count;
    size_t chain;
    size_t end_at;

    for (;;) {
        char ch;

        if (c->pos >= c->length) {
            if (in_group != 0) {
                return fail(c, c->pos, "Mismatched braces or brackets.");
            }
            end_at = c->pos;
            break;
        }
        ch = c->pattern[c->pos];
        if (ch == '}') {
            if (in_group == 0) {
                return fail(c, c->pos, "Mismatched braces or brackets.");
            }
            end_at = c->pos;
            c->pos++;
            break;
        }
        if (ch == '@' || ch == '+') {
            size_t last;
            size_t node;

            if (c->scratch_count == base || !closable) {
                return fail(c, c->pos, "Invalid closure.");
            }
            last = c->scratch[c->scratch_count - 1];
            node = add_repeat(c, last, ch == '+' ? 1 : 0, NONE,
                              c->options.maximal);
            if (node == NONE) {
                return NONE;
            }
            c->scratch[c->scratch_count - 1] = node;
            closable = 0;
            c->pos++;
        } else if (ch == '|') {
            size_t left;
            size_t right;
            size_t node;
            int right_closable;
            char next;

            if (c->scratch_count == base) {
                return fail(c, c->pos, "Illegal use of |.");
            }
            left = c->scratch[c->scratch_count - 1];
            if (c->nodes[left].type == N_CURSOR) {
                return fail(c, c->pos, "Illegal use of |.");
            }
            c->pos++;
            if (c->pos >= c->length) {
                return fail(c, c->pos - 1, "Illegal use of |.");
            }
            next = c->pattern[c->pos];
            if (next == '}' || next == '|' || next == '@' || next == '+') {
                return fail(c, c->pos - 1, "Illegal use of |.");
            }
            right = brief_atom(c, &right_closable);
            if (right == NONE) {
                return NONE;
            }
            if (c->nodes[right].type == N_CURSOR) {
                return fail(c, c->pos - 1, "Illegal use of |.");
            }
            node = add_pair(c, N_ALT, left, right);
            if (node == NONE) {
                return NONE;
            }
            c->scratch[c->scratch_count - 1] = node;
            closable = 1;
        } else {
            size_t node = brief_atom(c, &closable);

            if (node == NONE || scratch_push(c, node) != 0) {
                return NONE;
            }
        }
    }
    count = c->scratch_count - base;
    if (count == 0) {
        return fail(c, end_at, "Null pattern or group.");
    }
    chain = make_chain(c, base, count);
    c->scratch_count = base;

    return chain;
}


/* ---- The POSIX syntax ---- */

static size_t
posix_alt(struct comp *c);


static size_t
digit_value(char ch)
{
    return conv_size(ch - '0');
}


/* The numbers of a repeat, after the brace.  Returns 0 and the bounds. */
static int
posix_bounds(struct comp *c, size_t *min, size_t *max)
{
    size_t start = c->pos - 1;
    size_t value = 0;
    size_t digits = 0;

    while (c->pos < c->length && c->pattern[c->pos] >= '0' &&
           c->pattern[c->pos] <= '9') {
        value = value * 10 + digit_value(c->pattern[c->pos]);
        if (value > 100000) {
            value = 100000;
        }
        digits++;
        c->pos++;
    }
    if (digits == 0) {
        fail(c, start, "Invalid repeat count.");

        return -1;
    }
    *min = value;
    *max = value;
    if (c->pos < c->length && c->pattern[c->pos] == ',') {
        c->pos++;
        digits = 0;
        value = 0;
        while (c->pos < c->length && c->pattern[c->pos] >= '0' &&
               c->pattern[c->pos] <= '9') {
            value = value * 10 + digit_value(c->pattern[c->pos]);
            if (value > 100000) {
                value = 100000;
            }
            digits++;
            c->pos++;
        }
        *max = digits == 0 ? NONE : value;
    }
    if (c->pos >= c->length || c->pattern[c->pos] != '}' ||
        *min > MAX_REPEAT || (*max != NONE && (*max > MAX_REPEAT ||
                                               *max < *min))) {
        fail(c, start, "Invalid repeat count.");

        return -1;
    }
    c->pos++;

    return 0;
}


static size_t
posix_atom(struct comp *c)
{
    size_t start = c->pos;
    char ch = c->pattern[c->pos];
    uint32_t code;
    size_t n;

    switch (ch) {
    case '(':
        {
            size_t index = NONE;
            size_t inner;

            if (c->depth >= MAX_DEPTH) {
                return fail(c, start, "Pattern nested too deeply.");
            }
            c->pos++;
            if (c->pos + 1 < c->length && c->pattern[c->pos] == '?' &&
                c->pattern[c->pos + 1] == ':') {
                c->pos += 2;
            } else {
                if (c->groups >= RE_TAGS) {
                    return fail(c, start, "Too many groups.");
                }
                index = c->groups++;
            }
            c->depth++;
            inner = posix_alt(c);
            c->depth--;
            if (inner == NONE) {
                return NONE;
            }
            if (c->pos >= c->length || c->pattern[c->pos] != ')') {
                return fail(c, start, "Mismatched braces or brackets.");
            }
            c->pos++;
            if (index == NONE) {
                return inner;
            }
            n = add_node(c, N_GROUP);
            if (n != NONE) {
                c->nodes[n].a = inner;
                c->nodes[n].index = index;
            }

            return n;
        }
    case '[':
        c->pos++;

        return parse_set(c, 1);
    case '.':
        c->pos++;

        return add_node(c, N_ANY);
    case '^':
        c->pos++;

        return add_node(c, N_BOL);
    case '$':
        c->pos++;

        return add_node(c, N_EOL);
    case '*':
    case '+':
    case '?':
    case '{':
        return fail(c, start, "Invalid closure.");
    case '\\':
        c->pos++;
        if (c->pos >= c->length) {
            return fail(c, start, "Invalid character after '\\'.");
        }
        {
            int negate;
            enum class_id id = class_letter(c->pattern[c->pos], &negate);

            if (id != CLASS_COUNT) {
                c->pos++;

                return class_node(c, id, negate);
            }
        }
        if (c->pattern[c->pos] == 'b' || c->pattern[c->pos] == 'B') {
            ch = c->pattern[c->pos];
            c->pos++;

            return add_node(c, ch == 'b' ? N_WORDB : N_NWORDB);
        }
        if (c->pattern[c->pos] == 'r') {
            c->pos++;

            return add_char(c, 13);
        }
        if (c->pattern[c->pos] >= '0' && c->pattern[c->pos] <= '9') {
            return fail(c, start, "Back references are not supported.");
        }

        return parse_escape_char(c, start);
    default:
        break;
    }
    n = re_decode(c->pattern, c->length, c->pos, &code);
    c->pos += n;

    return add_char(c, code);
}


static size_t
posix_rep(struct comp *c)
{
    size_t atom = posix_atom(c);

    if (atom == NONE) {
        return NONE;
    }
    while (c->pos < c->length) {
        char ch = c->pattern[c->pos];
        size_t min;
        size_t max;
        int greedy = 1;

        if (ch == '*') {
            min = 0;
            max = NONE;
        } else if (ch == '+') {
            min = 1;
            max = NONE;
        } else if (ch == '?') {
            min = 0;
            max = 1;
        } else if (ch == '{') {
            c->pos++;
            if (posix_bounds(c, &min, &max) != 0) {
                return NONE;
            }
            c->pos--;
        } else {
            break;
        }
        c->pos++;
        if (c->pos < c->length && c->pattern[c->pos] == '?') {
            greedy = 0;
            c->pos++;
        }
        atom = add_repeat(c, atom, min, max, greedy);
        if (atom == NONE) {
            return NONE;
        }
        if (c->pos < c->length && (c->pattern[c->pos] == '*' ||
                                   c->pattern[c->pos] == '+' ||
                                   c->pattern[c->pos] == '?' ||
                                   c->pattern[c->pos] == '{')) {
            return fail(c, c->pos, "Invalid closure.");
        }
    }

    return atom;
}


static size_t
posix_cat(struct comp *c)
{
    size_t base = c->scratch_count;
    size_t chain;

    while (c->pos < c->length && c->pattern[c->pos] != '|' &&
           c->pattern[c->pos] != ')') {
        size_t node = posix_rep(c);

        if (node == NONE || scratch_push(c, node) != 0) {
            return NONE;
        }
    }
    chain = make_chain(c, base, c->scratch_count - base);
    c->scratch_count = base;

    return chain;
}


static size_t
posix_alt(struct comp *c)
{
    size_t node = posix_cat(c);

    while (node != NONE && c->pos < c->length && c->pattern[c->pos] == '|') {
        size_t right;

        c->pos++;
        right = posix_cat(c);
        node = add_pair(c, N_ALT, node, right);
    }

    return node;
}


/* ---- The program ---- */

static size_t
add_inst(struct comp *c, enum op op, uint32_t code, size_t x, size_t y)
{
    struct re_inst *inst;

    if (c->program_count >= MAX_PROGRAM) {
        return fail(c, c->pos, "Pattern too large.");
    }
    if (c->program_count == c->program_capacity) {
        size_t capacity = c->program_capacity == 0 ? 64 :
            c->program_capacity * 2;
        struct re_inst *grown = realloc(c->program,
                                        capacity * sizeof *grown);

        if (grown == NULL) {
            return fail(c, c->pos, "Out of memory.");
        }
        c->program = grown;
        c->program_capacity = capacity;
    }
    inst = &c->program[c->program_count];
    inst->op = op;
    inst->code = code;
    inst->x = x;
    inst->y = y;
    inst->ordinal = 0;

    return c->program_count++;
}


static int
emit(struct comp *c, size_t n);


static int
emit_repeat(struct comp *c, const struct node *node)
{
    size_t i;
    size_t splits[MAX_REPEAT];
    size_t split_count = 0;

    for (i = 0; i < node->min; i++) {
        if (emit(c, node->a) != 0) {
            return -1;
        }
    }
    if (node->max == NONE) {
        size_t split = add_inst(c, OP_SPLIT, 0, 0, 0);
        size_t jump;

        if (split == NONE || emit(c, node->a) != 0) {
            return -1;
        }
        jump = add_inst(c, OP_JMP, 0, split, 0);
        if (jump == NONE) {
            return -1;
        }
        c->program[split].x = node->greedy != 0 ? split + 1 : c->program_count;
        c->program[split].y = node->greedy != 0 ? c->program_count : split + 1;

        return 0;
    }
    for (i = node->min; i < node->max; i++) {
        size_t split = add_inst(c, OP_SPLIT, 0, 0, 0);

        if (split == NONE) {
            return -1;
        }
        splits[split_count++] = split;
        if (emit(c, node->a) != 0) {
            return -1;
        }
    }
    for (i = 0; i < split_count; i++) {
        size_t split = splits[i];

        c->program[split].x = node->greedy != 0 ? split + 1 : c->program_count;
        c->program[split].y = node->greedy != 0 ? c->program_count : split + 1;
    }

    return 0;
}


static int
emit(struct comp *c, size_t n)
{
    struct node node;

    for (;;) {
        node = c->nodes[n];
        if (node.type != N_CAT) {
            break;
        }
        if (emit(c, node.a) != 0) {
            return -1;
        }
        n = node.b;
    }
    switch (node.type) {
    case N_EMPTY:
        return 0;
    case N_CHAR:
        return add_inst(c, OP_CHAR, node.code, 0, 0) == NONE ? -1 : 0;
    case N_ANY:
        return add_inst(c, OP_ANY, 0, 0, 0) == NONE ? -1 : 0;
    case N_SET:
        return add_inst(c, OP_SET, 0, node.index, 0) == NONE ? -1 : 0;
    case N_NL:
        return add_inst(c, OP_NL, 0, 0, 0) == NONE ? -1 : 0;
    case N_BOL:
        return add_inst(c, OP_BOL, 0, 0, 0) == NONE ? -1 : 0;
    case N_EOL:
        return add_inst(c, OP_EOL, 0, 0, 0) == NONE ? -1 : 0;
    case N_CURSOR:
        return add_inst(c, OP_CURSOR, 0, 0, 0) == NONE ? -1 : 0;
    case N_WORDB:
        return add_inst(c, OP_WORDB, 0, 0, 0) == NONE ? -1 : 0;
    case N_NWORDB:
        return add_inst(c, OP_NWORDB, 0, 0, 0) == NONE ? -1 : 0;
    case N_ALT:
        {
            size_t split = add_inst(c, OP_SPLIT, 0, 0, 0);
            size_t jump;

            if (split == NONE) {
                return -1;
            }
            c->program[split].x = split + 1;
            if (emit(c, node.a) != 0) {
                return -1;
            }
            jump = add_inst(c, OP_JMP, 0, 0, 0);
            if (jump == NONE) {
                return -1;
            }
            c->program[split].y = c->program_count;
            if (emit(c, node.b) != 0) {
                return -1;
            }
            c->program[jump].x = c->program_count;

            return 0;
        }
    case N_REP:
        return emit_repeat(c, &node);
    case N_GROUP:
        if (add_inst(c, OP_SAVE, 0, 2 * node.index, 0) == NONE ||
            emit(c, node.a) != 0 ||
            add_inst(c, OP_SAVE, 0, 2 * node.index + 1, 0) == NONE) {
            return -1;
        }

        return 0;
    case N_CAT:
        break;
    default:
        break;
    }

    return -1;
}


/* If the whole pattern is a chain of plain characters, make it the literal
 * of the pattern (the bytes, folded, and the table of the scan). */
static int
make_literal(struct comp *c, size_t root, struct re_pattern *p)
{
    size_t node = root;
    size_t count = 0;
    size_t i;
    size_t k;
    char *bytes;
    size_t used = 0;

    for (;;) {
        enum node_type type = c->nodes[node].type;

        if (type == N_CAT) {
            if (c->nodes[c->nodes[node].a].type != N_CHAR) {
                return 0;
            }
            count++;
            node = c->nodes[node].b;
        } else if (type == N_CHAR) {
            count++;
            break;
        } else {
            return 0;
        }
    }
    bytes = malloc(count * 4 + 1);
    p->failure = malloc((count * 4 + 1) * sizeof *p->failure);
    if (bytes == NULL || p->failure == NULL) {
        free(bytes);
        free(p->failure);
        p->failure = NULL;

        return -1;
    }
    node = root;
    for (i = 0; i < count; i++) {
        size_t item = c->nodes[node].type == N_CAT ? c->nodes[node].a : node;
        unsigned char encoded[4];
        size_t n = re_encode(c->nodes[item].code, encoded);

        memcpy(bytes + used, encoded, n);
        used += n;
        if (c->nodes[node].type == N_CAT) {
            node = c->nodes[node].b;
        }
    }
    p->failure[0] = 0;
    k = 0;
    for (i = 1; i < used; i++) {
        while (k > 0 && bytes[i] != bytes[k]) {
            k = p->failure[k - 1];
        }
        if (bytes[i] == bytes[k]) {
            k++;
        }
        p->failure[i] = k;
    }
    p->bytes = bytes;
    p->byte_count = used;
    p->char_count = count;
    p->literal = 1;

    return 0;
}


static void
free_comp(struct comp *c)
{
    size_t i;

    free(c->nodes);
    free(c->scratch);
    free(c->program);
    for (i = 0; i < c->set_count; i++) {
        free(c->sets[i].ranges);
    }
    free(c->sets);
}


void
re_free(struct re_pattern *pattern)
{
    size_t i;

    if (pattern == NULL) {
        return;
    }
    for (i = 0; i < pattern->set_count; i++) {
        free(pattern->sets[i].ranges);
    }
    free(pattern->sets);
    free(pattern->program);
    free(pattern->bytes);
    free(pattern->failure);
    free(pattern);
}


size_t
re_tag_count(const struct re_pattern *pattern)
{
    return pattern->tags;
}


/* The first byte which every match must start with: sets has_first. */
static void
find_first_byte(struct re_pattern *p)
{
    size_t pc = 0;

    while (pc < p->program_count) {
        const struct re_inst *inst = &p->program[pc];

        if (inst->op == OP_SAVE || inst->op == OP_CURSOR ||
            inst->op == OP_WSTART) {
            pc++;
        } else if (inst->op == OP_CHAR && inst->code < 0x80) {
            p->has_first = 1;
            p->first_code = inst->code;

            return;
        } else {
            break;
        }
    }
}


/* Number the branch points, and find out if a match can leave its line. */
static void
classify(struct re_pattern *p)
{
    size_t i;

    p->single_line = 1;
    for (i = 0; i < p->program_count; i++) {
        struct re_inst *inst = &p->program[i];

        if (inst->op == OP_SPLIT) {
            inst->ordinal = p->split_count;
            p->split_count++;
        } else if (inst->op == OP_NL) {
            p->single_line = 0;
        } else if (inst->op == OP_SET) {
            const struct re_set *set = &p->sets[inst->x];
            int hit = 0;
            size_t k;

            for (k = 0; k < set->count; k++) {
                if (set->ranges[k].lo <= NEWLINE &&
                    set->ranges[k].hi >= NEWLINE) {
                    hit = 1;
                }
            }
            if (hit != set->negate) {
                p->single_line = 0;
            }
        }
    }
}


struct re_pattern *
re_compile(const char *pattern, size_t length, const struct re_options *options,
           struct re_error *error)
{
    struct comp c;
    struct re_pattern *p = NULL;
    size_t root = NONE;

    memset(&c, 0, sizeof c);
    c.pattern = pattern;
    c.length = length;
    c.options = *options;
    c.error = error;
    error->message[0] = '\0';
    error->position = 0;
    if (length == 0) {
        fail(&c, 0, "Null pattern or group.");

        return NULL;
    }
    if (length > MAX_PATTERN) {
        fail(&c, MAX_PATTERN, "Pattern too long.");

        return NULL;
    }
    if (options->syntax == RE_LITERAL) {
        size_t base = c.scratch_count;

        while (c.pos < c.length) {
            uint32_t code;
            size_t n = re_decode(pattern, length, c.pos, &code);
            size_t node;

            node = code == NEWLINE ? add_node(&c, N_NL) : add_char(&c, code);
            if (node == NONE || scratch_push(&c, node) != 0) {
                break;
            }
            c.pos += n;
        }
        if (c.failed == 0) {
            root = make_chain(&c, base, c.scratch_count - base);
        }
        c.groups = 1;
    } else if (options->syntax == RE_BRIEF) {
        root = brief_seq(&c, 0);
    } else {
        c.groups = 1;
        root = posix_alt(&c);
        if (root != NONE && c.pos < c.length) {
            root = fail(&c, c.pos, "Mismatched braces or brackets.");
        }
    }
    if (root == NONE || c.failed) {
        free_comp(&c);

        return NULL;
    }
    p = calloc(1, sizeof *p);
    if (p == NULL) {
        fail(&c, 0, "Out of memory.");
        free_comp(&c);

        return NULL;
    }
    p->syntax = options->syntax;
    p->options = *options;
    p->tags = c.groups;
    if (options->whole_word == 0 && make_literal(&c, root, p) != 0) {
        fail(&c, 0, "Out of memory.");
        free_comp(&c);
        re_free(p);

        return NULL;
    }
    if (p->literal == 0) {
        if ((options->whole_word != 0 &&
             add_inst(&c, OP_WSTART, 0, 0, 0) == NONE) ||
            emit(&c, root) != 0 ||
            (options->whole_word != 0 &&
             add_inst(&c, OP_WEND, 0, 0, 0) == NONE) ||
            add_inst(&c, OP_MATCH, 0, 0, 0) == NONE) {
            free_comp(&c);
            re_free(p);

            return NULL;
        }
        p->program = c.program;
        p->program_count = c.program_count;
        c.program = NULL;
        p->sets = c.sets;
        p->set_count = c.set_count;
        c.sets = NULL;
        c.set_count = 0;
        find_first_byte(p);
        classify(p);
    }
    p->sets = p->sets == NULL ? c.sets : p->sets;
    p->set_count = p->set_count == 0 ? c.set_count : p->set_count;
    c.sets = NULL;
    c.set_count = 0;
    free_comp(&c);

    return p;
}


/* ---- The matcher ---- */

struct frame {
    size_t pc;              /* The next instruction, or the slot to restore. */
    struct re_pos pos;
    int restore;
};

struct memo_entry {
    size_t line;
    size_t offset;
    size_t pc;
    unsigned long generation;
};

struct matcher {
    const struct re_pattern *pattern;
    const struct re_text *text;
    struct re_region region;
    struct re_pos slots[SLOTS];
    struct frame *stack;
    size_t stack_count;
    size_t stack_capacity;
    struct memo_entry *memo;
    size_t memo_capacity;
    size_t memo_count;
    unsigned long generation;
    uint64_t *bits;             /* The table of a line, if use_bits. */
    size_t bits_capacity;       /* In words. */
    size_t stride;
    int use_bits;
    unsigned long steps;
    unsigned long allowed;
    char *fold_buffer;
    size_t fold_capacity;
};


static void
matcher_free(struct matcher *m)
{
    free(m->stack);
    free(m->memo);
    free(m->bits);
    free(m->fold_buffer);
}


/* The bytes of a line which a match may use: [low, high).  Returns 0 if the
 * line holds no such bytes at all (the region cuts it away). */
static int
line_span(const struct matcher *m, size_t line, const char **bytes,
          size_t *length, size_t *low, size_t *high)
{
    *bytes = m->text->line(m->text->context, line, length);
    *low = 0;
    *high = *length;
    if (m->text->bounds != NULL) {
        m->text->bounds(m->text->context, line, low, high);
        if (*high > *length) {
            *high = *length;
        }
    }
    if (line == m->region.first.line && m->region.first.offset > *low) {
        *low = m->region.first.offset;
    }
    if (line == m->region.last.line && m->region.last.offset < *high) {
        *high = m->region.last.offset;
    }

    return *low <= *high;
}


/* The next character at a position: its code and the position after it.  A
 * line end is the code 10.  Returns 0 at the end of the region. */
static int
step_char(const struct matcher *m, struct re_pos pos, uint32_t *code,
          struct re_pos *next)
{
    const char *bytes;
    size_t length;
    size_t low;
    size_t high;

    if (pos.line >= m->text->lines || pos.line > m->region.last.line) {
        return 0;
    }
    if (line_span(m, pos.line, &bytes, &length, &low, &high) == 0) {
        return 0;
    }
    if (pos.offset < high) {
        size_t n = re_decode(bytes, length, pos.offset, code);

        next->line = pos.line;
        next->offset = pos.offset + n;

        return 1;
    }
    if (m->text->bounds == NULL && pos.offset == length && high == length &&
        pos.line + 1 <= m->region.last.line &&
        m->text->has_end(m->text->context, pos.line) != 0) {
        *code = NEWLINE;
        next->line = pos.line + 1;
        next->offset = 0;

        return 1;
    }

    return 0;
}


/* The character before a position (in the whole text), or 0 for none. */
static int
prev_char(const struct matcher *m, struct re_pos pos, uint32_t *code)
{
    const char *bytes;
    size_t length;
    size_t k;
    size_t n;

    if (pos.line >= m->text->lines) {
        if (m->text->lines == 0) {
            return 0;
        }
        pos.line = m->text->lines - 1;
        bytes = m->text->line(m->text->context, pos.line, &length);
        pos.offset = length;
        if (m->text->has_end(m->text->context, pos.line) == 0) {
            return 0;
        }
        *code = NEWLINE;

        return 1;
    }
    bytes = m->text->line(m->text->context, pos.line, &length);
    if (pos.offset == 0) {
        if (pos.line == 0 ||
            m->text->has_end(m->text->context, pos.line - 1) == 0) {
            return 0;
        }
        *code = NEWLINE;

        return 1;
    }
    if (pos.offset > length) {
        pos.offset = length;
    }
    k = pos.offset - 1;
    while (k > 0 && pos.offset - k < 4 &&
           is_continuation(conv_byte(bytes[k])) != 0) {
        k--;
    }
    n = re_decode(bytes, pos.offset, k, code);
    if (k + n != pos.offset) {
        re_decode(bytes, pos.offset, pos.offset - 1, code);
    }

    return 1;
}


static int
word_code(uint32_t code)
{
    if (code < 0x80) {
        return (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z') ||
            (code >= 'a' && code <= 'z') || code == '_';
    }
    if (code >= INVALID_BASE) {
        return 1;
    }
    if (code <= 0xBF) {
        return code == 0xAA || code == 0xB5 || code == 0xBA;
    }
    if (code == 0xD7 || code == 0xF7) {
        return 0;
    }

    return !((code >= 0x2000 && code <= 0x206F) ||
             (code >= 0x3000 && code <= 0x303F));
}


static int
in_ranges(const struct re_set *set, uint32_t code)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        if (code >= set->ranges[i].lo && code <= set->ranges[i].hi) {
            return 1;
        }
    }

    return 0;
}


static int
set_matches(const struct re_set *set, uint32_t code, int fold)
{
    int hit = in_ranges(set, code);

    if (hit == 0 && fold != 0) {
        hit = in_ranges(set, re_lower(code)) != 0 ||
            in_ranges(set, re_upper(code)) != 0;
    }

    return hit != set->negate;
}


static uint64_t
memo_hash(size_t pc, struct re_pos pos)
{
    uint64_t h = pc * 0x9E3779B97F4A7C15ull;

    h ^= pos.line * 0xC2B2AE3D27D4EB4Full;
    h ^= pos.offset * 0x165667B19E3779F9ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;

    return h;
}


static int
memo_grow(struct matcher *m)
{
    size_t capacity = m->memo_capacity == 0 ? 1024 : m->memo_capacity * 2;
    struct memo_entry *table;
    size_t i;

    if (capacity > MEMO_MAX) {
        return -1;
    }
    table = calloc(capacity, sizeof *table);
    if (table == NULL) {
        return -1;
    }
    for (i = 0; i < m->memo_capacity; i++) {
        const struct memo_entry *old = &m->memo[i];
        struct re_pos pos;
        size_t slot;

        if (old->generation != m->generation) {
            continue;
        }
        pos.line = old->line;
        pos.offset = old->offset;
        slot = memo_hash(old->pc, pos) & (capacity - 1);
        while (table[slot].generation == m->generation) {
            slot = (slot + 1) & (capacity - 1);
        }
        table[slot] = *old;
    }
    free(m->memo);
    m->memo = table;
    m->memo_capacity = capacity;

    return 0;
}


static void
memo_clear(struct matcher *m)
{
    m->generation++;
    m->memo_count = 0;
}


/* Note a branch point.  Returns 1 if it was seen before (since the memory
 * was last cleared), 0 if it is new, and -1 if the table is full. */
static int
memo_seen(struct matcher *m, const struct re_inst *inst, size_t pc,
          struct re_pos pos)
{
    size_t slot;

    if (m->use_bits != 0) {
        size_t bit = inst->ordinal * m->stride + pos.offset;
        uint64_t mask = 1;

        mask <<= bit % 64;

        if ((m->bits[bit / 64] & mask) != 0) {
            return 1;
        }
        m->bits[bit / 64] |= mask;

        return 0;
    }

    if ((m->memo_count + 1) * 2 > m->memo_capacity && memo_grow(m) != 0) {
        /* The table is full: forget it all.  Only the pruning is lost; the
         * step limit still ends a run which would never end. */
        if (m->memo_capacity == 0) {
            return -1;
        }
        memo_clear(m);
    }
    slot = memo_hash(pc, pos) & (m->memo_capacity - 1);
    while (m->memo[slot].generation == m->generation) {
        if (m->memo[slot].pc == pc && m->memo[slot].line == pos.line &&
            m->memo[slot].offset == pos.offset) {
            return 1;
        }
        slot = (slot + 1) & (m->memo_capacity - 1);
    }
    m->memo[slot].pc = pc;
    m->memo[slot].line = pos.line;
    m->memo[slot].offset = pos.offset;
    m->memo[slot].generation = m->generation;
    m->memo_count++;

    return 0;
}


static int
push_frame(struct matcher *m, size_t pc, struct re_pos pos, int restore)
{
    if (m->stack_count == m->stack_capacity) {
        size_t capacity = m->stack_capacity == 0 ? 256 :
            m->stack_capacity * 2;
        struct frame *grown = realloc(m->stack, capacity * sizeof *grown);

        if (grown == NULL) {
            return -1;
        }
        m->stack = grown;
        m->stack_capacity = capacity;
    }
    m->stack[m->stack_count].pc = pc;
    m->stack[m->stack_count].pos = pos;
    m->stack[m->stack_count].restore = restore;
    m->stack_count++;

    return 0;
}


/* Run the program from a start.  Returns 1 for a match (its end is set), 0
 * for none, and -1 if the step limit or the memory was used up. */
static int
run(struct matcher *m, struct re_pos start, struct re_pos *end)
{
    const struct re_inst *program = m->pattern->program;
    int fold = m->pattern->options.fold;
    struct re_pos pos = start;
    size_t pc = 0;
    size_t i;

    for (i = 0; i < SLOTS; i++) {
        m->slots[i].line = NONE;
        m->slots[i].offset = 0;
    }
    m->stack_count = 0;
    for (;;) {
        const struct re_inst *inst = &program[pc];
        int ok = 1;
        uint32_t code;
        struct re_pos next;

        if (++m->steps > m->allowed) {
            return -1;
        }
        switch (inst->op) {
        case OP_CHAR:
            ok = step_char(m, pos, &code, &next) != 0 &&
                (fold != 0 ? re_lower(code) : code) == inst->code;
            if (ok != 0) {
                pos = next;
                pc++;
            }
            break;
        case OP_ANY:
            ok = step_char(m, pos, &code, &next) != 0 &&
                (code != NEWLINE || m->pattern->options.dot_newline != 0);
            if (ok != 0) {
                pos = next;
                pc++;
            }
            break;
        case OP_SET:
            ok = step_char(m, pos, &code, &next) != 0 &&
                set_matches(&m->pattern->sets[inst->x], code, fold);
            if (ok != 0) {
                pos = next;
                pc++;
            }
            break;
        case OP_NL:
            ok = step_char(m, pos, &code, &next) != 0 && code == NEWLINE;
            if (ok != 0) {
                pos = next;
                pc++;
            }
            break;
        case OP_BOL:
            ok = pos.line < m->text->lines && pos.offset == 0;
            pc++;
            break;
        case OP_EOL:
            if (pos.line < m->text->lines) {
                size_t length;

                m->text->line(m->text->context, pos.line, &length);
                ok = pos.offset == length;
            } else {
                ok = 0;
            }
            pc++;
            break;
        case OP_SPLIT:
            {
                int seen = memo_seen(m, inst, pc, pos);

                if (seen < 0) {
                    return -1;
                }
                if (seen == 1) {
                    ok = 0;
                } else if (push_frame(m, inst->y, pos, 0) != 0) {
                    return -1;
                } else {
                    pc = inst->x;
                }
            }
            break;
        case OP_JMP:
            pc = inst->x;
            break;
        case OP_SAVE:
            if (push_frame(m, inst->x, m->slots[inst->x], 1) != 0) {
                return -1;
            }
            m->slots[inst->x] = pos;
            pc++;
            break;
        case OP_CURSOR:
            if (push_frame(m, CURSOR_SLOT, m->slots[CURSOR_SLOT], 1) != 0) {
                return -1;
            }
            m->slots[CURSOR_SLOT] = pos;
            pc++;
            break;
        case OP_WORDB:
        case OP_NWORDB:
            {
                uint32_t before = NEWLINE;
                uint32_t after = NEWLINE;
                int is_before = prev_char(m, pos, &before) != 0 &&
                    word_code(before);
                int is_after = step_char(m, pos, &after, &next) != 0 &&
                    word_code(after);

                ok = (is_before != is_after) == (inst->op == OP_WORDB);
                pc++;
            }
            break;
        case OP_WSTART:
            {
                uint32_t before = NEWLINE;
                int word_after = step_char(m, pos, &code, &next) != 0 &&
                    word_code(code) != 0;
                int word_before = prev_char(m, pos, &before) != 0 &&
                    word_code(before) != 0;

                ok = word_after == 0 || word_before == 0;
                pc++;
            }
            break;
        case OP_WEND:
            {
                uint32_t before = NEWLINE;
                int word_before = prev_char(m, pos, &before) != 0 &&
                    word_code(before) != 0;
                int word_after = step_char(m, pos, &code, &next) != 0 &&
                    word_code(code) != 0;

                ok = word_before == 0 || word_after == 0;
                pc++;
            }
            break;
        case OP_MATCH:
            *end = pos;

            return 1;
        default:
            break;
        }
        while (ok == 0) {
            if (m->stack_count == 0) {
                return 0;
            }
            m->stack_count--;
            if (m->stack[m->stack_count].restore) {
                m->slots[m->stack[m->stack_count].pc] =
                    m->stack[m->stack_count].pos;
            } else {
                pc = m->stack[m->stack_count].pc;
                pos = m->stack[m->stack_count].pos;
                ok = 1;
            }
        }
    }
}


/* Count the characters between two positions. */
static size_t
count_chars(const struct matcher *m, struct re_pos from, struct re_pos to)
{
    size_t count = 0;

    while (from.line != to.line || from.offset != to.offset) {
        uint32_t code;
        struct re_pos next;

        if (step_char(m, from, &code, &next) == 0) {
            break;
        }
        from = next;
        count++;
    }

    return count;
}


static void
fill_match(const struct matcher *m, struct re_pos start, struct re_pos end,
           struct re_match *match)
{
    const struct re_pattern *p = m->pattern;
    size_t i;

    memset(match, 0, sizeof *match);
    match->start = start;
    match->end = end;
    match->length = count_chars(m, start, end);
    for (i = 0; i < RE_TAGS; i++) {
        if (m->slots[2 * i].line != NONE && m->slots[2 * i + 1].line != NONE) {
            match->tags[i].set = 1;
            match->tags[i].start = m->slots[2 * i];
            match->tags[i].end = m->slots[2 * i + 1];
        }
    }
    if (p->syntax != RE_BRIEF) {
        match->tags[0].set = 1;
        match->tags[0].start = start;
        match->tags[0].end = end;
    }
    if (m->slots[CURSOR_SLOT].line != NONE) {
        match->has_cursor = 1;
        match->cursor = m->slots[CURSOR_SLOT];
    }
}


/* The start of the character which ends at "offset" (not below "low"). */
static size_t
char_before(const char *bytes, size_t offset, size_t low)
{
    size_t k = offset - 1;
    uint32_t code;
    size_t n;

    while (k > low && offset - k < 4 &&
           is_continuation(conv_byte(bytes[k])) != 0) {
        k--;
    }
    n = re_decode(bytes, offset, k, &code);
    if (k + n == offset) {
        return k;
    }

    return offset - 1;
}


static int
first_matches(const struct re_pattern *p, char byte)
{
    unsigned char unsigned_byte = conv_byte(byte);
    uint32_t code = unsigned_byte;

    if (p->options.fold != 0) {
        code = re_lower(code);
    }

    return code == p->first_code;
}


/* Get ready for a line: the table of the branch points seen. */
static void
prepare_line(struct matcher *m, size_t length)
{
    const struct re_pattern *p = m->pattern;
    size_t total = p->split_count * (length + 1);

    m->allowed += STEPS_PER_BYTE * (length + 1);
    m->use_bits = 0;
    if (p->single_line != 0 && total <= BITS_MAX && total > 0) {
        size_t words = (total + 63) / 64;

        if (words > m->bits_capacity) {
            uint64_t *grown = realloc(m->bits, words * sizeof *grown);

            if (grown == NULL) {
                memo_clear(m);

                return;
            }
            m->bits = grown;
            m->bits_capacity = words;
        }
        memset(m->bits, 0, words * sizeof *m->bits);
        m->stride = length + 1;
        m->use_bits = 1;

        return;
    }
    memo_clear(m);
}


/* Try the starts of the lines in order.  Returns RE_FOUND, RE_NOMATCH or
 * RE_LIMIT. */
static enum re_status
exec_program(struct matcher *m, struct re_pos from, int backward,
             struct re_match *match)
{
    const struct re_pattern *p = m->pattern;
    size_t lines = m->text->lines;
    size_t line;
    size_t last_line = m->region.last.line;

    m->generation = 1;
    if (lines == 0) {
        return RE_NOMATCH;
    }
    if (last_line >= lines) {
        last_line = lines - 1;
    }
    if (backward != 0) {
        if (from.line > last_line) {
            size_t length;

            from.line = last_line;
            m->text->line(m->text->context, from.line, &length);
            from.offset = length;
        }
        line = from.line;
    } else {
        line = from.line;
        if (from.line > last_line) {
            return RE_NOMATCH;
        }
    }
    for (;;) {
        const char *bytes;
        size_t length;
        size_t low;
        size_t high;
        size_t offset;

        if (line_span(m, line, &bytes, &length, &low, &high) != 0) {
            prepare_line(m, length);
            if (backward != 0) {
                offset = line == from.line && from.offset < high ?
                    from.offset : high;
            } else {
                offset = line == from.line && from.offset > low ?
                    from.offset : low;
            }
            while (offset >= low && offset <= high) {
                int result;
                struct re_pos start;
                struct re_pos end;

                if (p->has_first != 0 &&
                    (offset >= high || first_matches(p, bytes[offset]) == 0)) {
                    result = 0;
                } else {
                    start.line = line;
                    start.offset = offset;
                    result = run(m, start, &end);
                    if (result < 0) {
                        return RE_LIMIT;
                    }
                    if (result == 1) {
                        fill_match(m, start, end, match);
                        return RE_FOUND;
                    }
                }
                if (backward != 0) {
                    if (offset <= low) {
                        break;
                    }
                    offset = char_before(bytes, offset, low);
                } else {
                    uint32_t code;

                    if (offset >= high) {
                        break;
                    }
                    offset += re_decode(bytes, length, offset, &code);
                }
            }
        }
        if (backward != 0) {
            if (line == m->region.first.line || line == 0) {
                break;
            }
            line--;
        } else {
            if (line >= last_line) {
                break;
            }
            line++;
        }
    }

    return RE_NOMATCH;
}


/* The line folded into the buffer of the matcher: every character has its
 * lower case, and the length is the same. */
static const char *
fold_line(struct matcher *m, const char *bytes, size_t length)
{
    size_t offset = 0;

    if (length > m->fold_capacity) {
        char *grown = realloc(m->fold_buffer, length);

        if (grown == NULL) {
            return NULL;
        }
        m->fold_buffer = grown;
        m->fold_capacity = length;
    }
    while (offset < length) {
        uint32_t code;
        size_t n = re_decode(bytes, length, offset, &code);
        unsigned char encoded[4];

        if (code < INVALID_BASE && re_encode(re_lower(code), encoded) == n) {
            memcpy(m->fold_buffer + offset, encoded, n);
        } else {
            memcpy(m->fold_buffer + offset, bytes + offset, n);
        }
        offset += n;
    }

    return m->fold_buffer;
}


/* The plain search: the scan of each line with the table of the pattern. */
static enum re_status
exec_literal(struct matcher *m, struct re_pos from, int backward,
             struct re_match *match)
{
    const struct re_pattern *p = m->pattern;
    size_t lines = m->text->lines;
    size_t last_line = m->region.last.line;
    size_t line;

    if (lines == 0) {
        return RE_NOMATCH;
    }
    if (last_line >= lines) {
        last_line = lines - 1;
    }
    if (backward != 0) {
        if (from.line > last_line) {
            size_t length;

            from.line = last_line;
            m->text->line(m->text->context, from.line, &length);
            from.offset = length;
        }
    } else if (from.line > last_line) {
        return RE_NOMATCH;
    }
    line = from.line;
    for (;;) {
        const char *bytes;
        const char *hay;
        size_t length;
        size_t low;
        size_t high;

        if (line_span(m, line, &bytes, &length, &low, &high) != 0 &&
            high - low >= p->byte_count) {
            size_t k = 0;
            size_t i;
            size_t first = low;
            size_t limit = high;
            size_t found = NONE;

            hay = p->options.fold != 0 ? fold_line(m, bytes, length) : bytes;
            if (hay == NULL) {
                return RE_LIMIT;
            }
            if (backward == 0 && line == from.line && from.offset > low) {
                first = from.offset;
            }
            if (backward != 0 && line == from.line && from.offset < high &&
                from.offset + p->byte_count < high) {
                limit = from.offset + p->byte_count;
            }
            for (i = first; i < limit; i++) {
                while (k > 0 && hay[i] != p->bytes[k]) {
                    k = p->failure[k - 1];
                }
                if (hay[i] == p->bytes[k]) {
                    k++;
                }
                if (k == p->byte_count) {
                    found = i + 1 - p->byte_count;
                    if (backward == 0) {
                        break;
                    }
                    k = p->failure[k - 1];
                }
            }
            if (found != NONE) {
                struct re_pos start;
                struct re_pos end;

                start.line = line;
                start.offset = found;
                end.line = line;
                end.offset = found + p->byte_count;
                memset(match, 0, sizeof *match);
                match->start = start;
                match->end = end;
                match->length = p->char_count;
                match->tags[0].set = 1;
                match->tags[0].start = start;
                match->tags[0].end = end;

                return RE_FOUND;
            }
        }
        if (backward != 0) {
            if (line == m->region.first.line || line == 0) {
                break;
            }
            line--;
        } else {
            if (line >= last_line) {
                break;
            }
            line++;
        }
    }

    return RE_NOMATCH;
}


unsigned long
re_last_steps(void)
{
    return last_steps;
}


enum re_status
re_exec(const struct re_pattern *pattern, const struct re_text *text,
        const struct re_region *region, struct re_pos from, int backward,
        struct re_match *match)
{
    struct matcher m;
    enum re_status status;

    memset(&m, 0, sizeof m);
    m.pattern = pattern;
    m.text = text;
    m.region = *region;
    m.allowed = pattern->options.step_limit == 0 ? RE_DEFAULT_STEPS :
        pattern->options.step_limit;
    if (pattern->literal != 0) {
        status = exec_literal(&m, from, backward, match);
    } else {
        status = exec_program(&m, from, backward, match);
    }
    last_steps = m.steps;
    matcher_free(&m);

    return status;
}
