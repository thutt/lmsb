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
 * The primitives for searching; see macro_search.h.
 */

#include "macro_search.h"

#include "cursor.h"
#include "macro_dialog.h"
#include "macro_marks.h"
#include "marks.h"
#include "screen.h"
#include "search.h"
#include "undo.h"
#include "conv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MESSAGE_TEXT 160

struct macro_search {
    int64_t regexp;             /* 0 plain text, 1 the syntax is on. */
    int64_t syntax;             /* 1 RE_BRIEF, 2 RE_POSIX. */
    int64_t sensitive;
    int64_t block;              /* The block search toggle. */
    int64_t wrap;               /* On at first: go on from the other end. */
    int64_t wrapped;            /* The last search went round the end. */
    int64_t word;
    int64_t maximal;
    int64_t keep_case;
    int64_t steps;
    char pattern[SEARCH_PATTERN_MAX];
    char translate_pattern[SEARCH_PATTERN_MAX];
    char replacement[SEARCH_PATTERN_MAX];
    int64_t forward;            /* 1: the last search went forward. */
    int64_t translate_mode;     /* 0 first, 1 all, 2 ask. */
    int translate_forward;
    int have_search;
    int have_translate;
    int has_match;
    struct search_result match;
    char *tags[RE_TAGS];
    size_t tag_lengths[RE_TAGS];
    enum search_status status;
    char message[RE_MESSAGE];
    size_t error_position;
};


static struct macro_editor *
editor_of(const struct macro_call *call)
{
    return macro_call_user(call);
}


/* The state of the primitives; made on the first use. */
static struct macro_search *
state_of(struct macro_editor *editor)
{
    if (editor->search == NULL) {
        struct macro_search *state = calloc(1, sizeof *state);

        if (state == NULL) {
            return NULL;
        }
        state->regexp = 1;
        state->syntax = 1;
        state->sensitive = 1;
        state->wrap = 1;
        state->forward = 1;
        state->translate_forward = 1;
        state->translate_mode = 2;
        editor->search = state;
    }

    return editor->search;
}


static void
forget_tags(struct macro_search *state)
{
    size_t i;

    for (i = 0; i < RE_TAGS; i++) {
        free(state->tags[i]);
        state->tags[i] = NULL;
        state->tag_lengths[i] = 0;
    }
}


void
macro_search_release(struct macro_editor *editor)
{
    if (editor->search == NULL) {
        return;
    }
    forget_tags(editor->search);
    free(editor->search);
    editor->search = NULL;
}


static void
complain(struct macro_call *call, const char *text)
{
    macro_call_message(call, 1, text);
}


/* ---- Helpers ---- */

static const struct buffer *
buffer_of(const struct macro_editor *editor)
{
    return editor->view->buffer;
}


/* The position of the cursor as a buffer position. */
static struct re_pos
cursor_pos(const struct macro_editor *editor)
{
    return search_position(buffer_of(editor), editor->view->line,
                           editor->view->column);
}


static void
cursor_to(struct macro_editor *editor, struct re_pos pos)
{
    view_goto(editor->view, pos.line,
              buffer_column_of_offset(buffer_of(editor), pos.line,
                                      pos.offset));
    view_other_command(editor->view);
}


/* The search options of a call: the syntax code and the case are arguments,
 * the rest is kept in the state.  Returns nonzero for a bad code. */
static int
make_options(const struct macro_search *state, int64_t regexp, int sensitive,
             struct search_options *o)
{
    search_options_default(o);
    switch (regexp) {
    case 0:
        o->syntax = RE_LITERAL;
        break;
    case 1:
        o->syntax = RE_BRIEF;
        break;
    case 2:
        o->syntax = RE_POSIX;
        break;
    case -2:
        o->syntax = RE_BRIEF;
        o->maximal = 1;
        break;
    default:
        return 1;
    }
    o->fold = sensitive == 0;
    o->wrap = state->wrap != 0;
    o->whole_word = state->word != 0;
    o->keep_case = state->keep_case != 0;
    o->maximal = o->maximal || state->maximal != 0;
    o->step_limit = conv_size(state->steps);

    return 0;
}


