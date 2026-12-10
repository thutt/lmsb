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
 * The lexer and the preprocessor of the macro language.  See macro_lex.h.
 */

#include "macro_lex.h"
#include "conv.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_CHUNK_UNITS 8192
#define MAX_COND_DEPTH 32
#define MAX_EXPAND_DEPTH 16


union arena_unit {
    long long integer;
    long double real;
    void *pointer;
};

struct macro_arena_chunk {
    struct macro_arena_chunk *next;
    size_t used;
    size_t units;
    union arena_unit data[1];
};

struct define {
    char *name;
    size_t length;
    struct macro_tokens body;
};

struct cond {
    int parent_active;
    int taking;
    int taken;
};

struct lexer {
    const struct macro_lex_env *env;
    struct macro_error *error;
    struct macro_tokens *out;
    struct define *defines;
    size_t define_count;
    size_t define_capacity;
    struct cond conds[MAX_COND_DEPTH];
    size_t cond_count;
    size_t include_depth;
    size_t brace_depth;
    int expand;
};

struct source {
    const char *file;
    const char *text;
    size_t length;
    size_t pos;
    int line;
    int column;
    int at_line_start;
};

struct punct {
    const char *text;
    enum macro_tok kind;
};

struct keyword {
    const char *text;
    enum macro_tok kind;
};

static const struct punct puncts[] = {
    { "...", TOK_ELLIPSIS },
    { "::", TOK_SCOPE },
    { "<<=", TOK_SHLEQ },
    { ">>=", TOK_SHREQ },
    { "++", TOK_INC },
    { "--", TOK_DEC },
    { "==", TOK_EQ },
    { "!=", TOK_NE },
    { "<=", TOK_LE },
    { ">=", TOK_GE },
    { "&&", TOK_ANDAND },
    { "||", TOK_OROR },
    { "<<", TOK_SHL },
    { ">>", TOK_SHR },
    { "+=", TOK_PLUSEQ },
    { "-=", TOK_MINUSEQ },
    { "*=", TOK_STAREQ },
    { "/=", TOK_SLASHEQ },
    { "%=", TOK_PERCENTEQ },
    { "&=", TOK_AMPEQ },
    { "|=", TOK_PIPEEQ },
    { "^=", TOK_CARETEQ },
    { "(", TOK_LPAREN },
    { ")", TOK_RPAREN },
    { "{", TOK_LBRACE },
    { "}", TOK_RBRACE },
    { "[", TOK_LBRACKET },
    { "]", TOK_RBRACKET },
    { ";", TOK_SEMI },
    { ",", TOK_COMMA },
    { ":", TOK_COLON },
    { "?", TOK_QUESTION },
    { "~", TOK_TILDE },
    { "+", TOK_PLUS },
    { "-", TOK_MINUS },
    { "*", TOK_STAR },
    { "/", TOK_SLASH },
    { "%", TOK_PERCENT },
    { "&", TOK_AMP },
    { "|", TOK_PIPE },
    { "^", TOK_CARET },
    { "!", TOK_BANG },
    { "<", TOK_LT },
    { ">", TOK_GT },
    { "=", TOK_ASSIGN }
};

static const struct keyword keywords[] = {
    { "int", TOK_KW_INT },
    { "string", TOK_KW_STRING },
    { "void", TOK_KW_VOID },
    { "list", TOK_KW_LIST },
    { "bool", TOK_KW_BOOL },
    { "true", TOK_KW_TRUE },
    { "false", TOK_KW_FALSE },
    { "static", TOK_KW_STATIC },
    { "module", TOK_KW_MODULE },
    { "if", TOK_KW_IF },
    { "else", TOK_KW_ELSE },
    { "while", TOK_KW_WHILE },
    { "do", TOK_KW_DO },
    { "for", TOK_KW_FOR },
    { "switch", TOK_KW_SWITCH },
    { "case", TOK_KW_CASE },
    { "default", TOK_KW_DEFAULT },
    { "break", TOK_KW_BREAK },
    { "continue", TOK_KW_CONTINUE },
    { "return", TOK_KW_RETURN },
    { "loop", TOK_KW_LOOP }
};


