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
 * Primitives on strings and lists: patterns (string_match, string_replace),
 * sorting and slicing of lists, and bytes as hexadecimal text.  See
 * docs/MACRO-REDESIGN.txt sections 8.1, 8.2 and 8.5.  The patterns are those
 * of the pattern engine of the editor (pattern.h).
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "conv.h"
#include "pattern.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The most lines of a subject of string_match (it is split at newlines). */
#define SUBJECT_LINES 65536

/* Added to the syntax of string_match and string_replace: the subject is one
 * line, and a line feed in it is an ordinary character. */
#define SYNTAX_ONE_LINE 16
#define SYNTAX_MASK 15


/* The subject as the text of the pattern engine. */
struct subject {
    const char *text;
    size_t length;
    size_t *start;              /* The offset of the start of each line. */
    size_t lines;
};


static const char *
subject_line(void *context, size_t index, size_t *length)
{
    const struct subject *s = context;
    size_t begin = s->start[index];
    size_t end = index + 1 < s->lines ? s->start[index + 1] - 1 : s->length;

    *length = end - begin;

    return s->text + begin;
}


static int
subject_has_end(void *context, size_t index)
{
    const struct subject *s = context;

    return index + 1 < s->lines;
}


/* Split the text at newlines; returns nonzero if memory is short or there
 * are too many lines. */
static int
subject_make(struct subject *s, const char *text, int one_line)
{
    size_t i;
    size_t capacity = 16;

    s->text = text;
    s->length = strlen(text);
    s->lines = 1;
    s->start = malloc(capacity * sizeof *s->start);
    if (s->start == NULL) {
        return 1;
    }
    s->start[0] = 0;
    for (i = 0; i < s->length && one_line == 0; i++) {
        if (text[i] == '\n') {
            if (s->lines == capacity) {
                size_t *bigger;

                capacity *= 2;
                bigger = realloc(s->start, capacity * sizeof *s->start);
                if (bigger == NULL || s->lines >= SUBJECT_LINES) {
                    if (bigger != NULL) {
                        s->start = bigger;
                    }

                    return 1;
                }
                s->start = bigger;
            }
            s->start[s->lines] = i + 1;
            s->lines++;
        }
    }

    return 0;
}


static size_t
subject_offset(const struct subject *s, struct re_pos pos)
{
    return s->start[pos.line] + pos.offset;
}


void
macro_strings_free(struct macro_core *core)
{
    size_t i;

    for (i = 0; i < CORE_PATTERNS; i++) {
        if (core->pattern[i].pattern != NULL) {
            re_free(core->pattern[i].pattern);
            core->pattern[i].pattern = NULL;
        }
        free(core->pattern[i].text);
        core->pattern[i].text = NULL;
    }
    core->pattern_next = 0;
}


/* The compiled pattern, from the cache of the core when it is the same as
 * the last one.  Fails the macro for a bad pattern. */
static struct re_pattern *
get_pattern(struct macro_call *call, struct macro_core *core,
            const char *text, int64_t syntax_flags)
{
    int64_t syntax = syntax_flags & SYNTAX_MASK;
    int one_line = (syntax_flags & SYNTAX_ONE_LINE) != 0;
    struct re_options options;
    struct re_error error;
    struct re_pattern *pattern;
    struct core_pattern *slot;
    size_t i;
    char *copy;

    if (syntax < 0 || syntax > 2) {
        macro_fail(call, "the syntax of a pattern is 0 (editor), 1 (posix) "
                   "or 2 (literal), not %" PRId64, syntax);

        return NULL;
    }
    for (i = 0; i < CORE_PATTERNS; i++) {
        if (core->pattern[i].pattern != NULL &&
            core->pattern[i].syntax == conv_int(syntax_flags) &&
            strcmp(core->pattern[i].text, text) == 0) {
            return core->pattern[i].pattern;
        }
    }
    memset(&options, 0, sizeof options);
    options.dot_newline = one_line;
    options.syntax = syntax == 0 ? RE_BRIEF : syntax == 1 ? RE_POSIX :
        RE_LITERAL;
    pattern = re_compile(text, strlen(text), &options, &error);
    if (pattern == NULL) {
        macro_fail(call, "bad pattern: %s (at %zu)", error.message,
                   error.position);

        return NULL;
    }
    copy = malloc(strlen(text) + 1);
    if (copy == NULL) {
        re_free(pattern);
        macro_fail(call, "out of memory");

        return NULL;
    }
    strcpy(copy, text);
    slot = &core->pattern[core->pattern_next];
    core->pattern_next = (core->pattern_next + 1) % CORE_PATTERNS;
    if (slot->pattern != NULL) {
        re_free(slot->pattern);
    }
    free(slot->text);
    slot->pattern = pattern;
    slot->text = copy;
    slot->syntax = conv_int(syntax_flags);

    return pattern;
}


