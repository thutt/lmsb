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
 * The parser and compiler of the macro language.  See macro_parse.h.
 */

#include "macro_parse.h"
#include "conv.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PARAMS 32

struct pvar {
    const char *name;
    size_t slot;
    enum macro_type type;
};

struct parser {
    const struct macro_tokens *tokens;
    size_t pos;
    struct macro_module *module;
    const struct macro_parse_env *env;
    const struct macro_limits *limits;
    struct macro_error *error;
    struct macro_node **pending;
    size_t pending_count;
    size_t pending_capacity;
    struct pvar *vars;
    size_t var_count;
    size_t var_capacity;
    size_t scope_start;
    size_t slot_count;
    enum macro_type *slot_types;
    size_t slot_types_capacity;
    struct macro_func *func;
    size_t depth;
    size_t loop_depth;
    size_t switch_depth;
};


static const struct macro_token *
cur(const struct parser *p)
{
    return &p->tokens->items[p->pos];
}


static const struct macro_token *
peek_token(const struct parser *p, size_t offset)
{
    size_t last = p->tokens->count - 1;
    size_t index = p->pos + offset;

    return &p->tokens->items[index > last ? last : index];
}


static void
advance(struct parser *p)
{
    if (cur(p)->kind != TOK_EOF) {
        p->pos++;
    }
}


static void
describe(const struct macro_token *tok, char *text, size_t size)
{
    if (tok->kind == TOK_EOF) {
        snprintf(text, size, "end of file");
    } else if (tok->kind == TOK_INT) {
        snprintf(text, size, "a number");
    } else if (tok->kind == TOK_STRING) {
        snprintf(text, size, "a string");
    } else {
        snprintf(text, size, "'%s'", tok->text != NULL ? tok->text : "?");
    }
}


static int
fail_at(struct parser *p, const struct macro_token *tok, const char *format,
        ...) MACRO_PRINTF(3, 4);


static int
fail_at(struct parser *p, const struct macro_token *tok, const char *format,
        ...)
{
    va_list args;
    char text[sizeof p->error->message];

    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    macro_error_set(p->error, tok->file, tok->line, tok->column, "%s", text);
    return 1;
}


static int
fail_oom(struct parser *p)
{
    return fail_at(p, cur(p), "out of memory");
}


/* Report that "what" was expected where the current token stands. */
static int
fail_expected(struct parser *p, const char *what)
{
    char found[80];

    describe(cur(p), found, sizeof found);
    return fail_at(p, cur(p), "expected %s before %s", what, found);
}


static int
expect(struct parser *p, enum macro_tok kind, const char *what)
{
    if (cur(p)->kind != kind) {
        return fail_expected(p, what);
    }
    advance(p);
    return 0;
}


static struct macro_node *
node_new(struct parser *p, enum node_kind kind, const struct macro_token *tok)
{
    struct macro_node *node = macro_arena_alloc(&p->module->arena,
                                                sizeof *node);

    if (node == NULL) {
        fail_oom(p);
        return NULL;
    }
    node->kind = kind;
    node->line = tok->line;
    node->column = tok->column;
    node->file = tok->file;
    node->hits = 0;
    return node;
}


static int
enter(struct parser *p)
{
    p->depth++;
    if (p->depth > p->limits->max_parse_depth) {
        return fail_at(p, cur(p), "nested more than %zu levels deep",
                       p->limits->max_parse_depth);
    }
    return 0;
}


static void
leave(struct parser *p)
{
    p->depth--;
}


static int
is_name_token(const struct macro_token *tok)
{
    return tok->kind == TOK_IDENT || tok->kind == TOK_KW_DEFAULT;
}


static int
is_type_token(enum macro_tok kind)
{
    return kind == TOK_KW_INT || kind == TOK_KW_STRING ||
           kind == TOK_KW_VOID || kind == TOK_KW_LIST ||
           kind == TOK_KW_BOOL;
}


static enum macro_type
type_of_token(enum macro_tok kind)
{
    if (kind == TOK_KW_INT) {
        return MACRO_INT;
    }
    if (kind == TOK_KW_STRING) {
        return MACRO_STRING;
    }
    if (kind == TOK_KW_LIST) {
        return MACRO_LIST;
    }
    if (kind == TOK_KW_BOOL) {
        return MACRO_BOOL;
    }
    if (kind == TOK_KW_VOID) {
        return MACRO_VOID;
    }
    return MACRO_ANY;
}


static const char *
type_name(enum macro_type type)
{
    switch (type) {
    case MACRO_INT:
        return "int";

    case MACRO_STRING:
        return "string";

    case MACRO_LIST:
        return "list";

    case MACRO_BOOL:
        return "bool";

    case MACRO_VOID:
        return "void";

    case MACRO_ANY:
        break;
    default:
        break;
    }
    return "any";
}


/* The type a node has without running, or MACRO_ANY if it is not known. */
static enum macro_type
static_type(const struct macro_node *node)
{
    if (node->kind == N_INT) {
        return MACRO_INT;
    }
    if (node->kind == N_STR) {
        return MACRO_STRING;
    }
    if (node->kind == N_BOOL) {
        return MACRO_BOOL;
    }
    if (node->kind == N_LIST) {
        return MACRO_LIST;
    }
    if (node->kind == N_LOCAL || node->kind == N_UNITVAR) {
        return node->type;
    }
    return MACRO_ANY;
}


static int
check_assignable(struct parser *p, const struct macro_token *tok,
                 enum macro_type declared, const struct macro_node *value)
{
    enum macro_type have = static_type(value);

    if (declared != MACRO_ANY && have != MACRO_ANY && have != declared) {
        return fail_at(p, tok, "cannot assign %s to %s", type_name(have),
                       type_name(declared));
    }
    return 0;
}


static int
is_lvalue(const struct macro_node *node)
{
    return node->kind == N_LOCAL || node->kind == N_UNITVAR ||
           node->kind == N_NAME || node->kind == N_QVAR;
}


