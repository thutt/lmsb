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
 * The engine of the languages on a buffer: the analysis of lines (the facts
 * which the indent rules use), smart indent, slide, comment blocks,
 * templates, matching of brackets and the list of routines.  The data are in
 * struct language (lang.h); nothing here is specific to a language.
 *
 * How the indent of a line is found (see docs/LANGUAGE-DATA.txt for the
 * data words).  The line above which holds code (not a blank line, a comment
 * or a directive) is P.  The indent of a new line after P is worked out from
 * the innermost bracket (or word pair, or markup tag) of P which is not
 * closed yet, from the statement which P ends (a statement is the chain of
 * lines up to the one which P continues, see statement_start), and from the
 * last and first tokens of P.  The line itself may then move: a line which
 * starts with a closing bracket takes the indent of the line which opened
 * it, a line which starts with a word of "outdent-words" goes one step out,
 * and a line which starts with a word of "align-with" takes the indent of
 * the nearest line above, at the same level, which starts with one of its
 * partners.
 */

#include "lang.h"
#include "lang_forms.h"
#include "conv.h"
#include "unused.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LSTACK 64
#define MAX_CHAIN 64
#define MAX_BODY 16
#define SEGMENT 8               /* Words kept for opens-not-after. */


static int
is_digit(int c)
{
    return c >= '0' && c <= '9';
}


static int
is_alpha(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}


static int
is_word_byte(const struct language *lang, int c)
{
    if (is_alpha(c) || is_digit(c) || c == '_' || c >= 0x80) {
        return 1;
    }

    return c != 0 && lang->word_chars != NULL &&
        strchr(lang->word_chars, c) != NULL;
}


static int
is_blank(int c)
{
    return c == ' ' || c == '\t';
}


/* ---- The analysis ---- */

void
lang_an_init(struct lang_an *an)
{
    memset(an, 0, sizeof *an);
}


void
lang_an_free(struct lang_an *an)
{
    free(an->states);
    free(an->enc);
    free(an->stack);
    free(an->roles);
    free(an->marks);
    memset(an, 0, sizeof *an);
}


/* Forget the states if the buffer was changed since they were made. */
static void
an_validate(struct lang_an *an)
{
    if (an->buffer != NULL && an->change != buffer_change_count(an->buffer)) {
        an->count = 0;
        an->change = buffer_change_count(an->buffer);
    }
}


void
lang_an_bind(struct lang_an *an, const struct language *lang,
             const struct buffer *buffer)
{
    if (an->lang != lang || an->buffer != buffer ||
        (lang != NULL && an->revision != lang->revision)) {
        an->count = 0;
    }
    an->lang = lang;
    an->revision = lang != NULL ? lang->revision : 0;
    an->buffer = buffer;
    if (buffer != NULL && an->change != buffer_change_count(buffer)) {
        an->count = 0;
    }
    if (buffer != NULL) {
        an->change = buffer_change_count(buffer);
    }
}


void
lang_an_resync(struct lang_an *an)
{
    if (an->buffer != NULL) {
        an->change = buffer_change_count(an->buffer);
    }
}


/* The text was changed only in its white space: the states stay as they
 * are. */
static void
an_synchronize(struct lang_an *an)
{
    lang_an_resync(an);
}


static size_t
line_count(const struct lang_an *an)
{
    return buffer_line_count(an->buffer);
}


/* The text of a line; the lines which do not exist are empty. */
static const char *
text_of(const struct lang_an *an, size_t line, size_t *length)
{
    const char *text = buffer_line_text(an->buffer, line, length);

    if (text == NULL) {
        *length = 0;

        return "";
    }

    return text;
}


static int
roles_room(struct lang_an *an, size_t length)
{
    if (an->roles_capacity < length + 1) {
        size_t capacity = length + 1 < 256 ? 256 : length + 1;
        unsigned char *grown = realloc(an->roles, capacity);

        if (grown == NULL) {
            return 1;
        }
        an->roles = grown;
        grown = realloc(an->marks, capacity);
        if (grown == NULL) {
            return 1;
        }
        an->marks = grown;
        an->roles_capacity = capacity;
    }

    return 0;
}


/* ---- Facts about a line ---- */

enum tok_kind {
    TOK_NONE,
    TOK_WORD,
    TOK_SYMBOL,
    TOK_OTHER
};

struct tok {
    enum tok_kind kind;
    char text[LANG_WORD];
    size_t offset;
    int closer;
    int opener;
    size_t pair;
};

struct opener {
    size_t offset;
    size_t pair;
};

struct facts {
    size_t length;
    int blank;
    int code;                   /* There is a token which is code. */
    int comment_only;           /* Comment bytes, and no code. */
    int string_only;            /* The rest of a here document, no code. */
    int preproc_start;          /* The line begins a directive. */
    int preproc;                /* The line is part of a directive. */
    enum lang_mode start_mode;
    int column1;            /* A line of a comment of column 1. */
    size_t first_off;           /* The first byte which is not blank. */
    size_t indent;              /* The width of the white space before it. */
    struct tok first;
    struct tok real_first;      /* The first token after leading closers. */
    struct tok last;
    size_t extra;               /* Closers which close earlier openers. */
    size_t extra_pair[LSTACK];  /* The pairs of the first of them. */
    size_t total;               /* Openers which stay open at the end. */
    struct opener stack[LSTACK];
    size_t nstack;              /* The innermost ones are kept. */
    int ends_cont;
    int host;                   /* Starts or ends outside the tags. */
    int close_tag_only;         /* Holds only the closing tag. */
    struct tok key;             /* real_first, after a label "name :". */
    int key_state;              /* How far the search for a label is. */
    int labels;                 /* The language has labels. */
    int soft;                   /* A directive which is indented as code. */
    int section;                /* A word which only starts a part. */
    int line_string;            /* Starts with a "line-string". */
};


static int
word_is(const char *a, size_t length, const char *b, int case_sensitive)
{
    size_t i;

    if (strlen(b) != length) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        int x = conv_uchar(a[i]);
        int y = conv_uchar(b[i]);

        if (case_sensitive == 0) {
            if (x >= 'A' && x <= 'Z') {
                x += 'a' - 'A';
            }
            if (y >= 'A' && y <= 'Z') {
                y += 'a' - 'A';
            }
        }
        if (x != y) {
            return 0;
        }
    }

    return 1;
}


/* The key of a line is its first token which is not a closer, or the one
 * after a label "name :" when the language has labels. */
static void
note_key(struct facts *f, const struct tok *token)
{
    if (f->key_state == 0) {
        f->key = *token;
        f->key_state = 1;
    } else if (f->key_state == 1) {
        f->key_state = f->labels != 0 && f->key.kind == TOK_WORD &&
            strcmp(token->text, ":") == 0 ? 2 : 3;
    } else if (f->key_state == 2) {
        f->key = *token;
        f->key_state = 3;
    }
}


static void
note_token(struct facts *f, enum tok_kind kind, const char *text,
           size_t length, size_t offset, int opener, int closer, size_t pair)
{
    struct tok token;

    memset(&token, 0, sizeof token);
    token.kind = kind;
    if (length >= LANG_WORD) {
        length = LANG_WORD - 1;
    }
    memcpy(token.text, text, length);
    token.offset = offset;
    token.opener = opener;
    token.closer = closer;
    token.pair = pair;
    f->code = 1;
    if (f->first.kind == TOK_NONE) {
        f->first = token;
    }
    if (f->real_first.kind == TOK_NONE && closer == 0) {
        f->real_first = token;
    }
    if (closer == 0) {
        note_key(f, &token);
    }
    f->last = token;
}


static void
push_opener(struct facts *f, size_t offset, size_t pair)
{
    if (f->nstack == LSTACK) {
        memmove(f->stack, f->stack + 1, (LSTACK - 1) * sizeof f->stack[0]);
        f->nstack--;
    }
    f->stack[f->nstack].offset = offset;
    f->stack[f->nstack].pair = pair;
    f->nstack++;
    f->total++;
}


/* A closer: it takes the nearest opener of its pair, and the ones above it
 * (which were never closed) go with it; with none it closes an earlier
 * line. */
static void
pop_opener(struct facts *f, size_t pair, int lone)
{
    size_t k = f->nstack;

    while (k > 0) {
        k--;
        if (f->stack[k].pair == pair) {
            f->total -= f->nstack - k;
            f->nstack = k;

            return;
        }
    }
    if (f->nstack == 0 && f->total > 0) {
        f->total--;

        return;
    }
    if (f->extra < LSTACK) {
        f->extra_pair[f->extra] = lone != 0 ? pair : SIZE_MAX;
    }
    f->extra++;
}


static int
is_markup_name_start(int c)
{
    return is_alpha(c) || c == '_' || c == ':';
}


static int
is_markup_name_byte(int c)
{
    return is_alpha(c) || is_digit(c) || c == '_' || c == ':' || c == '-' ||
        c == '.';
}


/* The index of the pair with this opening bracket byte, or the closing
 * one; LANG_MAX_PAIRS if there is none.  Words and markup are not taken. */
static size_t
bracket_pair(const struct language *lang, int c, int *closer)
{
    size_t i;

    for (i = 0; i < lang->pair_count; i++) {
        const struct lang_pair *pair = &lang->pairs[i];

        if (pair->is_word != 0 || pair->markup != 0) {
            continue;
        }
        if (conv_uchar(pair->open[0]) == c) {
            *closer = 0;

            return i;
        }
        if (conv_uchar(pair->close[0]) == c) {
            *closer = 1;

            return i;
        }
    }

    return LANG_MAX_PAIRS;
}


static size_t
markup_pair(const struct language *lang)
{
    size_t i;

    for (i = 0; i < lang->pair_count; i++) {
        if (lang->pairs[i].markup != 0) {
            return i;
        }
    }

    return LANG_MAX_PAIRS;
}


static int
any_word_pairs(const struct language *lang)
{
    size_t i;

    for (i = 0; i < lang->pair_count; i++) {
        if (lang->pairs[i].is_word != 0) {
            return 1;
        }
    }

    return 0;
}


/* The pair which a closing word closes.  Several pairs may share the word
 * ("end"): it is the one of the innermost opener of the line which has it,
 * and else the pair "k" which was found. */
static size_t
closed_pair(const struct language *lang, const struct facts *f, size_t k)
{
    size_t top;

    if (f->nstack == 0) {
        return k;
    }
    top = f->stack[f->nstack - 1].pair;
    if (lang->pairs[top].is_word != 0 &&
        strcmp(lang->pairs[top].close, lang->pairs[k].close) == 0) {
        return top;
    }

    return k;
}


/* State of the markup scanner while one line is read. */
struct markup {
    int pending;                /* A start tag is open: no ">" seen yet. */
    int is_void;
    int skip;                   /* In "<?" or "<!": no tag. */
};


/* Handle a "<" or ">" of a markup language at the place; returns the number
 * of bytes used, or zero if the byte is not special.  "voids" are the
 * elements which have no closing tag. */
static size_t
markup_byte(const struct language *lang, const struct lang_words *voids,
            const char *text, size_t length, size_t at, struct facts *f,
            struct markup *state)
{
    size_t pair = markup_pair(lang);
    int c = conv_uchar(text[at]);

    if (c == '<' && at + 1 < length) {
        int next = conv_uchar(text[at + 1]);

        if (next == '/') {
            note_token(f, TOK_SYMBOL, "</", 2, at, 0, 1, pair);
            pop_opener(f, pair, 0);

            return 2;
        }
        if (next == '?' || next == '!') {
            note_token(f, TOK_SYMBOL, "<", 1, at, 0, 0, pair);
            state->skip = 1;

            return 1;
        }
        if (is_markup_name_start(next) != 0) {
            size_t end = at + 1;

            while (end < length &&
                   is_markup_name_byte(conv_uchar(text[end])) != 0) {
                end++;
            }
            state->is_void = 0;
            if (lang_words_has(voids, text + at + 1,
                               end - at - 1, 0) != 0) {
                state->is_void = 1;
            }
            note_token(f, TOK_SYMBOL, "<", 1, at, 1, 0, pair);
            push_opener(f, at, pair);
            state->pending = 1;

            return end - at;
        }

        return 0;
    }
    if (c == '>') {
        if (state->pending != 0) {
            state->pending = 0;
            if ((at > 0 && text[at - 1] == '/') || state->is_void != 0) {
                pop_opener(f, pair, 0);
            }
        }
        state->skip = 0;
        note_token(f, TOK_SYMBOL, ">", 1, at, 0, 0, pair);

        return 1;
    }

    return 0;
}


/* A byte of the text outside the tags: only the tags of its markup count,
 * and a brace which ends a line or starts one (the scripts and styles of a
 * page).  The words and signs of the text are not those of the code.
 * Returns the number of bytes used. */
static size_t
host_byte(const struct language *lang, const char *text, size_t length,
          size_t at, struct facts *f, struct markup *markup)
{
    int c = conv_uchar(text[at]);
    size_t end = at + 1;
    int closer = 0;
    size_t pair;

    if (lang->outer->markup != 0 && (c == '<' || c == '>')) {
        size_t used = markup_byte(lang, &lang->outer->void_elements, text,
                                  length, at, f, markup);

        if (used != 0) {
            return used;
        }
    }
    pair = bracket_pair(lang, c, &closer);
    if (pair != LANG_MAX_PAIRS && c == '{') {
        while (end < length && is_blank(conv_uchar(text[end])) != 0) {
            end++;
        }
        if (end == length) {
            note_token(f, TOK_SYMBOL, "{", 1, at, 1, 0, pair);
            push_opener(f, at, pair);

            return 1;
        }
        end = at + 1;
    }
    if (pair != LANG_MAX_PAIRS && c == '}' && at == f->first_off) {
        note_token(f, TOK_SYMBOL, "}", 1, at, 0, 1, pair);
        pop_opener(f, pair, 0);

        return 1;
    }
    note_token(f, TOK_OTHER, "", 0, at, 0, 0, 0);

    return end - at;
}


/* Whether the state is in a here document or a verbatim string (@" of
 * PowerShell). */
static int
here_document(const struct language *lang, const struct lang_state *state)
{
    return state->mode == LANG_MODE_HEREDOC ||
        state->mode == LANG_MODE_QUOTE ||
        (state->mode == LANG_MODE_STRING &&
         lang->strings[state->index].verbatim != 0);
}


/* Whether the state is in a comment whose marks stand in column 1 (the POD
 * of Perl): the indent leaves its lines alone. */
static int
column1_comment(const struct language *lang, const struct lang_state *state)
{
    return state->mode == LANG_MODE_BLOCK_COMMENT &&
        lang->block_comments[state->index].column1 != 0;
}


/* Whether the state is in a comment whose lines the indent leaves alone
 * (the help text of PowerShell). */
static int
keep_comment(const struct language *lang, const struct lang_state *state)
{
    return state->mode == LANG_MODE_BLOCK_COMMENT &&
        lang->block_comments[state->index].keep != 0;
}


/* Whether the state is in a comment, of the code or of the text around the
 * tags. */
static int
in_comment(const struct lang_state *state)
{
    return state->mode == LANG_MODE_BLOCK_COMMENT ||
        (state->inside == 0 && state->outer_mode == LANG_MODE_BLOCK_COMMENT);
}


/* Whether the closing tag of embedded code stands at the place and nothing
 * but blanks follows. */
static int
starts_close_tag(const struct language *lang, const char *text, size_t length,
                 size_t at)
{
    size_t n = strlen(lang->embed_close);

    if (n == 0 || at + n > length ||
        memcmp(text + at, lang->embed_close, n) != 0) {
        return 0;
    }
    at += n;
    while (at < length && is_blank(conv_uchar(text[at])) != 0) {
        at++;
    }

    return at == length;
}


/* ---- Conditions on block words ---- */

/* Whether the text of the line from "from" on holds, in code, one of the
 * words, or one of the single bytes, of the set. */
static int
has_word(const struct language *lang, const char *text,
         const unsigned char *roles, size_t length, size_t from,
         const struct lang_words *set)
{
    size_t i = from;

    while (i < length) {
        size_t end = i + 1;

        if (roles[i] != LANG_COMMENT && roles[i] != LANG_STRING &&
            roles[i] != LANG_CHARACTER) {
            if (is_word_byte(lang, conv_uchar(text[i])) != 0) {
                while (end < length &&
                       is_word_byte(lang, conv_uchar(text[end])) != 0) {
                    end++;
                }
            }
            if (lang_words_has(set, text + i, end - i,
                               lang->case_sensitive) != 0) {
                return 1;
            }
        }
        i = end;
    }

    return 0;
}


/* The entry of a kind of rule for a word, or NULL. */
static const struct lang_align *
rule_for(const struct language *lang, enum lang_rule kind, const char *text,
         size_t length)
{
    size_t i;

    for (i = 0; i < lang->rules[kind].count; i++) {
        if (word_is(text, length, lang->rules[kind].items[i].word,
                    lang->case_sensitive) != 0) {
            return &lang->rules[kind].items[i];
        }
    }

    return NULL;
}


static int
pair_word_in(const struct language *lang, size_t pair,
             const struct lang_words *set)
{
    const struct lang_pair *p = &lang->pairs[pair];

    return p->is_word != 0 &&
        lang_words_has(set, p->open, strlen(p->open),
                       lang->case_sensitive) != 0;
}


/* The words of a line since the last ";" or bracket. */
struct segment {
    size_t offset[SEGMENT];
    size_t length[SEGMENT];
    size_t count;
};


static void
segment_add(struct segment *s, size_t offset, size_t length)
{
    if (s->count == SEGMENT) {
        memmove(s->offset, s->offset + 1, (SEGMENT - 1) * sizeof s->offset[0]);
        memmove(s->length, s->length + 1, (SEGMENT - 1) * sizeof s->length[0]);
        s->count--;
    }
    s->offset[s->count] = offset;
    s->length[s->count] = length;
    s->count++;
}


/* What a line knows of its surroundings while it is read. */
struct context {
    size_t pair;        /* The pair open at the start, or LANG_MAX_PAIRS. */
    int section;        /* A word of opens-section here starts a part. */
};


/* The innermost pair at the place of the line, or LANG_MAX_PAIRS. */
static size_t
pair_here(const struct facts *f, const struct context *x)
{
    if (f->nstack > 0) {
        return f->stack[f->nstack - 1].pair;
    }

    return f->extra == 0 ? x->pair : LANG_MAX_PAIRS;
}