/* Find a match from the byte offset "from" of the subject. */
static enum re_status
find(const struct re_pattern *pattern, struct subject *s, size_t from,
     struct re_match *match)
{
    struct re_text text;
    struct re_region region;
    struct re_pos at;
    size_t line = 0;

    memset(&text, 0, sizeof text);
    text.context = s;
    text.lines = s->lines;
    text.line = subject_line;
    text.has_end = subject_has_end;
    while (line + 1 < s->lines && s->start[line + 1] <= from) {
        line++;
    }
    at.line = line;
    at.offset = from - s->start[line];
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = s->lines;
    region.last.offset = 0;

    return re_exec(pattern, &text, &region, at, 0, match);
}


/* The text between two positions of the subject, as a list item. */
static int
add_range(struct macro_value *list, const struct subject *s,
          struct re_pos from, struct re_pos to, int present)
{
    struct macro_value item;
    int rc;

    memset(&item, 0, sizeof item);
    if (present != 0) {
        size_t begin = subject_offset(s, from);
        size_t end = subject_offset(s, to);

        rc = macro_value_set_string_n(&item, s->text + begin,
                                      end >= begin ? end - begin : 0);
    } else {
        rc = macro_value_set_string_n(&item, "", 0);
    }
    if (rc == 0) {
        rc = macro_list_append(list->list, &item);
    }
    macro_value_clear(&item);

    return rc;
}


/* The first tag which is a group: 1 for the posix syntax. */
static size_t
first_group(int64_t syntax)
{
    return syntax == 1 ? 1 : 0;
}


/* Put the whole match and the groups into a new list. */
static int
make_captures(struct macro_value *list, const struct re_pattern *pattern,
              const struct subject *s, const struct re_match *match,
              int64_t syntax)
{
    size_t i;
    size_t count = re_tag_count(pattern);

    memset(list, 0, sizeof *list);
    if (macro_value_set_list(list) != 0) {
        return 1;
    }
    if (add_range(list, s, match->start, match->end, 1) != 0) {
        macro_value_clear(list);

        return 1;
    }
    if (syntax == 2) {
        return 0;
    }
    for (i = first_group(syntax); i < count && i < RE_TAGS; i++) {
        if (add_range(list, s, match->tags[i].start, match->tags[i].end,
                      match->tags[i].set) != 0) {
            macro_value_clear(list);

            return 1;
        }
    }

    return 0;
}