/* Expressions. */

static struct macro_node *parse_assignment(struct parser *p);
static struct macro_node *parse_expression(struct parser *p);


static struct macro_node *
make_variable(struct parser *p, const struct macro_token *tok)
{
    struct macro_node *node;
    size_t i;

    for (i = p->var_count; i > 0; i--) {
        const struct pvar *v = &p->vars[i - 1];

        if (strcmp(v->name, tok->text) == 0) {
            node = node_new(p, N_LOCAL, tok);
            if (node != NULL) {
                node->slot = v->slot;
                node->type = v->type;
                node->text = tok->text;
            }
            return node;
        }
    }
    for (i = p->module->decl_count; i > 0; i--) {
        const struct macro_decl *d = &p->module->decls[i - 1];

        if (strcmp(d->name, tok->text) == 0) {
            node = node_new(p, N_UNITVAR, tok);
            if (node != NULL) {
                node->var = d->var;
                node->type = d->type;
                node->text = tok->text;
            }
            return node;
        }
    }

    /* Not known yet: the module may declare it further on. */
    node = node_new(p, N_NAME, tok);
    if (node == NULL) {
        return NULL;
    }
    node->text = tok->text;
    node->length = tok->length;
    node->type = MACRO_ANY;
    if (p->pending_count == p->pending_capacity) {
        size_t capacity = p->pending_capacity == 0 ?
                          32 : p->pending_capacity * 2;
        struct macro_node **bigger = realloc(p->pending,
                                             capacity * sizeof *bigger);

        if (bigger == NULL) {
            fail_oom(p);
            return NULL;
        }
        p->pending = bigger;
        p->pending_capacity = capacity;
    }
    p->pending[p->pending_count] = node;
    p->pending_count++;
    return node;
}


/*
 * Resolve the plain names which were not known where they stood, when the
 * module is complete.  A name which is no variable of the module is an
 * error, with the module which has such a variable named when there is
 * exactly one.
 */
static int
resolve_pending(struct parser *p)
{
    size_t i;
    size_t k;

    for (i = 0; i < p->pending_count; i++) {
        struct macro_node *node = p->pending[i];
        char other[80];
        struct macro_token at;

        for (k = 0; k < p->module->decl_count; k++) {
            struct macro_decl *d = &p->module->decls[k];

            if (strcmp(d->name, node->text) == 0) {
                node->kind = N_UNITVAR;
                node->var = d->var;
                node->type = d->type;
                break;
            }
        }
        if (node->kind == N_UNITVAR) {
            continue;
        }
        memset(&at, 0, sizeof at);
        at.file = node->file;
        at.line = node->line;
        at.column = node->column;
        if (p->env->variable_hint != NULL &&
            p->env->variable_hint(p->env->context, node->text, other,
                                  sizeof other) != 0) {
            return fail_at(p, &at, "'%s' is not declared in module '%s'; "
                           "the module '%s' has a variable of that name: "
                           "write %s::%s", node->text, p->module->name,
                           other, other, node->text);
        }
        return fail_at(p, &at, "'%s' is not declared in module '%s'",
                       node->text, p->module->name);
    }
    return 0;
}


/*
 * The call of a name.  The current token is the opening parenthesis; "first"
 * is where the expression began, "name_tok" is the name, "scope" says how it
 * was written, and "qualifier" is the module of module::name.
 */
static struct macro_node *
parse_call(struct parser *p, const struct macro_token *first,
           const struct macro_token *name_tok, enum name_scope scope,
           const struct macro_token *qualifier)
{
    struct macro_node *call = node_new(p, N_CALL, first);
    struct macro_node **tail;
    size_t count = 0;

    if (call == NULL) {
        return NULL;
    }
    call->text = name_tok->text;
    call->length = name_tok->length;
    call->scope = scope;
    call->qualifier = qualifier != NULL ? qualifier->text : NULL;
    tail = &call->a;
    advance(p);
    if (cur(p)->kind == TOK_RPAREN) {
        advance(p);
    } else {
        for (;;) {
            struct macro_node *arg = parse_assignment(p);

            if (arg == NULL) {
                return NULL;
            }
            *tail = arg;
            tail = &arg->next;
            count++;
            if (cur(p)->kind == TOK_COMMA) {
                advance(p);
                continue;
            }
            if (expect(p, TOK_RPAREN, "',' or ')'") != 0) {
                return NULL;
            }
            break;
        }
    }
    call->slot = count;
    if (scope == SCOPE_PLAIN && strcmp(name_tok->text, "returns") == 0) {
        struct macro_node *ret;

        if (count != 1) {
            fail_at(p, name_tok, "returns takes one argument");
            return NULL;
        }
        ret = node_new(p, N_RETURNS, name_tok);
        if (ret == NULL) {
            return NULL;
        }
        ret->a = call->a;
        return ret;
    }
    return call;
}


static struct macro_node *
parse_list_literal(struct parser *p)
{
    struct macro_node *node = node_new(p, N_LIST, cur(p));
    struct macro_node **tail;

    if (node == NULL) {
        return NULL;
    }
    tail = &node->a;
    advance(p);
    while (cur(p)->kind != TOK_RBRACKET) {
        struct macro_node *item = parse_assignment(p);

        if (item == NULL) {
            return NULL;
        }
        *tail = item;
        tail = &item->next;
        if (cur(p)->kind == TOK_COMMA) {
            advance(p);
        } else if (cur(p)->kind != TOK_RBRACKET) {
            fail_expected(p, "',' or ']'");
            return NULL;
        }
    }
    advance(p);
    return node;
}