/* Whether the word text[at, end) opens its pair where it stands. */
static int
word_opens(const struct language *lang, const char *text,
           const unsigned char *roles, size_t length, size_t at, size_t end,
           const struct facts *f, const struct context *x,
           const struct segment *s)
{
    const char *word = text + at;
    size_t size = end - at;
    size_t here = pair_here(f, x);
    const struct lang_align *rule;
    size_t k;

    rule = rule_for(lang, LANG_OPENS_ONLY_IN, word, size);
    if (rule != NULL && (here == LANG_MAX_PAIRS ||
                         pair_word_in(lang, here, &rule->openers) == 0)) {
        return 0;
    }
    if (lang_words_has(&lang->bare_words, word, size,
                       lang->case_sensitive) != 0 &&
        here != LANG_MAX_PAIRS && lang->pairs[here].is_word == 0) {
        return 0;
    }
    rule = rule_for(lang, LANG_OPENS_NOT_AFTER, word, size);
    for (k = 0; rule != NULL && k < s->count; k++) {
        if (lang_words_has(&rule->openers, text + s->offset[k], s->length[k],
                           lang->case_sensitive) != 0) {
            return 0;
        }
    }
    rule = rule_for(lang, LANG_OPENS_NOT_BEFORE, word, size);
    if (rule != NULL &&
        has_word(lang, text, roles, length, end, &rule->openers) != 0) {
        return 0;
    }
    rule = rule_for(lang, LANG_OPENS_ONLY_WITH, word, size);

    return rule == NULL ||
        has_word(lang, text, roles, length, end, &rule->openers) != 0;
}


/* The pair which a word closes because of the words after it ("else
 * generate"), or LANG_MAX_PAIRS. */
static size_t
closes_with(const struct language *lang, const char *text,
            const unsigned char *roles, size_t length, size_t at, size_t end)
{
    const struct lang_align *rule = rule_for(lang, LANG_CLOSES_WITH,
                                             text + at, end - at);
    size_t k;

    if (rule == NULL ||
        has_word(lang, text, roles, length, end, &rule->openers) == 0) {
        return LANG_MAX_PAIRS;
    }
    for (k = 0; k < lang->pair_count; k++) {
        if (pair_word_in(lang, k, &rule->openers) != 0) {
            return k;
        }
    }

    return LANG_MAX_PAIRS;
}


static int
section_owner(struct lang_an *an, size_t line, const struct lang_align *entry);


/* The end of the label ": name" which may follow a closing word in a
 * language with labels, or "at" if there is none. */
static size_t
label_end(const struct language *lang, const char *text, size_t length,
          size_t at)
{
    size_t i = at;
    size_t start;

    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    if (lang->labels == 0 || i + 1 >= length || text[i] != ':' ||
        text[i + 1] == ':' || text[i + 1] == '=') {
        return at;
    }
    i++;
    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    start = i;
    while (i < length && is_word_byte(lang, conv_uchar(text[i])) != 0) {
        i++;
    }

    return i > start ? i : at;
}


/*
 * What surrounds a line.  A word of "opens-section" (the begin of a VHDL
 * generate) starts a part of the block around it when no owner of the word
 * (an opener of its align-with entry, a process) stands between the start of
 * that block and the line.  The search reads the lines above, which uses the
 * roles of the analysis, so it is made before the line itself is read.
 */
static void
line_context(struct lang_an *an, size_t line, struct context *x)
{
    const struct language *lang = an->lang;
    size_t i;

    x->pair = LANG_MAX_PAIRS;
    x->section = 0;
    if (line >= an->count || an->enc[line].line == SIZE_MAX) {
        return;
    }
    x->pair = an->enc[line].pair;
    for (i = 0; i < lang->rules[LANG_OPENS_SECTION].count; i++) {
        const struct lang_align *rule = &lang->rules[LANG_OPENS_SECTION]
            .items[i];
        size_t length;
        const char *text = text_of(an, line, &length);
        size_t n = strlen(rule->word);
        size_t at = 0;
        size_t k;

        if (pair_word_in(lang, x->pair, &rule->openers) == 0) {
            continue;
        }
        while (at < length && is_blank(conv_uchar(text[at])) != 0) {
            at++;
        }
        if (at + n > length ||
            word_is(text + at, n, rule->word, lang->case_sensitive) == 0) {
            continue;
        }
        for (k = 0; k < lang->align_count; k++) {
            if (strcmp(lang->aligns[k].word, rule->word) == 0) {
                x->section = section_owner(an, line, &lang->aligns[k]) == 0;
            }
        }
    }
}


/* Whether a line is a label alone: a word and a colon. */
static int
label_line(const struct language *lang, const char *text, size_t length)
{
    size_t i = 0;
    size_t start;

    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    start = i;
    while (i < length && is_word_byte(lang, conv_uchar(text[i])) != 0) {
        i++;
    }
    if (i == start || i >= length || text[i] != ':') {
        return 0;
    }
    i++;
    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }

    return i == length || text[i] == '#';
}


/*
 * Read a line: the roles, the tokens that count (the first, the first after
 * leading closers, the last), and the brackets which it opens and closes.
 * "in" is the state at the start of the line; "out" gets the state at its
 * end.
 */
static int
analyze(struct lang_an *an, size_t line, const struct lang_state *in,
        struct lang_state *out, struct facts *f)
{
    const struct language *lang = an->lang;
    size_t length;
    const char *text = text_of(an, line, &length);
    const unsigned char *roles;
    struct markup markup;
    char last_closer[LANG_WORD];
    int words = any_word_pairs(lang);
    struct context around;
    struct segment segment;
    size_t i = 0;

    line_context(an, line, &around);
    text = text_of(an, line, &length);
    memset(&segment, 0, sizeof segment);
    memset(f, 0, sizeof *f);
    f->labels = lang->labels;
    memset(&markup, 0, sizeof markup);
    markup.pending = in->tag != 0;
    markup.is_void = in->tag == 2;
    last_closer[0] = '\0';
    if (roles_room(an, length) != 0) {
        return 1;
    }
    *out = *in;
    lang_scan_structure(lang, out, text, length, an->roles, an->marks);
    roles = an->roles;
    f->length = length;
    /* A line of a here document is a line of a string. */
    f->start_mode = in->mode == LANG_MODE_HEREDOC ||
        in->mode == LANG_MODE_QUOTE ? LANG_MODE_STRING : in->mode;
    f->preproc = in->preprocessor != 0;
    f->column1 = column1_comment(lang, in) || column1_comment(lang, out) ||
        keep_comment(lang, in);
    if (lang->outer != NULL && in->inside == 0 &&
        in->outer_mode == LANG_MODE_BLOCK_COMMENT) {
        f->start_mode = LANG_MODE_BLOCK_COMMENT;
    }
    i = lang_code_offset(lang, text, length);
    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    f->first_off = i;
    f->indent = buffer_column_of_offset(an->buffer, line, i);
    f->blank = i == length;
    if (lang->preprocessor != 0 && i < length &&
        roles[i] == LANG_PREPROCESSOR) {
        f->preproc = 1;
        f->preproc_start = in->preprocessor == 0;
    }
    if (f->preproc_start != 0 && lang->directives_indented.count != 0 &&
        conv_uchar(text[i]) == conv_uchar(lang->preprocessor)) {
        size_t from = i + 1;
        size_t end;

        while (from < length && is_blank(conv_uchar(text[from])) != 0) {
            from++;
        }
        end = from;
        while (end < length &&
               is_word_byte(lang, conv_uchar(text[end])) != 0) {
            end++;
        }
        if (lang_words_has(&lang->directives_indented, text + from,
                           end - from, lang->case_sensitive) != 0) {
            f->soft = 1;
        }
    }
    f->line_string = lang->line_string[0] != '\0' &&
        in->mode == LANG_MODE_NORMAL &&
        i + strlen(lang->line_string) <= length &&
        memcmp(text + i, lang->line_string, strlen(lang->line_string)) == 0;
    f->ends_cont = lang_continuation(lang) != 0 && length > 0 &&
        conv_uchar(text[length - 1]) == conv_uchar(lang_continuation(lang));
    if (lang->outer != NULL) {
        f->host = in->inside == 0 || out->inside == 0;
        f->close_tag_only = in->inside != 0 && out->inside == 0 &&
            starts_close_tag(lang, text, length, i);
    }
    if (lang->directive_lines.count != 0 && i < length &&
        roles[i] == LANG_PREPROCESSOR) {
        size_t end = i;

        while (end < length &&
               is_word_byte(lang, conv_uchar(text[end])) != 0) {
            end++;
        }
        /* The lines which a directive goes on are not touched; the first
         * is indented as code. */
        if (in->preprocessor != 0) {
            f->preproc = 1;
        } else if (lang_words_has(&lang->directive_lines, text + i, end - i,
                                  lang->case_sensitive) != 0) {
            f->preproc = 1;
            f->preproc_start = 1;
            f->soft = 1;
        }
    }

    while (i < length) {
        int c = conv_uchar(text[i]);
        int role = roles[i];
        size_t end = i + 1;
        size_t pair;
        int closer = 0;

        if (is_blank(c) != 0) {
            i++;

            continue;
        }
        if (role == LANG_COMMENT) {
            i++;

            continue;
        }
        if (role == LANG_PREPROCESSOR ||
            (f->preproc != 0 && f->soft == 0)) {
            i++;

            continue;
        }
        if (lang->outer != NULL && (an->marks[i] & LANG_MARK_HOST) != 0 &&
            role != LANG_STRING) {
            i += host_byte(lang, text, length, i, f, &markup);

            continue;
        }
        /* Code inside a string is a part of the string here. */
        if ((an->marks[i] & LANG_MARK_CODE) != 0) {
            while (end < length && (an->marks[end] & LANG_MARK_CODE) != 0) {
                end++;
            }
            note_token(f, TOK_OTHER, "", 0, i, 0, 0, 0);
            i = end;

            continue;
        }
        if (role == LANG_STRING || role == LANG_CHARACTER ||
            role == LANG_NUMBER) {
            while (end < length && roles[end] == role &&
                   (an->marks[end] & LANG_MARK_CODE) == 0) {
                end++;
            }
            /* The lines of a here document and its closing word are no
             * code: the statement is that of the line which opened it. */
            if (here_document(lang, in) != 0 && i == f->first_off) {
                f->string_only = 1;
                i = end;

                continue;
            }
            note_token(f, TOK_OTHER, "", 0, i, 0, 0, 0);
            i = end;

            continue;
        }
        if (is_word_byte(lang, c) != 0) {
            size_t k;
            int skipped = 0;
            int found = 0;

            while (end < length &&
                   is_word_byte(lang, conv_uchar(text[end])) != 0 &&
                   roles[end] != LANG_COMMENT) {
                end++;
            }
            for (k = 0; k < lang->suffix_count && last_closer[0] != '\0'; k++) {
                if (strcmp(lang->suffixes[k].word, last_closer) == 0 &&
                    lang_words_has(&lang->suffixes[k].follow, text + i,
                                   end - i, lang->case_sensitive) != 0) {
                    skipped = 1;
                }
            }
            last_closer[0] = '\0';
            if (skipped != 0) {
                segment_add(&segment, i, end - i);
                i = end;

                continue;
            }
            k = closes_with(lang, text, roles, length, i, end);
            if (k != LANG_MAX_PAIRS) {
                note_token(f, TOK_WORD, text + i, end - i, i, 0, 1, k);
                pop_opener(f, k, 0);
                i = end;

                continue;
            }
            if (around.section != 0 &&
                rule_for(lang, LANG_OPENS_SECTION, text + i,
                         end - i) != NULL && i == f->first_off) {
                f->section = 1;
                note_token(f, TOK_WORD, text + i, end - i, i, 0, 0, 0);
                i = end;

                continue;
            }
            for (k = 0; k < lang->pair_count && words != 0 && found == 0;
                 k++) {
                const struct lang_pair *p = &lang->pairs[k];

                if (p->is_word == 0) {
                    continue;
                }
                if (word_is(text + i, end - i, p->open,
                            lang->case_sensitive) != 0 &&
                    word_opens(lang, text, roles, length, i, end, f, &around,
                               &segment) != 0) {
                    note_token(f, TOK_WORD, text + i, end - i, i, 1, 0, k);
                    push_opener(f, i, k);
                    found = 1;
                } else if (word_is(text + i, end - i, p->close,
                                   lang->case_sensitive) != 0) {
                    size_t take = closed_pair(lang, f, k);

                    note_token(f, TOK_WORD, text + i, end - i, i, 0, 1, take);
                    pop_opener(f, take, 0);
                    snprintf(last_closer, sizeof last_closer, "%s", p->close);
                    end = label_end(lang, text, length, end);
                    found = 1;
                }
            }
            if (found == 0) {
                note_token(f, TOK_WORD, text + i, end - i, i, 0, 0, 0);
            }
            segment_add(&segment, i, end - i);
            i = end;

            continue;
        }
        if (lang->markup != 0 && (c == '<' || c == '>')) {
            size_t used = markup_byte(lang, &lang->void_elements, text,
                                      length, i, f, &markup);

            if (used != 0) {
                i += used;

                continue;
            }
        }
        pair = bracket_pair(lang, c, &closer);
        if (pair != LANG_MAX_PAIRS) {
            char one[2];

            segment.count = 0;

            one[0] = conv_char(c);
            one[1] = '\0';
            note_token(f, TOK_SYMBOL, one, 1, i, closer == 0, closer, pair);
            if (closer == 0) {
                push_opener(f, i, pair);
            } else {
                pop_opener(f, pair,
                           lang_words_has(&lang->indent_after_unmatched, one,
                                          1, 1));
            }
            i++;

            continue;
        }
        if (c == ',' || c == ';') {
            if (c == ';') {
                segment.count = 0;
            }
            note_token(f, TOK_SYMBOL, text + i, 1, i, 0, 0, 0);
            i++;

            continue;
        }
        while (end < length && is_blank(conv_uchar(text[end])) == 0 &&
               roles[end] == LANG_NORMAL &&
               is_word_byte(lang, conv_uchar(text[end])) == 0 &&
               text[end] != ',' && text[end] != ';' &&
               bracket_pair(lang, conv_uchar(text[end]), &closer) ==
               LANG_MAX_PAIRS &&
               (lang->markup == 0 || (text[end] != '<' && text[end] != '>'))) {
            end++;
        }
        note_token(f, TOK_SYMBOL, text + i, end - i, i, 0, 0, 0);
        segment_add(&segment, i, end - i);
        i = end;
    }
    /* A start tag which has no ">" yet goes on in the next line. */
    out->tag = markup.pending == 0 ? 0 : 1 + (markup.is_void != 0 ? 1 : 0);
    if (f->soft != 0) {
        f->code = 0;
        f->nstack = 0;
        f->total = 0;
        f->extra = 0;
    }
    f->comment_only = f->code == 0 && f->blank == 0 &&
        f->preproc == 0 && f->string_only == 0;
    /* The end of a text block, and a label alone, end a statement. */
    if ((in->mode == LANG_MODE_HEREDOC &&
         (in->flags & LANG_HEREDOC_BLOCK) != 0 &&
         out->mode == LANG_MODE_NORMAL) ||
        (lang->label_lines != 0 && label_line(lang, text, length) != 0)) {
        note_token(f, TOK_SYMBOL, ";", 1, f->first_off, 0, 0, 0);
        f->string_only = 0;
        f->comment_only = 0;
    }

    return 0;
}


/* Make room for one more line of states. */
static int
an_grow(struct lang_an *an)
{
    size_t capacity;
    struct lang_state *states;
    struct lang_enc *enc;

    if (an->count < an->capacity) {
        return 0;
    }
    capacity = an->capacity == 0 ? 64 : an->capacity * 2;
    states = realloc(an->states, capacity * sizeof *states);
    if (states == NULL) {
        return 1;
    }
    an->states = states;
    enc = realloc(an->enc, capacity * sizeof *enc);
    if (enc == NULL) {
        return 1;
    }
    an->enc = enc;
    an->capacity = capacity;

    return 0;
}


/* Make the states of the lines up to the line known. */
static int
an_extend(struct lang_an *an, size_t line)
{
    size_t lines = line_count(an);

    an_validate(an);
    if (line > lines) {
        line = lines;
    }
    if (an->count == 0) {
        if (an_grow(an) != 0) {
            return 1;
        }
        memset(&an->states[0], 0, sizeof an->states[0]);
        an->enc[0].line = SIZE_MAX;
        an->stack_count = 0;
        an->count = 1;
    }
    while (an->count <= line) {
        size_t l = an->count - 1;
        struct facts *f;
        struct lang_state out;
        size_t k;

        if (an_grow(an) != 0) {
            return 1;
        }
        f = malloc(sizeof *f);
        if (f == NULL) {
            return 1;
        }
        if (analyze(an, l, &an->states[l], &out, f) != 0) {
            free(f);

            return 1;
        }
        for (k = 0; k < f->extra && k < LSTACK; k++) {
            size_t top = an->stack_count;

            /* A closer takes the innermost opener.  One which may stand
             * alone (the closing parenthesis of a case pattern) takes the
             * nearest opener of its pair, with the ones above it, or none. */
            if (f->extra_pair[k] == SIZE_MAX) {
                if (top > 0) {
                    an->stack_count = top - 1;
                }

                continue;
            }
            while (top > 0 && an->stack[top - 1].pair != f->extra_pair[k]) {
                top--;
            }
            if (top > 0) {
                an->stack_count = top - 1;
            }
        }
        for (k = 0; k < f->nstack; k++) {
            if (an->stack_count == an->stack_capacity) {
                size_t more = an->stack_capacity == 0 ? 64 :
                    an->stack_capacity * 2;
                struct lang_enc *grown = realloc(an->stack,
                                                 more * sizeof *grown);

                if (grown == NULL) {
                    free(f);

                    return 1;
                }
                an->stack = grown;
                an->stack_capacity = more;
            }
            an->stack[an->stack_count].line = l;
            an->stack[an->stack_count].index = k;
            an->stack[an->stack_count].pair = f->stack[k].pair;
            an->stack_count++;
        }
        an->states[l + 1] = out;
        if (an->stack_count > 0) {
            an->enc[l + 1] = an->stack[an->stack_count - 1];
        } else {
            an->enc[l + 1].line = SIZE_MAX;
        }
        an->count++;
        free(f);
    }

    return 0;
}