/* string_match (subject, pattern, syntax, start, captures) */
static int
prim_string_match(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *text = macro_arg_string(call, 0);
    int64_t start = macro_arg_int(call, 3);
    int64_t syntax_flags = macro_arg_int(call, 2);
    int one_line = (syntax_flags & SYNTAX_ONE_LINE) != 0;
    int64_t syntax = syntax_flags & SYNTAX_MASK;
    struct re_pattern *pattern;
    struct subject s;
    struct re_match match;
    struct macro_value captures;
    enum re_status status;
    int rc;

    if (core == NULL) {
        return 1;
    }
    pattern = get_pattern(call, core, macro_arg_string(call, 1), syntax_flags);
    if (pattern == NULL) {
        return 1;
    }
    if (start < 1 || conv_size(start) > strlen(text) + 1) {
        memset(&captures, 0, sizeof captures);
        if (macro_value_set_list(&captures) != 0) {
            return macro_fail(call, "out of memory");
        }
        rc = macro_out_value(call, 4, &captures);
        macro_value_clear(&captures);
        if (rc != 0) {
            return 1;
        }

        return macro_return_int(call, 0);
    }
    if (subject_make(&s, text, one_line) != 0) {
        free(s.start);

        return macro_fail(call, "string_match: out of memory or too many "
                          "lines");
    }
    status = find(pattern, &s, conv_size(start) - 1, &match);
    if (status == RE_LIMIT) {
        free(s.start);

        return macro_fail(call, "string_match: the pattern needs too many "
                          "steps");
    }
    if (status == RE_NOMATCH) {
        memset(&captures, 0, sizeof captures);
        rc = macro_value_set_list(&captures);
        free(s.start);
        if (rc != 0) {
            return macro_fail(call, "out of memory");
        }
        rc = macro_out_value(call, 4, &captures);
        macro_value_clear(&captures);
        if (rc != 0) {
            return 1;
        }

        return macro_return_int(call, 0);
    }
    rc = make_captures(&captures, pattern, &s, &match, syntax);
    if (rc != 0) {
        free(s.start);

        return macro_fail(call, "out of memory");
    }
    rc = macro_out_value(call, 4, &captures);
    macro_value_clear(&captures);
    if (rc == 0) {
        rc = macro_return_int(call, conv_i64(subject_offset(&s, match.start) +
                                             1));
    }
    free(s.start);

    return rc;
}


/* Append the replacement text, with \0 to \9 replaced by the captures. */
static int
add_replacement(struct macro_value *out, const char *replacement,
                const struct macro_value *captures, int literal)
{
    size_t i;

    if (literal != 0) {
        return macro_string_append(out, replacement, strlen(replacement));
    }
    for (i = 0; replacement[i] != '\0'; i++) {
        if (replacement[i] == '\\' && replacement[i + 1] >= '0' &&
            replacement[i + 1] <= '9') {
            size_t n = conv_size(replacement[i + 1] - '0');

            if (n < captures->list->count &&
                macro_string_append(out, captures->list->items[n].s,
                                    strlen(captures->list->items[n].s)) != 0) {
                return 1;
            }
            i++;
        } else if (replacement[i] == '\\' && replacement[i + 1] == '\\') {
            if (macro_string_append(out, "\\", 1) != 0) {
                return 1;
            }
            i++;
        } else if (macro_string_append(out, replacement + i, 1) != 0) {
            return 1;
        }
    }

    return 0;
}