static struct macro_node *
parse_primary(struct parser *p)
{
    const struct macro_token *tok = cur(p);
    struct macro_node *node;

    if (tok->kind == TOK_INT) {
        node = node_new(p, N_INT, tok);
        if (node != NULL) {
            node->ival = tok->value;
        }
        advance(p);
        return node;
    }
    if (tok->kind == TOK_KW_TRUE || tok->kind == TOK_KW_FALSE) {
        node = node_new(p, N_BOOL, tok);
        if (node != NULL) {
            node->ival = tok->kind == TOK_KW_TRUE ? 1 : 0;
        }
        advance(p);
        return node;
    }
    if (tok->kind == TOK_STRING) {
        node = node_new(p, N_STR, tok);
        if (node != NULL) {
            node->text = tok->text;
            node->length = tok->length;
        }
        advance(p);
        return node;
    }
    if (tok->kind == TOK_LPAREN) {
        advance(p);
        node = parse_expression(p);
        if (node == NULL || expect(p, TOK_RPAREN, "')'") != 0) {
            return NULL;
        }
        return node;
    }
    if (tok->kind == TOK_LBRACKET) {
        return parse_list_literal(p);
    }
    if (tok->kind == TOK_SCOPE) {
        const struct macro_token *name = peek_token(p, 1);

        if (!is_name_token(name)) {
            advance(p);
            fail_expected(p, "a name after '::'");
            return NULL;
        }
        if (peek_token(p, 2)->kind != TOK_LPAREN) {
            fail_at(p, tok, "'::%s' must be a call of a primitive",
                    name->text);
            return NULL;
        }
        advance(p);
        advance(p);
        return parse_call(p, tok, name, SCOPE_GLOBAL, NULL);
    }
    if (tok->kind == TOK_IDENT && peek_token(p, 1)->kind == TOK_SCOPE) {
        const struct macro_token *name = peek_token(p, 2);

        if (!is_name_token(name)) {
            advance(p);
            advance(p);
            fail_expected(p, "a name after '::'");
            return NULL;
        }
        if (peek_token(p, 3)->kind == TOK_LPAREN) {
            advance(p);
            advance(p);
            advance(p);
            return parse_call(p, tok, name, SCOPE_MODULE, tok);
        }
        node = node_new(p, N_QVAR, tok);
        if (node != NULL) {
            node->qualifier = tok->text;
            node->text = name->text;
            node->length = name->length;
            node->type = MACRO_ANY;
        }
        advance(p);
        advance(p);
        advance(p);
        return node;
    }
    if (is_name_token(tok)) {
        if (peek_token(p, 1)->kind == TOK_LPAREN) {
            advance(p);
            return parse_call(p, tok, tok, SCOPE_PLAIN, NULL);
        }
        if (tok->kind == TOK_KW_DEFAULT) {
            fail_expected(p, "an expression");
            return NULL;
        }
        node = make_variable(p, tok);
        advance(p);
        return node;
    }
    fail_expected(p, "an expression");
    return NULL;
}


static struct macro_node *
parse_postfix(struct parser *p)
{
    struct macro_node *node = parse_primary(p);

    while (node != NULL &&
           (cur(p)->kind == TOK_INC || cur(p)->kind == TOK_DEC)) {
        struct macro_node *inc;

        if (!is_lvalue(node)) {
            fail_at(p, cur(p), "this expression cannot be changed");
            return NULL;
        }
        inc = node_new(p, N_INCDEC, cur(p));
        if (inc == NULL) {
            return NULL;
        }
        inc->op = cur(p)->kind;
        inc->a = node;
        advance(p);
        node = inc;
    }
    return node;
}


static struct macro_node *
parse_unary(struct parser *p)
{
    const struct macro_token *tok = cur(p);
    struct macro_node *node = NULL;
    struct macro_node *operand;

    if (enter(p) != 0) {
        return NULL;
    }
    if (tok->kind == TOK_MINUS || tok->kind == TOK_PLUS ||
        tok->kind == TOK_BANG || tok->kind == TOK_TILDE) {
        advance(p);
        operand = parse_unary(p);
        if (operand == NULL) {
            node = NULL;
        } else if (tok->kind == TOK_MINUS && operand->kind == N_INT) {
            operand->ival = macro_int_from_bits(0u -
                                                macro_int_bits(operand->ival));
            node = operand;
        } else {
            node = node_new(p, N_UNARY, tok);
            if (node != NULL) {
                node->op = tok->kind;
                node->a = operand;
            }
        }
    } else if (tok->kind == TOK_INC || tok->kind == TOK_DEC) {
        advance(p);
        operand = parse_unary(p);
        if (operand != NULL && !is_lvalue(operand)) {
            fail_at(p, tok, "this expression cannot be changed");
            operand = NULL;
        }
        if (operand != NULL) {
            node = node_new(p, N_INCDEC, tok);
            if (node != NULL) {
                node->op = tok->kind;
                node->ival = 1;
                node->a = operand;
            }
        }
    } else {
        node = parse_postfix(p);
    }
    leave(p);
    return node;
}


/* The binding strength of a binary operator, or zero if it is not one. */
static int
precedence(enum macro_tok kind)
{
    static const struct {
        enum macro_tok kind;
        int level;
    } table[] = {
        { TOK_OROR, 1 }, { TOK_ANDAND, 2 }, { TOK_PIPE, 3 },
        { TOK_CARET, 4 }, { TOK_AMP, 5 }, { TOK_EQ, 6 }, { TOK_NE, 6 },
        { TOK_LT, 7 }, { TOK_GT, 7 }, { TOK_LE, 7 }, { TOK_GE, 7 },
        { TOK_SHL, 8 }, { TOK_SHR, 8 }, { TOK_PLUS, 9 }, { TOK_MINUS, 9 },
        { TOK_STAR, 10 }, { TOK_SLASH, 10 }, { TOK_PERCENT, 10 }
    };
    size_t i;

    for (i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].kind == kind) {
            return table[i].level;
        }
    }
    return 0;
}