void *
macro_arena_alloc(struct macro_arena *arena, size_t size)
{
    struct macro_arena_chunk *chunk = arena->chunks;
    size_t units = (size + sizeof (union arena_unit) - 1) /
                   sizeof (union arena_unit);
    void *result;

    if (units == 0) {
        units = 1;
    }
    if (chunk == NULL || chunk->used + units > chunk->units) {
        size_t want = units > ARENA_CHUNK_UNITS ? units : ARENA_CHUNK_UNITS;

        chunk = calloc(1, sizeof *chunk +
                          (want - 1) * sizeof (union arena_unit));
        if (chunk == NULL) {
            return NULL;
        }
        chunk->units = want;
        chunk->next = arena->chunks;
        arena->chunks = chunk;
    }
    result = &chunk->data[chunk->used];
    chunk->used += units;
    return result;
}


char *
macro_arena_strndup(struct macro_arena *arena, const char *text,
                    size_t length)
{
    char *copy = macro_arena_alloc(arena, length + 1);

    if (copy != NULL) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}


void
macro_arena_free(struct macro_arena *arena)
{
    struct macro_arena_chunk *chunk = arena->chunks;

    while (chunk != NULL) {
        struct macro_arena_chunk *next = chunk->next;

        free(chunk);
        chunk = next;
    }
    arena->chunks = NULL;
}


void
macro_error_file(struct macro_error *error, const char *file)
{
    size_t length = strlen(file);

    if (length >= sizeof error->file) {
        file += length - (sizeof error->file - 1);
    }
    snprintf(error->file, sizeof error->file, "%s", file);
}


void
macro_error_set(struct macro_error *error, const char *file, int line,
                int column, const char *format, ...)
{
    va_list args;

    if (error == NULL) {
        return;
    }
    memset(error, 0, sizeof *error);
    va_start(args, format);
    vsnprintf(error->message, sizeof error->message, format, args);
    va_end(args);
    if (file != NULL) {
        macro_error_file(error, file);
    }
    error->line = line;
    error->column = column;
}


void
macro_includes_free(struct macro_includes *includes)
{
    size_t i;

    for (i = 0; i < includes->count; i++) {
        struct macro_included *inc = includes->items[i];

        free(inc->file);
        macro_tokens_free(&inc->tokens);
        macro_arena_free(&inc->arena);
        free(inc);
    }
    free(includes->items);
    memset(includes, 0, sizeof *includes);
}


void
macro_tokens_free(struct macro_tokens *tokens)
{
    free(tokens->items);
    tokens->items = NULL;
    tokens->count = 0;
    tokens->capacity = 0;
}


static int
tokens_push(struct macro_tokens *tokens, const struct macro_token *token)
{
    if (tokens->count == tokens->capacity) {
        size_t capacity = tokens->capacity == 0 ? 256 : tokens->capacity * 2;
        struct macro_token *items;

        items = realloc(tokens->items, capacity * sizeof *items);
        if (items == NULL) {
            return 1;
        }
        tokens->items = items;
        tokens->capacity = capacity;
    }
    tokens->items[tokens->count] = *token;
    tokens->count++;
    return 0;
}


static void
lexer_error(struct lexer *lx, const struct source *src, int line, int column,
            const char *format, ...)
{
    va_list args;
    char text[sizeof lx->error->message];

    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    macro_error_set(lx->error, src->file, line, column, "%s", text);
}


static int
lexer_oom(struct lexer *lx, const struct source *src)
{
    lexer_error(lx, src, src->line, src->column, "out of memory");
    return 1;
}


static int
is_ident_start(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}


static int
is_ident_char(int c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}


static int
is_digit(int c)
{
    return c >= '0' && c <= '9';
}


static int
hex_value(int c)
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


/* The byte at an offset from the position, or -1 at the end of the text. */
static int
peek(const struct source *src, size_t offset)
{
    if (src->pos + offset >= src->length) {
        return -1;
    }
    return conv_uchar(src->text[src->pos + offset]);
}


static void
advance(struct source *src)
{
    int c = peek(src, 0);

    if (c < 0) {
        return;
    }
    src->pos++;
    if (c == '\n') {
        src->line++;
        src->column = 1;
        src->at_line_start = 1;
    } else {
        src->column++;
        if (c != ' ' && c != '\t' && c != '\r') {
            src->at_line_start = 0;
        }
    }
}


