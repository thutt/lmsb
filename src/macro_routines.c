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
 * The scan of the lines of a buffer by the rules of a language: the part of
 * the symbol list which a macro cannot do fast enough.  See macro_routines.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_routines.h"

#include "buffer.h"
#include "conv.h"
#include "lang.h"
#include "macro_edit.h"
#include "macro_lang.h"
#include "pattern.h"
#include "unused.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROUTINE_SETS 64
#define ROUTINE_SET_NAME 64
#define ROUTINE_RULES_MAX 32
#define ROUTINE_KIND_MAX 24
#define ROUTINE_NAME_MAX 120
#define ROUTINE_KINDS_MAX 8

#define MASK_COMMENT 1
#define MASK_STRING 2
#define MASK_CHARACTER 4

struct rule {
    char kind[ROUTINE_KIND_MAX];
    struct re_pattern *pattern;
};

/* The rules of one language, as the macro module routines gave them. */
struct rule_set {
    char name[ROUTINE_SET_NAME];
    int used;
    unsigned long tick;         /* When the set was last used. */
    struct rule rules[ROUTINE_RULES_MAX];
    size_t count;
    int mask;                   /* MASK_...: the roles the rules do not see. */
    char container[ROUTINE_KINDS_MAX][ROUTINE_KIND_MAX];
    size_t container_count;     /* Kinds whose next brace opens a scope. */
    char outside[ROUTINE_KINDS_MAX][ROUTINE_KIND_MAX];
    size_t outside_count;       /* Kinds found only outside bodies. */
};

static struct rule_set sets[ROUTINE_SETS];
static unsigned long clock_tick;

/* The line which a rule reads: the text, or the text with the masked parts
 * blanked. */
struct line_source {
    const char *text;
    size_t length;
};

/* The braces of the lines scanned so far: one byte for each open brace (1 is
 * a body of code, 0 a scope of declarations). */
struct scopes {
    unsigned char *stack;
    size_t depth;
    size_t capacity;
    size_t bodies;
    int pending;
};


static void
set_clear(struct rule_set *set)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        re_free(set->rules[i].pattern);
    }
    memset(set, 0, sizeof *set);
}


void
macro_routines_free(void)
{
    size_t i;

    for (i = 0; i < ROUTINE_SETS; i++) {
        set_clear(&sets[i]);
    }
    clock_tick = 0;
}


/* The set of a language, or NULL. */
static struct rule_set *
set_find(const char *name)
{
    size_t i;

    for (i = 0; i < ROUTINE_SETS; i++) {
        if (sets[i].used != 0 && strcmp(sets[i].name, name) == 0) {
            clock_tick++;
            sets[i].tick = clock_tick;

            return &sets[i];
        }
    }

    return NULL;
}


/* The set for a language which is to be filled: the one of the name, else a
 * free one, else the one which was used longest ago. */
static struct rule_set *
set_make(const char *name)
{
    struct rule_set *found = set_find(name);
    size_t i;

    if (found == NULL) {
        found = &sets[0];
        for (i = 0; i < ROUTINE_SETS; i++) {
            if (sets[i].used == 0) {
                found = &sets[i];

                break;
            }
            if (sets[i].tick < found->tick) {
                found = &sets[i];
            }
        }
    }
    set_clear(found);
    snprintf(found->name, sizeof found->name, "%s", name);
    found->used = 1;
    clock_tick++;
    found->tick = clock_tick;

    return found;
}


/* Copy the kinds of a list argument into a table of kinds. */
static void
take_kinds(char table[][ROUTINE_KIND_MAX], size_t *count,
           const struct macro_list *list)
{
    size_t i;

    *count = 0;
    for (i = 0; i < list->count && *count < ROUTINE_KINDS_MAX; i++) {
        if (list->items[i].type == MACRO_STRING &&
            strlen(list->items[i].s) < ROUTINE_KIND_MAX) {
            snprintf(table[*count], ROUTINE_KIND_MAX, "%s",
                     list->items[i].s);
            (*count)++;
        }
    }
}