/* The syntax code which the state stands for. */
static int
state_regexp(const struct macro_search *state)
{
    if (state->regexp == 0) {
        return 0;
    }

    return state->syntax == 2 ? 2 : 1;
}


/* The marked block, if it is wanted and there is one.  Returns 0 and a
 * message if it is wanted and there is none. */
static int
get_block(struct macro_call *call, struct macro_editor *editor, int wanted,
          struct mark_block *block, const struct mark_block **use)
{
    *use = NULL;
    if (wanted == 0) {
        return 1;
    }
    if (editor->marks == NULL ||
        marks_block(&editor->marks->marks, editor->view->line,
                    editor->view->column, block) != 0) {
        complain(call, "No block is marked.");

        return 0;
    }
    *use = block;

    return 1;
}


static void
remember_match(struct macro_search *state, const struct buffer *buffer,
               const struct search_result *r)
{
    size_t i;

    forget_tags(state);
    state->match = *r;
    state->has_match = 1;
    for (i = 0; i < RE_TAGS; i++) {
        if (r->match.tags[i].set) {
            state->tags[i] = search_text(buffer, r->match.tags[i].start,
                                         r->match.tags[i].end,
                                         &state->tag_lengths[i]);
        }
    }
}


/* Tell the person what went wrong with a search, and keep it for
 * inq_search_status.  Returns nothing. */
static void
note_status(struct macro_call *call, struct macro_search *state,
            enum search_status status, const char *message, size_t position)
{
    char text[MESSAGE_TEXT];

    state->status = status;
    snprintf(state->message, sizeof state->message, "%s", message);
    state->error_position = position;
    if (status == SEARCH_BAD_PATTERN) {
        snprintf(text, sizeof text, "%s (at character %zu of the pattern)",
                 message, position + 1);
        complain(call, text);
    } else if (status == SEARCH_LIMIT) {
        complain(call, message);
    } else if (status == SEARCH_NO_BLOCK) {
        complain(call, "No block is marked.");
    }
}


/* The int of the macro language for a size. */
static int64_t
to_int(size_t value, int64_t add)
{
    if (value >= INT64_MAX - 1) {
        return INT64_MAX;
    }

    return conv_i64(value) + add;
}


/* ---- search_fwd, search_back ---- */

/* Search from the cursor and move to the match.  Returns the length of the
 * match (at least one when found) or zero. */
static int64_t
find_and_move(struct macro_call *call, struct macro_editor *editor,
              struct macro_search *state, const struct search_options *o,
              const char *pattern, struct re_pos from, int backward,
              int block_wanted, int64_t *length)
{
    struct mark_block block;
    const struct mark_block *use;
    struct search_result r;
    enum search_status status;

    *length = 0;
    if (get_block(call, editor, block_wanted, &block, &use) == 0) {
        state->status = SEARCH_NO_BLOCK;
        state->message[0] = '\0';

        return 0;
    }
    status = search_find(buffer_of(editor), o, pattern, from, backward, use,
                         &r);
    note_status(call, state, status, r.message, r.error_position);
    state->wrapped = status == SEARCH_FOUND && r.wrapped != 0;
    if (status != SEARCH_FOUND) {
        return 0;
    }
    remember_match(state, buffer_of(editor), &r);
    cursor_to(editor, r.cursor);
    matchmark_set(&editor->match, buffer_of(editor), r.start, r.end,
                  editor->view->line, editor->view->column);
    *length = to_int(r.length, 0);

    return r.length == 0 ? 1 : to_int(r.length, 0);
}


static int
search_prim(struct macro_call *call, int backward)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_search *state = state_of(editor);
    const char *pattern = macro_arg_string(call, 0);
    struct search_options o;
    int64_t length = 0;
    int64_t found;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (make_options(state, macro_arg_int(call, 1),
                     macro_arg_int(call, 2) != 0, &o) != 0) {
        return macro_fail(call, "%s: the regular expression code is 0 (plain "
                          "text), 1 (BRIEF), 2 (POSIX) or -2 (BRIEF, longest "
                          "match).",
                          backward != 0 ? "search_back" : "search_fwd");
    }
    snprintf(state->pattern, sizeof state->pattern, "%s", pattern);
    state->have_search = 1;
    state->forward = !backward;
    found = find_and_move(call, editor, state, &o, pattern, cursor_pos(editor),
                          backward, macro_arg_int(call, 4) != 0, &length);
    if (macro_out_int(call, 3, found != 0 ? length : 0) != 0) {
        return 1;
    }

    return macro_return_int(call, found);
}