/* Skip blanks and comments.  Returns nonzero on an unterminated comment. */
static int
skip_space(struct lexer *lx, struct source *src)
{
    for (;;) {
        int c = peek(src, 0);

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
            c == '\f' || c == '\v') {
            advance(src);
        } else if (c == '/' && peek(src, 1) == '/') {
            while (peek(src, 0) >= 0 && peek(src, 0) != '\n') {
                advance(src);
            }
        } else if (c == '/' && peek(src, 1) == '*') {
            int line = src->line;
            int column = src->column;

            advance(src);
            advance(src);
            while (peek(src, 0) >= 0 &&
                   !(peek(src, 0) == '*' && peek(src, 1) == '/')) {
                advance(src);
            }
            if (peek(src, 0) < 0) {
                lexer_error(lx, src, line, column, "unterminated comment");
                return 1;
            }
            advance(src);
            advance(src);
        } else {
            return 0;
        }
    }
}


static int
lex_number(struct lexer *lx, struct source *src, struct macro_token *tok)
{
    uint64_t value = 0;
    int hex = 0;

    if (peek(src, 0) == '0' && (peek(src, 1) == 'x' || peek(src, 1) == 'X')) {
        hex = 1;
        advance(src);
        advance(src);
        if (hex_value(peek(src, 0)) < 0) {
            lexer_error(lx, src, tok->line, tok->column,
                        "hexadecimal constant has no digits");
            return 1;
        }
    }
    for (;;) {
        int c = peek(src, 0);
        int found = hex ? hex_value(c) : (is_digit(c) ? c - '0' : -1);
        uint64_t digit = conv_u64(found);

        if (found < 0) {
            break;
        }
        if (hex ? (value >> 60) != 0 :
            value > (UINT64_MAX - digit) / 10u) {
            lexer_error(lx, src, tok->line, tok->column,
                        "integer constant too large");
            return 1;
        }
        value = value * (hex ? 16u : 10u) + digit;
        advance(src);
    }
    if (is_ident_char(peek(src, 0))) {
        lexer_error(lx, src, tok->line, tok->column, "invalid number");
        return 1;
    }
    if (!hex && value > INT64_MAX) {
        lexer_error(lx, src, tok->line, tok->column,
                    "integer constant too large");
        return 1;
    }
    tok->kind = TOK_INT;
    tok->value = macro_int_from_bits(value);
    return 0;
}


/*
 * Read one escape after a backslash (the backslash is consumed already) and
 * give the byte.  Returns -1 on an error.  \n, \t, \r, \\, \", \' and \xHH
 * are known; any other character stands for itself (the sources use \; ).
 */
static int
lex_escape(struct lexer *lx, struct source *src, int line, int column)
{
    int c = peek(src, 0);

    if (c < 0 || c == '\n') {
        lexer_error(lx, src, line, column, "unterminated escape");
        return -1;
    }
    advance(src);
    switch (c) {
    case 'n':
        return '\n';

    case 't':
        return '\t';

    case 'r':
        return '\r';

    case 'x': {
        int value = 0;
        int digits = 0;

        while (digits < 2 && hex_value(peek(src, 0)) >= 0) {
            value = value * 16 + hex_value(peek(src, 0));
            advance(src);
            digits++;
        }
        if (digits == 0) {
            lexer_error(lx, src, line, column, "\\x has no hex digits");
            return -1;
        }
        return value;
    }

    default:
        return c;
    }
}


static int
lex_char(struct lexer *lx, struct source *src, struct macro_token *tok)
{
    int value;

    advance(src);
    if (peek(src, 0) == '\\') {
        advance(src);
        value = lex_escape(lx, src, tok->line, tok->column);
        if (value < 0) {
            return 1;
        }
    } else if (peek(src, 0) < 0 || peek(src, 0) == '\n' ||
               peek(src, 0) == '\'') {
        lexer_error(lx, src, tok->line, tok->column,
                    "bad character constant");
        return 1;
    } else {
        value = peek(src, 0);
        advance(src);
    }
    if (peek(src, 0) != '\'') {
        lexer_error(lx, src, tok->line, tok->column,
                    "unterminated or too long character constant");
        return 1;
    }
    advance(src);
    tok->kind = TOK_INT;
    tok->value = value;
    return 0;
}