/*
 * routine_rules_set (name, rules, options, container, outside, errors): make
 * the rules of the language "name" the rules for routine_scan_lines.  The
 * list "rules" has three items for each rule: its kind (a word), its regular
 * expression (the syntax POSIX of the pattern engine, the first group is the
 * name) and 1 when the case of letters does not matter.  "options" is the sum
 * of 1 (the rules do not see comments), 2 (strings), 4 (characters) and 8
 * (a name which follows an entry of the same kind and name is not listed;
 * the macros apply this one).  "container" and "outside" are lists of kinds:
 * the kinds whose entry makes the next brace a scope of declarations, and the
 * kinds which are found only when no brace of code is open.  The list
 * "errors" gets one item for each rule: "" when the rule was taken, else the
 * reason.  Returns the number of rules which were taken.
 */
static int
prim_routine_rules_set(struct macro_call *call)
{
    const char *name = macro_arg_string(call, 0);
    const struct macro_list *rules = macro_arg_list(call, 1);
    int64_t options = macro_arg_int(call, 2);
    const struct macro_list *container = macro_arg_list(call, 3);
    const struct macro_list *outside = macro_arg_list(call, 4);
    struct macro_value errors;
    struct rule_set *set;
    size_t i;
    int taken = 0;
    int rc = 0;

    if (strlen(name) >= ROUTINE_SET_NAME) {
        return macro_fail(call, "routine_rules_set: the name is too long");
    }
    set = set_make(name);
    set->mask = conv_int(options & 7);
    take_kinds(set->container, &set->container_count, container);
    take_kinds(set->outside, &set->outside_count, outside);
    memset(&errors, 0, sizeof errors);
    if (macro_value_set_list(&errors) != 0) {
        return macro_fail(call, "out of memory");
    }
    for (i = 0; i + 3 <= rules->count && rc == 0; i += 3) {
        const char *kind = rules->items[i].s;
        const char *expression = rules->items[i + 1].s;
        struct re_options flags;
        struct re_error error;
        struct re_pattern *pattern;
        struct macro_value item;
        char what[RE_MESSAGE + 40];

        what[0] = '\0';
        if (rules->items[i].type != MACRO_STRING ||
            rules->items[i + 1].type != MACRO_STRING) {
            snprintf(what, sizeof what, "the rule is not two strings");
        } else if (set->count >= ROUTINE_RULES_MAX) {
            snprintf(what, sizeof what, "too many rules");
        } else if (kind[0] == '\0' || strlen(kind) >= ROUTINE_KIND_MAX) {
            snprintf(what, sizeof what, "the kind is missing or too long");
        } else {
            memset(&flags, 0, sizeof flags);
            flags.syntax = RE_POSIX;
            flags.fold = rules->items[i + 2].type == MACRO_INT &&
                rules->items[i + 2].i != 0;
            pattern = re_compile(expression, strlen(expression), &flags,
                                 &error);
            if (pattern == NULL) {
                snprintf(what, sizeof what, "bad expression: %s",
                         error.message);
            } else if (re_tag_count(pattern) < 2) {
                re_free(pattern);
                snprintf(what, sizeof what, "the expression has no group");
            } else {
                snprintf(set->rules[set->count].kind, ROUTINE_KIND_MAX,
                         "%s", kind);
                set->rules[set->count].pattern = pattern;
                set->count++;
                taken++;
            }
        }
        memset(&item, 0, sizeof item);
        rc = macro_value_set_string(&item, what);
        if (rc == 0) {
            rc = macro_list_append(errors.list, &item);
        }
        macro_value_clear(&item);
    }
    if (rc != 0) {
        macro_value_clear(&errors);

        return macro_fail(call, "out of memory");
    }
    rc = macro_out_value(call, 5, &errors);
    macro_value_clear(&errors);
    if (rc != 0) {
        return 1;
    }

    return macro_return_int(call, taken);
}


static const char *
source_line(void *context, size_t index, size_t *length)
{
    const struct line_source *source = context;

    LMSB_UNUSED(index);
    *length = source->length;

    return source->text;
}


static int
source_has_end(void *context, size_t index)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(index);

    return 0;
}


/* The name which the rule finds in the line, copied into "name"; zero if the
 * rule matches and the group is not empty. */