struct lang_state
lang_an_state(struct lang_an *an, size_t line)
{
    struct lang_state zero;

    memset(&zero, 0, sizeof zero);
    if (an_extend(an, line) != 0 || line >= an->count) {
        return zero;
    }

    return an->states[line];
}


static size_t
an_roles(struct lang_an *an, size_t line, const unsigned char **roles,
         int structure)
{
    size_t length;
    const char *text;
    struct lang_state state;

    *roles = NULL;
    if (line >= line_count(an) || an_extend(an, line) != 0) {
        return 0;
    }
    text = text_of(an, line, &length);
    if (roles_room(an, length) != 0) {
        return 0;
    }
    state = an->states[line];
    if (structure != 0) {
        lang_scan_structure(an->lang, &state, text, length, an->roles,
                            an->marks);
    } else {
        lang_scan_marks(an->lang, &state, text, length, an->roles,
                        an->marks);
    }
    *roles = an->roles;

    return length;
}


size_t
lang_an_roles(struct lang_an *an, size_t line, const unsigned char **roles)
{
    return an_roles(an, line, roles, 0);
}


static size_t
an_structure(struct lang_an *an, size_t line, const unsigned char **roles)
{
    return an_roles(an, line, roles, 1);
}


static int
get_facts(struct lang_an *an, size_t line, struct facts *f)
{
    struct lang_state out;

    if (an_extend(an, line) != 0 || line >= an->count) {
        memset(f, 0, sizeof *f);
        f->blank = 1;

        return 1;
    }

    return analyze(an, line, &an->states[line], &out, f);
}


/* ---- Indent: small helpers ---- */

size_t
lang_line_indent(const struct lang_an *an, size_t line)
{
    size_t length;
    const char *text = text_of(an, line, &length);
    size_t i = lang_code_offset(an->lang, text, length);

    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }

    return buffer_column_of_offset(an->buffer, line, i);
}


static size_t
code_zero(const struct language *lang)
{
    return lang->code_column > 0 ? lang->code_column - 1 : 0;
}


static size_t
step_up(const struct language *lang, size_t width)
{
    size_t zero = code_zero(lang);

    if (lang->indent_width != 0) {
        size_t from = width < zero ? zero : width;

        return (from / lang->indent_width + 1) * lang->indent_width;
    }

    return lang_next_tab_stop(lang, width < zero ? zero : width);
}


static size_t
step_down(const struct language *lang, size_t width)
{
    size_t zero = code_zero(lang);
    size_t stop = 0;

    if (width <= zero) {
        return zero;
    }
    for (;;) {
        size_t next = lang->indent_width != 0 ?
            (stop / lang->indent_width + 1) * lang->indent_width :
            lang_next_tab_stop(lang, stop);

        if (next >= width) {
            break;
        }
        stop = next;
    }

    return stop < zero ? zero : stop;
}


size_t
lang_indent_text(const struct language *lang, const struct buffer *buffer,
                 size_t width, char *text, size_t size)
{
    size_t used = 0;
    size_t column = 0;

    LMSB_UNUSED(lang);
    if (lang->use_tabs != 0) {
        while (used < size) {
            size_t next = buffer_next_tab_stop(buffer, column);

            if (next > width) {
                break;
            }
            text[used] = '\t';
            used++;
            column = next;
        }
    }
    while (column < width && used < size) {
        text[used] = ' ';
        used++;
        column++;
    }

    return used;
}


int
lang_set_line_indent(struct buffer *buffer, const struct language *lang,
                     size_t line, size_t width)
{
    size_t length;
    const char *text = buffer_line_text(buffer, line, &length);
    size_t start;
    size_t i;
    size_t room = width + 16;
    char *indent;
    size_t used;
    int rc;

    if (text == NULL) {
        /* The empty line after the last: white space makes a line of it. */
        if (line == buffer_line_count(buffer) && width > 0) {
            char *spaces = malloc(room);

            if (spaces == NULL) {
                return 1;
            }
            used = lang_indent_text(lang, buffer, width, spaces, room);
            rc = buffer_insert(buffer, line, 0, spaces, used);
            free(spaces);

            return rc;
        }

        return 0;
    }
    if (lang_column_comment(lang, text, length) != 0) {
        /* A comment line of the fixed form keeps all of its columns. */
        return 0;
    }
    start = lang_code_offset(lang, text, length);
    i = start;
    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    indent = malloc(room);
    if (indent == NULL) {
        return 1;
    }
    if (start == 0) {
        used = lang_indent_text(lang, buffer, width, indent, room);
    } else {
        /* Behind a number area only spaces are used. */
        size_t column = buffer_column_of_offset(buffer, line, start);

        used = 0;
        while (column < width && used < room) {
            indent[used] = ' ';
            used++;
            column++;
        }
    }
    if (i - start == used && memcmp(indent, text + start, used) == 0) {
        free(indent);

        return 0;
    }
    rc = buffer_replace(buffer, line, start, line, i, indent, used);
    free(indent);

    return rc;
}


/* ---- Indent: where the lines are ---- */

struct ref {
    size_t line;
    size_t offset;
    size_t pair;
};


/* The innermost opener which is not closed at the end of the line. */
static int
enclosing(struct lang_an *an, size_t line, struct ref *ref)
{
    struct facts f;
    const struct lang_enc *enc;

    if (an_extend(an, line + 1) != 0 || line + 1 >= an->count) {
        return 0;
    }
    enc = &an->enc[line + 1];
    if (enc->line == SIZE_MAX || get_facts(an, enc->line, &f) != 0 ||
        enc->index >= f.nstack) {
        return 0;
    }
    ref->line = enc->line;
    ref->offset = f.stack[enc->index].offset;
    ref->pair = enc->pair;

    return 1;
}


/* The opener which is "up" steps outside the innermost one which is open at
 * the end of the line (zero steps: the innermost).  A line which closes
 * several openers of earlier lines ("then ;" of Forth) belongs to the
 * statement of the outermost of them. */
static int
enclosing_up(struct lang_an *an, size_t line, size_t up, struct ref *ref)
{
    size_t steps = up;

    for (;;) {
        struct facts f;
        const struct lang_enc *enc;
        size_t index;

        if (an_extend(an, line + 1) != 0 || line + 1 >= an->count) {
            return 0;
        }
        enc = &an->enc[line + 1];
        if (enc->line == SIZE_MAX ||
            get_facts(an, enc->line, &f) != 0 || enc->index >= f.nstack) {
            return 0;
        }
        index = enc->index;
        while (steps > 0 && index > 0) {
            steps--;
            index--;
        }
        if (steps == 0) {
            ref->line = enc->line;
            ref->offset = f.stack[index].offset;
            ref->pair = f.stack[index].pair;

            return 1;
        }
        if (enc->line == 0) {
            return 0;
        }
        steps = steps - 1 + f.extra;
        line = enc->line - 1;
    }
}


/* The nearest line above which holds code. */
static int
prev_code_line(struct lang_an *an, size_t line, size_t *found)
{
    struct facts f;
    size_t l = line;

    while (l > 0) {
        l--;
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (f.code != 0) {
            *found = l;

            return 1;
        }
    }

    return 0;
}


/* The nearest line above which is not blank. */
static int
prev_text_line(struct lang_an *an, size_t line, size_t *found)
{
    struct facts f;
    size_t l = line;

    while (l > 0) {
        l--;
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (f.blank == 0) {
            *found = l;

            return 1;
        }
    }

    return 0;
}


static int
token_in(const struct language *lang, const struct tok *token,
         const struct lang_words *set)
{
    return token->kind != TOK_NONE &&
        lang_words_has(set, token->text, strlen(token->text),
                       lang->case_sensitive) != 0;
}


/* Whether the opener holds a block: its pair says so, or it is a bracket
 * of "hanging-block" which ends its line (the "{" of a constraint). */
static int
is_block(struct lang_an *an, const struct ref *enc)
{
    const struct language *lang = an->lang;
    const struct lang_pair *pair = &lang->pairs[enc->pair];
    const unsigned char *roles = NULL;
    size_t length;
    const char *text;
    size_t at = enc->offset + 1;

    if (pair->block != 0) {
        return 1;
    }
    if (lang_words_has(&lang->hanging_blocks, pair->open, strlen(pair->open),
                       1) == 0) {
        return 0;
    }
    text = text_of(an, enc->line, &length);
    an_structure(an, enc->line, &roles);
    while (roles != NULL && at < length &&
           (is_blank(conv_uchar(text[at])) != 0 ||
            roles[at] == LANG_COMMENT)) {
        at++;
    }

    return roles != NULL && at >= length;
}


/* Whether the line stands inside an open bracket which aligns, or inside
 * any bracket of single bytes. */
static int
inside_bracket(struct lang_an *an, size_t line)
{
    struct ref enc;

    return enclosing(an, line, &enc) != 0 &&
        an->lang->pairs[enc.pair].is_word == 0;
}


static int
line_has(struct lang_an *an, size_t line, const struct lang_words *set)
{
    const unsigned char *roles = NULL;
    size_t length;
    const char *text = text_of(an, line, &length);

    an_structure(an, line, &roles);

    return roles != NULL &&
        has_word(an->lang, text, roles, length, 0, set) != 0;
}


static int
ends_with(const struct facts *f, const char *token)
{
    return f->last.kind != TOK_NONE && strcmp(f->last.text, token) == 0;
}


/* Whether a line ends in a token which makes the statement go on: one of
 * "goes-on", or of "goes-on-with" on a line which holds one of its words. */
static int
goes_on(struct lang_an *an, size_t line, const struct facts *f)
{
    const struct language *lang = an->lang;
    const struct lang_align *rule;

    if (f->code == 0 || f->total != 0 || f->last.kind == TOK_NONE) {
        return 0;
    }
    rule = rule_for(lang, LANG_GOES_ON_WITH, f->last.text,
                    strlen(f->last.text));
    if (token_in(lang, &f->last, &lang->goes_on) != 0) {
        /* A word which stands alone ("else") is no operator. */
        if (f->last.kind == TOK_WORD && f->last.offset == f->first.offset) {
            return 0;
        }
    } else if (rule == NULL || line_has(an, line, &rule->openers) == 0) {
        return 0;
    }

    {
        struct ref enc;

        if (enclosing(an, line, &enc) == 0) {
            return 1;
        }
        /* In a block of "comma-level" (case) a "," lists labels. */
        if (lang->pairs[enc.pair].is_word != 0) {
            return ends_with(f, ",") == 0 ||
                pair_word_in(lang, enc.pair, &lang->comma_level) == 0;
        }

        /* In a brace which holds a block, a "," still separates. */
        return lang->pairs[enc.pair].block == 0 && is_block(an, &enc) != 0 &&
            ends_with(f, ",") == 0;
    }
}


/* The rule of "header" which the line starts, or NULL. */
static const struct lang_align *
header_rule(const struct language *lang, const struct facts *f)
{
    const struct lang_align *rule = NULL;

    if (f->first.kind != TOK_NONE) {
        rule = rule_for(lang, LANG_HEADER, f->first.text,
                        strlen(f->first.text));
    }
    if (rule == NULL && f->key.kind != TOK_NONE) {
        rule = rule_for(lang, LANG_HEADER, f->key.text, strlen(f->key.text));
    }

    return rule;
}


static int
opens_word_block(const struct language *lang, const struct facts *f)
{
    size_t k;

    for (k = 0; k < f->nstack; k++) {
        if (lang->pairs[f->stack[k].pair].is_word != 0) {
            return 1;
        }
    }

    return 0;
}


/*
 * Whether the code line stands in a header which is not complete: a line
 * above (or itself) starts with a word of "header", and no line from there
 * on has one of the words which end it, a ";" at its end or the opener of a
 * block.  "start" gets the first line of the header.
 */
static int
header_start(struct lang_an *an, size_t line, size_t *start)
{
    const struct language *lang = an->lang;
    size_t l = line;
    size_t count = 0;

    if (lang->rules[LANG_HEADER].count == 0 || inside_bracket(an, line) != 0) {
        return 0;
    }
    while (count < MAX_CHAIN) {
        struct facts f;
        const struct lang_align *rule;
        size_t k;

        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        rule = f.code != 0 ? header_rule(lang, &f) : NULL;
        if (f.code != 0 && opens_word_block(lang, &f) != 0) {
            return 0;
        }
        if (f.code != 0 && ends_with(&f, ";") != 0 &&
            inside_bracket(an, l) == 0) {
            return 0;
        }
        if (rule != NULL) {
            for (k = l; k <= line; k++) {
                if (line_has(an, k, &rule->openers) != 0) {
                    return 0;
                }
            }
            *start = l;

            return 1;
        }
        for (k = 0; f.code != 0 && k < lang->rules[LANG_HEADER].count; k++) {
            if (line_has(an, l,
                         &lang->rules[LANG_HEADER].items[k].openers) != 0) {
                return 0;
            }
        }
        if (l == 0) {
            break;
        }
        l--;
        count++;
    }

    return 0;
}


/* Whether the statement which the line starts with is a whole one, or a
 * part opener, so that a clause word after it does not belong to it. */
static int
is_complete(const struct language *lang, const struct facts *f)
{
    return f->total != 0 || f->section != 0 || ends_with(f, ";") != 0 ||
        token_in(lang, &f->last, &lang->indent_after_end) != 0;
}


/* For "control-bare": whether the line ends in a word of "control-words"
 * ("else"), or in the ")" of a list before which one stands ("if (x)",
 * "function(x)"), so that the body comes on the next line. */
static int
bare_control(struct lang_an *an, size_t line, const struct facts *end)
{
    const struct language *lang = an->lang;
    size_t open_line;
    size_t at;
    size_t first;
    size_t length;
    const char *text;

    if (end->last.kind == TOK_WORD) {
        return token_in(lang, &end->last, &lang->control_words);
    }
    if (strcmp(end->last.text, ")") != 0 ||
        lang_match_bracket(an, line, end->last.offset, 0, &open_line, &at) !=
        LANG_MATCH_FOUND) {
        return 0;
    }
    text = text_of(an, open_line, &length);
    while (at > 0 && is_blank(conv_uchar(text[at - 1])) != 0) {
        at--;
    }
    first = at;
    while (first > 0 && is_word_byte(lang, conv_uchar(text[first - 1])) != 0) {
        first--;
    }

    return first < at &&
        lang_words_has(&lang->control_words, text + first, at - first,
                       lang->case_sensitive) != 0;
}


/* Whether a line which holds a control word and no body yet: "if (x)" or
 * "else" with nothing after, so that the body is on the next line. */
static int
chain_is_header(struct lang_an *an, const struct facts *first, size_t last,
                const struct facts *end)
{
    const struct language *lang = an->lang;
    struct ref enc;

    if (lang->control_bare != 0) {
        return end->total == 0 && bare_control(an, last, end) != 0;
    }
    if (token_in(lang, &first->key, &lang->control_words) == 0 ||
        end->total != 0 || end->last.kind == TOK_NONE ||
        token_in(lang, &end->last, &lang->statement_end) != 0) {
        return 0;
    }
    if (enclosing(an, last, &enc) != 0 && is_block(an, &enc) == 0) {
        return 0;
    }

    return 1;
}


/* The nearest line below which holds code. */
static int
next_code_line(struct lang_an *an, size_t line, size_t *found)
{
    struct facts f;
    size_t lines = line_count(an);
    size_t l;

    for (l = line + 1; l < lines; l++) {
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (f.code != 0) {
            *found = l;

            return 1;
        }
    }

    return 0;
}


/* Whether the byte before the offset, blanks skipped, ends a value: a
 * number, a variable, a quoted text or a closing bracket. */
static int
value_before(struct lang_an *an, size_t line, size_t offset)
{
    const struct language *lang = an->lang;
    size_t length;
    const char *text = text_of(an, line, &length);
    size_t end = offset;
    size_t first;

    while (end > 0 && is_blank(conv_uchar(text[end - 1])) != 0) {
        end--;
    }
    if (end == 0) {
        return 0;
    }
    if (strchr(")]}\"'", text[end - 1]) != NULL) {
        return 1;
    }
    first = end;
    while (first > 0 && is_word_byte(lang, conv_uchar(text[first - 1])) != 0) {
        first--;
    }

    return first < end && (text[first] == '$' ||
                           is_digit(conv_uchar(text[first])) != 0);
}


/* Whether the last token of a code line makes it go on ("a |"). */
static int
ends_with_operator(struct lang_an *an, size_t line, const struct facts *f)
{
    const struct language *lang = an->lang;

    return token_in(lang, &f->last, &lang->continue_after) != 0 ||
        (token_in(lang, &f->last, &lang->continue_after_value) != 0 &&
         value_before(an, line, f->last.offset) != 0);
}


/* Whether the first token of a line puts it after the line above
 * ("->get()"). */
static int
starts_with_operator(const struct language *lang, const struct facts *f)
{
    return f->host == 0 && token_in(lang, &f->first, &lang->continue_before) !=
        0;
}


/* Whether a line starts with an operator which puts it after the line
 * above: not when that ends in a token of "continue-not-after" (the line
 * then starts an element of a list, ".name = 1" or ".case"). */
static int
leading_operator(struct lang_an *an, size_t line, const struct facts *f)
{
    struct facts above;
    size_t q;

    if (starts_with_operator(an->lang, f) == 0) {
        return 0;
    }

    return an->lang->continue_not_after.count == 0 ||
        prev_code_line(an, line, &q) == 0 || get_facts(an, q, &above) != 0 ||
        token_in(an->lang, &above.last, &an->lang->continue_not_after) == 0;
}


/* Whether a line which ends in "," is one of a list of labels which goes on:
 * it, or a line above in the list, starts with a word of "level-with". */
