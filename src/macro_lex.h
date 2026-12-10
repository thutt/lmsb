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
 * The lexer and the preprocessor of the macro language.  Internal to the
 * macro engine.
 *
 * macro_lex turns source text into a vector of tokens.  The preprocessor is
 * part of it: #include "file" and #include <file> (the text comes from the
 * loader of the engine), #define NAME with no parameters, #undef, #ifdef,
 * #ifndef, #else and #endif.  Names defined this way are replaced in the
 * tokens.
 */

#ifndef MACRO_LEX_H
#define MACRO_LEX_H

#include "macro.h"

#include <stddef.h>

/* A pool which holds the strings and the tree of one unit; freed at once. */
struct macro_arena {
    struct macro_arena_chunk *chunks;
};

enum macro_tok {
    TOK_EOF,
    TOK_INT,
    TOK_STRING,
    TOK_IDENT,
    TOK_KW_INT,
    TOK_KW_STRING,
    TOK_KW_VOID,
    TOK_KW_LIST,
    TOK_KW_BOOL,
    TOK_KW_TRUE,
    TOK_KW_FALSE,
    TOK_KW_STATIC,
    TOK_KW_MODULE,
    TOK_KW_IF,
    TOK_KW_ELSE,
    TOK_KW_WHILE,
    TOK_KW_DO,
    TOK_KW_FOR,
    TOK_KW_SWITCH,
    TOK_KW_CASE,
    TOK_KW_DEFAULT,
    TOK_KW_BREAK,
    TOK_KW_CONTINUE,
    TOK_KW_RETURN,
    TOK_KW_LOOP,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_LBRACKET,
    TOK_RBRACKET,
    TOK_SEMI,
    TOK_COMMA,
    TOK_COLON,
    TOK_SCOPE,
    TOK_QUESTION,
    TOK_TILDE,
    TOK_ELLIPSIS,
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_SLASH,
    TOK_PERCENT,
    TOK_AMP,
    TOK_PIPE,
    TOK_CARET,
    TOK_BANG,
    TOK_LT,
    TOK_GT,
    TOK_ASSIGN,
    TOK_INC,
    TOK_DEC,
    TOK_EQ,
    TOK_NE,
    TOK_LE,
    TOK_GE,
    TOK_ANDAND,
    TOK_OROR,
    TOK_SHL,
    TOK_SHR,
    TOK_PLUSEQ,
    TOK_MINUSEQ,
    TOK_STAREQ,
    TOK_SLASHEQ,
    TOK_PERCENTEQ,
    TOK_AMPEQ,
    TOK_PIPEEQ,
    TOK_CARETEQ,
    TOK_SHLEQ,
    TOK_SHREQ
};

struct macro_token {
    enum macro_tok kind;
    int64_t value;          /* For TOK_INT, a number or a character. */
    const char *text;       /* For TOK_IDENT and TOK_STRING, in the arena. */
    size_t length;          /* The length of text. */
    int line;
    int column;
    const char *file;       /* In the arena. */
};

struct macro_tokens {
    struct macro_token *items;
    size_t count;
    size_t capacity;
};

/*
 * A module file which an #include brought in outside a module block.  It is
 * lexed on its own: with its own arena and with no definitions from the
 * including text, so that the module can outlive the text which included it.
 * "file" is the name under which the loader found it.
 */
struct macro_included {
    char *file;
    struct macro_arena arena;
    struct macro_tokens tokens;
};

/* The module files included by one text, nested ones first. */
struct macro_includes {
    struct macro_included **items;
    size_t count;
    size_t capacity;
};

/*
 * "includes" may be NULL; then an #include always puts the tokens of the
 * included file into the token vector, even if the file is a module.
 */
struct macro_lex_env {
    macro_loader loader;
    void *loader_context;
    struct macro_arena *arena;
    const struct macro_limits *limits;
    struct macro_includes *includes;
};


void *
macro_arena_alloc(struct macro_arena *arena, size_t size);


/* Copy a string of "length" bytes and add a NUL; NULL if memory is short. */
char *
macro_arena_strndup(struct macro_arena *arena, const char *text,
                    size_t length);


void
macro_arena_free(struct macro_arena *arena);


/*
 * Put the name of a file into the error.  A name which does not fit keeps its
 * end (the file, not the folders), so that the error still names the file.
 */
void
macro_error_file(struct macro_error *error, const char *file);


/* Set an error with a place. */
void
macro_error_set(struct macro_error *error, const char *file, int line,
                int column, const char *format, ...) MACRO_PRINTF(5, 6);


void
macro_tokens_free(struct macro_tokens *tokens);


/* Free the module files of an include list, and the list. */
void
macro_includes_free(struct macro_includes *includes);


/*
 * Make the tokens of a text; "file" is the name shown in errors.  The last
 * token is TOK_EOF.  Returns zero, or nonzero with the error set (the tokens
 * are then empty).
 */
int
macro_lex(const struct macro_lex_env *env, const char *file, const char *text,
          size_t length, struct macro_tokens *tokens,
          struct macro_error *error);

#endif