static int
rule_name(const struct rule *rule, struct line_source *source, char *name,
          size_t size)
{
    struct re_text text;
    struct re_region region;
    struct re_pos from;
    struct re_match match;
    const struct re_tag *tag;
    size_t length;

    memset(&text, 0, sizeof text);
    text.context = source;
    text.lines = 1;
    text.line = source_line;
    text.has_end = source_has_end;
    region.first.line = 0;
    region.first.offset = 0;
    region.last.line = 1;
    region.last.offset = 0;
    from.line = 0;
    from.offset = 0;
    if (re_exec(rule->pattern, &text, &region, from, 0, &match) != RE_FOUND) {
        return 1;
    }
    tag = &match.tags[1];
    if (tag->set == 0 || tag->start.line != 0 || tag->end.line != 0 ||
        tag->end.offset <= tag->start.offset) {
        return 1;
    }
    length = tag->end.offset - tag->start.offset;
    if (length >= size) {
        length = size - 1;
    }
    memcpy(name, source->text + tag->start.offset, length);
    name[length] = '\0';

    return 0;
}


/* Whether the role of a byte is one the rules do not see. */
static int
masked(int mask, unsigned char role)
{
    return (role == LANG_COMMENT && (mask & MASK_COMMENT) != 0) ||
        (role == LANG_STRING && (mask & MASK_STRING) != 0) ||
        (role == LANG_CHARACTER && (mask & MASK_CHARACTER) != 0);
}


/* The line as the rules see it: the text with every masked byte replaced by
 * a blank, in "scratch" (grown as needed).  Returns nonzero if memory is
 * short. */
static int
mask_line(const struct rule_set *set, struct lang_an *an, size_t line,
          struct line_source *source, char **scratch, size_t *capacity)
{
    const unsigned char *roles = NULL;
    char *out;
    size_t length;
    size_t i;

    if (an == NULL || set->mask == 0) {
        return 0;
    }
    length = lang_an_roles(an, line, &roles);
    if (roles == NULL || length != source->length) {
        return 0;
    }
    if (length + 1 > *capacity) {
        char *grown = realloc(*scratch, length + 1);

        if (grown == NULL) {
            return 1;
        }
        *scratch = grown;
        *capacity = length + 1;
    }
    out = *scratch;
    if (out == NULL) {
        return 1;
    }
    for (i = 0; i < length; i++) {
        if (masked(set->mask, roles[i]) != 0) {
            out[i] = ' ';
        } else {
            out[i] = source->text[i];
        }
    }
    source->text = out;

    return 0;
}


/* Whether the kind is in the list. */
static int
kind_in(const char list[][ROUTINE_KIND_MAX], size_t count, const char *kind)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (strcmp(list[i], kind) == 0) {
            return 1;
        }
    }

    return 0;
}


/* Count the braces of a line as the rules see it, without the lines of the
 * preprocessor.  Returns nonzero if memory is short. */
static int
scopes_line(struct scopes *scopes, struct lang_an *an, size_t line,
            const char *text, size_t length)
{
    const unsigned char *roles = NULL;
    size_t i;

    if (an != NULL && lang_an_roles(an, line, &roles) != length) {
        roles = NULL;
    }
    for (i = 0; i < length; i++) {
        if (roles != NULL && roles[i] == LANG_PREPROCESSOR) {
            continue;
        }
        if (text[i] == ';') {
            scopes->pending = 0;
        } else if (text[i] == '{') {
            if (scopes->depth == scopes->capacity) {
                size_t wanted = scopes->capacity == 0 ? 32 :
                    scopes->capacity * 2;
                unsigned char *grown = realloc(scopes->stack, wanted);

                if (grown == NULL) {
                    return 1;
                }
                scopes->stack = grown;
                scopes->capacity = wanted;
            }
            if (scopes->pending == 0) {
                scopes->stack[scopes->depth] = 1;
                scopes->bodies++;
            } else {
                scopes->stack[scopes->depth] = 0;
            }
            scopes->depth++;
            scopes->pending = 0;
        } else if (text[i] == '}' && scopes->depth > 0) {
            scopes->depth--;
            if (scopes->stack[scopes->depth] != 0) {
                scopes->bodies--;
            }
        }
    }

    return 0;
}


/* The first rule which gives an entry for the line: its index, or the number
 * of rules if none.  A rule of the kind outside-bodies is passed over while
 * a body of code is open. */
static size_t
first_rule(const struct rule_set *set, struct line_source *source,
           size_t bodies, char *name, size_t size)
{
    size_t i;

    for (i = 0; i < set->count; i++) {
        if (bodies != 0 && kind_in(set->outside, set->outside_count,
                                   set->rules[i].kind) != 0) {
            continue;
        }
        if (rule_name(&set->rules[i], source, name, size) == 0) {
            return i;
        }
    }

    return set->count;
}