static struct macro_node *
parse_binary(struct parser *p, int minimum)
{
    struct macro_node *left = parse_unary(p);

    while (left != NULL) {
        const struct macro_token *tok = cur(p);
        int level = precedence(tok->kind);
        struct macro_node *right;
        struct macro_node *node;
        enum node_kind kind = N_BINARY;

        if (level == 0 || level < minimum) {
            break;
        }
        advance(p);
        right = parse_binary(p, level + 1);
        if (right == NULL) {
            return NULL;
        }
        if (tok->kind == TOK_ANDAND) {
            kind = N_LOGAND;
        } else if (tok->kind == TOK_OROR) {
            kind = N_LOGOR;
        }
        node = node_new(p, kind, tok);
        if (node == NULL) {
            return NULL;
        }
        node->op = tok->kind;
        node->a = left;
        node->b = right;
        left = node;
    }
    return left;
}


static struct macro_node *
parse_conditional(struct parser *p)
{
    struct macro_node *cond = parse_binary(p, 1);
    struct macro_node *node;

    if (cond == NULL || cur(p)->kind != TOK_QUESTION) {
        return cond;
    }
    node = node_new(p, N_COND, cur(p));
    if (node == NULL) {
        return NULL;
    }
    advance(p);
    node->a = cond;
    node->b = parse_assignment(p);
    if (node->b == NULL || expect(p, TOK_COLON, "':'") != 0) {
        return NULL;
    }
    node->c = parse_assignment(p);
    if (node->c == NULL) {
        return NULL;
    }
    return node;
}


static int
is_assign_op(enum macro_tok kind)
{
    return kind == TOK_ASSIGN || kind == TOK_PLUSEQ ||
           kind == TOK_MINUSEQ || kind == TOK_STAREQ ||
           kind == TOK_SLASHEQ || kind == TOK_PERCENTEQ ||
           kind == TOK_AMPEQ || kind == TOK_PIPEEQ ||
           kind == TOK_CARETEQ || kind == TOK_SHLEQ || kind == TOK_SHREQ;
}


static struct macro_node *
parse_assignment(struct parser *p)
{
    struct macro_node *left;
    struct macro_node *node;
    const struct macro_token *tok;

    if (enter(p) != 0) {
        return NULL;
    }
    left = parse_conditional(p);
    tok = cur(p);
    if (left == NULL || !is_assign_op(tok->kind)) {
        leave(p);
        return left;
    }
    if (!is_lvalue(left)) {
        fail_at(p, tok, "the left side of an assignment is not a variable");
        leave(p);
        return NULL;
    }
    advance(p);
    node = node_new(p, N_ASSIGN, tok);
    if (node == NULL) {
        leave(p);
        return NULL;
    }
    node->op = tok->kind;
    node->a = left;
    node->b = parse_assignment(p);
    leave(p);
    if (node->b == NULL) {
        return NULL;
    }
    if (tok->kind == TOK_ASSIGN &&
        check_assignable(p, tok, static_type(left), node->b) != 0) {
        return NULL;
    }
    return node;
}


static struct macro_node *
parse_expression(struct parser *p)
{
    struct macro_node *left = parse_assignment(p);

    while (left != NULL && cur(p)->kind == TOK_COMMA) {
        struct macro_node *node = node_new(p, N_COMMA, cur(p));

        if (node == NULL) {
            return NULL;
        }
        advance(p);
        node->a = left;
        node->b = parse_assignment(p);
        if (node->b == NULL) {
            return NULL;
        }
        left = node;
    }
    return left;
}


/* Statements. */

static struct macro_node *parse_statement(struct parser *p);


/* Make a local variable; returns nonzero on an error. */
static int
declare_local(struct parser *p, const struct macro_token *tok,
              enum macro_type type, size_t *slot)
{
    size_t i;

    for (i = p->var_count; tok->text[0] != '\0' && i > p->scope_start; i--) {
        if (strcmp(p->vars[i - 1].name, tok->text) == 0) {
            return fail_at(p, tok, "'%s' is already declared in this block",
                           tok->text);
        }
    }
    if (p->slot_count >= p->limits->max_locals) {
        return fail_at(p, tok, "more than %zu variables in one macro",
                       p->limits->max_locals);
    }
    if (p->var_count == p->var_capacity) {
        size_t capacity = p->var_capacity == 0 ? 32 : p->var_capacity * 2;
        struct pvar *bigger = realloc(p->vars, capacity * sizeof *bigger);

        if (bigger == NULL) {
            return fail_oom(p);
        }
        p->vars = bigger;
        p->var_capacity = capacity;
    }
    if (p->slot_count >= p->slot_types_capacity) {
        size_t capacity = p->slot_types_capacity == 0 ?
                          32 : p->slot_types_capacity * 2;
        enum macro_type *bigger = realloc(p->slot_types,
                                          capacity * sizeof *bigger);

        if (bigger == NULL) {
            return fail_oom(p);
        }
        p->slot_types = bigger;
        p->slot_types_capacity = capacity;
    }
    p->slot_types[p->slot_count] = type;
    p->vars[p->var_count].name = tok->text;
    p->vars[p->var_count].slot = p->slot_count;
    p->vars[p->var_count].type = type;
    p->var_count++;
    *slot = p->slot_count;
    p->slot_count++;
    return 0;
}


static struct macro_node *
parse_block(struct parser *p)
{
    const struct macro_token *open = cur(p);
    struct macro_node *block = node_new(p, N_BLOCK, open);
    struct macro_node **tail;
    size_t saved_vars = p->var_count;
    size_t saved_start = p->scope_start;

    if (block == NULL) {
        return NULL;
    }
    advance(p);
    tail = &block->a;
    p->scope_start = p->var_count;
    while (cur(p)->kind != TOK_RBRACE) {
        struct macro_node *stmt;

        if (cur(p)->kind == TOK_EOF) {
            fail_at(p, open, "this '{' is never closed");
            return NULL;
        }
        stmt = parse_statement(p);
        if (stmt == NULL) {
            return NULL;
        }
        *tail = stmt;
        while (stmt->next != NULL) {
            stmt = stmt->next;
        }
        tail = &stmt->next;
    }
    advance(p);
    p->var_count = saved_vars;
    p->scope_start = saved_start;
    return block;
}