static int
label_continues(struct lang_an *an, size_t line, const struct facts *f,
                size_t *first)
{
    const struct language *lang = an->lang;
    struct facts g = *f;
    size_t l = line;
    size_t count = 0;

    while ((lang->rules[LANG_LEVEL_WITH].count != 0 ||
            lang->list_after.count != 0) && count < MAX_CHAIN &&
           g.code != 0 && ends_with(&g, ",") != 0) {
        size_t q;

        if (g.real_first.kind != TOK_NONE &&
            (token_in(lang, &g.real_first, &lang->list_after) != 0 ||
             rule_for(lang, LANG_LEVEL_WITH, g.real_first.text,
                      strlen(g.real_first.text)) != NULL)) {
            if (first != NULL) {
                *first = l;
            }

            return 1;
        }
        if (prev_code_line(an, l, &q) == 0 || get_facts(an, q, &g) != 0) {
            break;
        }
        l = q;
        count++;
    }

    return 0;
}


/* Whether the statement of a code line goes on in the next code line by an
 * operator at the end of the one or the start of the other. */
static int
operator_continues(struct lang_an *an, size_t line, const struct facts *f)
{
    struct facts next;
    size_t q;

    if (f->host != 0 || f->total != 0) {
        return 0;
    }
    if (ends_with_operator(an, line, f) != 0) {
        return 1;
    }

    return an->lang->continue_before.count != 0 &&
        next_code_line(an, line, &q) != 0 && get_facts(an, q, &next) == 0 &&
        leading_operator(an, q, &next) != 0;
}


/* Whether a code line is one of the later lines of a statement which goes on
 * by operators or by the continuation byte. */
static int
hanging_line(struct lang_an *an, size_t line, const struct facts *f)
{
    struct facts above;
    struct ref enc;
    size_t q;

    if (an->lang->continue_after.count == 0 &&
        an->lang->continue_before.count == 0) {
        return 0;
    }
    if (leading_operator(an, line, f) != 0) {
        return 1;
    }
    if (prev_code_line(an, line, &q) == 0 || get_facts(an, q, &above) != 0 ||
        (enclosing(an, q, &enc) != 0 &&
         an->lang->pairs[enc.pair].block == 0)) {
        return 0;
    }

    return above.ends_cont != 0 ||
        (above.total == 0 && above.host == 0 &&
         ends_with_operator(an, q, &above) != 0);
}


/* Whether the indent of what a line opens counts from the line itself and
 * not from the start of its statement: a line of a statement which goes on by
 * operators, and, in a language which has such lines, a line inside
 * parentheses. */
static int
counts_from_itself(struct lang_an *an, size_t line, const struct facts *f)
{
    struct ref enc;

    /* A line which closes parentheses of lines above ("$b) {") belongs to
     * the line which opened them. */
    if ((an->lang->continue_after.count == 0 &&
         an->lang->continue_before.count == 0) || f->extra != 0) {
        return 0;
    }
    if (line > 0 && f->first.closer == 0 &&
        enclosing(an, line - 1, &enc) != 0 &&
        an->lang->pairs[enc.pair].block == 0) {
        return 1;
    }

    return hanging_line(an, line, f);
}


/* Whether a line may be followed by a statement modifier: it ends, inside
 * no new bracket, in a "}" of its own or in a comma. */
static int
before_modifier(const struct facts *f)
{
    return f->total == 0 && f->extra == 0 && f->first.closer == 0 &&
        ((f->last.closer != 0 && f->last.text[0] == '}') ||
         f->last.text[0] == ',');
}


/* Whether a line is a statement modifier on its own ("unless $x;"). */
static int
modifier_line(const struct language *lang, const struct facts *f)
{
    return token_in(lang, &f->real_first, &lang->modifier_words) != 0 &&
        f->total == 0 && f->extra == 0 && f->last.text[0] == ';';
}


static int
modifier_follows(struct lang_an *an, size_t line, const struct facts *f)
{
    size_t l;

    if (an->lang->modifier_words.count == 0 || before_modifier(f) == 0) {
        return 0;
    }
    for (l = line + 1; l < line_count(an) && l < line + 8; l++) {
        struct facts next;

        if (get_facts(an, l, &next) != 0) {
            break;
        }
        if (next.code != 0) {
            return modifier_line(an->lang, &next);
        }
    }

    return 0;
}


/* Whether the statement of a code line goes on in the next code line. */
static int
statement_continues(struct lang_an *an, size_t line, const struct facts *f)
{
    const struct language *lang = an->lang;
    struct ref enc;
    int inside = enclosing(an, line, &enc);
    size_t start;

    if (inside != 0 && is_block(an, &enc) == 0) {
        return 1;
    }
    if (lang->string_statements != 0 && line + 1 < line_count(an) &&
        an_extend(an, line + 1) == 0 &&
        an->states[line + 1].mode == LANG_MODE_STRING) {
        return 1;
    }
    if (f->ends_cont != 0 || (f->line_string != 0 && f->total == 0) ||
        label_continues(an, line, f, NULL) != 0) {
        return 1;
    }
    if (goes_on(an, line, f) != 0 || header_start(an, line, &start) != 0) {
        return 1;
    }
    if (f->host != 0 || chain_is_header(an, f, line, f) != 0) {
        return 0;
    }
    if (operator_continues(an, line, f) != 0) {
        return 1;
    }

    if (modifier_follows(an, line, f) != 0) {
        return 1;
    }
    /* "grep { ... }" in a chain over lines does not end the statement. */
    if (f->total == 0 && f->extra == 0 && f->last.closer != 0 &&
        token_in(lang, &f->real_first, &lang->chain_words) != 0) {
        size_t q;
        struct facts fq;

        return prev_code_line(an, line, &q) != 0 &&
            get_facts(an, q, &fq) == 0 &&
            statement_continues(an, q, &fq) != 0;
    }

    return lang->continuation_indent != 0 &&
        (inside != 0 || lang->continuation_indent == 2) &&
        f->last.kind != TOK_NONE && f->total == 0 &&
        token_in(lang, &f->last, &lang->statement_end) == 0;
}


/* One step of a continuation by the operator "token" from "width". */
static size_t
step_operator(const struct language *lang, size_t width,
              const struct tok *token)
{
    return token_in(lang, token, &lang->continue_wide) != 0 ?
        width + lang->continue_width : step_up(lang, width);
}


/* Whether a line closes a bracket which an earlier line opened; a closer
 * which may stand alone (the ")" of a case pattern) does not count. */
static int
has_matched_closer(const struct facts *f)
{
    size_t k;

    for (k = 0; k < f->extra && k < LSTACK; k++) {
        if (f->extra_pair[k] == SIZE_MAX) {
            return 1;
        }
    }

    return 0;
}


/* The first line of the statement which the code line ends. */
static size_t
statement_start(struct lang_an *an, size_t line)
{
    size_t start = line;
    size_t count = 0;

    while (count < MAX_CHAIN) {
        size_t q;
        struct facts fq;
        struct ref enc;

        /* A line outside the tags starts what it holds. */
        if (an->lang->outer != NULL && get_facts(an, start, &fq) == 0 &&
            fq.host != 0) {
            break;
        }
        /* A line which closes a bracket in the middle (not at its start)
         * belongs to the statement of the line which opened the bracket,
         * not to the lines inside the bracket. */
        if (start > 0 && get_facts(an, start, &fq) == 0 &&
            has_matched_closer(&fq) != 0 && fq.first.closer == 0 &&
            enclosing_up(an, start - 1, fq.extra - 1, &enc) != 0 &&
            enc.line < start) {
            start = enc.line;
            count++;

            continue;
        }
        if (prev_code_line(an, start, &q) == 0 ||
            get_facts(an, q, &fq) != 0 ||
            statement_continues(an, q, &fq) == 0) {
            break;
        }
        start = q;
        count++;
    }

    return start;
}


/* The first line of the statement which a code line ends: the chain of its
 * continuation lines, and, when that starts with a closing bracket (the "}"
 * of "} else {"), the statement which the bracket closes. */
static size_t
statement_line(struct lang_an *an, size_t line)
{
    size_t s = statement_start(an, line);
    size_t guard = 0;

    while (guard < MAX_BODY && s > 0) {
        struct facts f;
        struct ref enc;

        if (get_facts(an, s, &f) != 0 || f.first.closer == 0 ||
            enclosing_up(an, s - 1, f.extra > 0 ? f.extra - 1 : 0,
                         &enc) == 0) {
            break;
        }
        s = statement_start(an, enc.line);
        guard++;
    }

    return s;
}


/*
 * The indent numbers of braces (item P02): whether a line which starts with
 * a "{" or a "}" is indented one level more than the code which it encloses
 * would put it.  The engine places such a line at the level of its statement
 * (the numbers false); the number of the opening brace (indent-open-brace)
 * and of the closing brace (indent-close-brace) add one level.  The braces
 * which are not inside other braces, those of a function, keep their place
 * unless the three numbers are true (indent-function-braces).  The lines
 * which are inside a brace never count from the indent of the brace, so the
 * shift is added to the result and nothing else changes.
 */
/* Whether the block which the opener "enc" starts is not inside another one:
 * the nearest line above which holds an opener, looking through the closers
 * which start a line ("} else {"), has none. */
static int
outer_block(struct lang_an *an, const struct ref *enc)
{
    struct ref cur = *enc;
    size_t guard = 0;

    while (guard < MAX_CHAIN) {
        struct facts f;
        struct ref above;

        if (cur.line == 0 || enclosing(an, cur.line - 1, &above) == 0) {
            return 1;
        }
        if (get_facts(an, cur.line, &f) != 0 || f.first.closer == 0 ||
            f.first.offset > cur.offset) {
            return 0;
        }
        cur = above;
        guard++;
    }

    return 0;
}


static int
brace_shift(struct lang_an *an, size_t line)
{
    const struct language *lang = an->lang;
    const int *flag = lang->indent_flag;
    struct facts f;
    struct ref enc;
    int closing;
    int outer;

    if (flag[LANG_INDENT_OPEN_BRACE] == 0 &&
        flag[LANG_INDENT_CLOSE_BRACE] == 0) {
        return 0;
    }
    if (get_facts(an, line, &f) != 0 || f.blank != 0 ||
        f.first.text[0] == '\0' || f.first.text[1] != '\0' ||
        (f.first.text[0] != '{' && f.first.text[0] != '}') ||
        (f.first.opener == 0 && f.first.closer == 0)) {
        return 0;
    }
    closing = f.first.closer != 0;
    if (closing != 0) {
        if (line == 0 || enclosing(an, line - 1, &enc) == 0) {
            return 0;
        }
        outer = outer_block(an, &enc);
    } else {
        /* An opening brace counts when nothing else is on its line, and
         * when it holds a block: the brace of a concatenation (Verilog) or
         * of a set (Eiffel) leaves the lines inside to the bracket. */
        if (f.last.offset != f.first.offset ||
            lang->pairs[f.first.pair].block == 0) {
            return 0;
        }
        outer = line == 0 || enclosing(an, line - 1, &enc) == 0;
    }
    if (outer != 0 && (flag[LANG_INDENT_OPEN_BRACE] == 0 ||
                       flag[LANG_INDENT_CLOSE_BRACE] == 0 ||
                       flag[LANG_INDENT_FUNCTION_BRACES] == 0)) {
        return 0;
    }

    return closing != 0 ? flag[LANG_INDENT_CLOSE_BRACE] != 0 :
        flag[LANG_INDENT_OPEN_BRACE] != 0;
}


/* The indent of a line without the shift of its brace: what the lines which
 * count from it go by. */
static size_t
natural_indent(struct lang_an *an, size_t line)
{
    size_t indent = lang_line_indent(an, line);

    return brace_shift(an, line) != 0 ? step_down(an->lang, indent) : indent;
}


/* The indent of the statement which a code line belongs to. */
static size_t
statement_own(struct lang_an *an, size_t line)
{
    return natural_indent(an, statement_line(an, line));
}


/* The line above "s" with the same indent which starts with "if" or the
 * like: the partner of a word of "body-chain" (else), by its align-with
 * entry.  Returns "s" if there is none. */
static size_t
chain_partner(struct lang_an *an, size_t s)
{
    const struct language *lang = an->lang;
    struct facts f;
    struct facts g;
    size_t l = s;
    size_t k;

    if (get_facts(an, s, &f) != 0 ||
        token_in(lang, &f.key, &lang->body_chain) == 0) {
        return s;
    }
    for (k = 0; k < lang->align_count; k++) {
        if (strcmp(lang->aligns[k].word, f.key.text) != 0) {
            continue;
        }
        while (prev_code_line(an, l, &l) != 0 && get_facts(an, l, &g) == 0 &&
               g.indent >= f.indent) {
            if (g.indent == f.indent &&
                token_in(lang, &g.key, &lang->body_chain) == 0 &&
                token_in(lang, &g.key, &lang->aligns[k].openers) != 0) {
                return l;
            }
        }
    }

    return s;
}


/* The indent which the statement after a complete one takes.  A statement
 * which is the body of a control line (an "if" without braces) is followed
 * by a statement at the indent of that line. */
static size_t
statement_base(struct lang_an *an, size_t line)
{
    size_t s = statement_line(an, line);
    size_t base;
    size_t guard = 0;

    /* A clause ("port map") belongs to the statement above it. */
    while (guard < MAX_BODY) {
        struct facts f;
        struct facts above;
        size_t q;

        if (get_facts(an, s, &f) != 0 ||
            token_in(an->lang, &f.key, &an->lang->clause_words) == 0 ||
            prev_code_line(an, s, &q) == 0 ||
            get_facts(an, q, &above) != 0 ||
            is_complete(an->lang, &above) != 0) {
            break;
        }
        s = statement_line(an, q);
        guard++;
    }
    base = natural_indent(an, s);
    guard = 0;

    while (guard < MAX_BODY) {
        size_t q;
        size_t qs;
        struct facts fq;
        struct facts fs;

        s = chain_partner(an, s);
        if (prev_code_line(an, s, &q) == 0) {
            break;
        }
        qs = statement_line(an, q);
        if (get_facts(an, q, &fq) != 0 || get_facts(an, qs, &fs) != 0 ||
            chain_is_header(an, &fs, q, &fq) == 0) {
            break;
        }
        s = qs;
        base = natural_indent(an, s);
        guard++;
    }
    /* The end of the body of a routine (the do of Eiffel) is followed by
     * the next feature, level with the heading of the routine. */
    {
        struct facts first;

        if (an->lang->align_first.count != 0 &&
            get_facts(an, s, &first) == 0 &&
            token_in(an->lang, &first.key, &an->lang->align_first) != 0) {
            base = step_down(an->lang, base);
        }
    }

    return base;
}


/* The indent of the lines inside a bracket (a parenthesis or the like) which
 * is opened on an earlier line than the line P: under the first thing after
 * the bracket, or, when the bracket ends its line, as the first line inside
 * is indented. */
static size_t
bracket_indent(struct lang_an *an, const struct ref *enc, size_t p)
{
    size_t length;
    const char *text = text_of(an, enc->line, &length);
    const unsigned char *roles = NULL;
    size_t at = enc->offset + 1;
    size_t l;

    an_structure(an, enc->line, &roles);
    while (roles != NULL && at < length &&
           (is_blank(conv_uchar(text[at])) != 0 ||
            roles[at] == LANG_COMMENT)) {
        at++;
    }
    if (roles != NULL && at < length) {
        return buffer_column_of_offset(an->buffer, enc->line, at);
    }
    for (l = enc->line + 1; l < p; l++) {
        struct facts f;

        if (get_facts(an, l, &f) == 0 && f.code != 0) {
            return f.indent;
        }
    }

    return lang_line_indent(an, p);
}


/*
 * The indent which a new line takes after the code line P.  "incomplete" is
 * set when the step comes from a statement which is not complete (a body, a
 * continuation), so that a line which opens a block takes "base" instead.
 */