/* Read the state of a scan: "PENDING:DEPTH:BITS" with a bit for each open
 * brace.  An empty or a bad text is the state of a scan which starts. */
static int
state_read(struct scopes *scopes, const char *text)
{
    char *end;
    unsigned long pending;
    unsigned long depth;
    size_t i;

    memset(scopes, 0, sizeof *scopes);
    if (text[0] == '\0') {
        return 0;
    }
    pending = strtoul(text, &end, 10);
    if (end[0] != ':') {
        return 0;
    }
    depth = strtoul(end + 1, &end, 10);
    if (end[0] != ':' || strlen(end + 1) != depth) {
        return 0;
    }
    if (depth > 0) {
        scopes->stack = malloc(depth);
        if (scopes->stack == NULL) {
            return 1;
        }
        scopes->capacity = depth;
    }
    for (i = 0; i < depth; i++) {
        scopes->stack[i] = end[1 + i] == '1';
        if (scopes->stack[i] != 0) {
            scopes->bodies++;
        }
    }
    scopes->depth = depth;
    scopes->pending = pending != 0;

    return 0;
}


/* The text of the state of a scan, in a block from malloc (or NULL). */
static char *
state_text(const struct scopes *scopes)
{
    char *text = malloc(scopes->depth + 48);
    size_t used;
    size_t i;

    if (text == NULL) {
        return NULL;
    }
    used = conv_size(snprintf(text, 48, "%d:%zu:", scopes->pending != 0,
                              scopes->depth));
    for (i = 0; i < scopes->depth; i++) {
        text[used + i] = scopes->stack[i] != 0 ? '1' : '0';
    }
    text[used + scopes->depth] = '\0';

    return text;
}


/* Put kind, name and line (from one) at the end of the list of the output.
 * Returns nonzero after a failure. */
static int
put_entry(struct macro_call *call, const char *kind, const char *name,
          size_t line)
{
    struct macro_value item;
    int rc;

    memset(&item, 0, sizeof item);
    rc = macro_value_set_string(&item, kind);
    if (rc == 0) {
        rc = macro_out_list_append(call, 4, &item);
    }
    macro_value_clear(&item);
    if (rc != 0) {
        return 1;
    }
    rc = macro_value_set_string(&item, name);
    if (rc == 0) {
        rc = macro_out_list_append(call, 4, &item);
    }
    macro_value_clear(&item);
    if (rc != 0) {
        return 1;
    }
    macro_value_set_int(&item, conv_i64(line) + 1);

    return macro_out_list_append(call, 4, &item);
}


/* The analysis of the buffer, if it is the one of the language (the masks
 * need it), else NULL. */
static struct lang_an *
scan_analysis(struct macro_editor *editor, const char *language)
{
    struct lang_an *an = macro_lang_analysis(editor);

    if (an != NULL && (an->lang == NULL ||
                       strcmp(an->lang->name, language) != 0)) {
        an = NULL;
    }

    return an;
}


/* The scan by the rules of a set of the lines first to last (from zero).
 * Returns zero, or nonzero after a failure of the primitive. */
static int
scan_rules(struct macro_call *call, struct macro_editor *editor,
           const struct rule_set *set, struct lang_an *an, size_t first,
           size_t last, struct scopes *scopes)
{
    const struct buffer *buffer = editor->view->buffer;
    char *scratch = NULL;
    size_t scratch_size = 0;
    size_t line;
    int failed = 0;

    for (line = first; line < last && failed == 0; line++) {
        struct line_source source;
        char name[ROUTINE_NAME_MAX];
        size_t found;
        const char *kind;

        source.text = buffer_line_text(buffer, line, &source.length);
        if (mask_line(set, an, line, &source, &scratch, &scratch_size) != 0) {
            failed = 1;

            break;
        }
        found = first_rule(set, &source, scopes->bodies, name, sizeof name);
        if (found < set->count) {
            kind = set->rules[found].kind;
            if (strcmp(kind, "skip") != 0 && strcmp(kind, "scope") != 0 &&
                put_entry(call, kind, name, line) != 0) {
                failed = 1;

                break;
            }
        }
        if (set->outside_count != 0) {
            if (found < set->count) {
                kind = set->rules[found].kind;
                scopes->pending = strcmp(kind, "scope") == 0 ||
                    kind_in(set->container, set->container_count, kind) != 0;
            }
            if (scopes_line(scopes, an, line, source.text,
                            source.length) != 0) {
                failed = 1;
            }
        }
    }
    free(scratch);

    return failed;
}