static int
prim_search_fwd(struct macro_call *call)
{
    return search_prim(call, 0);
}


static int
prim_search_back(struct macro_call *call)
{
    return search_prim(call, 1);
}


/* The place where a search which went off the end goes on: the start of the
 * text, or for a backward search its end. */
static struct re_pos
other_end(const struct buffer *buffer, int backward)
{
    struct re_pos pos;
    size_t lines = buffer_line_count(buffer);
    size_t length = 0;

    pos.line = 0;
    pos.offset = 0;
    if (backward != 0 && lines > 0) {
        pos.line = lines - 1;
        buffer_line_text(buffer, pos.line, &length);
        pos.offset = length;
    }

    return pos;
}


/* search_again (): the last pattern again, in the direction of the last
 * search, from one character on.  Returns the length of the match or 0. */
static int
prim_search_again(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_search *state = state_of(editor);
    struct search_options o;
    struct re_pos from;
    int64_t length;
    int64_t found = 0;
    int backward;
    int stepped;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    state->status = SEARCH_CANCELLED;
    if (state->have_search == 0) {
        complain(call, "No previous search pattern.");

        return macro_return_int(call, 0);
    }
    make_options(state, state_regexp(state), state->sensitive != 0, &o);
    o.stay = 1;
    backward = state->forward == 0;
    from = cursor_pos(editor);
    state->status = SEARCH_NOT_FOUND;
    stepped = search_step(buffer_of(editor), &from, backward) != 0;
    if (stepped == 0 && state->wrap != 0 && state->block == 0) {
        /* At the end of the text: go on from the other end. */
        from = other_end(buffer_of(editor), backward);
        stepped = 1;
    }
    if (stepped != 0) {
        found = find_and_move(call, editor, state, &o, state->pattern, from,
                              backward, state->block != 0, &length);
    }

    return macro_return_int(call, found);
}


/* search_string (pattern, text, regexp, case, length): the position of the
 * first match in the string, counted in bytes from one, or 0.  The length of
 * the match in bytes is put into the last argument. */
static int
prim_search_string(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_search *state = state_of(editor);
    const char *text = macro_arg_string(call, 1);
    struct search_options o;
    struct search_result r;
    size_t start;
    size_t length;
    enum search_status status;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (make_options(state, macro_arg_int(call, 2),
                     macro_arg_int(call, 3) != 0, &o) != 0) {
        return macro_fail(call, "search_string: the regular expression code "
                          "is 0 (plain text), 1 (BRIEF), 2 (POSIX) or -2 "
                          "(BRIEF, longest match).");
    }
    o.wrap = 0;
    status = search_in_string(macro_arg_string(call, 0), text, strlen(text),
                              &o, &start, &length, &r);
    if (status == SEARCH_BAD_PATTERN) {
        char message[MESSAGE_TEXT];

        snprintf(message, sizeof message,
                 "search_string: invalid pattern: %s (at character %zu)",
                 r.message, r.error_position + 1);
        complain(call, message);
    }
    if (macro_out_int(call, 4, status == SEARCH_FOUND ?
                      to_int(length, 0) : 0) != 0) {
        return 1;
    }

    return macro_return_int(call, status == SEARCH_FOUND ?
                            to_int(start, 1) : 0);
}


/* ---- translate ---- */

struct ask_context {
    struct macro_editor *editor;
    struct re_pos match_end;    /* The end of the match which is shown. */
};


static int
ask_choice(struct macro_editor *editor, const char *question,
           const char *choices)
{
    if (editor->dialogs != NULL && editor->dialogs->host != NULL) {
        return macro_dialog_ask(editor->dialogs, question, choices);
    }
    if (editor->ask != NULL) {
        return editor->ask(editor->hook_context, question, choices);
    }

    return 0;
}