static size_t
next_indent(struct lang_an *an, size_t p, int *incomplete, size_t *base_out)
{
    const struct language *lang = an->lang;
    struct facts f;
    struct ref enc;
    size_t s;
    size_t own;
    int inside;

    *incomplete = 0;
    if (get_facts(an, p, &f) != 0) {
        return 0;
    }
    s = statement_line(an, p);
    own = natural_indent(an, s);
    *base_out = own;
    if (f.nstack > 0) {
        struct opener top = f.stack[f.nstack - 1];
        size_t k = f.nstack;
        size_t steps = 0;
        size_t result;

        if (counts_from_itself(an, p, &f) != 0) {
            own = f.indent;
            *base_out = own;
        }
        result = own;
        if (lang->pairs[top.pair].block == 0) {
            size_t text_length;
            const char *text = text_of(an, p, &text_length);
            const unsigned char *roles = NULL;
            size_t at = top.offset + 1;

            an_structure(an, p, &roles);
            while (roles != NULL && at < text_length &&
                   (is_blank(conv_uchar(text[at])) != 0 ||
                    roles[at] == LANG_COMMENT)) {
                at++;
            }
            if (at < text_length) {
                return buffer_column_of_offset(an->buffer, p, at);
            }

            return step_up(lang, own);
        }
        while (k > 0) {
            k--;
            if (lang->pairs[f.stack[k].pair].block == 0) {
                break;
            }
            steps++;
        }
        while (steps > 0) {
            result = step_up(lang, result);
            steps--;
        }

        return result;
    }
    inside = enclosing(an, p, &enc);
    if (inside != 0 && is_block(an, &enc) == 0) {
        if (lang->control_in_brackets != 0 && f.total == 0 &&
            token_in(lang, &f.key, &lang->control_words) != 0 &&
            bare_control(an, p, &f) != 0) {
            return step_up(lang, f.indent);
        }
        return bracket_indent(an, &enc, p);
    }
    if (f.section != 0) {
        return step_up(lang, f.indent);
    }
    /* The body after a header of several lines (a port list). */
    if (inside != 0 && enc.line != p && statement_start(an, p) == enc.line &&
        pair_word_in(lang, enc.pair, &lang->header_body) != 0) {
        return step_up(lang, lang_line_indent(an, enc.line));
    }
    {
        size_t start;

        if (header_start(an, p, &start) != 0) {
            *incomplete = 1;
            *base_out = lang_line_indent(an, start);

            return step_up(lang, *base_out);
        }
    }
    if (goes_on(an, p, &f) != 0) {
        size_t q;
        struct facts above;

        if (prev_code_line(an, p, &q) != 0 && get_facts(an, q, &above) == 0 &&
            goes_on(an, q, &above) != 0) {
            return f.indent;
        }
        *incomplete = 1;
        *base_out = lang_line_indent(an, statement_start(an, p));

        return step_up(lang, *base_out);
    }
    if (lang->opens_part.count != 0 && f.total == 0 &&
        ends_with(&f, ";") == 0) {
        size_t start = statement_start(an, p);
        struct facts first;

        if (get_facts(an, start, &first) == 0 &&
            token_in(lang, &first.key, &lang->opens_part) != 0) {
            *incomplete = 1;
            *base_out = lang_line_indent(an, start);

            return step_up(lang, *base_out);
        }
    }
    {
        struct facts first;

        if (get_facts(an, s, &first) == 0 &&
            chain_is_header(an, &first, p, &f) != 0) {
            *incomplete = 1;

            return step_up(lang, own);
        }
    }
    /* "const x = if (c)" with the value on the next line. */
    if (lang->control_anywhere != 0 && f.total == 0 && f.extra == 0 &&
        f.last.kind == TOK_SYMBOL && bare_control(an, p, &f) != 0) {
        *incomplete = 1;

        return step_up(lang, own);
    }
    if (f.ends_cont != 0 ||
        (f.host == 0 && f.total == 0 && ends_with_operator(an, p, &f) != 0)) {
        *incomplete = 1;

        return step_operator(lang, own, &f.last);
    }
    if (lang->continuation_indent != 0 &&
        (inside != 0 || lang->continuation_indent == 2) && f.host == 0 &&
        f.last.kind != TOK_NONE && f.total == 0 &&
        token_in(lang, &f.last, &lang->statement_end) == 0) {
        *incomplete = 1;

        return step_up(lang, own);
    }
    if (token_in(lang, &f.last, &lang->indent_after_end) != 0) {
        *incomplete = 1;

        return step_up(lang, own);
    }
    if (token_in(lang, &f.real_first, &lang->chain_words) != 0 &&
        statement_continues(an, p, &f) != 0) {
        return lang_line_indent(an, p);
    }
    if (f.last.closer != 0 && f.extra > 0 &&
        token_in(lang, &f.last, &lang->indent_after_unmatched) != 0 &&
        (p == 0 || enclosing(an, p - 1, &enc) == 0 ||
         enc.pair != f.last.pair)) {
        *incomplete = 1;

        return step_up(lang, own);
    }
    if (token_in(lang, &f.real_first, &lang->indent_after_start) != 0) {
        return step_up(lang, own);
    }
    if (token_in(lang, &f.real_first, &lang->dedent_after_start) != 0) {
        return step_down(lang, own);
    }

    /* A statement which a bracket closes in its middle, in the line of a
     * block bracket which is still open: the next line is inside it. */
    if (inside != 0 && is_block(an, &enc) != 0 && enc.line < p &&
        f.nstack == 0 && statement_start(an, p) == enc.line) {
        return step_up(lang, lang_line_indent(an, enc.line));
    }

    return statement_base(an, p);
}


/* Whether the line "first", which starts with a word of the rules of
 * "align-declaration", declares and has no body: ";" comes before the word
 * ("is") and before any block. */
static int
only_declares(struct lang_an *an, size_t first, size_t before,
              const struct facts *key)
{
    const struct language *lang = an->lang;
    const struct lang_rules *rules = &lang->rules[LANG_ALIGN_DECLARATION];
    size_t i;

    for (i = 0; i < rules->count; i++) {
        size_t l;

        if (token_in(lang, &key->key, &rules->items[i].openers) == 0) {
            continue;
        }
        for (l = first; l < before; l++) {
            struct facts f;

            if (get_facts(an, l, &f) != 0 ||
                ends_with(&f, rules->items[i].word) != 0 ||
                opens_word_block(lang, &f) != 0) {
                return 0;
            }
            if (ends_with(&f, ";") != 0 && inside_bracket(an, l) == 0) {
                return 1;
            }
        }
    }

    return 0;
}


static int
is_block_end(const struct language *lang, const struct tok *token)
{
    size_t i;

    for (i = 0; i < lang->align_count; i++) {
        if (lang->aligns[i].block_end != 0 && token->kind == TOK_WORD &&
            word_is(token->text, strlen(token->text), lang->aligns[i].word,
                    lang->case_sensitive) != 0) {
            return 1;
        }
    }

    return 0;
}


static int
opens_block(const struct language *lang, const struct facts *f)
{
    size_t i;

    if (token_in(lang, &f->last, &lang->indent_after_end) == 0) {
        return 0;
    }
    for (i = 0; i < lang->align_count; i++) {
        if (lang->aligns[i].block_end != 0 &&
            token_in(lang, &f->real_first, &lang->aligns[i].openers) != 0) {
            return 1;
        }
    }

    return 0;
}


/* The indent of the nearest line above, at the same level, which starts
 * with one of the partners of a word.  For a word of "align-skip-closed"
 * (begin) each block of it which is closed on the way takes one partner. */
static int
align_search(struct lang_an *an, size_t line, const struct lang_align *entry,
             size_t *indent)
{
    const struct language *lang = an->lang;
    int skipping = lang_words_has(&lang->skip_closed, entry->word,
                                  strlen(entry->word), lang->case_sensitive);
    size_t closed = 0;          /* Whole blocks which are passed over. */
    size_t bodies = 0;          /* Blocks of align-skip-closed passed. */
    long rel = 0;
    size_t l = line;

    while (l > 0) {
        struct facts f;
        long start;
        long level;

        l--;
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (f.code == 0) {
            continue;
        }
        start = rel - conv_i64(f.total) + conv_i64(f.extra);
        level = start - (f.first.closer != 0 ? 1 : 0);
        if (level < 0) {
            return 0;
        }
        rel = start;
        if (level != 0) {
            continue;
        }
        if (is_block_end(lang, &f.real_first) != 0) {
            closed++;

            continue;
        }
        if (closed > 0) {
            if (opens_block(lang, &f) != 0) {
                closed--;
            }

            continue;
        }
        if (skipping != 0 && f.key.opener != 0 &&
            token_in(lang, &f.key, &lang->skip_closed) != 0) {
            bodies++;
        } else if (token_in(lang, &f.key, &entry->openers) != 0 &&
                   f.key.kind == TOK_WORD &&
                   (entry->block_end == 0 || opens_block(lang, &f) != 0) &&
                   (skipping == 0 || only_declares(an, l, line, &f) == 0)) {
            if (bodies == 0) {
                *indent = f.indent;

                return 1;
            }
            bodies--;
        }
        /* A partner is not looked for outside of an open block. */
        if (opens_block(lang, &f) != 0) {
            return 0;
        }
    }

    return 0;
}


static int
section_owner(struct lang_an *an, size_t line, const struct lang_align *entry)
{
    size_t indent;

    return align_search(an, line, entry, &indent);
}


static const struct lang_align *
align_entry(const struct language *lang, const struct tok *token)
{
    size_t i;

    if (token->kind != TOK_WORD) {
        return NULL;
    }
    for (i = 0; i < lang->align_count; i++) {
        if (word_is(token->text, strlen(token->text), lang->aligns[i].word,
                    lang->case_sensitive) != 0) {
            return &lang->aligns[i];
        }
    }

    return NULL;
}


/* The indent of the opener of a line which continues a block, in a language
 * whose blocks are made by the indent (Python): the nearest line above the
 * code line "prev" with a smaller indent which starts with one of the
 * openers of the word.  A line which starts with a word of outdent-words
 * (else, except) closes its own chain, so the search goes on above it. */
static int
match_search(struct lang_an *an, size_t prev, const struct lang_align *entry,
             size_t *indent)
{
    const struct language *lang = an->lang;
    struct facts f;
    size_t limit;
    size_t l = prev;

    if (get_facts(an, prev, &f) != 0) {
        return 0;
    }
    limit = f.indent;
    while (l > 0) {
        l--;
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (f.code == 0 || f.indent >= limit) {
            continue;
        }
        if (f.real_first.kind == TOK_WORD &&
            token_in(lang, &f.real_first, &entry->openers) != 0) {
            *indent = f.indent;

            return 1;
        }
        if (token_in(lang, &f.real_first, &lang->outdent_words) == 0) {
            return 0;
        }
        limit = f.indent;
    }

    return 0;
}


static const struct lang_align *
match_entry(const struct language *lang, const struct tok *token)
{
    size_t i;

    if (token->kind != TOK_WORD) {
        return NULL;
    }
    for (i = 0; i < lang->match_count; i++) {
        if (word_is(token->text, strlen(token->text), lang->matches[i].word,
                    lang->case_sensitive) != 0) {
            return &lang->matches[i];
        }
    }

    return NULL;
}


static const struct lang_align *
middle_entry(const struct language *lang, const struct tok *token)
{
    size_t i;

    if (token->kind != TOK_WORD) {
        return NULL;
    }
    for (i = 0; i < lang->middle_count; i++) {
        if (word_is(token->text, strlen(token->text), lang->middles[i].word,
                    lang->case_sensitive) != 0) {
            return &lang->middles[i];
        }
    }

    return NULL;
}


/* The line which opens the block that a middle word (else, elif, when)
 * belongs to, if its opener is one of the words of the entry. */
static int
middle_opener(struct lang_an *an, size_t line, const struct lang_align *entry,
              size_t *found)
{
    const struct language *lang = an->lang;
    struct ref enc;
    struct facts f;
    const struct lang_pair *pair;

    if (line == 0 || enclosing(an, line - 1, &enc) == 0) {
        return 0;
    }
    pair = &lang->pairs[enc.pair];
    if (pair->is_word == 0 ||
        lang_words_has(&entry->openers, pair->open, strlen(pair->open),
                       lang->case_sensitive) == 0 ||
        get_facts(an, enc.line, &f) != 0) {
        return 0;
    }
    *found = enc.line;

    return 1;
}


static int
facts_electric(const struct language *lang, const struct facts *f)
{
    return f->first.closer != 0 || f->section != 0 ||
        starts_with_operator(lang, f) != 0 ||
        token_in(lang, &f->key, &lang->clause_words) != 0 ||
        (f->first.opener != 0 && lang->pairs[f->first.pair].block != 0 &&
         lang->pairs[f->first.pair].markup == 0) ||
        token_in(lang, &f->real_first, &lang->outdent_words) != 0 ||
        align_entry(lang, &f->real_first) != NULL ||
        match_entry(lang, &f->real_first) != NULL ||
        middle_entry(lang, &f->real_first) != NULL ||
        (lang->begin_words.count != 0 &&
         (token_in(lang, &f->real_first, &lang->declare_words) != 0 ||
          token_in(lang, &f->real_first, &lang->routine_words) != 0 ||
          token_in(lang, &f->real_first, &lang->begin_words) != 0));
}


/* Whether a line closes a list of words or a text block. */
static int
form_closes(struct lang_an *an, size_t line)
{
    struct lang_state state = lang_an_state(an, line);
    size_t length;
    const char *text = text_of(an, line, &length);
    size_t i = 0;

    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    if (state.mode == LANG_MODE_QUOTE) {
        return (state.flags & LANG_QUOTE_LIST) != 0 && i < length &&
            conv_uchar(text[i]) == state.close;
    }

    return state.mode == LANG_MODE_HEREDOC &&
        (state.flags & LANG_HEREDOC_BLOCK) != 0 &&
        lang_forms_block_closes(an->lang, state.index, text, length) != 0;
}


int
lang_line_electric(struct lang_an *an, size_t line)
{
    struct facts f;

    if (get_facts(an, line, &f) != 0) {
        return 0;
    }
    if (f.start_mode == LANG_MODE_STRING) {
        return form_closes(an, line);
    }
    if (f.start_mode != LANG_MODE_NORMAL) {
        return 0;
    }

    {
        struct facts above;
        size_t p;

        /* "if $x;" after a line which ends in "}". */
        if (modifier_line(an->lang, &f) != 0 &&
            prev_code_line(an, line, &p) != 0 &&
            get_facts(an, p, &above) == 0 && before_modifier(&above) != 0) {
            return 1;
        }
    }

    /* A label which stands level with the opener of its block. */
    if (f.real_first.kind != TOK_NONE &&
        an->lang->rules[LANG_LEVEL_WITH].count != 0 &&
        rule_for(an->lang, LANG_LEVEL_WITH, f.real_first.text,
                 strlen(f.real_first.text)) != NULL) {
        return 1;
    }

    return f.preproc_start != 0 || facts_electric(an->lang, &f);
}


static size_t
calc_regular(struct lang_an *an, size_t line)
{
    size_t q;
    size_t width;

    if (prev_text_line(an, line, &q) == 0) {
        return code_zero(an->lang);
    }
    width = lang_line_indent(an, q);

    return width < code_zero(an->lang) ? code_zero(an->lang) : width;
}


/* The indent of a line which starts with an operator of "continue-before":
 * one step from the start of its statement.  Inside parentheses it goes one
 * step in from the line above, but an operator of "continue-aligned" (&&)
 * lines up as usual. */
static size_t
operator_indent(struct lang_an *an, size_t line, size_t p,
                const struct facts *f, size_t usual)
{
    const struct language *lang = an->lang;
    struct ref enc;
    struct facts above;

    /* ".then()" after a "})" of its own stays level with it. */
    if (get_facts(an, p, &above) == 0 && above.total == 0 &&
        token_in(lang, &above.first, &lang->continue_level_after) != 0) {
        return above.indent;
    }
    if (line > 0 && enclosing(an, line - 1, &enc) != 0 &&
        lang->pairs[enc.pair].block == 0) {
        if (token_in(lang, &f->first, &lang->continue_aligned) != 0 ||
            get_facts(an, p, &above) != 0 || above.first.closer != 0) {
            return usual;
        }

        return leading_operator(an, p, &above) != 0 ?
            above.indent : step_operator(lang, above.indent, &f->first);
    }
    if (get_facts(an, p, &above) == 0 &&
        leading_operator(an, p, &above) != 0 && above.total == 0) {
        return above.indent;
    }

    return step_operator(lang, lang_line_indent(an, statement_line(an, line)),
                         &f->first);
}


/* A line which holds only the closing tag takes the indent of the line with
 * the opening tag, when that line holds nothing else. */
static int
open_tag_indent(struct lang_an *an, size_t line, size_t *indent)
{
    size_t l = line;

    while (l > 0) {
        struct facts f;

        l--;
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (an->states[l].inside == 0) {
            *indent = f.indent;

            return f.code == 0;
        }
    }

    return 0;
}


/* The lines inside a list of words (qw) go one step in and its end goes
 * back; the closing word of a text block takes the indent of the opening. */
static int
inside_form(struct lang_an *an, size_t line, size_t *indent)
{
    const struct language *lang = an->lang;
    struct lang_state state = lang_an_state(an, line);
    size_t first = line;
    int closes = form_closes(an, line);

    /* The other lines of a text block are not touched. */
    if (closes == 0 && (state.mode != LANG_MODE_QUOTE ||
                        (state.flags & LANG_QUOTE_LIST) == 0)) {
        return 0;
    }
    while (first > 0 && an->states[first].mode == state.mode) {
        first--;
    }
    *indent = lang_line_indent(an, first);
    if (closes == 0) {
        *indent = step_up(lang, *indent);
    }

    return 1;
}


/* The indent of a line which starts with a word of "level-with" directly
 * in a block whose statement holds one of the partners ("case" of a
 * "switch"): that of the statement of the block. */
static int
level_with(struct lang_an *an, size_t line, const struct facts *f,
           size_t *indent)
{
    const struct language *lang = an->lang;
    const struct lang_align *rule;
    struct ref enc;
    size_t start;
    size_t l;

    if (f->real_first.kind == TOK_NONE ||
        lang->rules[LANG_LEVEL_WITH].count == 0) {
        return 0;
    }
    rule = rule_for(lang, LANG_LEVEL_WITH, f->real_first.text,
                    strlen(f->real_first.text));
    if (rule == NULL || line == 0 || enclosing(an, line - 1, &enc) == 0 ||
        lang->pairs[enc.pair].block == 0) {
        return 0;
    }
    start = statement_line(an, enc.line);
    for (l = start; l <= enc.line; l++) {
        if (line_has(an, l, &rule->openers) != 0) {
            *indent = lang_line_indent(an, start);

            return 1;
        }
    }

    return 0;
}


/* For "control-anywhere": the indent of the line "x = if (c)" to which a
 * line "else" belongs, which stands two or more lines above it. */
static int
else_of_value(struct lang_an *an, size_t line, const struct facts *f,
              size_t *indent)
{
    size_t l = line;
    size_t count = 0;

    if (an->lang->control_anywhere == 0 ||
        strcmp(f->real_first.text, "else") != 0 || f->first.closer != 0) {
        return 0;
    }
    while (count < 4 && prev_code_line(an, l, &l) != 0) {
        struct facts g;

        if (get_facts(an, l, &g) != 0) {
            break;
        }
        if (g.total == 0 && g.last.kind == TOK_SYMBOL &&
            strcmp(g.key.text, "if") != 0 &&
            bare_control(an, l, &g) != 0) {
            *indent = g.indent;

            return 1;
        }
        count++;
    }

    return 0;
}