/*
 * A declaration of local variables: "int a, b = 1;".  The result is a chain
 * of N_DECL nodes (in a block with no scope).
 */
static struct macro_node *
parse_local_declaration(struct parser *p)
{
    struct macro_node *block = node_new(p, N_BLOCK, cur(p));
    struct macro_node **tail;
    enum macro_type type = MACRO_ANY;

    if (block == NULL) {
        return NULL;
    }
    block->ival = 1;
    tail = &block->a;
    if (is_type_token(cur(p)->kind)) {
        type = type_of_token(cur(p)->kind);
        if (type == MACRO_VOID) {
            fail_at(p, cur(p), "a variable cannot be void");
            return NULL;
        }
        advance(p);
    }
    for (;;) {
        const struct macro_token *name = cur(p);
        struct macro_node *decl;

        if (!is_name_token(name)) {
            fail_expected(p, "a variable name");
            return NULL;
        }
        advance(p);
        decl = node_new(p, N_DECL, name);
        if (decl == NULL) {
            return NULL;
        }
        decl->type = type;
        if (cur(p)->kind == TOK_ASSIGN) {
            const struct macro_token *eq = cur(p);

            advance(p);
            decl->a = parse_assignment(p);
            if (decl->a == NULL ||
                check_assignable(p, eq, type, decl->a) != 0) {
                return NULL;
            }
        }
        if (declare_local(p, name, type, &decl->slot) != 0) {
            return NULL;
        }
        *tail = decl;
        tail = &decl->next;
        if (cur(p)->kind == TOK_COMMA) {
            advance(p);
            continue;
        }
        break;
    }
    if (expect(p, TOK_SEMI, "';'") != 0) {
        return NULL;
    }
    return block;
}


static struct macro_node *
parse_condition(struct parser *p)
{
    struct macro_node *cond;

    if (expect(p, TOK_LPAREN, "'('") != 0) {
        return NULL;
    }
    cond = parse_expression(p);
    if (cond == NULL || expect(p, TOK_RPAREN, "')'") != 0) {
        return NULL;
    }
    return cond;
}


static struct macro_node *
parse_loop_body(struct parser *p)
{
    struct macro_node *body;

    p->loop_depth++;
    body = parse_statement(p);
    p->loop_depth--;
    return body;
}


static struct macro_node *
parse_switch(struct parser *p)
{
    const struct macro_token *open;
    struct macro_node *node = node_new(p, N_SWITCH, cur(p));
    struct macro_node **tail;
    size_t saved_vars = p->var_count;
    size_t saved_start = p->scope_start;
    int seen_default = 0;

    if (node == NULL) {
        return NULL;
    }
    advance(p);
    node->ival = p->loop_depth > 0;
    node->a = parse_condition(p);
    if (node->a == NULL) {
        return NULL;
    }
    open = cur(p);
    if (expect(p, TOK_LBRACE, "'{'") != 0) {
        return NULL;
    }
    tail = &node->b;
    p->scope_start = p->var_count;
    p->switch_depth++;
    while (cur(p)->kind != TOK_RBRACE) {
        struct macro_node *item;

        if (cur(p)->kind == TOK_EOF) {
            fail_at(p, open, "this '{' is never closed");
            return NULL;
        }
        if (cur(p)->kind == TOK_KW_CASE) {
            item = node_new(p, N_CASE, cur(p));
            if (item == NULL) {
                return NULL;
            }
            advance(p);
            item->a = parse_conditional(p);
            if (item->a == NULL || expect(p, TOK_COLON, "':'") != 0) {
                return NULL;
            }
        } else if (cur(p)->kind == TOK_KW_DEFAULT &&
                   peek_token(p, 1)->kind == TOK_COLON) {
            if (seen_default) {
                fail_at(p, cur(p), "a switch has only one default");
                return NULL;
            }
            seen_default = 1;
            item = node_new(p, N_DEFAULT, cur(p));
            if (item == NULL) {
                return NULL;
            }
            advance(p);
            advance(p);
        } else {
            item = parse_statement(p);
            if (item == NULL) {
                return NULL;
            }
        }
        *tail = item;
        while (item->next != NULL) {
            item = item->next;
        }
        tail = &item->next;
    }
    advance(p);
    p->switch_depth--;
    p->var_count = saved_vars;
    p->scope_start = saved_start;
    return node;
}