/* The question of a translate: the cursor goes to the match first. */
static int
translate_choice_hook(void *context, struct re_pos start, struct re_pos end)
{
    struct ask_context *ask = context;

    ask->match_end = end;
    cursor_to(ask->editor, start);

    return ask_choice(ask->editor, "Change [Yes|No|Global|One]?", "yngo");
}


static void
translate_message(struct macro_call *call, const struct translate_result *t)
{
    if (t->status == SEARCH_BAD_PATTERN) {
        char text[MESSAGE_TEXT];

        snprintf(text, sizeof text, "%s (at character %zu)", t->message,
                 t->error_position + 1);
        complain(call, text);
    } else if (t->status == SEARCH_LIMIT) {
        complain(call, t->message);
    } else if (t->status == SEARCH_NO_BLOCK) {
        complain(call, "No block is marked.");
    }
}


/* Run a translate with the state's settings.  "mode" is a translate_mode.
 * Returns the number of replacements. */
static int64_t
run_translate(struct macro_call *call, struct macro_editor *editor,
              struct macro_search *state, const struct search_options *o,
              const char *pattern, const char *replacement, int forward,
              int block_wanted, enum translate_mode mode)
{
    struct mark_block block;
    const struct mark_block *use;
    struct translate_result t;
    struct ask_context ask;
    struct undo *undo = editor->marks != NULL ? editor->marks->undo : NULL;

    if (get_block(call, editor, block_wanted, &block, &use) == 0) {
        state->status = SEARCH_NO_BLOCK;

        return 0;
    }
    ask.editor = editor;
    ask.match_end = cursor_pos(editor);
    if (undo != NULL) {
        undo_break(undo);
    }
    search_translate(editor->view->buffer, o, pattern, replacement,
                     cursor_pos(editor), !forward, use, mode,
                     translate_choice_hook, &ask, &t);
    if (undo != NULL) {
        undo_break(undo);
    }
    state->status = t.status;
    snprintf(state->message, sizeof state->message, "%s", t.message);
    state->error_position = t.error_position;
    translate_message(call, &t);
    if (t.moved != 0) {
        cursor_to(editor, t.cursor);
    }

    return to_int(t.count, 0);
}


static int
prim_translate(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_search *state = state_of(editor);
    struct search_options o;
    int64_t mode = macro_arg_int(call, 6);
    int forward = macro_arg_int(call, 4) != 0;
    int64_t count;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (make_options(state, macro_arg_int(call, 2),
                     macro_arg_int(call, 3) != 0, &o) != 0) {
        return macro_fail(call, "translate: the regular expression code is 0 "
                          "(plain text), 1 (BRIEF), 2 (POSIX) or -2 (BRIEF, "
                          "longest match).");
    }
    if (mode < 0 || mode > 2) {
        return macro_fail(call, "translate: the mode is 0 (the first match), "
                          "1 (all matches) or 2 (ask for each).");
    }
    snprintf(state->translate_pattern, sizeof state->translate_pattern, "%s",
             macro_arg_string(call, 0));
    snprintf(state->replacement, sizeof state->replacement, "%s",
             macro_arg_string(call, 1));
    state->have_translate = 1;
    state->translate_forward = forward;
    state->translate_mode = mode;
    count = run_translate(call, editor, state, &o,
                          state->translate_pattern, state->replacement,
                          forward, macro_arg_int(call, 5) != 0,
                          mode == 0 ? TRANSLATE_FIRST :
                          mode == 1 ? TRANSLATE_ALL : TRANSLATE_CONFIRM);

    return macro_return_int(call, count);
}


/* translate_again (): the last translate again.  A marked block limits it,
 * as it does every translate.  Returns the number of replacements. */