static size_t
calc_natural(struct lang_an *an, size_t line)
{
    const struct language *lang = an->lang;
    struct facts fl;
    struct facts fq;
    struct ref enc;
    size_t zero = code_zero(lang);
    size_t q;
    size_t p;
    size_t base = 0;
    size_t result;
    int incomplete = 0;

    if (get_facts(an, line, &fl) != 0) {
        return zero;
    }
    /* A new line of a comment which is left alone starts as the one above. */
    if (fl.blank != 0 && an_extend(an, line) == 0 &&
        keep_comment(lang, &an->states[line]) != 0) {
        return calc_regular(an, line);
    }
    if (fl.start_mode == LANG_MODE_STRING &&
        inside_form(an, line, &result) != 0) {
        return result;
    }
    if (fl.start_mode == LANG_MODE_STRING || fl.column1 != 0) {
        return lang_line_indent(an, line);
    }
    if (fl.start_mode == LANG_MODE_BLOCK_COMMENT) {
        size_t length;
        const char *text = text_of(an, line, &length);

        if (line == 0 || get_facts(an, line - 1, &fq) != 0) {
            return lang_line_indent(an, line);
        }
        if (an_extend(an, line) == 0 &&
            in_comment(&an->states[line - 1]) != 0) {
            return fq.indent;
        }

        return fq.indent + (fl.first_off < length &&
                            text[fl.first_off] == '*' ? 1 : 0);
    }
    if (fl.close_tag_only != 0 && open_tag_indent(an, line, &result) != 0) {
        return result;
    }
    if (fl.preproc_start != 0 && fl.soft == 0) {
        return zero;
    }
    if (modifier_line(lang, &fl) != 0 && prev_code_line(an, line, &p) != 0 &&
        get_facts(an, p, &fq) == 0 && before_modifier(&fq) != 0) {
        size_t start = statement_line(an, p);

        return start == p ? step_up(lang, fq.indent) : fq.indent;
    }
    if (fl.preproc != 0 && fl.soft == 0) {
        return lang_line_indent(an, line);
    }
    if (facts_electric(lang, &fl) == 0 && prev_text_line(an, line, &q) != 0 &&
        get_facts(an, q, &fq) == 0 && fq.comment_only != 0 &&
        fq.column1 == 0) {
        while (q > 0 && an_extend(an, q) == 0 &&
               in_comment(&an->states[q]) != 0) {
            q--;
        }

        result = lang_line_indent(an, q);

        return result < zero ? zero : result;
    }
    if (prev_code_line(an, line, &p) == 0) {
        return zero;
    }
    result = next_indent(an, p, &incomplete, &base);
    /* "F(x => new" and the brace on its own line below it. */
    if (lang->continue_level_after.count != 0 && fl.first.opener != 0 &&
        lang->pairs[fl.first.pair].block != 0 &&
        get_facts(an, p, &fq) == 0 && fq.nstack > 0 &&
        lang->pairs[fq.stack[fq.nstack - 1].pair].block == 0 &&
        fq.last.opener == 0 && strcmp(fq.last.text, ",") != 0) {
        return fq.indent;
    }
    if (fl.first.closer != 0) {
        if (line > 0 && enclosing(an, line - 1, &enc) != 0) {
            if (get_facts(an, enc.line, &fq) == 0 &&
                counts_from_itself(an, enc.line, &fq) != 0) {
                return fq.indent;
            }

            return statement_own(an, enc.line);
        }

        /* A closing word which closes nothing ends the unit (the "end" of
         * an Eiffel class): it stands in the first column. */
        if (fl.first.kind == TOK_WORD && lang->begin_words.count == 0) {
            return zero;
        }

        return result;
    }
    if (token_in(lang, &fl.real_first, &lang->outdent_words) != 0) {
        result = step_down(lang, result);
    }
    if (leading_operator(an, line, &fl) != 0) {
        result = operator_indent(an, line, p, &fl, result);
    }
    {
        const struct lang_align *entry = align_entry(lang, &fl.real_first);
        const struct lang_align *middle = middle_entry(lang, &fl.real_first);
        const struct lang_align *match = match_entry(lang, &fl.real_first);
        size_t found;

        if (match != NULL && match_search(an, p, match, &found) != 0) {
            result = found;
        }

        if (entry != NULL && align_search(an, line, entry, &found) != 0) {
            result = found;
        } else if (entry != NULL && fl.first.closer == 0 &&
                   token_in(lang, &fl.real_first, &lang->align_first) != 0 &&
                   get_facts(an, p, &fq) == 0 && fq.nstack == 0) {
            /* The first part of the first routine: no part above to line
             * up with, so it stands one step in from the heading. */
            result = step_up(lang, statement_own(an, p));
        }
        /* The begin of a process in a generate is no part of the latter. */
        if (middle != NULL && fl.first.opener != 0 &&
            rule_for(lang, LANG_OPENS_SECTION, fl.first.text,
                     strlen(fl.first.text)) != NULL) {
            middle = NULL;
        }
        if (middle != NULL && middle_opener(an, line, middle, &found) != 0) {
            result = statement_own(an, found);
        }
        if (else_of_value(an, line, &fl, &found) != 0) {
            result = found;
        } else if (level_with(an, line, &fl, &found) != 0) {
            result = found;
        } else if (get_facts(an, p, &fq) == 0 &&
                   label_continues(an, p, &fq, &found) != 0) {
            result = step_up(lang, lang_line_indent(an, found));
        } else if (get_facts(an, p, &fq) == 0 && fq.line_string != 0 &&
                   fq.total == 0) {
            /* The next line of the string stays, and so does the empty
             * line which Enter opens below it; a "," after it goes back
             * to the statement. */
            if (fl.line_string != 0 || fl.first.kind == TOK_NONE) {
                result = fq.indent;
            } else if (strcmp(fl.first.text, ",") == 0) {
                result = statement_own(an, p);
            }
        }
    }
    if (fl.first.closer == 0 &&
        token_in(lang, &fl.key, &lang->clause_words) != 0 &&
        get_facts(an, p, &fq) == 0 && is_complete(lang, &fq) == 0) {
        size_t s = statement_line(an, p);

        if (get_facts(an, s, &fq) == 0) {
            result = lang_line_indent(an, s);
            if (token_in(lang, &fq.key, &lang->clause_words) == 0) {
                result = step_up(lang, result);
            }
        }
    }
    if (incomplete != 0 && fl.first.opener != 0 &&
        token_in(lang, &fl.first, &lang->nested_blocks) == 0 &&
        lang->pairs[fl.first.pair].block != 0 &&
        lang->pairs[fl.first.pair].markup == 0) {
        result = base;
    }

    return result < zero ? zero : result;
}


/*
 * The indent numbers of BEGIN and END (item P02), for the languages whose
 * data names the words of the model (begin-words, header-words and
 * declare-words: Pascal, Lazarus, Modula-2).  The engine finds the indent
 * from the lines above, and these rules correct it where the original
 * differs:
 *
 *   - the declarations which follow the header (program, MODULE) are
 *     indented one level with indent-declarations, the body of a routine
 *     (its BEGIN) is one level in from its heading with it, and the BEGIN of
 *     the program stands one level less than that, back at the declarations;
 *   - the statements of a BEGIN block are one level more than the BEGIN with
 *     indent-block-contents, level with it without;
 *   - a BEGIN which is the body of a control statement is one level more than
 *     the statement with indent-begin-end, level with it without;
 *   - the END of a BEGIN is level with its BEGIN, and the END of any other
 *     block is one level more than its opener with indent-block-end.
 */

/* Whether a BEGIN line opens the body of a routine (and not the program): the
 * nearest line above at the same level which is no declaration is the
 * heading of a routine and not the END of one. */
static int
routine_begin(struct lang_an *an, size_t line)
{
    const struct language *lang = an->lang;
    long rel = 0;
    size_t l = line;

    while (l > 0) {
        struct facts f;
        long start;
        long level;

        l--;
        if (get_facts(an, l, &f) != 0) {
            return 0;
        }
        if (f.code == 0) {
            continue;
        }
        start = rel - conv_i64(f.total) + conv_i64(f.extra);
        level = start - (f.first.closer != 0 ? 1 : 0);
        if (level < 0) {
            return 0;
        }
        rel = start;
        if (level != 0) {
            continue;
        }
        if (f.first.closer != 0 ||
            token_in(lang, &f.real_first, &lang->header_words) != 0) {
            return 0;
        }
        if (token_in(lang, &f.real_first, &lang->routine_words) != 0) {
            return 1;
        }
    }

    return 0;
}


/* Whether the line is the body of a control statement above it. */
static int
is_body(struct lang_an *an, size_t line)
{
    struct facts first;
    struct facts last;
    size_t p;

    return prev_code_line(an, line, &p) != 0 &&
        get_facts(an, p, &last) == 0 &&
        get_facts(an, statement_line(an, p), &first) == 0 &&
        chain_is_header(an, &first, p, &last) != 0;
}


static size_t
model_adjust(struct lang_an *an, size_t line, size_t result)
{
    const struct language *lang = an->lang;
    const int *flag = lang->indent_flag;
    struct facts fl;
    struct facts fp;
    struct ref enc;
    size_t p;
    int inside;

    if (lang->begin_words.count == 0 || get_facts(an, line, &fl) != 0 ||
        fl.start_mode != LANG_MODE_NORMAL || fl.preproc != 0) {
        return result;
    }
    inside = line > 0 && enclosing(an, line - 1, &enc) != 0;

    /* The END of a block; one which closes nothing ends a unit. */
    if (fl.first.closer != 0) {
        if (inside == 0) {
            return code_zero(lang);
        }
        if (lang->pairs[enc.pair].is_word != 0) {
            if (pair_word_in(lang, enc.pair, &lang->begin_words) != 0) {
                return lang_line_indent(an, enc.line);
            }
            if (flag[LANG_INDENT_BLOCK_END] != 0) {
                return step_up(lang, result);
            }
        }

        return result;
    }
    /* A declaration after the header. */
    if (fl.real_first.kind == TOK_WORD &&
        (token_in(lang, &fl.real_first, &lang->declare_words) != 0 ||
         token_in(lang, &fl.real_first, &lang->routine_words) != 0)) {
        if (flag[LANG_INDENT_DECLARATIONS] != 0 &&
            prev_code_line(an, line, &p) != 0 &&
            get_facts(an, p, &fp) == 0 &&
            token_in(lang, &fp.real_first, &lang->header_words) != 0) {
            return step_up(lang, result);
        }

        return result;
    }
    /* A BEGIN. */
    if (fl.real_first.kind == TOK_WORD &&
        token_in(lang, &fl.real_first, &lang->begin_words) != 0) {
        if (is_body(an, line) != 0) {
            return flag[LANG_INDENT_BEGIN_END] != 0 ? step_up(lang, result) :
                result;
        }
        if (routine_begin(an, line) != 0) {
            return flag[LANG_INDENT_DECLARATIONS] != 0 ?
                step_up(lang, result) : result;
        }

        return flag[LANG_INDENT_DECLARATIONS] != 0 ? result :
            step_down(lang, result);
    }
    /* A statement of a BEGIN block. */
    if (inside != 0 && flag[LANG_INDENT_BLOCK_CONTENTS] == 0 &&
        pair_word_in(lang, enc.pair, &lang->begin_words) != 0 &&
        is_body(an, line) == 0) {
        size_t opener = lang_line_indent(an, enc.line);

        if (result == step_up(lang, opener)) {
            return opener;
        }
    }

    return result;
}


static size_t
calc_smart(struct lang_an *an, size_t line)
{
    size_t result = model_adjust(an, line, calc_natural(an, line));

    if (brace_shift(an, line) != 0) {
        result = step_up(an->lang, result);
    }

    return result;
}


size_t
lang_calc_indent(struct lang_an *an, size_t line)
{
    switch (an->lang->indent_mode) {
    case LANG_INDENT_NONE:
        return lang_line_indent(an, line);
    case LANG_INDENT_REGULAR:
        return calc_regular(an, line);
    case LANG_INDENT_SMART:
        break;
    default:
        break;
    }

    return calc_smart(an, line);
}


/* ---- Slide ---- */

size_t
lang_slide(struct lang_an *an, struct buffer *buffer, size_t first,
           size_t last, int out)
{
    const struct language *lang = an->lang;
    size_t lines = buffer_line_count(buffer);
    size_t changed = 0;
    size_t l;

    if (lines == 0) {
        return 0;
    }
    if (last >= lines) {
        last = lines - 1;
    }
    if (an_extend(an, last + 1) != 0) {
        return 0;
    }
    for (l = first; l <= last; l++) {
        struct facts f;
        size_t width;
        size_t target;

        if (get_facts(an, l, &f) != 0 || f.blank != 0 || f.column1 != 0 ||
            f.start_mode == LANG_MODE_STRING) {
            continue;
        }
        width = f.indent;
        target = out != 0 ? step_down(lang, width) : step_up(lang, width);
        if (out != 0 && width == 0) {
            continue;
        }
        if (target != width) {
            if (lang_set_line_indent(buffer, lang, l, target) != 0) {
                break;
            }
            changed++;
            an_synchronize(an);
        }
    }

    return changed;
}


/* ---- A growing string ---- */

struct sbuf {
    char *text;
    size_t length;
    size_t capacity;
    int failed;
};


static void
sbuf_add(struct sbuf *sb, const char *bytes, size_t length)
{
    if (sb->failed != 0) {
        return;
    }
    if (sb->length + length + 1 > sb->capacity) {
        size_t capacity = sb->capacity == 0 ? 128 : sb->capacity;
        char *grown;

        while (capacity < sb->length + length + 1) {
            capacity *= 2;
        }
        grown = realloc(sb->text, capacity);
        if (grown == NULL) {
            sb->failed = 1;

            return;
        }
        sb->text = grown;
        sb->capacity = capacity;
    }
    memcpy(sb->text + sb->length, bytes, length);
    sb->length += length;
    sb->text[sb->length] = '\0';
}


static void
sbuf_add_indent(struct sbuf *sb, const struct language *lang,
                const struct buffer *buffer, size_t width)
{
    char *room = malloc(width + 16);
    size_t used;

    if (room == NULL) {
        sb->failed = 1;

        return;
    }
    used = lang_indent_text(lang, buffer, width, room, width + 16);
    sbuf_add(sb, room, used);
    free(room);
}


static void
sbuf_add_spaces(struct sbuf *sb, size_t count)
{
    while (count > 0) {
        sbuf_add(sb, " ", 1);
        count--;
    }
}


/* ---- Comment and uncomment ---- */

/* The line comment mark which a line starts with (after its indent); the
 * longest, or NULL. */
static const char *
line_mark_at(struct lang_an *an, size_t line, size_t *offset)
{
    const struct language *lang = an->lang;
    const unsigned char *roles;
    size_t length = an_structure(an, line, &roles);
    const char *text = text_of(an, line, &length);
    size_t i = lang_code_offset(lang, text, length);
    const char *best = NULL;
    size_t k;

    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    if (roles == NULL || i >= length || roles[i] != LANG_COMMENT) {
        return NULL;
    }
    for (k = 0; k < lang->line_comments.count; k++) {
        const char *mark = lang->line_comments.items[k];
        size_t n = strlen(mark);

        if (i + n <= length &&
            word_is(text + i, n, mark,
                    lang->case_sensitive != 0) != 0 &&
            (best == NULL || n > strlen(best))) {
            best = mark;
        }
    }
    *offset = i;

    return best;
}


/* Whether a line holds only the text (and blanks). */
static int
line_is_only(struct lang_an *an, size_t line, const char *mark)
{
    size_t length;
    const char *text = text_of(an, line, &length);
    size_t i = 0;
    size_t n = strlen(mark);

    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }
    if (i + n > length || memcmp(text + i, mark, n) != 0) {
        return 0;
    }
    i += n;
    while (i < length && is_blank(conv_uchar(text[i])) != 0) {
        i++;
    }

    return i == length;
}


static int
range_has_text(struct lang_an *an, size_t first, size_t last, const char *mark)
{
    size_t l;

    for (l = first; l <= last; l++) {
        size_t length;
        const char *text = text_of(an, l, &length);
        size_t n = strlen(mark);
        size_t i;

        for (i = 0; i + n <= length; i++) {
            if (memcmp(text + i, mark, n) == 0) {
                return 1;
            }
        }
    }

    return 0;
}


size_t
lang_comment_block(struct lang_an *an, struct buffer *buffer, size_t first,
                   size_t last)
{
    const struct language *lang = an->lang;
    size_t lines = buffer_line_count(buffer);
    size_t margin = SIZE_MAX;
    size_t l;
    int as_block;
    size_t changed = 0;
    size_t *indents;
    size_t *offsets;

    if (lines == 0 || first >= lines || first > last) {
        return 0;
    }
    if (last >= lines) {
        last = lines - 1;
    }
    indents = malloc((last - first + 1) * sizeof *indents);
    offsets = malloc((last - first + 1) * sizeof *offsets);
    if (indents == NULL || offsets == NULL) {
        free(indents);
        free(offsets);

        return 0;
    }
    for (l = first; l <= last; l++) {
        struct facts f;
        size_t length;
        const char *text;

        if (get_facts(an, l, &f) != 0) {
            free(indents);
            free(offsets);

            return 0;
        }
        /* A blank line, and a comment line of the fixed form, which is
         * already a comment, are marked by an offset of SIZE_MAX. */
        text = text_of(an, l, &length);
        if (lang_column_comment(lang, text, length) != 0) {
            f.blank = 1;
        }
        indents[l - first] = f.indent;
        offsets[l - first] = f.blank != 0 ? SIZE_MAX : f.first_off;
        if (f.blank == 0 && f.indent < margin) {
            margin = f.indent;
        }
    }
    if (margin == SIZE_MAX) {
        free(indents);
        free(offsets);

        return 0;
    }
    as_block = (lang->comment_block != 0 || lang->line_comments.count == 0) &&
        lang->block_comment_count > 0;
    if (as_block != 0 && lang->line_comments.count > 0 &&
        range_has_text(an, first, last, lang->block_comments[0].close) != 0) {
        as_block = 0;
    }
    if (as_block == 0 && lang->line_comments.count == 0) {
        free(indents);
        free(offsets);

        return 0;
    }

    if (as_block != 0) {
        struct sbuf sb;
        size_t length;
        int rc;

        free(indents);
        free(offsets);
        memset(&sb, 0, sizeof sb);
        sbuf_add_indent(&sb, lang, buffer, margin);
        sbuf_add(&sb, lang->block_comments[0].close,
                 strlen(lang->block_comments[0].close));
        if (last + 1 == lines &&
            buffer_line_end(buffer, last) == LINE_END_NONE) {
            struct sbuf tail;

            memset(&tail, 0, sizeof tail);
            sbuf_add(&tail, "\n", 1);
            sbuf_add(&tail, sb.text, sb.length);
            buffer_line_text(buffer, last, &length);
            rc = tail.failed != 0 ? 1 :
                buffer_insert(buffer, last, length, tail.text, tail.length);
            free(tail.text);
        } else {
            sbuf_add(&sb, "\n", 1);
            rc = sb.failed != 0 ? 1 :
                buffer_insert_lines(buffer, last + 1, sb.text, sb.length);
        }
        free(sb.text);
        if (rc != 0) {
            return 0;
        }
        memset(&sb, 0, sizeof sb);
        sbuf_add_indent(&sb, lang, buffer, margin);
        sbuf_add(&sb, lang->block_comments[0].open,
                 strlen(lang->block_comments[0].open));
        sbuf_add(&sb, "\n", 1);
        rc = sb.failed != 0 ? 1 :
            buffer_insert_lines(buffer, first, sb.text, sb.length);
        free(sb.text);

        return rc != 0 ? 0 : last - first + 3;
    }

    /* The lines are changed from the last to the first, so that what was
     * learnt about the lines which are not changed yet stays true. */
    for (l = last + 1; l > first; l--) {
        size_t k = l - 1 - first;
        struct sbuf sb;
        const char *mark = lang->line_comments.items[0];
        size_t start = 0;
        int rc;

        if (offsets[k] == SIZE_MAX) {
            continue;
        }
        memset(&sb, 0, sizeof sb);
        if (lang->sequence_end != 0) {
            /* The columns before the code area are kept as they are. */
            size_t n;
            const char *line_text = buffer_line_text(buffer, l - 1, &n);

            start = line_text == NULL ? 0 :
                lang_code_offset(lang, line_text, n);
            sbuf_add_spaces(&sb, margin - buffer_column_of_offset(
                                buffer, l - 1, start));
        } else {
            sbuf_add_indent(&sb, lang, buffer, margin);
        }
        sbuf_add(&sb, mark, strlen(mark));
        sbuf_add(&sb, " ", 1);
        sbuf_add_spaces(&sb, indents[k] - margin);
        rc = sb.failed != 0 ? 1 :
            buffer_replace(buffer, l - 1, start, l - 1, offsets[k], sb.text,
                           sb.length);
        free(sb.text);
        if (rc != 0) {
            break;
        }
        changed++;
    }
    free(indents);
    free(offsets);

    return changed;
}