static int
lex_string(struct lexer *lx, struct source *src, struct macro_token *tok)
{
    size_t capacity = 32;
    size_t length = 0;
    char *buffer = malloc(capacity);
    int result = 1;

    if (buffer == NULL) {
        return lexer_oom(lx, src);
    }
    advance(src);
    for (;;) {
        int c = peek(src, 0);

        if (c < 0 || c == '\n') {
            lexer_error(lx, src, tok->line, tok->column,
                        "unterminated string");
            break;
        }
        advance(src);
        if (c == '"') {
            buffer[length] = '\0';
            tok->text = macro_arena_strndup(lx->env->arena, buffer, length);
            tok->length = length;
            tok->kind = TOK_STRING;
            if (tok->text == NULL) {
                lexer_oom(lx, src);
            } else {
                result = 0;
            }
            break;
        }
        if (c == '\\') {
            c = lex_escape(lx, src, tok->line, tok->column);
            if (c < 0) {
                break;
            }
        }
        if (c == 0) {
            lexer_error(lx, src, tok->line, tok->column,
                        "a string cannot hold a zero byte");
            break;
        }
        if (length + 2 > capacity) {
            char *bigger;

            capacity *= 2;
            bigger = realloc(buffer, capacity);
            if (bigger == NULL) {
                lexer_oom(lx, src);
                break;
            }
            buffer = bigger;
        }
        if (length + 1 > lx->env->limits->max_string) {
            lexer_error(lx, src, tok->line, tok->column,
                        "string constant longer than %zu bytes",
                        lx->env->limits->max_string);
            break;
        }
        buffer[length] = conv_char(c);
        length++;
    }
    free(buffer);
    return result;
}


static int
lex_ident(struct lexer *lx, struct source *src, struct macro_token *tok)
{
    size_t start = src->pos;
    size_t length;
    size_t i;

    if (peek(src, 0) == '.') {
        advance(src);
    }
    while (is_ident_char(peek(src, 0))) {
        advance(src);
    }
    length = src->pos - start;
    tok->kind = TOK_IDENT;
    for (i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        if (strlen(keywords[i].text) == length &&
            memcmp(keywords[i].text, src->text + start, length) == 0) {
            tok->kind = keywords[i].kind;
            break;
        }
    }
    tok->text = macro_arena_strndup(lx->env->arena, src->text + start,
                                    length);
    tok->length = length;
    if (tok->text == NULL) {
        return lexer_oom(lx, src);
    }
    return 0;
}


static int
lex_punct(struct lexer *lx, struct source *src, struct macro_token *tok)
{
    size_t i;

    for (i = 0; i < sizeof puncts / sizeof puncts[0]; i++) {
        size_t length = strlen(puncts[i].text);

        if (src->pos + length <= src->length &&
            memcmp(src->text + src->pos, puncts[i].text, length) == 0) {
            size_t k;

            for (k = 0; k < length; k++) {
                advance(src);
            }
            tok->kind = puncts[i].kind;
            tok->text = puncts[i].text;
            tok->length = length;
            return 0;
        }
    }
    lexer_error(lx, src, tok->line, tok->column,
                "unexpected character '%c'", conv_char(peek(src, 0)));
    return 1;
}


static struct define *
find_define(struct lexer *lx, const char *name, size_t length)
{
    size_t i;

    for (i = 0; i < lx->define_count; i++) {
        if (lx->defines[i].length == length &&
            memcmp(lx->defines[i].name, name, length) == 0) {
            return &lx->defines[i];
        }
    }
    return NULL;
}


static int
cond_active(const struct lexer *lx)
{
    if (lx->cond_count == 0) {
        return 1;
    }
    return lx->conds[lx->cond_count - 1].taking;
}


/*
 * Put a token into the output, replacing a defined name by its body.  "stack"
 * holds the definitions being expanded, which are not expanded again.
 */