static int
prim_translate_again(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_search *state = state_of(editor);
    struct search_options o;
    int marked;
    struct mark_block block;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (state->have_translate == 0) {
        complain(call, "No previous translate pattern.");

        return macro_return_int(call, 0);
    }
    make_options(state, state_regexp(state), state->sensitive != 0, &o);
    marked = editor->marks != NULL &&
        marks_block(&editor->marks->marks, editor->view->line,
                    editor->view->column, &block) == 0;

    return macro_return_int(call, run_translate(
        call, editor, state, &o, state->translate_pattern, state->replacement,
        state->translate_forward, marked,
        state->translate_mode == 0 ? TRANSLATE_FIRST :
        state->translate_mode == 1 ? TRANSLATE_ALL : TRANSLATE_CONFIRM));
}


/* ---- Options and the last search ---- */

static int64_t *
option_slot(struct macro_search *state, const char *name)
{
    if (strcmp(name, "regexp") == 0) {
        return &state->regexp;
    }
    if (strcmp(name, "syntax") == 0) {
        return &state->syntax;
    }
    if (strcmp(name, "case") == 0) {
        return &state->sensitive;
    }
    if (strcmp(name, "block") == 0) {
        return &state->block;
    }
    if (strcmp(name, "wrap") == 0) {
        return &state->wrap;
    }
    if (strcmp(name, "wrapped") == 0) {
        return &state->wrapped;
    }
    if (strcmp(name, "word") == 0) {
        return &state->word;
    }
    if (strcmp(name, "maximal") == 0) {
        return &state->maximal;
    }
    if (strcmp(name, "keep_case") == 0) {
        return &state->keep_case;
    }
    if (strcmp(name, "steps") == 0) {
        return &state->steps;
    }
    if (strcmp(name, "forward") == 0) {
        return &state->forward;
    }

    return NULL;
}


#define OPTION_NAMES "regexp, syntax, case, block, wrap, wrapped, word, " \
    "maximal, keep_case, steps or forward"


static int
prim_set_search(struct macro_call *call)
{
    struct macro_search *state = state_of(editor_of(call));
    const char *name = macro_arg_string(call, 0);
    int64_t value = macro_arg_int(call, 1);
    int64_t *slot;
    int64_t old;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    slot = option_slot(state, name);
    if (slot == NULL) {
        return macro_fail(call, "set_search: the option %s is not known (it "
                          "is %s).", name, OPTION_NAMES);
    }
    if (slot == &state->syntax && value != 1 && value != 2) {
        return macro_fail(call, "set_search: the syntax is 1 (BRIEF) or 2 "
                          "(POSIX).");
    }
    if (slot == &state->steps && value < 0) {
        return macro_fail(call, "set_search: steps is not negative.");
    }
    old = *slot;
    *slot = slot == &state->syntax || slot == &state->steps ? value :
        value != 0;

    return macro_return_int(call, old);
}


static int
prim_inq_search(struct macro_call *call)
{
    struct macro_search *state = state_of(editor_of(call));
    const char *name = macro_arg_string(call, 0);
    int64_t *slot;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    slot = option_slot(state, name);
    if (slot == NULL) {
        return macro_fail(call, "inq_search: the option %s is not known (it "
                          "is %s).", name, OPTION_NAMES);
    }

    return macro_return_int(call, *slot);
}


int
macro_search_match(const struct macro_editor *editor, size_t *line,
                   size_t *offset, size_t *end_line, size_t *end_offset)
{
    const struct macro_search *state = editor->search;

    if (state == NULL || state->has_match == 0) {
        return 0;
    }
    *line = state->match.start.line;
    *offset = state->match.start.offset;
    *end_line = state->match.end.line;
    *end_offset = state->match.end.offset;

    return 1;
}


/* inq_search_match (start line, start column, end line, end column): the
 * place of the last match, lines and columns from one.  Returns 1 if there
 * was a match. */
static int
prim_inq_search_match(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct macro_search *state = state_of(editor);
    const struct buffer *buffer = buffer_of(editor);
    const struct search_result *r;

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    r = &state->match;
    if (state->has_match == 0 ||
        r->end.line > buffer_line_count(buffer)) {
        return macro_return_int(call, 0);
    }
    if (macro_out_int(call, 0, to_int(r->start.line, 1)) != 0 ||
        macro_out_int(call, 1, to_int(buffer_column_of_offset(
            buffer, r->start.line, r->start.offset), 1)) != 0 ||
        macro_out_int(call, 2, to_int(r->end.line, 1)) != 0 ||
        macro_out_int(call, 3, to_int(r->end.line < buffer_line_count(buffer) ?
                                      buffer_column_of_offset(
                                          buffer, r->end.line, r->end.offset) :
                                      0, 1)) != 0) {
        return 1;
    }

    return macro_return_int(call, 1);
}