size_t
lang_uncomment_block(struct lang_an *an, struct buffer *buffer, size_t first,
                     size_t last)
{
    const struct language *lang = an->lang;
    size_t lines = buffer_line_count(buffer);
    size_t changed = 0;
    size_t l;
    size_t k;
    size_t *places;
    size_t *lengths;

    if (lines == 0 || first >= lines || first > last) {
        return 0;
    }
    if (last >= lines) {
        last = lines - 1;
    }
    for (k = 0; k < lang->block_comment_count && last > first; k++) {
        if (line_is_only(an, first, lang->block_comments[k].open) != 0 &&
            line_is_only(an, last, lang->block_comments[k].close) != 0) {
            size_t length = 0;
            int rc;

            if (buffer_line_end(buffer, last) == LINE_END_NONE) {
                /* The last line has no end: take the end before it too. */
                size_t before = 0;

                buffer_line_text(buffer, last, &length);
                buffer_line_text(buffer, last - 1, &before);
                rc = buffer_delete(buffer, last - 1, before, last, length);
            } else {
                rc = buffer_delete_lines(buffer, last, 1);
            }
            if (rc != 0 || buffer_delete_lines(buffer, first, 1) != 0) {
                return 0;
            }

            return 2;
        }
    }
    places = malloc((last - first + 1) * sizeof *places);
    lengths = malloc((last - first + 1) * sizeof *lengths);
    if (places == NULL || lengths == NULL) {
        free(places);
        free(lengths);

        return 0;
    }
    for (l = first; l <= last; l++) {
        size_t at = 0;
        const char *mark = line_mark_at(an, l, &at);
        size_t length;
        const char *text = text_of(an, l, &length);
        size_t end;

        places[l - first] = SIZE_MAX;
        if (mark == NULL) {
            continue;
        }
        end = at + strlen(mark);
        if (end < length && text[end] == ' ') {
            end++;
        }
        places[l - first] = at;
        lengths[l - first] = end - at;
    }
    for (l = last + 1; l > first; l--) {
        size_t i = l - 1 - first;

        if (places[i] == SIZE_MAX) {
            continue;
        }
        if (buffer_delete(buffer, l - 1, places[i], l - 1,
                          places[i] + lengths[i]) != 0) {
            break;
        }
        changed++;
    }
    free(places);
    free(lengths);

    return changed;
}


/* ---- Templates ---- */

static const struct lang_template *
find_template(const struct language *lang, const char *name, size_t length)
{
    size_t i;

    for (i = 0; i < lang->template_count; i++) {
        if (word_is(name, length, lang->templates[i].name,
                    lang->case_sensitive) != 0) {
            return &lang->templates[i];
        }
    }

    return NULL;
}


/* ---- The brace style of a template (item C174) ---- */

/* Add a line of template text, with "steps" steps of indent, to the lines. */
static void
brace_add(struct lang_brace_lines *out, size_t steps, const char *text,
          size_t length)
{
    char *to;
    size_t i;

    if (out->count == LANG_BRACE_LINES ||
        steps + length + 1 > LANG_BRACE_LINE_WIDTH) {
        return;
    }
    to = out->text[out->count];
    for (i = 0; i < steps; i++) {
        to[i] = '>';
    }
    memcpy(to + steps, text, length);
    to[steps + length] = '\0';
    out->line[out->count] = to;
    out->count++;
}


/* The length of a text without the blanks at its end. */
static size_t
brace_trimmed(const char *text)
{
    size_t length = strlen(text);

    while (length > 0 && text[length - 1] == ' ') {
        length--;
    }

    return length;
}


/*
 * Put the braces of the lines of a template (or of a sample of code, which
 * has the same form) as the brace style says.  Allman moves an
 * opening brace at the end of a line to a line of its own, at the level of
 * the line, and splits "} else {" into three lines.  Whitesmiths does the
 * same and indents each brace, and the code which it holds, one more level
 * for each block which is open.  The other styles leave the template as it
 * is (the knr style has its braces where the templates have them).
 */
void
lang_brace_apply(int style, char *const *in, size_t count,
                 struct lang_brace_lines *out)
{
    size_t shift = style == LANG_BRACE_WHITESMITHS ? 1 : 0;
    size_t depth = 0;
    size_t k;

    out->count = 0;
    if (style != LANG_BRACE_ALLMAN && style != LANG_BRACE_WHITESMITHS) {
        for (k = 0; k < count && k < LANG_BRACE_LINES; k++) {
            out->line[k] = in[k];
            out->count++;
        }

        return;
    }
    for (k = 0; k < count; k++) {
        const char *body = in[k];
        size_t steps = 0;
        size_t length;

        while (*body == '>') {
            steps++;
            body++;
        }
        length = brace_trimmed(body);
        if (length > 0 && body[0] == '}') {
            /* A closer, with the words after it when it has some. */
            if (depth > 0) {
                depth--;
            }
            if (length > 3 && body[1] == ' ' && body[length - 1] == '{') {
                size_t words = length - 1;

                while (words > 2 && body[words - 1] == ' ') {
                    words--;
                }
                brace_add(out, steps + (depth + 1) * shift, "}", 1);
                brace_add(out, steps + depth * shift, body + 2, words - 2);
                brace_add(out, steps + (depth + 1) * shift, "{", 1);
                depth++;
            } else {
                brace_add(out, steps + (depth + 1) * shift, body, length);
            }
        } else if (length == 1 && body[0] == '{') {
            brace_add(out, steps + (depth + 1) * shift, "{", 1);
            depth++;
        } else if (length > 2 && body[length - 1] == '{' &&
                   body[length - 2] == ' ') {
            size_t head = length - 1;

            while (head > 0 && body[head - 1] == ' ') {
                head--;
            }
            brace_add(out, steps + depth * shift, body, head);
            brace_add(out, steps + (depth + 1) * shift, "{", 1);
            depth++;
        } else if (length == 0 && steps == 0) {
            brace_add(out, 0, body, 0);
        } else {
            brace_add(out, steps + depth * shift, body, length);
        }
    }
}


int
lang_expand_template(struct lang_an *an, struct buffer *buffer, size_t line,
                     size_t offset, size_t *cursor_line,
                     size_t *cursor_column)
{
    const struct language *lang = an->lang;
    size_t length;
    const char *text = buffer_line_text(buffer, line, &length);
    const struct lang_template *template;
    struct lang_brace_lines braced;
    const char **lines;
    size_t count;
    size_t first;
    size_t base;
    size_t k;
    struct sbuf sb;
    int rc;
    int placed = 0;
    int moved = 0;
    size_t at_line = 0;
    size_t at_column = 0;

    if (text == NULL || offset > length) {
        return 1;
    }
    first = lang_code_offset(lang, text, length);
    while (first < length && is_blank(conv_uchar(text[first])) != 0) {
        first++;
    }
    for (k = offset; k < length; k++) {
        if (is_blank(conv_uchar(text[k])) == 0) {
            return 1;
        }
    }
    if (first >= offset) {
        /* The abbreviation may stand in the sequence area (columns 1 to 6). */
        first = 0;
        while (first < length && is_blank(conv_uchar(text[first])) != 0) {
            first++;
        }
        if (first >= offset) {
            return 1;
        }
        moved = 1;
    }
    for (k = first; k < offset; k++) {
        if (is_blank(conv_uchar(text[k])) != 0) {
            return 1;
        }
    }
    template = find_template(lang, text + first, offset - first);
    if (template == NULL || template->count == 0) {
        return 1;
    }
    lang_brace_apply(lang->brace_style, template->lines, template->count,
                     &braced);
    lines = braced.line;
    count = braced.count;
    memset(&sb, 0, sizeof sb);
    if (moved != 0) {
        /* The text starts in the code area, in place of the abbreviation. */
        base = code_zero(lang);
        sbuf_add_indent(&sb, lang, buffer, base);
    } else {
        base = buffer_column_of_offset(buffer, line, first);
        sbuf_add(&sb, text, first);
    }
    for (k = 0; k < count; k++) {
        const char *body = lines[k];
        size_t steps = 0;
        size_t width = base;
        size_t emitted;
        size_t i;
        int stepped;

        while (*body == '>') {
            steps++;
            body++;
        }
        stepped = steps > 0;
        while (steps > 0) {
            width = step_up(lang, width);
            steps--;
        }
        if (k > 0) {
            sbuf_add(&sb, "\n", 1);
            if (*body != '\0' || stepped != 0) {
                sbuf_add_indent(&sb, lang, buffer, width);
            }
        } else if (width > base) {
            sbuf_add_spaces(&sb, width - base);
        }
        emitted = 0;
        for (i = 0; body[i] != '\0'; i++) {
            if (body[i] == '\\' && body[i + 1] == 'c') {
                if (placed == 0) {
                    placed = 1;
                    at_line = line + k;
                    at_column = width + emitted;
                }
                i++;
            } else if (body[i] == '\\' && body[i + 1] == '\\') {
                sbuf_add(&sb, "\\", 1);
                emitted++;
                i++;
            } else {
                sbuf_add(&sb, body + i, 1);
                if ((conv_uchar(body[i]) & 0xc0) != 0x80) {
                    emitted += buffer_char_columns(body, strlen(body), i);
                }
            }
        }
        if (placed == 0 && k + 1 == count) {
            at_line = line + k;
            at_column = width + emitted;
        }
    }
    if (sb.failed != 0) {
        free(sb.text);

        return -1;
    }
    rc = buffer_replace(buffer, line, 0, line, length, sb.text, sb.length);
    free(sb.text);
    if (rc != 0) {
        return -1;
    }
    *cursor_line = at_line;
    *cursor_column = at_column;

    return 0;
}


/* ---- Brackets ---- */

struct bpair {
    int open;
    int close;
};


/* The pairs of bracket bytes of the language, and the angle pair when it is
 * asked for. */
static size_t
effective_pairs(const struct language *lang, int angles, struct bpair *out)
{
    size_t n = 0;
    size_t i;
    int has_angle = 0;

    for (i = 0; i < lang->pair_count; i++) {
        if (lang->pairs[i].is_word != 0) {
            continue;
        }
        if (lang->markup != 0 && lang->pairs[i].markup != 0) {
            /* The tags of a markup language are not a bracket pair. */
            has_angle = 1;

            continue;
        }
        out[n].open = conv_uchar(lang->pairs[i].open[0]);
        out[n].close = conv_uchar(lang->pairs[i].close[0]);
        if (out[n].open == '<') {
            has_angle = 1;
        }
        n++;
    }
    if (angles != 0 && has_angle == 0) {
        out[n].open = '<';
        out[n].close = '>';
        n++;
    }

    return n;
}


/* ---- The tags of a markup language ---- */

enum mtag_kind {
    MTAG_OPEN,
    MTAG_CLOSE,
    MTAG_SINGLE         /* Ends in "/>", a void element, "<?" or "<!". */
};

/* A tag: "<" up to and including the next ">" of the code (not one in a
 * string or a comment). */
struct mtag {
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    int ended;          /* The ">" was found. */
    enum mtag_kind kind;
    char name[64];
};


static int
tag_add(struct mtag **tags, size_t *count, size_t *capacity,
        const struct mtag *tag)
{
    if (*count == *capacity) {
        size_t more = *capacity == 0 ? 64 : *capacity * 2;
        struct mtag *grown = realloc(*tags, more * sizeof *grown);

        if (grown == NULL) {
            return 1;
        }
        *tags = grown;
        *capacity = more;
    }
    (*tags)[*count] = *tag;
    (*count)++;

    return 0;
}


/* The start of a tag at the place, if there is one: fills in the kind and
 * the name of "tag"; returns nonzero if "<" does not start a tag (a lone "<"
 * of the text). */
static int
tag_start(const struct language *lang, const char *text, size_t length,
          size_t at, struct mtag *tag)
{
    size_t from = at + 1;
    size_t end;
    size_t n;

    memset(tag->name, 0, sizeof tag->name);
    tag->kind = MTAG_OPEN;
    if (at + 1 >= length) {
        return 1;
    }
    if (text[at + 1] == '?' || text[at + 1] == '!') {
        tag->kind = MTAG_SINGLE;

        return 0;
    }
    if (text[at + 1] == '/') {
        tag->kind = MTAG_CLOSE;
        from = at + 2;
    }
    if (from >= length || is_markup_name_start(conv_uchar(text[from])) == 0) {
        return 1;
    }
    end = from;
    while (end < length && is_markup_name_byte(conv_uchar(text[end])) != 0) {
        end++;
    }
    n = end - from;
    if (n >= sizeof tag->name) {
        n = sizeof tag->name - 1;
    }
    memcpy(tag->name, text + from, n);
    if (tag->kind == MTAG_OPEN &&
        lang_words_has(&lang->void_elements, text + from, end - from, 0) !=
        0) {
        tag->kind = MTAG_SINGLE;
    }

    return 0;
}


/* The tags of the buffer in order.  A tag with no ">" is the last and has
 * "ended" zero.  Returns nonzero if memory is short. */
static int
markup_tags(struct lang_an *an, struct mtag **out, size_t *count)
{
    size_t lines = line_count(an);
    struct mtag *tags = NULL;
    size_t capacity = 0;
    struct mtag cur;
    int inside = 0;
    size_t l;

    *out = NULL;
    *count = 0;
    memset(&cur, 0, sizeof cur);
    for (l = 0; l < lines; l++) {
        const unsigned char *roles;
        size_t length = an_structure(an, l, &roles);
        const char *text = text_of(an, l, &length);
        size_t i;

        for (i = 0; roles != NULL && i < length; i++) {
            if (inside != 0) {
                if (roles[i] == LANG_NORMAL && text[i] == '>') {
                    cur.end_line = l;
                    cur.end_offset = i;
                    cur.ended = 1;
                    if (cur.kind == MTAG_OPEN && i > 0 && text[i - 1] == '/' &&
                        (l != cur.line || i - 1 > cur.offset)) {
                        cur.kind = MTAG_SINGLE;
                    }
                    if (tag_add(&tags, count, &capacity, &cur) != 0) {
                        free(tags);
                        *count = 0;

                        return 1;
                    }
                    inside = 0;
                }

                continue;
            }
            if (roles[i] == LANG_COMMENT || text[i] != '<' ||
                tag_start(an->lang, text, length, i, &cur) != 0) {
                continue;
            }
            cur.line = l;
            cur.offset = i;
            cur.ended = 0;
            inside = 1;
        }
    }
    if (inside != 0 && tag_add(&tags, count, &capacity, &cur) != 0) {
        free(tags);
        *count = 0;

        return 1;
    }
    *out = tags;

    return 0;
}


/* The byte as a lower case letter, for names which are not case sensitive. */
static int
lower_byte(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}


static int
tag_same_name(const struct language *lang, const struct mtag *a,
              const struct mtag *b)
{
    size_t i = 0;

    while (a->name[i] != '\0' && b->name[i] != '\0') {
        int x = conv_uchar(a->name[i]);
        int y = conv_uchar(b->name[i]);

        if (x != y &&
            (lang->case_sensitive != 0 || lower_byte(x) != lower_byte(y))) {
            return 0;
        }
        i++;
    }

    return a->name[i] == b->name[i];
}


/* The tag which belongs to tag "k": the closing tag of an opening one, the
 * opening tag of a closing one, the tag itself for a single tag.  The count
 * of the tags if there is none. */
static size_t
tag_partner(const struct language *lang, const struct mtag *tags,
            size_t count, size_t k)
{
    size_t depth = 1;
    size_t j;

    if (tags[k].kind == MTAG_SINGLE) {
        return k;
    }
    if (tags[k].kind == MTAG_OPEN) {
        for (j = k + 1; j < count; j++) {
            if (tags[j].kind == MTAG_SINGLE ||
                tag_same_name(lang, &tags[k], &tags[j]) == 0) {
                continue;
            }
            if (tags[j].kind == MTAG_OPEN) {
                depth++;
            } else {
                depth--;
            }
            if (depth == 0) {
                return j;
            }
        }

        return count;
    }
    for (j = k; j > 0; j--) {
        if (tags[j - 1].kind == MTAG_SINGLE ||
            tag_same_name(lang, &tags[k], &tags[j - 1]) == 0) {
            continue;
        }
        if (tags[j - 1].kind == MTAG_CLOSE) {
            depth++;
        } else {
            depth--;
        }
        if (depth == 0) {
            return j - 1;
        }
    }

    return count;
}


/* The partner of the "<" or ">" of a tag: the same byte of the other tag of
 * the element; a single tag matches its own "<" and ">".  A "<" or ">" which
 * is not part of a tag is no bracket. */