static int
emit(struct lexer *lx, const struct macro_token *tok, struct define **stack,
     size_t depth)
{
    struct define *def = NULL;

    if (!cond_active(lx)) {
        return 0;
    }
    if (tok->kind == TOK_IDENT && lx->expand) {
        def = find_define(lx, tok->text, tok->length);
    }
    if (def != NULL) {
        size_t i;

        for (i = 0; i < depth; i++) {
            if (stack[i] == def) {
                def = NULL;
                break;
            }
        }
    }
    if (def != NULL) {
        size_t i;

        if (depth >= MAX_EXPAND_DEPTH) {
            macro_error_set(lx->error, tok->file, tok->line, tok->column,
                            "definitions nested too deeply at '%s'",
                            tok->text);
            return 1;
        }
        stack[depth] = def;
        for (i = 0; i < def->body.count; i++) {
            struct macro_token copy = def->body.items[i];

            copy.line = tok->line;
            copy.column = tok->column;
            copy.file = tok->file;
            if (emit(lx, &copy, stack, depth + 1) != 0) {
                return 1;
            }
        }
        return 0;
    }
    if (tokens_push(lx->out, tok) != 0) {
        macro_error_set(lx->error, tok->file, tok->line, tok->column,
                        "out of memory");
        return 1;
    }
    if (tok->kind == TOK_LBRACE) {
        lx->brace_depth++;
    } else if (tok->kind == TOK_RBRACE && lx->brace_depth > 0) {
        lx->brace_depth--;
    }
    return 0;
}


/*
 * Take the rest of the line, joining lines which end in a backslash.  The
 * result is a block from malloc, NUL terminated; the line break is consumed.
 */
static char *
take_line(struct lexer *lx, struct source *src)
{
    size_t capacity = 64;
    size_t length = 0;
    char *buffer = malloc(capacity);

    if (buffer == NULL) {
        lexer_oom(lx, src);
        return NULL;
    }
    for (;;) {
        int c = peek(src, 0);

        if (c < 0) {
            break;
        }
        if (c == '\\' && (peek(src, 1) == '\n' ||
                          (peek(src, 1) == '\r' && peek(src, 2) == '\n'))) {
            advance(src);
            if (peek(src, 0) == '\r') {
                advance(src);
            }
            advance(src);
            continue;
        }
        if (c == '\n') {
            advance(src);
            break;
        }
        if (length + 2 > capacity) {
            char *bigger = realloc(buffer, capacity * 2);

            if (bigger == NULL) {
                free(buffer);
                lexer_oom(lx, src);
                return NULL;
            }
            buffer = bigger;
            capacity *= 2;
        }
        buffer[length] = conv_char(c);
        length++;
        advance(src);
    }
    buffer[length] = '\0';
    return buffer;
}


static int lex_source(struct lexer *lx, struct source *src);


static int
directive_define(struct lexer *lx, struct source *src, const char *rest,
                 int line, int column)
{
    struct lexer sub;
    struct source body;
    struct define *def;
    const char *name;
    size_t length = 0;

    while (*rest == ' ' || *rest == '\t') {
        rest++;
    }
    name = rest;
    if (!is_ident_start(conv_uchar(*name))) {
        lexer_error(lx, src, line, column, "#define needs a name");
        return 1;
    }
    while (is_ident_char(conv_uchar(name[length]))) {
        length++;
    }
    if (name[length] == '(') {
        lexer_error(lx, src, line, column,
                    "#define with parameters is not supported");
        return 1;
    }
    def = find_define(lx, name, length);
    if (def == NULL) {
        if (lx->define_count == lx->define_capacity) {
            size_t capacity = lx->define_capacity == 0 ?
                              16 : lx->define_capacity * 2;
            struct define *bigger = realloc(lx->defines,
                                            capacity * sizeof *bigger);

            if (bigger == NULL) {
                return lexer_oom(lx, src);
            }
            lx->defines = bigger;
            lx->define_capacity = capacity;
        }
        def = &lx->defines[lx->define_count];
        memset(def, 0, sizeof *def);
        def->name = malloc(length + 1);
        if (def->name == NULL) {
            return lexer_oom(lx, src);
        }
        memcpy(def->name, name, length);
        def->name[length] = '\0';
        def->length = length;
        lx->define_count++;
    } else {
        macro_tokens_free(&def->body);
    }
    sub = *lx;
    sub.out = &def->body;
    sub.expand = 0;
    sub.cond_count = 0;
    body.file = src->file;
    body.text = name + length;
    body.length = strlen(name + length);
    body.pos = 0;
    body.line = line;
    body.column = column;
    body.at_line_start = 0;
    return lex_source(&sub, &body);
}


static void
drop_define(struct lexer *lx, const char *name, size_t length)
{
    struct define *def = find_define(lx, name, length);

    if (def != NULL) {
        size_t index = conv_size(def - lx->defines);

        free(def->name);
        macro_tokens_free(&def->body);
        lx->define_count--;
        if (index != lx->define_count) {
            lx->defines[index] = lx->defines[lx->define_count];
        }
    }
}