/* inq_search_tag (n, text): the text which tag n of the last match matched.
 * Returns 1 if the tag matched something, 0 (and an empty text) if not. */
static int
prim_inq_search_tag(struct macro_call *call)
{
    struct macro_search *state = state_of(editor_of(call));
    int64_t n = macro_arg_int(call, 0);

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (n < 0 || n >= RE_TAGS) {
        return macro_fail(call, "inq_search_tag: the tag is 0 to 9.");
    }
    if (macro_out_string(call, 1, state->tags[n] != NULL ?
                         state->tags[n] : "") != 0) {
        return 1;
    }

    return macro_return_int(call, state->tags[n] != NULL);
}


/* inq_search_pattern (search, translate, replacement): the last patterns.
 * Returns 1 if there has been a search. */
static int
prim_inq_search_pattern(struct macro_call *call)
{
    struct macro_search *state = state_of(editor_of(call));

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (macro_out_string(call, 0, state->pattern) != 0 ||
        macro_out_string(call, 1, state->translate_pattern) != 0 ||
        macro_out_string(call, 2, state->replacement) != 0) {
        return 1;
    }

    return macro_return_int(call, state->have_search);
}


/* set_search_pattern (search, translate, replacement): put the last patterns
 * back (the restore of a session).  An empty pattern is no pattern. */
static int
prim_set_search_pattern(struct macro_call *call)
{
    struct macro_search *state = state_of(editor_of(call));

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    snprintf(state->pattern, sizeof state->pattern, "%s",
             macro_arg_string(call, 0));
    snprintf(state->translate_pattern, sizeof state->translate_pattern, "%s",
             macro_arg_string(call, 1));
    snprintf(state->replacement, sizeof state->replacement, "%s",
             macro_arg_string(call, 2));
    state->have_search = state->pattern[0] != '\0';
    state->have_translate = state->translate_pattern[0] != '\0';

    return macro_return_int(call, 1);
}


/* inq_search_status (message, position): how the last search or translate
 * ended: 0 found, 1 not found, 2 bad pattern, 3 too many steps, 4 no block,
 * 5 cancelled.  The message and the character of the pattern (from one)
 * belong to a bad pattern. */