/* string_replace (subject, pattern, replacement, syntax, all) */
static int
prim_string_replace(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    const char *text = macro_arg_string(call, 0);
    const char *replacement = macro_arg_string(call, 2);
    int64_t syntax_flags = macro_arg_int(call, 3);
    int one_line = (syntax_flags & SYNTAX_ONE_LINE) != 0;
    int64_t syntax = syntax_flags & SYNTAX_MASK;
    int all = macro_arg_int(call, 4) != 0;
    struct re_pattern *pattern;
    struct subject s;
    struct macro_value out;
    size_t at = 0;
    size_t done = 0;
    int rc = 0;

    if (core == NULL) {
        return 1;
    }
    pattern = get_pattern(call, core, macro_arg_string(call, 1),
                          syntax_flags);
    if (pattern == NULL) {
        return 1;
    }
    if (subject_make(&s, text, one_line) != 0) {
        free(s.start);

        return macro_fail(call, "string_replace: out of memory or too many "
                          "lines");
    }
    memset(&out, 0, sizeof out);
    if (macro_value_set_string(&out, "") != 0) {
        free(s.start);

        return macro_fail(call, "out of memory");
    }
    while (at <= s.length && (all != 0 || done == 0)) {
        struct re_match match;
        struct macro_value captures;
        enum re_status status = find(pattern, &s, at, &match);
        size_t begin;
        size_t end;

        if (status == RE_LIMIT) {
            rc = macro_fail(call, "string_replace: the pattern needs too "
                            "many steps");
            break;
        }
        if (status != RE_FOUND) {
            break;
        }
        begin = subject_offset(&s, match.start);
        end = subject_offset(&s, match.end);
        if (make_captures(&captures, pattern, &s, &match, syntax) != 0) {
            rc = macro_fail(call, "out of memory");
            break;
        }
        if (macro_string_append(&out, text + at, begin - at) != 0 ||
            add_replacement(&out, replacement, &captures, syntax == 2) != 0) {
            macro_value_clear(&captures);
            rc = macro_fail(call, "out of memory");
            break;
        }
        macro_value_clear(&captures);
        done++;
        if (end == begin) {
            if (begin < s.length &&
                macro_string_append(&out, text + begin, 1) != 0) {
                rc = macro_fail(call, "out of memory");
                break;
            }
            at = begin + 1;
        } else {
            at = end;
        }
    }
    if (rc == 0 && at < s.length &&
        macro_string_append(&out, text + at, s.length - at) != 0) {
        rc = macro_fail(call, "out of memory");
    }
    if (rc == 0) {
        rc = macro_return_value(call, &out);
    }
    macro_value_clear(&out);
    free(s.start);

    return rc;
}


/* Lists. */

#define SORT_NUMBERS 1
#define SORT_DESCENDING 2
#define SORT_NO_CASE 4
#define SORT_FIELD 8


/* The text which an item sorts by. */
static const char *
item_text(const struct macro_value *item, char *buffer, size_t size,
          int by_field)
{
    const char *text = buffer;

    if (item->type == MACRO_INT) {
        snprintf(buffer, size, "%" PRId64, item->i);
    } else if (item->type == MACRO_BOOL) {
        snprintf(buffer, size, "%s", item->i != 0 ? "true" : "false");
    } else {
        text = item->s;
    }
    if (by_field != 0) {
        const char *tab = strchr(text, '\t');

        text = tab != NULL ? tab + 1 : "";
    }

    return text;
}


/* Compare two items by the flags; the result is below zero, zero or above. */
static int
compare(const struct macro_value *a, const struct macro_value *b, int flags)
{
    char buffer_a[32];
    char buffer_b[32];
    const char *x = item_text(a, buffer_a, sizeof buffer_a,
                              (flags & SORT_FIELD) != 0);
    const char *y = item_text(b, buffer_b, sizeof buffer_b,
                              (flags & SORT_FIELD) != 0);
    int order;

    if ((flags & SORT_NUMBERS) != 0) {
        long long u = strtoll(x, NULL, 10);
        long long v = strtoll(y, NULL, 10);

        order = u < v ? -1 : u > v ? 1 : 0;
    } else if ((flags & SORT_NO_CASE) != 0) {
        order = strcasecmp(x, y);
    } else {
        order = strcmp(x, y);
    }

    return (flags & SORT_DESCENDING) != 0 ? -order : order;
}