/*
 * Whether the text of an included file is a module file: after the blanks,
 * the comments and the preprocessor lines, the word "module" comes first.
 */
static int
text_is_module(const char *text, size_t length)
{
    size_t i = 0;
    int line_start = 1;

    while (i < length) {
        char c = text[i];

        if (c == '\n') {
            line_start = 1;
            i++;
        } else if (c == ' ' || c == '\t' || c == '\r') {
            i++;
        } else if (c == '/' && i + 1 < length && text[i + 1] == '/') {
            while (i < length && text[i] != '\n') {
                i++;
            }
        } else if (c == '/' && i + 1 < length && text[i + 1] == '*') {
            i += 2;
            while (i + 1 < length &&
                   !(text[i] == '*' && text[i + 1] == '/')) {
                i++;
            }
            i += 2;
            line_start = 0;
        } else if (c == '#' && line_start) {
            while (i < length && text[i] != '\n') {
                if (text[i] == '\\' && i + 1 < length) {
                    i++;
                }
                i++;
            }
        } else {
            break;
        }
    }
    return i + 6 <= length && memcmp(text + i, "module", 6) == 0 &&
           (i + 6 == length || !is_ident_char(conv_uchar(text[i + 6])));
}


/* Ask the loader for an include file; a name with no period may also be a
 * module, which is in the file with the extension .cb.  Returns zero and
 * sets "found" to the name under which the file was found (a block from
 * malloc), or nonzero. */
static int
load_include(const struct lexer *lx, const char *name, int system,
             char **text, size_t *length, char **found)
{
    const struct macro_lex_env *env = lx->env;
    size_t n = strlen(name);
    char *copy;

    if (env->loader == NULL) {
        return 1;
    }
    copy = malloc(n + 4);
    if (copy == NULL) {
        return 1;
    }
    memcpy(copy, name, n + 1);
    if (env->loader(env->loader_context, copy, system, text, length) == 0) {
        *found = copy;
        return 0;
    }
    if (strchr(name, '.') == NULL) {
        memcpy(copy + n, ".cb", 4);
        if (env->loader(env->loader_context, copy, system, text,
                        length) == 0) {
            *found = copy;
            return 0;
        }
    }
    free(copy);
    return 1;
}


static int
lex_unit(const struct macro_lex_env *env, const char *file, const char *text,
         size_t length, size_t include_depth, struct macro_tokens *tokens,
         struct macro_error *error);


/* Lex a module file which is included outside a module block, as a unit of
 * its own, and add it to the list of the includes. */
static int
include_module(struct lexer *lx, struct source *src, const char *file,
               const char *text, size_t length)
{
    struct macro_includes *list = lx->env->includes;
    struct macro_included *inc = calloc(1, sizeof *inc);
    struct macro_lex_env env = *lx->env;
    struct macro_included **bigger;

    if (inc == NULL) {
        return lexer_oom(lx, src);
    }
    inc->file = malloc(strlen(file) + 1);
    if (inc->file == NULL) {
        free(inc);
        return lexer_oom(lx, src);
    }
    strcpy(inc->file, file);
    env.arena = &inc->arena;
    if (lex_unit(&env, file, text, length, lx->include_depth + 1,
                 &inc->tokens, lx->error) != 0) {
        free(inc->file);
        macro_arena_free(&inc->arena);
        free(inc);
        return 1;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 8 : list->capacity * 2;

        bigger = realloc(list->items, capacity * sizeof *bigger);
        if (bigger == NULL) {
            macro_includes_free(list);
            macro_tokens_free(&inc->tokens);
            macro_arena_free(&inc->arena);
            free(inc->file);
            free(inc);
            return lexer_oom(lx, src);
        }
        list->items = bigger;
        list->capacity = capacity;
    }
    list->items[list->count] = inc;
    list->count++;
    return 0;
}