static int
prim_inq_search_status(struct macro_call *call)
{
    struct macro_search *state = state_of(editor_of(call));

    if (state == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (macro_out_string(call, 0, state->message) != 0 ||
        macro_out_int(call, 1, state->status == SEARCH_BAD_PATTERN ?
                      to_int(state->error_position, 1) : 0) != 0) {
        return 1;
    }

    return macro_return_int(call, state->status);
}


/* ---- Incremental search ---- */

struct isearch_data {
    struct macro_editor *editor;
    struct isearch is;
    size_t line;                /* The cursor when the search began. */
    size_t column;
    int columns;
    int accepted;
};


static void
isearch_draw(struct layer *layer)
{
    struct isearch_data *d = layer->data;
    char text[SEARCH_PATTERN_MAX + 96];

    snprintf(text, sizeof text, "I-search%s%s: %s%s%s",
             d->is.backward != 0 ? " backward" : "",
             d->is.fold != 0 ? " (any case)" : "", d->is.pattern,
             d->is.failing != 0 ? "   (failing)" : "",
             d->is.wrapped != 0 && d->is.failing == 0 ? "   (wrapped)" : "");
    screen_fill(layer->surface, 0, 0, d->columns, 1, ' ', LAYER_PROMPT_FG,
                LAYER_PROMPT_BG);
    screen_text(layer->surface, 1, 0, text, LAYER_PROMPT_FG, LAYER_PROMPT_BG);
}


static void
isearch_key_event(struct layer *layer, const struct layer_event *event)
{
    struct isearch_data *d = layer->data;
    enum isearch_event result;

    if (event->type != LAYER_EVENT_KEY) {
        return;
    }
    result = isearch_key(&d->is, buffer_of(d->editor), event->name,
                         event->text);
    if (result == ISEARCH_CANCEL) {
        view_goto(d->editor->view, d->line, d->column);
        view_other_command(d->editor->view);
        layer->finished = 1;

        return;
    }
    if (d->is.found != 0) {
        cursor_to(d->editor, d->is.at);
        matchmark_set(&d->editor->match, buffer_of(d->editor), d->is.at,
                      d->is.end, d->editor->view->line,
                      d->editor->view->column);
    }
    if (result == ISEARCH_ACCEPT) {
        d->accepted = 1;
        layer->finished = 1;

        return;
    }
    isearch_draw(layer);
}


static void
isearch_close(struct layer *layer)
{
    struct isearch_data *d = layer->data;

    view_goto(d->editor->view, d->line, d->column);
    layer->finished = 1;
}


static void
isearch_release(struct layer *layer)
{
    free(layer->data);
    layer->data = NULL;
}


static const struct layer_ops isearch_ops = {
    isearch_key_event,
    NULL,
    isearch_close,
    isearch_release
};


struct layer *
macro_search_isearch_layer(struct macro_editor *editor, int backward,
                           int columns, int rows)
{
    struct macro_search *state = state_of(editor);
    struct isearch_data *d = calloc(1, sizeof *d);
    struct layer *layer;

    if (d == NULL || state == NULL) {
        free(d);

        return NULL;
    }
    d->editor = editor;
    d->line = editor->view->line;
    d->column = editor->view->column;
    d->columns = columns;
    isearch_start(&d->is, cursor_pos(editor), backward, state->sensitive == 0);
    layer = layer_new(0, rows - 1, columns, 1, &isearch_ops, d);
    if (layer == NULL) {
        free(d);

        return NULL;
    }
    isearch_draw(layer);

    return layer;
}


int
macro_search_isearch_accepted(const struct layer *layer)
{
    const struct isearch_data *d = layer->data;

    return d != NULL && d->accepted;
}


/* isearch (backward): search as the person types.  Returns 1 if the person
 * kept the place (Enter), 0 if not (Esc) or if there is no screen. */
static int
prim_isearch(struct macro_call *call)
{
    struct macro_editor *editor = editor_of(call);
    struct layer *layer;
    int columns;
    int rows;
    int accepted = 0;

    if (editor->dialogs == NULL || editor->dialogs->host == NULL) {
        complain(call, "Incremental search needs a screen.");

        return macro_return_int(call, 0);
    }
    layer_host_size(editor->dialogs->host, &columns, &rows);
    layer = macro_search_isearch_layer(editor, macro_arg_int(call, 0) != 0,
                                       columns, rows);
    if (layer == NULL) {
        return macro_fail(call, "Out of memory.");
    }
    if (layer_host_run(editor->dialogs->host, layer) == 0) {
        accepted = macro_search_isearch_accepted(layer);
    }
    layer_free(layer);

    return macro_return_int(call, accepted);
}


static const struct macro_primitive primitives[] = {
    { "search_fwd", "siiIi", prim_search_fwd },
    { "search_back", "siiIi", prim_search_back },
    { "search_again", "", prim_search_again },
    { "search_string", "ssiiI", prim_search_string },
    { "translate", "ssiiiii", prim_translate },
    { "translate_again", "", prim_translate_again },
    { "set_search", "si", prim_set_search },
    { "inq_search", "s", prim_inq_search },
    { "inq_search_match", "IIII", prim_inq_search_match },
    { "inq_search_tag", "iS", prim_inq_search_tag },
    { "inq_search_pattern", "SSS", prim_inq_search_pattern },
    { "set_search_pattern", "sss", prim_set_search_pattern },
    { "inq_search_status", "SI", prim_inq_search_status },
    { "isearch", "i", prim_isearch }
};


int
macro_search_register(struct macro_engine *engine)
{
    return macro_register_primitives(engine, primitives,
                                     sizeof primitives / sizeof primitives[0]);
}