static struct macro_node *
parse_statement_inner(struct parser *p)
{
    const struct macro_token *tok = cur(p);
    struct macro_node *node;

    switch (tok->kind) {
    case TOK_LBRACE:
        return parse_block(p);

    case TOK_SEMI:
        node = node_new(p, N_EMPTY, tok);
        advance(p);
        return node;

    case TOK_KW_INT:
    case TOK_KW_STRING:
    case TOK_KW_VOID:
    case TOK_KW_LIST:
    case TOK_KW_BOOL:
        return parse_local_declaration(p);

    case TOK_KW_IF:
        node = node_new(p, N_IF, tok);
        if (node == NULL) {
            return NULL;
        }
        advance(p);
        node->a = parse_condition(p);
        if (node->a == NULL) {
            return NULL;
        }
        node->b = parse_statement(p);
        if (node->b == NULL) {
            return NULL;
        }
        if (cur(p)->kind == TOK_KW_ELSE) {
            advance(p);
            node->c = parse_statement(p);
            if (node->c == NULL) {
                return NULL;
            }
        }
        return node;

    case TOK_KW_WHILE:
        node = node_new(p, N_WHILE, tok);
        if (node == NULL) {
            return NULL;
        }
        advance(p);
        node->a = parse_condition(p);
        if (node->a == NULL) {
            return NULL;
        }
        node->b = parse_loop_body(p);
        return node->b == NULL ? NULL : node;

    case TOK_KW_DO:
        node = node_new(p, N_DO, tok);
        if (node == NULL) {
            return NULL;
        }
        advance(p);
        node->b = parse_loop_body(p);
        if (node->b == NULL || cur(p)->kind != TOK_KW_WHILE) {
            if (node->b != NULL) {
                fail_expected(p, "'while'");
            }
            return NULL;
        }
        advance(p);
        node->a = parse_condition(p);
        if (node->a == NULL || expect(p, TOK_SEMI, "';'") != 0) {
            return NULL;
        }
        return node;

    case TOK_KW_LOOP:
        node = node_new(p, N_LOOP, tok);
        if (node == NULL) {
            return NULL;
        }
        advance(p);
        node->b = parse_loop_body(p);
        return node->b == NULL ? NULL : node;

    case TOK_KW_SWITCH:
        return parse_switch(p);

    case TOK_KW_CASE:
        fail_at(p, tok, "case outside of a switch");
        return NULL;

    case TOK_KW_DEFAULT:
        if (peek_token(p, 1)->kind == TOK_COLON) {
            fail_at(p, tok, "default outside of a switch");
            return NULL;
        }
        break;

    case TOK_KW_BREAK:
        if (p->loop_depth == 0 && p->switch_depth == 0) {
            fail_at(p, tok, "break outside of a loop or switch");
            return NULL;
        }
        node = node_new(p, N_BREAK, tok);
        advance(p);
        if (expect(p, TOK_SEMI, "';'") != 0) {
            return NULL;
        }
        return node;

    case TOK_KW_RETURN:
        node = node_new(p, N_RETURN, tok);
        if (node == NULL) {
            return NULL;
        }
        advance(p);
        if (cur(p)->kind != TOK_SEMI) {
            node->a = parse_expression(p);
            if (node->a == NULL) {
                return NULL;
            }
        }
        if (expect(p, TOK_SEMI, "';'") != 0) {
            return NULL;
        }
        return node;

    case TOK_EOF:
    case TOK_INT:
    case TOK_KW_TRUE:
    case TOK_KW_FALSE:
    case TOK_STRING:
    case TOK_IDENT:
    case TOK_KW_STATIC:
    case TOK_KW_MODULE:
    case TOK_KW_FOR:
    case TOK_KW_CONTINUE:
    case TOK_KW_ELSE:
    case TOK_LPAREN:
    case TOK_RPAREN:
    case TOK_RBRACE:
    case TOK_LBRACKET:
    case TOK_RBRACKET:
    case TOK_COMMA:
    case TOK_COLON:
    case TOK_SCOPE:
    case TOK_QUESTION:
    case TOK_TILDE:
    case TOK_ELLIPSIS:
    case TOK_PLUS:
    case TOK_MINUS:
    case TOK_STAR:
    case TOK_SLASH:
    case TOK_PERCENT:
    case TOK_AMP:
    case TOK_PIPE:
    case TOK_CARET:
    case TOK_BANG:
    case TOK_LT:
    case TOK_GT:
    case TOK_ASSIGN:
    case TOK_INC:
    case TOK_DEC:
    case TOK_EQ:
    case TOK_NE:
    case TOK_LE:
    case TOK_GE:
    case TOK_ANDAND:
    case TOK_OROR:
    case TOK_SHL:
    case TOK_SHR:
    case TOK_PLUSEQ:
    case TOK_MINUSEQ:
    case TOK_STAREQ:
    case TOK_SLASHEQ:
    case TOK_PERCENTEQ:
    case TOK_AMPEQ:
    case TOK_PIPEEQ:
    case TOK_CARETEQ:
    case TOK_SHLEQ:
    case TOK_SHREQ:
        break;
    default:
        break;
    }
    node = node_new(p, N_EXPR, tok);
    if (node == NULL) {
        return NULL;
    }
    node->a = parse_expression(p);
    if (node->a == NULL || expect(p, TOK_SEMI, "';'") != 0) {
        return NULL;
    }
    return node;
}


static struct macro_node *
parse_statement(struct parser *p)
{
    struct macro_node *node;

    if (enter(p) != 0) {
        return NULL;
    }
    node = parse_statement_inner(p);
    leave(p);
    return node;
}


/* Module level. */

static int
add_func(struct parser *p, struct macro_func *func)
{
    struct macro_module *module = p->module;
    size_t i;
    struct macro_token at;

    memset(&at, 0, sizeof at);
    at.file = func->file;
    at.line = func->line;
    at.column = func->column;
    for (i = 0; i < module->func_count; i++) {
        if (strcmp(module->funcs[i]->name, func->name) == 0) {
            return fail_at(p, &at, "macro '%s' is defined twice in module "
                           "'%s'", func->name, module->name);
        }
    }
    for (i = 0; i < module->decl_count; i++) {
        if (strcmp(module->decls[i].name, func->name) == 0) {
            return fail_at(p, &at, "'%s' is a variable of module '%s' and "
                           "cannot also be a macro", func->name,
                           module->name);
        }
    }
    if (module->func_count == module->func_capacity) {
        size_t capacity = module->func_capacity == 0 ?
                          16 : module->func_capacity * 2;
        struct macro_func **bigger = realloc(module->funcs,
                                             capacity * sizeof *bigger);

        if (bigger == NULL) {
            return fail_oom(p);
        }
        module->funcs = bigger;
        module->func_capacity = capacity;
    }
    module->funcs[module->func_count] = func;
    module->func_count++;
    if (strcmp(func->name, "_init") == 0) {
        module->init = func;
    } else if (strcmp(func->name, "_final") == 0) {
        module->final = func;
    }
    return 0;
}


/*
 * The parameters of a macro, after the opening parenthesis; reads up to and
 * including the closing one.  Fills the function and declares the names.
 */