/* A stable merge sort of the items of a list. */
static int
merge_sort(struct macro_value *items, size_t count, int flags)
{
    struct macro_value *work;
    size_t width;

    if (count < 2) {
        return 0;
    }
    work = malloc(count * sizeof *work);
    if (work == NULL) {
        return 1;
    }
    for (width = 1; width < count; width *= 2) {
        size_t i;

        for (i = 0; i < count; i += 2 * width) {
            size_t mid = i + width < count ? i + width : count;
            size_t end = i + 2 * width < count ? i + 2 * width : count;
            size_t a = i;
            size_t b = mid;
            size_t k = i;

            while (a < mid && b < end) {
                if (compare(&items[b], &items[a], flags) < 0) {
                    work[k] = items[b];
                    b++;
                } else {
                    work[k] = items[a];
                    a++;
                }
                k++;
            }
            while (a < mid) {
                work[k] = items[a];
                a++;
                k++;
            }
            while (b < end) {
                work[k] = items[b];
                b++;
                k++;
            }
        }
        memcpy(items, work, count * sizeof *items);
    }
    free(work);

    return 0;
}


/* list_sort (list, flags) */
static int
prim_list_sort(struct macro_call *call)
{
    struct macro_list *list;
    int64_t flags = macro_arg_int(call, 1);

    if (flags < 0 || flags > 15) {
        return macro_fail(call, "list_sort: bad flags %" PRId64, flags);
    }
    if (macro_out_list_open(call, 0, &list) != 0 || list == NULL) {
        return list == NULL ? 0 : 1;
    }
    if (merge_sort(list->items, list->count, conv_int(flags)) != 0) {
        return macro_fail(call, "out of memory");
    }

    return 0;
}


/* A set of the items seen, for list_unique: open addressing over the keys
 * "i" and number, or "s" and text. */
static size_t
item_hash(const struct macro_value *item)
{
    size_t hash = item->type != MACRO_STRING ? 7u : 13u;
    size_t i;

    if (item->type != MACRO_STRING) {
        uint64_t bits = macro_int_bits(item->i);

        for (i = 0; i < 8; i++) {
            hash = hash * 16777619u + conv_size(bits & 255u);
            bits >>= 8;
        }
    } else {
        for (i = 0; item->s[i] != '\0'; i++) {
            hash = hash * 16777619u + conv_size(conv_uchar(item->s[i]));
        }
    }

    return hash;
}


static int
item_equal(const struct macro_value *a, const struct macro_value *b)
{
    if (a->type != b->type) {
        return 0;
    }

    return a->type != MACRO_STRING ? a->i == b->i : strcmp(a->s, b->s) == 0;
}


/* list_unique (list): remove every later duplicate. */
static int
prim_list_unique(struct macro_call *call)
{
    struct macro_list *list;
    size_t *table;
    size_t size = 16;
    size_t kept = 0;
    size_t i;

    if (macro_out_list_open(call, 0, &list) != 0 || list == NULL) {
        return list == NULL ? 0 : 1;
    }
    while (size < list->count * 2) {
        size *= 2;
    }
    table = calloc(size, sizeof *table);
    if (table == NULL) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i < list->count; i++) {
        size_t at = item_hash(&list->items[i]) % size;
        int seen = 0;

        while (table[at] != 0) {
            if (item_equal(&list->items[table[at] - 1], &list->items[i])) {
                seen = 1;
                break;
            }
            at = (at + 1) % size;
        }
        if (seen != 0) {
            macro_value_clear(&list->items[i]);
            continue;
        }
        list->items[kept] = list->items[i];
        table[at] = kept + 1;
        kept++;
    }
    for (i = kept; i < list->count; i++) {
        memset(&list->items[i], 0, sizeof list->items[i]);
    }
    list->count = kept;
    free(table);

    return 0;
}


/* list_slice (list, first, count): a new list of count items from first. */
static int
prim_list_slice(struct macro_call *call)
{
    const struct macro_list *list = macro_arg_list(call, 0);
    int64_t first = macro_arg_int(call, 1);
    int64_t count = macro_arg_int(call, 2);
    struct macro_value out;
    size_t i;
    size_t from;
    int rc = 0;

    if (first < 1 || count < 0) {
        return macro_fail(call, "list_slice: first is from 1, count from 0");
    }
    memset(&out, 0, sizeof out);
    if (macro_value_set_list(&out) != 0) {
        return macro_fail(call, "out of memory");
    }
    from = conv_size(first) - 1;
    for (i = 0; i < conv_size(count) && from + i < list->count && rc == 0;
         i++) {
        rc = macro_list_append(out.list, &list->items[from + i]);
    }
    if (rc == 0) {
        rc = macro_return_value(call, &out);
    } else {
        macro_fail(call, "out of memory");
    }
    macro_value_clear(&out);

    return rc;
}