static int
directive_include(struct lexer *lx, struct source *src, const char *rest,
                  int line, int column)
{
    struct source inc;
    char *text = NULL;
    char *found = NULL;
    size_t length = 0;
    char *name;
    int system;
    char close;
    size_t n = 0;
    int result;

    while (*rest == ' ' || *rest == '\t') {
        rest++;
    }
    if (*rest == '"') {
        close = '"';
        system = 0;
    } else if (*rest == '<') {
        close = '>';
        system = 1;
    } else {
        lexer_error(lx, src, line, column,
                    "#include needs \"name\" or <name>");
        return 1;
    }
    rest++;
    while (rest[n] != close && rest[n] != '\0') {
        n++;
    }
    if (rest[n] == '\0' || n == 0) {
        lexer_error(lx, src, line, column, "bad #include name");
        return 1;
    }
    if (lx->include_depth >= lx->env->limits->max_include_depth) {
        lexer_error(lx, src, line, column, "includes nested too deeply");
        return 1;
    }
    name = macro_arena_strndup(lx->env->arena, rest, n);
    if (name == NULL) {
        return lexer_oom(lx, src);
    }
    if (load_include(lx, name, system, &text, &length, &found) != 0) {
        lexer_error(lx, src, line, column, "cannot open include file '%s'",
                    name);
        return 1;
    }
    if (length > lx->env->limits->max_source) {
        free(text);
        free(found);
        lexer_error(lx, src, line, column, "include file '%s' is too big",
                    name);
        return 1;
    }
    if (lx->env->includes != NULL && lx->brace_depth == 0 &&
        text_is_module(text, length)) {
        result = include_module(lx, src, found, text, length);
    } else {
        size_t before = lx->out->count;
        size_t i;

        name = macro_arena_strndup(lx->env->arena, found, strlen(found));
        if (name == NULL) {
            free(text);
            free(found);
            return lexer_oom(lx, src);
        }
        inc.file = name;
        inc.text = text;
        inc.length = length;
        inc.pos = 0;
        inc.line = 1;
        inc.column = 1;
        inc.at_line_start = 1;
        lx->include_depth++;
        result = lex_source(lx, &inc);
        lx->include_depth--;
        for (i = before; result == 0 && lx->env->includes != NULL &&
             lx->brace_depth > 0 && i < lx->out->count; i++) {
            if (lx->out->items[i].kind == TOK_KW_MODULE) {
                lexer_error(lx, src, line, column, "an #include inside a "
                            "module block must not bring in a module block");
                result = 1;
            }
        }
    }
    free(text);
    free(found);
    return result;
}


static int
directive(struct lexer *lx, struct source *src)
{
    int line = src->line;
    int column = src->column;
    char *buffer;
    char *rest;
    char *word;
    size_t length = 0;
    int result = 0;

    advance(src);
    buffer = take_line(lx, src);
    if (buffer == NULL) {
        return 1;
    }
    word = buffer;
    while (*word == ' ' || *word == '\t') {
        word++;
    }
    while (is_ident_char(conv_uchar(word[length]))) {
        length++;
    }
    rest = word + length;
    if (length == 7 && memcmp(word, "include", 7) == 0) {
        if (cond_active(lx)) {
            result = directive_include(lx, src, rest, line, column);
        }
    } else if (length == 6 && memcmp(word, "define", 6) == 0) {
        if (cond_active(lx)) {
            result = directive_define(lx, src, rest, line, column);
        }
    } else if (length == 5 && memcmp(word, "undef", 5) == 0) {
        if (cond_active(lx)) {
            size_t n = 0;

            while (*rest == ' ' || *rest == '\t') {
                rest++;
            }
            while (is_ident_char(conv_uchar(rest[n]))) {
                n++;
            }
            drop_define(lx, rest, n);
        }
    } else if ((length == 5 && memcmp(word, "ifdef", 5) == 0) ||
               (length == 6 && memcmp(word, "ifndef", 6) == 0)) {
        int negate = length == 6;
        size_t n = 0;
        int parent = cond_active(lx);
        int defined;

        while (*rest == ' ' || *rest == '\t') {
            rest++;
        }
        while (is_ident_char(conv_uchar(rest[n]))) {
            n++;
        }
        if (n == 0) {
            lexer_error(lx, src, line, column, "#%s needs a name", negate ?
                        "ifndef" : "ifdef");
            result = 1;
        } else if (lx->cond_count >= MAX_COND_DEPTH) {
            lexer_error(lx, src, line, column, "#if nested too deeply");
            result = 1;
        } else {
            struct cond *c = &lx->conds[lx->cond_count];

            defined = find_define(lx, rest, n) != NULL;
            c->parent_active = parent;
            c->taking = parent && (negate ? !defined : defined);
            c->taken = c->taking;
            lx->cond_count++;
        }
    } else if (length == 4 && memcmp(word, "else", 4) == 0) {
        if (lx->cond_count == 0) {
            lexer_error(lx, src, line, column, "#else without #if");
            result = 1;
        } else {
            struct cond *c = &lx->conds[lx->cond_count - 1];

            c->taking = c->parent_active && !c->taken;
            c->taken = 1;
        }
    } else if (length == 5 && memcmp(word, "endif", 5) == 0) {
        if (lx->cond_count == 0) {
            lexer_error(lx, src, line, column, "#endif without #if");
            result = 1;
        } else {
            lx->cond_count--;
        }
    } else {
        lexer_error(lx, src, line, column, "unknown directive #%.*s",
                    conv_uint_to_int(length), word);
        result = 1;
    }
    free(buffer);
    return result;
}