static enum lang_match
match_tag(struct lang_an *an, size_t line, size_t offset, size_t *match_line,
          size_t *match_offset)
{
    struct mtag *tags;
    size_t count;
    size_t k;
    size_t p;
    int at_start = 0;
    int to_end;

    if (markup_tags(an, &tags, &count) != 0) {
        return LANG_MATCH_NOT_BRACKET;
    }
    for (k = 0; k < count; k++) {
        if (tags[k].line == line && tags[k].offset == offset) {
            at_start = 1;

            break;
        }
        if (tags[k].ended != 0 && tags[k].end_line == line &&
            tags[k].end_offset == offset) {
            break;
        }
    }
    if (k == count) {
        free(tags);

        return LANG_MATCH_NOT_BRACKET;
    }
    p = tag_partner(an->lang, tags, count, k);
    to_end = (p == k) == (at_start != 0) ? 1 : 0;
    if (p == count || (to_end != 0 && tags[p].ended == 0)) {
        free(tags);

        return LANG_MATCH_NONE;
    }
    *match_line = to_end != 0 ? tags[p].end_line : tags[p].line;
    *match_offset = to_end != 0 ? tags[p].end_offset : tags[p].offset;
    free(tags);

    return LANG_MATCH_FOUND;
}


/* Check the tags with a stack of the open ones: a closing tag must close the
 * innermost open element.  Reports the "<" of the tag which is wrong. */
static enum lang_problem
check_tags(struct lang_an *an, size_t *line, size_t *offset, int *bracket)
{
    struct mtag *tags;
    size_t count;
    size_t *stack;
    size_t depth = 0;
    size_t k;
    enum lang_problem problem = LANG_PROBLEM_NONE;

    if (markup_tags(an, &tags, &count) != 0) {
        return LANG_PROBLEM_NONE;
    }
    stack = malloc((count + 1) * sizeof *stack);
    if (stack == NULL) {
        free(tags);

        return LANG_PROBLEM_NONE;
    }
    for (k = 0; k < count && problem == LANG_PROBLEM_NONE; k++) {
        if (tags[k].ended == 0) {
            problem = LANG_PROBLEM_UNMATCHED_OPEN;
            *line = tags[k].line;
            *offset = tags[k].offset;
        } else if (tags[k].kind == MTAG_OPEN) {
            stack[depth] = k;
            depth++;
        } else if (tags[k].kind == MTAG_CLOSE) {
            if (depth == 0) {
                problem = LANG_PROBLEM_UNMATCHED_CLOSE;
            } else if (tag_same_name(an->lang, &tags[stack[depth - 1]],
                                     &tags[k]) == 0) {
                problem = LANG_PROBLEM_MISMATCH;
            } else {
                depth--;
            }
            *line = tags[k].line;
            *offset = tags[k].offset;
        }
    }
    if (problem == LANG_PROBLEM_NONE && depth > 0) {
        problem = LANG_PROBLEM_UNMATCHED_OPEN;
        *line = tags[stack[depth - 1]].line;
        *offset = tags[stack[depth - 1]].offset;
    }
    if (problem != LANG_PROBLEM_NONE) {
        *bracket = '<';
    }
    free(stack);
    free(tags);

    return problem;
}


enum lang_match
lang_match_bracket(struct lang_an *an, size_t line, size_t offset, int angles,
                   size_t *match_line, size_t *match_offset)
{
    struct bpair pairs[LANG_MAX_PAIRS + 1];
    size_t n = effective_pairs(an->lang, angles, pairs);
    const unsigned char *roles;
    size_t length = an_structure(an, line, &roles);
    const char *text = text_of(an, line, &length);
    size_t lines = line_count(an);
    size_t k = 0;
    size_t depth = 1;
    size_t l;
    int forward = 0;
    int c;

    if (roles == NULL || offset >= length || roles[offset] != LANG_NORMAL) {
        return LANG_MATCH_NOT_BRACKET;
    }
    c = conv_uchar(text[offset]);
    if (an->lang->markup != 0 && (c == '<' || c == '>')) {
        return match_tag(an, line, offset, match_line, match_offset);
    }
    while (k < n && pairs[k].open != c && pairs[k].close != c) {
        k++;
    }
    if (k == n) {
        return LANG_MATCH_NOT_BRACKET;
    }
    forward = pairs[k].open == c;
    l = line;
    if (forward != 0) {
        size_t start = offset + 1;

        for (; l < lines; l++) {
            size_t i;

            length = an_structure(an, l, &roles);
            text = text_of(an, l, &length);
            for (i = start; roles != NULL && i < length; i++) {
                if (roles[i] != LANG_NORMAL) {
                    continue;
                }
                if (conv_uchar(text[i]) == pairs[k].open) {
                    depth++;
                } else if (conv_uchar(text[i]) == pairs[k].close) {
                    depth--;
                    if (depth == 0) {
                        *match_line = l;
                        *match_offset = i;

                        return LANG_MATCH_FOUND;
                    }
                }
            }
            start = 0;
        }

        return LANG_MATCH_NONE;
    }
    {
        size_t end = offset;

        for (;;) {
            size_t i = end;

            length = an_structure(an, l, &roles);
            text = text_of(an, l, &length);
            while (roles != NULL && i > 0) {
                i--;
                if (roles[i] != LANG_NORMAL) {
                    continue;
                }
                if (conv_uchar(text[i]) == pairs[k].close) {
                    depth++;
                } else if (conv_uchar(text[i]) == pairs[k].open) {
                    depth--;
                    if (depth == 0) {
                        *match_line = l;
                        *match_offset = i;

                        return LANG_MATCH_FOUND;
                    }
                }
            }
            if (l == 0) {
                break;
            }
            l--;
            text_of(an, l, &end);
        }
    }

    return LANG_MATCH_NONE;
}


struct bitem {
    size_t line;
    size_t offset;
    size_t pair;
};


static enum lang_problem
check_pairs(struct lang_an *an, int angles, size_t *line, size_t *offset,
            int *bracket)
{
    struct bpair pairs[LANG_MAX_PAIRS + 1];
    size_t n = effective_pairs(an->lang, angles, pairs);
    size_t lines = line_count(an);
    struct bitem *stack = NULL;
    size_t depth = 0;
    size_t capacity = 0;
    size_t l;

    for (l = 0; l < lines; l++) {
        const unsigned char *roles;
        size_t length = an_structure(an, l, &roles);
        const char *text = text_of(an, l, &length);
        size_t i;

        for (i = 0; roles != NULL && i < length; i++) {
            int c = conv_uchar(text[i]);
            size_t k;

            if (roles[i] != LANG_NORMAL) {
                continue;
            }
            for (k = 0; k < n; k++) {
                if (pairs[k].open == c) {
                    if (depth == capacity) {
                        size_t more = capacity == 0 ? 64 : capacity * 2;
                        struct bitem *grown = realloc(stack,
                                                      more * sizeof *stack);

                        if (grown == NULL) {
                            free(stack);

                            return LANG_PROBLEM_NONE;
                        }
                        stack = grown;
                        capacity = more;
                    }
                    stack[depth].line = l;
                    stack[depth].offset = i;
                    stack[depth].pair = k;
                    depth++;
                    break;
                }
                if (pairs[k].close == c) {
                    enum lang_problem problem = LANG_PROBLEM_NONE;

                    if (depth == 0) {
                        problem = LANG_PROBLEM_UNMATCHED_CLOSE;
                    } else if (stack[depth - 1].pair != k) {
                        problem = LANG_PROBLEM_MISMATCH;
                    }
                    if (problem != LANG_PROBLEM_NONE) {
                        char one[2];

                        one[0] = conv_char(c);
                        one[1] = '\0';
                        if (lang_words_has(&an->lang->indent_after_unmatched,
                                           one, 1, 1) != 0) {
                            /* A closer which may stand alone. */
                            break;
                        }
                    }
                    if (problem != LANG_PROBLEM_NONE) {
                        free(stack);
                        *line = l;
                        *offset = i;
                        *bracket = c;

                        return problem;
                    }
                    depth--;
                    break;
                }
            }
        }
    }
    if (depth > 0) {
        size_t k = stack[depth - 1].pair;

        *line = stack[depth - 1].line;
        *offset = stack[depth - 1].offset;
        *bracket = pairs[k].open;
        free(stack);

        return LANG_PROBLEM_UNMATCHED_OPEN;
    }
    free(stack);

    return LANG_PROBLEM_NONE;
}


enum lang_problem
lang_check_brackets(struct lang_an *an, int angles, size_t *line,
                    size_t *offset, int *bracket)
{
    enum lang_problem problem = check_pairs(an, angles, line, offset, bracket);

    if (problem != LANG_PROBLEM_NONE || an->lang->markup == 0) {
        return problem;
    }

    return check_tags(an, line, offset, bracket);
}


/* ---- Routines ---- */

static int
block_bracket(const struct language *lang, int c, int *closer)
{
    size_t i;

    for (i = 0; i < lang->pair_count; i++) {
        const struct lang_pair *pair = &lang->pairs[i];

        if (pair->is_word != 0 || pair->markup != 0 || pair->block == 0) {
            continue;
        }
        if (conv_uchar(pair->open[0]) == c) {
            *closer = 0;

            return 1;
        }
        if (conv_uchar(pair->close[0]) == c) {
            *closer = 1;

            return 1;
        }
    }

    return 0;
}


/* Whether what follows the ")" at the place is a body: "{" comes before a
 * ";" (the words of a declaration after the list are allowed). */
static int
body_follows(struct lang_an *an, size_t line, size_t offset)
{
    size_t lines = line_count(an);
    size_t l = line;
    size_t start = offset + 1;
    size_t parens = 0;

    for (; l < lines && l < line + 40; l++) {
        const unsigned char *roles;
        size_t length = an_structure(an, l, &roles);
        const char *text = text_of(an, l, &length);
        size_t i;

        for (i = start; roles != NULL && i < length; i++) {
            if (roles[i] != LANG_NORMAL) {
                continue;
            }
            if (text[i] == '(') {
                parens++;
            } else if (text[i] == ')' && parens > 0) {
                parens--;
            } else if (text[i] == '{') {
                return 1;
            } else if (parens == 0 && (text[i] == ';' || text[i] == '}')) {
                return 0;
            }
        }
        start = 0;
    }

    return 0;
}


static int
add_routine(struct lang_routine **list, size_t *count, size_t *capacity,
            const char *name, size_t length, size_t line)
{
    struct lang_routine *item;

    if (*count == *capacity) {
        size_t more = *capacity == 0 ? 32 : *capacity * 2;
        struct lang_routine *grown = realloc(*list, more * sizeof **list);

        if (grown == NULL) {
            return 1;
        }
        *list = grown;
        *capacity = more;
    }
    item = &(*list)[*count];
    if (length >= sizeof item->name) {
        length = sizeof item->name - 1;
    }
    memcpy(item->name, name, length);
    item->name[length] = '\0';
    item->line = line;
    (*count)++;

    return 0;
}


/* The end of a name which starts at the place: letters, digits and the
 * word characters, and "::" when the language has scopes. */
static size_t
name_end(const struct language *lang, const char *text, size_t length,
         size_t at)
{
    size_t end = at;

    while (end < length) {
        if (is_word_byte(lang, conv_uchar(text[end])) != 0) {
            end++;
        } else if (lang->routine_scope != 0 && text[end] == ':' &&
                   end + 2 < length && text[end + 1] == ':' &&
                   is_word_byte(lang, conv_uchar(text[end + 2])) != 0) {
            end += 2;
        } else {
            break;
        }
    }

    return end;
}


/* Whether the word before "at" is one of "routine-exclude". */
/* Whether the word, or else the byte, before the offset is one of the set. */
static int
word_before_in(const struct language *lang, const char *text, size_t at,
               const struct lang_words *words)
{
    size_t first;

    while (at > 0 && is_blank(conv_uchar(text[at - 1])) != 0) {
        at--;
    }
    first = at;
    while (first > 0 && is_word_byte(lang, conv_uchar(text[first - 1])) != 0) {
        first--;
    }
    /* No word: the one byte which stands there ("[", "."). */
    if (first == at && at > 0) {
        first--;
    }

    return first < at &&
        lang_words_has(words, text + first, at - first,
                       lang->case_sensitive) != 0;
}


int
lang_routines_range(struct lang_an *an, struct lang_routine_job *job,
                    size_t max_lines)
{
    const struct language *lang = an->lang;
    struct lang_routine *list = job->list;
    size_t capacity = job->capacity;
    size_t found = job->found;
    size_t lines = line_count(an);
    size_t depth = job->depth;
    size_t stop = lines;
    size_t l;

    if (job->line >= lines) {
        return 0;
    }
    if (max_lines < lines - job->line) {
        stop = job->line + max_lines;
    }
    for (l = job->line; l < stop; l++) {
        const unsigned char *roles;
        size_t length = an_structure(an, l, &roles);
        const char *text = text_of(an, l, &length);
        size_t i = lang_code_offset(lang, text, length);
        size_t skip_end = 0;

        while (roles != NULL && i < length) {
            int c = conv_uchar(text[i]);
            size_t end = i + 1;
            int closer = 0;

            if ((roles[i] != LANG_NORMAL && roles[i] != LANG_KEYWORD) ||
                (an->marks[i] & (LANG_MARK_HOST | LANG_MARK_CODE)) != 0) {
                i++;

                continue;
            }
            if (is_word_byte(lang, c) == 0 || is_digit(c) != 0) {
                if (roles[i] == LANG_NORMAL &&
                    block_bracket(lang, c, &closer) != 0) {
                    if (closer == 0) {
                        depth++;
                    } else if (depth > 0) {
                        depth--;
                    }
                }
                i++;

                continue;
            }
            while (end < length &&
                   is_word_byte(lang, conv_uchar(text[end])) != 0) {
                end++;
            }
            if (lang_words_has(&lang->routine_words, text + i, end - i,
                               lang->case_sensitive) != 0 &&
                (lang->routine_c != 0 ||
                 word_before_in(lang, text, i, &lang->routine_exclude) ==
                 0)) {
                size_t j = end;
                size_t name_start;
                size_t finish;

                while (j < length && (is_blank(conv_uchar(text[j])) != 0 ||
                                      (text[j] != '\0' &&
                                       strchr(lang->routine_skip, text[j]) !=
                                       NULL))) {
                    j++;
                }
                if (j < length && text[j] == '(' && lang->routine_c == 0 &&
                    lang->routine_no_receiver == 0) {
                    size_t depth_paren = 0;

                    while (j < length) {
                        if (text[j] == '(') {
                            depth_paren++;
                        } else if (text[j] == ')') {
                            depth_paren--;
                            if (depth_paren == 0) {
                                j++;

                                break;
                            }
                        }
                        j++;
                    }
                    while (j < length &&
                           is_blank(conv_uchar(text[j])) != 0) {
                        j++;
                    }
                }
                name_start = j;
                if (name_start < length && text[name_start] == '~' &&
                    lang->routine_scope != 0) {
                    j++;
                }
                finish = name_end(lang, text, length, j);
                if (finish > name_start && finish - name_start > 0 &&
                    is_digit(conv_uchar(text[name_start])) == 0 &&
                    (lang->routine_c != 0 ||
                     lang_words_has(&lang->routine_exclude, text + name_start,
                                    finish - name_start,
                                    lang->case_sensitive) == 0)) {
                    if (add_routine(&list, &found, &capacity,
                                    text + name_start, finish - name_start,
                                    l) != 0) {
                        free(list);
                        memset(job, 0, sizeof *job);

                        return 1;
                    }
                    skip_end = finish;
                }
                i = end;

                continue;
            }
            if (lang->routine_c != 0 && depth >= lang->routine_min_depth &&
                depth <= lang->routine_max_depth && i >= skip_end &&
                word_before_in(lang, text, i, &lang->routine_not_after) == 0 &&
                lang_words_has(&lang->routine_exclude, text + i, end - i,
                               lang->case_sensitive) == 0) {
                size_t j = end;

                while (j < length && is_blank(conv_uchar(text[j])) != 0) {
                    j++;
                }
                if (j < length && text[j] == '(') {
                    size_t ml;
                    size_t mo;
                    size_t start = i;

                    enum lang_match matched = lang_match_bracket(an, l, j, 0,
                                                                 &ml, &mo);
                    int accepted = 0;

                    if (matched == LANG_MATCH_FOUND) {
                        accepted = body_follows(an, ml, mo);
                    } else if (matched == LANG_MATCH_NOT_BRACKET) {
                        /* Parentheses are no brackets of this language: only
                         * an empty list, as in a shell function, counts. */
                        size_t k = j + 1;

                        length = an_structure(an, l, &roles);
                        text = text_of(an, l, &length);
                        while (k < length &&
                               is_blank(conv_uchar(text[k])) != 0) {
                            k++;
                        }
                        if (k < length && text[k] == ')') {
                            accepted = body_follows(an, l, k);
                        }
                    }
                    if (accepted != 0) {
                        if (lang->routine_scope != 0) {
                            while (start > 0 &&
                                   (is_word_byte(lang,
                                                 conv_uchar(text[start - 1])) !=
                                    0 ||
                                    text[start - 1] == ':' ||
                                    text[start - 1] == '~')) {
                                start--;
                            }
                        }
                        if (add_routine(&list, &found, &capacity,
                                        text + start, end - start, l) != 0) {
                            free(list);
                            memset(job, 0, sizeof *job);

                            return 1;
                        }
                    }
                    /* The roles array belongs to the last call. */
                    length = an_structure(an, l, &roles);
                    text = text_of(an, l, &length);
                }
            }
            i = end;
        }
    }
    job->list = list;
    job->capacity = capacity;
    job->found = found;
    job->depth = depth;
    job->line = stop;

    return 0;
}


int
lang_routines_done(const struct lang_an *an,
                   const struct lang_routine_job *job)
{
    return job->line >= line_count(an);
}


int
lang_routines(struct lang_an *an, struct lang_routine **routines,
              size_t *count)
{
    struct lang_routine_job job;

    memset(&job, 0, sizeof job);
    if (lang_routines_range(an, &job, SIZE_MAX) != 0) {
        return 1;
    }
    *routines = job.list;
    *count = job.found;

    return 0;
}