/* Bytes as hexadecimal text. */

static int
prim_bytes_to_hex(struct macro_call *call)
{
    const char *text = macro_arg_string(call, 0);
    char *hex = core_hex_encode(text, strlen(text));
    int rc;

    if (hex == NULL) {
        return macro_fail(call, "out of memory");
    }
    rc = macro_return_string(call, hex);
    free(hex);

    return rc;
}


static int
prim_hex_to_bytes(struct macro_call *call)
{
    char *bytes;
    size_t length;
    int rc = core_hex_decode(macro_arg_string(call, 0), &bytes, &length);

    if (rc == 1) {
        return macro_fail(call, "hex_to_bytes: not hexadecimal text");
    }
    if (rc != 0) {
        return macro_fail(call, "out of memory");
    }
    if (strlen(bytes) != length) {
        free(bytes);

        return macro_fail(call, "hex_to_bytes: the bytes hold a zero byte");
    }
    rc = macro_return_string(call, bytes);
    free(bytes);

    return rc;
}


static int
prim_hex_decode_ok(struct macro_call *call)
{
    char *bytes;
    size_t length;
    int rc = core_hex_decode(macro_arg_string(call, 0), &bytes, &length);
    int ok = rc == 0 && strlen(bytes) == length;

    free(bytes);

    return macro_return_bool(call, ok);
}


/*
 * string_pattern (pattern, syntax): checks a pattern without matching it.
 * Returns the number of groups of the pattern, or minus one with the reason
 * in inq_core_error for a pattern which does not compile.
 */
static int
prim_string_pattern(struct macro_call *call)
{
    struct macro_core *core = macro_core_of(call);
    int64_t syntax_flags = macro_arg_int(call, 1);
    int64_t syntax = syntax_flags & SYNTAX_MASK;
    const char *text = macro_arg_string(call, 0);
    struct re_options options;
    struct re_error error;
    struct re_pattern *pattern;
    int64_t groups;

    if (core == NULL) {
        return 1;
    }
    if (syntax < 0 || syntax > 2) {
        return macro_fail(call, "the syntax of a pattern is 0 (editor), 1 "
                          "(posix) or 2 (literal), not %" PRId64, syntax);
    }
    memset(&options, 0, sizeof options);
    options.dot_newline = (syntax_flags & SYNTAX_ONE_LINE) != 0;
    options.syntax = syntax == 0 ? RE_BRIEF : syntax == 1 ? RE_POSIX :
        RE_LITERAL;
    pattern = re_compile(text, strlen(text), &options, &error);
    if (pattern == NULL) {
        macro_core_set_error(core, "%s (at %zu)", error.message,
                             error.position);

        return macro_return_int(call, -1);
    }
    groups = conv_i64(re_tag_count(pattern));
    re_free(pattern);
    if (syntax == 1 || syntax == 2) {
        groups--;
    }

    return macro_return_int(call, groups);
}


static const struct macro_primitive primitives[] = {
    { "string_match", "ssiiL", prim_string_match },
    { "string_pattern", "si", prim_string_pattern },
    { "string_replace", "sssii", prim_string_replace },
    { "list_sort", "Li", prim_list_sort },
    { "list_unique", "L", prim_list_unique },
    { "list_slice", "lii", prim_list_slice },
    { "bytes_to_hex", "s", prim_bytes_to_hex },
    { "hex_to_bytes", "s", prim_hex_to_bytes },
    { "hex_decode_ok", "s", prim_hex_decode_ok }
};


int
macro_strings_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