static int
parse_params(struct parser *p, struct macro_func *func)
{
    struct macro_param params[MAX_PARAMS];
    const struct macro_token *names[MAX_PARAMS];
    size_t count = 0;
    size_t i;

    if (cur(p)->kind == TOK_KW_VOID && peek_token(p, 1)->kind == TOK_RPAREN) {
        advance(p);
    }
    if (cur(p)->kind != TOK_RPAREN) {
        for (;;) {
            struct macro_param *param;

            if (cur(p)->kind == TOK_ELLIPSIS) {
                func->variadic = 1;
                advance(p);
                break;
            }
            if (count == MAX_PARAMS) {
                return fail_at(p, cur(p), "more than %d parameters",
                               MAX_PARAMS);
            }
            param = &params[count];
            param->type = MACRO_ANY;
            names[count] = NULL;
            if (is_type_token(cur(p)->kind)) {
                param->type = type_of_token(cur(p)->kind);
                if (param->type == MACRO_VOID) {
                    return fail_at(p, cur(p), "a parameter cannot be void");
                }
                advance(p);
            } else if (!is_name_token(cur(p))) {
                return fail_expected(p, "a parameter");
            }
            if (is_name_token(cur(p))) {
                names[count] = cur(p);
                advance(p);
            }
            count++;
            if (cur(p)->kind == TOK_COMMA) {
                advance(p);
                continue;
            }
            break;
        }
    }
    if (expect(p, TOK_RPAREN, "',' or ')'") != 0) {
        return 1;
    }
    func->params = macro_arena_alloc(&p->module->arena,
                                     (count + 1) * sizeof *func->params);
    if (func->params == NULL) {
        return fail_oom(p);
    }
    for (i = 0; i < count; i++) {
        size_t slot;
        static const char unnamed[] = "";
        struct macro_token hidden;

        func->params[i] = params[i];
        if (names[i] != NULL) {
            if (declare_local(p, names[i], params[i].type, &slot) != 0) {
                return 1;
            }
        } else {
            memset(&hidden, 0, sizeof hidden);
            hidden.text = unnamed;
            hidden.file = cur(p)->file;
            hidden.line = cur(p)->line;
            if (declare_local(p, &hidden, params[i].type, &slot) != 0) {
                return 1;
            }
        }
    }
    func->param_count = count;
    return 0;
}


static int
add_decl(struct parser *p, const struct macro_token *name, enum macro_type type,
         int is_static, struct macro_node *init)
{
    struct macro_module *module = p->module;
    struct macro_decl *decl;
    size_t i;

    for (i = 0; i < module->decl_count; i++) {
        if (strcmp(module->decls[i].name, name->text) == 0) {
            return fail_at(p, name, "'%s' is declared twice", name->text);
        }
    }
    for (i = 0; i < module->func_count; i++) {
        if (strcmp(module->funcs[i]->name, name->text) == 0) {
            return fail_at(p, name, "'%s' is a macro of module '%s' and "
                           "cannot also be a variable", name->text,
                           module->name);
        }
    }
    if (module->decl_count == module->decl_capacity) {
        size_t capacity = module->decl_capacity == 0 ?
                          8 : module->decl_capacity * 2;
        struct macro_decl *bigger = realloc(module->decls,
                                            capacity * sizeof *bigger);

        if (bigger == NULL) {
            return fail_oom(p);
        }
        module->decls = bigger;
        module->decl_capacity = capacity;
    }
    decl = &module->decls[module->decl_count];
    memset(decl, 0, sizeof *decl);
    decl->name = name->text;
    decl->type = type;
    decl->is_static = is_static;
    decl->init = init;
    decl->file = name->file;
    decl->line = name->line;
    decl->column = name->column;
    decl->var = calloc(1, sizeof *decl->var);
    if (decl->var == NULL) {
        return fail_oom(p);
    }
    decl->var->declared = type;
    module->decl_count++;
    return 0;
}


/* The full name of a macro of the module, in the arena of the module. */
static const char *
full_name(struct parser *p, const char *name)
{
    size_t module_length = strlen(p->module->name);
    size_t length = strlen(name);
    char *text = macro_arena_alloc(&p->module->arena,
                                   module_length + length + 3);

    if (text != NULL) {
        memcpy(text, p->module->name, module_length);
        memcpy(text + module_length, "::", 2);
        memcpy(text + module_length + 2, name, length + 1);
    }
    return text;
}