static int
lex_source(struct lexer *lx, struct source *src)
{
    size_t base = lx->cond_count;
    struct define *stack[MAX_EXPAND_DEPTH];

    for (;;) {
        struct macro_token tok;
        int c;

        if (skip_space(lx, src) != 0) {
            return 1;
        }
        c = peek(src, 0);
        if (c < 0) {
            break;
        }
        if (c == '#' && src->at_line_start) {
            if (directive(lx, src) != 0) {
                return 1;
            }
            continue;
        }
        memset(&tok, 0, sizeof tok);
        tok.line = src->line;
        tok.column = src->column;
        tok.file = src->file;
        if (is_digit(c)) {
            if (lex_number(lx, src, &tok) != 0) {
                return 1;
            }
        } else if (c == '\'') {
            if (lex_char(lx, src, &tok) != 0) {
                return 1;
            }
        } else if (c == '"') {
            if (lex_string(lx, src, &tok) != 0) {
                return 1;
            }
        } else if (is_ident_start(c) ||
                   (c == '.' && is_ident_start(peek(src, 1)))) {
            if (lex_ident(lx, src, &tok) != 0) {
                return 1;
            }
        } else if (lex_punct(lx, src, &tok) != 0) {
            return 1;
        }
        if (emit(lx, &tok, stack, 0) != 0) {
            return 1;
        }
    }
    if (lx->cond_count != base) {
        lexer_error(lx, src, src->line, src->column,
                    "unterminated #ifdef or #ifndef");
        return 1;
    }
    return 0;
}


static int
lex_unit(const struct macro_lex_env *env, const char *file, const char *text,
         size_t length, size_t include_depth, struct macro_tokens *tokens,
         struct macro_error *error)
{
    struct lexer lx;
    struct source src;
    struct macro_token eof;
    char *name;
    size_t i;
    int result;

    memset(&lx, 0, sizeof lx);
    memset(tokens, 0, sizeof *tokens);
    lx.env = env;
    lx.error = error;
    lx.out = tokens;
    lx.expand = 1;
    lx.include_depth = include_depth;
    name = macro_arena_strndup(env->arena, file, strlen(file));
    if (name == NULL) {
        macro_error_set(error, file, 1, 1, "out of memory");
        return 1;
    }
    src.file = name;
    src.text = text;
    src.length = length;
    src.pos = 0;
    src.line = 1;
    src.column = 1;
    src.at_line_start = 1;
    result = lex_source(&lx, &src);
    if (result == 0) {
        memset(&eof, 0, sizeof eof);
        eof.kind = TOK_EOF;
        eof.line = src.line;
        eof.column = src.column;
        eof.file = name;
        if (tokens_push(tokens, &eof) != 0) {
            macro_error_set(error, file, src.line, src.column,
                            "out of memory");
            result = 1;
        }
    }
    if (result != 0) {
        macro_tokens_free(tokens);
    }
    for (i = 0; i < lx.define_count; i++) {
        free(lx.defines[i].name);
        macro_tokens_free(&lx.defines[i].body);
    }
    free(lx.defines);
    return result;
}


int
macro_lex(const struct macro_lex_env *env, const char *file, const char *text,
          size_t length, struct macro_tokens *tokens,
          struct macro_error *error)
{
    return lex_unit(env, file, text, length, 0, tokens, error);
}
