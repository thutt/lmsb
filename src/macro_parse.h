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
 * The parser and compiler of the macro language.  Internal to the macro
 * engine.
 *
 * The parser reads the tokens of one macro file, which must hold exactly one
 * "module NAME { ... }", and builds a tree of nodes in which every name that
 * can be resolved without running is already resolved: a local variable is a
 * slot of the frame of its macro, and a variable of the module is a pointer
 * to its cell.  A name of another module, and the target of a call, are found
 * when the call runs (the module may be loaded later).  The interpreter
 * (macro_vm.c) walks this tree.  The parser also finds the errors which need
 * no running: syntax, a break outside a loop, a variable declared twice in a
 * block, a plain name which is no variable, and a literal of the wrong type
 * given to a typed variable.
 */

#ifndef MACRO_PARSE_H
#define MACRO_PARSE_H

#include "macro.h"
#include "macro_lex.h"

enum node_kind {
    N_INT,
    N_BOOL,
    N_STR,
    N_LOCAL,
    N_UNITVAR,
    N_NAME,
    N_QVAR,
    N_CALL,
    N_RETURNS,
    N_UNARY,
    N_BINARY,
    N_LOGAND,
    N_LOGOR,
    N_ASSIGN,
    N_INCDEC,
    N_COND,
    N_COMMA,
    N_LIST,
    N_EXPR,
    N_BLOCK,
    N_IF,
    N_WHILE,
    N_DO,
    N_LOOP,
    N_SWITCH,
    N_CASE,
    N_DEFAULT,
    N_BREAK,
    N_RETURN,
    N_DECL,
    N_EMPTY
};

/* How a name in a call or a variable was written. */
enum name_scope {
    SCOPE_PLAIN,        /* Written as a plain name. */
    SCOPE_MODULE,       /* Written as module::name. */
    SCOPE_GLOBAL        /* Written as ::name. */
};

struct macro_name;
struct macro_module;

/* A variable cell: its declared type and its value. */
struct macro_var {
    enum macro_type declared;
    struct macro_value value;
};

/*
 * One node of the tree.  Which fields a kind uses is listed here, one kind to
 * a sentence.  N_INT uses ival.  N_BOOL uses ival, which is 1 for true and 0
 * for false.  N_STR uses text and length.  N_LOCAL uses slot and type.
 * N_UNITVAR uses var and type.  N_NAME is a plain name which is not yet known
 * to be a variable of the module; the parser turns it into N_UNITVAR when
 * the module is complete, or reports an error, so the tree which is run
 * holds none.  N_QVAR uses qualifier, the module, and text, the
 * variable.  N_CALL uses text, the name, scope, qualifier (the module of
 * module::name), a, the first argument (the others are linked by next), slot,
 * the number of arguments, and name, which caches the entry of the table.
 * N_RETURNS uses a.  N_UNARY uses op and a.  N_BINARY, N_LOGAND and N_LOGOR
 * use op, a and b.  N_ASSIGN uses op, which is TOK_ASSIGN or a compound
 * operator, a, the variable, and b.  N_INCDEC uses op, which is TOK_INC or
 * TOK_DEC, a, the variable, and ival, which is nonzero for a prefix.  N_COND
 * uses a, b and c.  N_COMMA uses a and b.  N_LIST uses a, the first item
 * (the others are linked by next).  N_EXPR uses a.  N_BLOCK uses a, the first
 * statement, and ival, which is nonzero for a block with no scope.  N_IF uses
 * a, b and c, which is the else part or NULL.  N_WHILE and N_DO use a, the
 * condition, and b.  N_LOOP uses b, the body.  N_SWITCH uses a, the value, b,
 * the items (N_CASE, N_DEFAULT and statements), and ival, which is nonzero
 * if a loop encloses it, so that a break leaves the loop.  N_CASE uses a.
 * N_RETURN uses a or NULL.  N_DECL uses slot, type and a, the initializer or
 * NULL.
 */
struct macro_node {
    enum node_kind kind;
    int line;
    int column;
    const char *file;
    enum macro_tok op;
    int64_t ival;
    const char *text;
    size_t length;
    size_t slot;
    unsigned long hits;         /* Times run, when coverage is on. */
    enum macro_type type;
    enum name_scope scope;
    const char *qualifier;
    struct macro_node *a;
    struct macro_node *b;
    struct macro_node *c;
    struct macro_node *next;
    struct macro_var *var;
    struct macro_name *name;
};

enum func_kind {
    FUNC_PRIMITIVE,
    FUNC_USER,
    FUNC_AUTOLOAD
};

struct macro_param {
    enum macro_type type;
};

/* A macro, a primitive or an autoload stub. */
struct macro_func {
    enum func_kind kind;
    const char *name;               /* The name in the module. */
    const char *full;               /* Module::name, or a plain name. */
    struct macro_primitive primitive;
    enum macro_type result_type;
    int variadic;
    int is_static;                  /* Private to its module. */
    struct macro_param *params;
    size_t param_count;
    size_t slot_count;
    enum macro_type *slot_types;
    struct macro_node *body;
    struct macro_module *module;
    char *autoload_file;
    int called;
    const char *file;
    int line;
    int column;
};

/* A declaration at module level, which may have an initializer. */
struct macro_decl {
    const char *name;
    enum macro_type type;
    int is_static;                  /* Private to its module. */
    struct macro_var *var;          /* The cell of the variable. */
    struct macro_node *init;
    const char *file;
    int line;
    int column;
};

/*
 * A module: everything one macro file defines.  "name" is the name of the
 * module and "file" the name of the file (the name given to the loader).
 * _init and _final are not in the table of macros: they belong to the module.
 */
struct macro_module {
    char *name;
    char *file;
    struct macro_arena arena;
    struct macro_module *next;      /* The module loaded after this one. */
    struct macro_func **funcs;
    size_t func_count;
    size_t func_capacity;
    struct macro_decl *decls;
    size_t decl_count;
    size_t decl_capacity;
    struct macro_func *init;
    struct macro_func *final;
    int name_line;                  /* Where the name of the module is. */
    int name_column;
    int deleting;                   /* delete_macro is taking it away. */
};

/* What the parser needs of the engine. */
struct macro_parse_env {
    const struct macro_limits *limits;
    void *context;
    /*
     * If exactly one module has a variable of this name which another module
     * may use, writes the module name into "module" and returns nonzero.
     */
    int (*variable_hint)(void *context, const char *name, char *module,
                         size_t size);
};


/*
 * Parse the tokens of one macro file into the module: its macros and
 * variables.  "file" is the name of the file, which the name of the module
 * must follow.  Returns zero, or nonzero with the error set.  The module may
 * then hold part of the result; free it with macro_module_free.
 */
int
macro_parse(const struct macro_tokens *tokens, struct macro_module *module,
            const struct macro_parse_env *env, struct macro_error *error);


/* The base name of a file name: no directory, no extension. */
void
macro_base_name(const char *file, char *base, size_t size);


/* Free a module: its macros, variables and tree.  The module is freed too. */
void
macro_module_free(struct macro_module *module);


/*
 * A debug build with the variable LMSB_COVERAGE_OUT set appends the lines of
 * the macros of the module which ran (as "module::macro:LINE: ran") to the
 * file which the variable names; macro_module_free calls it before the
 * module goes, so that every program and every test which runs macros adds
 * its count (worklist item C212).  It does nothing in any other case.
 */
void
macro_coverage_note_free(const struct macro_module *module);

#endif