/* One macro or one declaration of variables in the module block. */
static int
parse_member(struct parser *p)
{
    const struct macro_token *first = cur(p);
    const struct macro_token *name;
    enum macro_type type = MACRO_ANY;
    int has_type = 0;
    int is_static = 0;

    if (cur(p)->kind == TOK_KW_STATIC) {
        is_static = 1;
        advance(p);
    }
    if (is_type_token(cur(p)->kind)) {
        type = type_of_token(cur(p)->kind);
        has_type = 1;
        advance(p);
    }
    name = cur(p);
    if (!is_name_token(name)) {
        return fail_expected(p, "a name");
    }
    if (peek_token(p, 1)->kind == TOK_LPAREN) {
        struct macro_func *func;
        size_t saved_vars = p->var_count;

        advance(p);
        advance(p);
        func = calloc(1, sizeof *func);
        if (func == NULL) {
            return fail_oom(p);
        }
        func->kind = FUNC_USER;
        func->name = name->text;
        func->full = full_name(p, name->text);
        func->is_static = is_static;
        func->module = p->module;
        func->file = name->file;
        func->line = name->line;
        func->column = name->column;
        func->result_type = has_type ? type : MACRO_ANY;
        if (func->full == NULL) {
            free(func);
            return fail_oom(p);
        }
        p->func = func;
        p->var_count = 0;
        p->scope_start = 0;
        p->slot_count = 0;
        if (parse_params(p, func) != 0) {
            free(func);
            p->func = NULL;
            return 1;
        }
        if (cur(p)->kind == TOK_SEMI) {
            advance(p);
            free(func);
            p->func = NULL;
            p->var_count = saved_vars;
            return 0;
        }
        if (cur(p)->kind != TOK_LBRACE) {
            free(func);
            p->func = NULL;
            return fail_expected(p, "'{' or ';'");
        }
        func->body = parse_block(p);
        func->slot_count = p->slot_count;
        if (func->body != NULL) {
            func->slot_types = macro_arena_alloc(&p->module->arena,
                                                 (p->slot_count + 1) *
                                                 sizeof *func->slot_types);
            if (func->slot_types == NULL) {
                free(func);
                return fail_oom(p);
            }
            if (p->slot_count > 0) {
                memcpy(func->slot_types, p->slot_types,
                       p->slot_count * sizeof *func->slot_types);
            }
        }
        p->func = NULL;
        p->var_count = 0;
        if (func->body == NULL || add_func(p, func) != 0) {
            free(func);
            return 1;
        }
        return 0;
    }
    if (has_type == 0) {
        return fail_at(p, is_static != 0 ? first : name,
                       "expected a type or a macro definition");
    }
    if (type == MACRO_VOID) {
        return fail_at(p, name, "a variable cannot be void");
    }
    for (;;) {
        struct macro_node *init = NULL;
        const struct macro_token *var = cur(p);

        if (!is_name_token(var)) {
            return fail_expected(p, "a variable name");
        }
        advance(p);
        if (cur(p)->kind == TOK_ASSIGN) {
            const struct macro_token *eq = cur(p);

            advance(p);
            p->var_count = 0;
            p->scope_start = 0;
            p->slot_count = 0;
            init = parse_assignment(p);
            if (init == NULL || check_assignable(p, eq, type, init) != 0) {
                return 1;
            }
        }
        if (add_decl(p, var, type, is_static, init) != 0) {
            return 1;
        }
        if (cur(p)->kind == TOK_COMMA) {
            advance(p);
            continue;
        }
        break;
    }
    return expect(p, TOK_SEMI, "';'");
}


void
macro_base_name(const char *file, char *base, size_t size)
{
    const char *slash = strrchr(file, '/');
    const char *start = slash != NULL ? slash + 1 : file;
    const char *dot = strrchr(start, '.');
    size_t length = strlen(start);

    if (dot != NULL && dot != start) {
        length = conv_size(dot - start);
    }
    if (length >= size) {
        length = size - 1;
    }
    memcpy(base, start, length);
    base[length] = '\0';
}


/*
 * The whole file: exactly one "module NAME { ... }", with nothing else
 * outside the block (preprocessor lines and comments are gone by now).
 */
static int
parse_module(struct parser *p)
{
    const struct macro_token *open;
    const struct macro_token *name;
    char base[80];

    if (cur(p)->kind != TOK_KW_MODULE) {
        if (cur(p)->kind == TOK_EOF) {
            return fail_at(p, cur(p), "the file defines no module; a macro "
                           "file holds exactly one 'module NAME { ... }'");
        }
        return fail_at(p, cur(p), "a macro file holds only one module block; "
                       "'%s' stands outside it (only preprocessor lines and "
                       "comments may)", cur(p)->text != NULL ?
                       cur(p)->text : "this");
    }
    advance(p);
    name = cur(p);
    if (name->kind != TOK_IDENT) {
        return fail_expected(p, "the name of the module");
    }
    macro_base_name(p->module->file, base, sizeof base);
    if (strcmp(base, name->text) != 0) {
        return fail_at(p, name, "the module is named '%s' but its file "
                       "'%s' is named for '%s'; the module must be named "
                       "after the file", name->text, p->module->file, base);
    }
    p->module->name_line = name->line;
    p->module->name_column = name->column;
    p->module->name = malloc(strlen(name->text) + 1);
    if (p->module->name == NULL) {
        return fail_oom(p);
    }
    strcpy(p->module->name, name->text);
    advance(p);
    open = cur(p);
    if (expect(p, TOK_LBRACE, "'{'") != 0) {
        return 1;
    }
    while (cur(p)->kind != TOK_RBRACE) {
        if (cur(p)->kind == TOK_EOF) {
            return fail_at(p, open, "this '{' of the module is never "
                           "closed");
        }
        if (cur(p)->kind == TOK_KW_MODULE) {
            return fail_at(p, cur(p), "modules do not nest");
        }
        if (parse_member(p) != 0) {
            return 1;
        }
    }
    advance(p);
    if (cur(p)->kind == TOK_KW_MODULE) {
        return fail_at(p, cur(p), "a macro file holds exactly one module; "
                       "a second module starts here");
    }
    if (cur(p)->kind != TOK_EOF) {
        return fail_at(p, cur(p), "only preprocessor lines and comments may "
                       "stand outside the module block");
    }
    return resolve_pending(p);
}


int
macro_parse(const struct macro_tokens *tokens, struct macro_module *module,
            const struct macro_parse_env *env, struct macro_error *error)
{
    struct parser p;
    int result;

    memset(&p, 0, sizeof p);
    p.tokens = tokens;
    p.module = module;
    p.env = env;
    p.limits = env->limits;
    p.error = error;
    result = parse_module(&p);
    free(p.vars);
    free(p.slot_types);
    free(p.pending);
    return result;
}


void
macro_module_free(struct macro_module *module)
{
    size_t i;

    if (module == NULL) {
        return;
    }
    macro_coverage_note_free(module);
    for (i = 0; i < module->func_count; i++) {
        free(module->funcs[i]);
    }
    free(module->funcs);
    for (i = 0; i < module->decl_count; i++) {
        if (module->decls[i].var != NULL) {
            macro_value_clear(&module->decls[i].var->value);
            free(module->decls[i].var);
        }
    }
    free(module->decls);
    macro_arena_free(&module->arena);
    free(module->name);
    free(module->file);
    free(module);
}