/* The scan by the words of the language of the buffer: the state is the
 * depth of the blocks. */
static int
scan_words(struct macro_call *call, struct lang_an *an, size_t first,
           size_t count, const char *state)
{
    struct lang_routine_job job;
    size_t i;
    int failed = 0;
    char text[32];

    memset(&job, 0, sizeof job);
    job.line = first;
    job.depth = conv_size(atol(state));
    if (lang_routines_range(an, &job, count) != 0) {
        return 1;
    }
    for (i = 0; i < job.found && failed == 0; i++) {
        failed = put_entry(call, "routine", job.list[i].name,
                           job.list[i].line);
    }
    snprintf(text, sizeof text, "%zu", job.depth);
    free(job.list);
    if (failed != 0 || macro_out_string(call, 5, text) != 0) {
        return 1;
    }

    return 0;
}


/*
 * routine_scan_lines (name, first, count, state, entries, state_out): read
 * "count" lines of the current buffer from line "first" (from one) for its
 * routines by the rules which routine_rules_set made for the language
 * "name"; with the name "" by the routine words of the language of the buffer
 * (the entries then have the kind "routine").  The entries are put at the end
 * of the list "entries" as kind, name, line (from one).  The rules read the
 * lines without the comments and the strings of the language when the buffer
 * is of that language.  The scan is made in steps: "state" is "" for the
 * first line and else the state_out of the step before, which holds the
 * braces which are open.  Returns the number of lines which were read (0 past
 * the end of the buffer), -2 when there are no rules of that name (the sets
 * which were used longest ago are dropped when there are too many), or -1
 * when the name is "" and the buffer has no language.
 */
static int
prim_routine_scan_lines(struct macro_call *call)
{
    struct macro_editor *editor = macro_call_user(call);
    const char *name = macro_arg_string(call, 0);
    int64_t first = macro_arg_int(call, 1);
    int64_t count = macro_arg_int(call, 2);
    const char *state = macro_arg_string(call, 3);
    size_t lines = buffer_line_count(editor->view->buffer);
    size_t from;
    size_t to;
    struct lang_an *an;
    struct scopes scopes;
    char *text;
    int failed;

    if (first < 1 || count < 0) {
        macro_out_string(call, 5, "");

        return macro_return_int(call, -1);
    }
    from = conv_size(first - 1);
    to = lines;
    if (from >= lines) {
        macro_out_string(call, 5, state);

        return macro_return_int(call, 0);
    }
    if (conv_size(count) < lines - from) {
        to = from + conv_size(count);
    }
    if (name[0] == '\0') {
        an = macro_lang_analysis(editor);
        if (an == NULL) {
            macro_out_string(call, 5, "");

            return macro_return_int(call, -1);
        }
        if (scan_words(call, an, from, to - from, state) != 0) {
            return macro_fail(call, "out of memory");
        }

        return macro_return_int(call, conv_i64(to - from));
    } else {
        const struct rule_set *set = set_find(name);

        if (set == NULL) {
            macro_out_string(call, 5, "");

            return macro_return_int(call, -2);
        }
        an = scan_analysis(editor, name);
        if (state_read(&scopes, state) != 0) {
            return macro_fail(call, "out of memory");
        }
        failed = scan_rules(call, editor, set, an, from, to, &scopes);
        text = failed == 0 ? state_text(&scopes) : NULL;
        free(scopes.stack);
        if (failed != 0 || text == NULL) {
            free(text);

            return macro_fail(call, "out of memory");
        }
        failed = macro_out_string(call, 5, text);
        free(text);
        if (failed != 0) {
            return 1;
        }
    }

    return macro_return_int(call, conv_i64(to - from));
}


static const struct macro_primitive primitives[] = {
    { "routine_rules_set", "slillL", prim_routine_rules_set },
    { "routine_scan_lines", "siisLS", prim_routine_scan_lines }
};


int
macro_routines_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
