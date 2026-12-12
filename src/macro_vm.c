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
 * The interpreter of the macro language: the engine, the table of macros,
 * loading, and the walk over the tree which the parser built.  See macro.h
 * and macro_vm.h.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_vm.h"
#include "buildtype.h"
#include "conv.h"

#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum exec {
    EX_OK,
    EX_BREAK,
    EX_RETURN,
    EX_ERROR
};


static int eval(struct macro_engine *e, struct macro_frame *f,
                struct macro_node *n, struct macro_value *out);
static enum exec exec(struct macro_engine *e, struct macro_frame *f,
                      struct macro_node *n);
static int call_func(struct macro_engine *e, struct macro_node *node,
                     struct macro_func *func, struct macro_arg *args,
                     size_t count, struct macro_value *out);
static void dead_free(struct macro_engine *engine);


/* Limits, errors and the engine. */

void
macro_limits_default(struct macro_limits *limits)
{
    limits->max_depth = 100;
    limits->max_steps = 100000000;
    limits->max_string = 16777216;
    limits->max_list = 1048576;
    limits->max_run_ms = 10000;
    limits->max_source = 16777216;
    limits->max_include_depth = 16;
    limits->max_parse_depth = 100;
    limits->max_locals = 500;
}


struct macro_engine *
macro_engine_new(void)
{
    struct macro_engine *engine = calloc(1, sizeof *engine);
    const char *mode = getenv("LMSB_CONDITION_MODE");

    if (engine != NULL) {
        const char *cover = getenv("LMSB_COVERAGE_OUT");

        /* A debug build counts the statements for the file of the variable
         * (macro_coverage_note_free writes the count). */
        if (lmsb_debug && cover != NULL && cover[0] != '\0') {
            engine->coverage = 1;
        }
        macro_limits_default(&engine->limits);
        engine->condition_mode = MACRO_CONDITION_STRICT;
        if (mode != NULL && strcmp(mode, "warn") == 0) {
            engine->condition_mode = MACRO_CONDITION_WARN;
        } else if (mode != NULL && strcmp(mode, "lax") == 0) {
            engine->condition_mode = MACRO_CONDITION_LAX;
        }
    }
    return engine;
}


void
macro_set_condition_mode(struct macro_engine *engine,
                         enum macro_condition_mode mode)
{
    engine->condition_mode = mode;
}


void
macro_set_coverage(struct macro_engine *engine, int on)
{
    engine->coverage = on != 0;
}


/* Unload a module: run its _final, drop its macros, free it.  See below. */
static void
module_remove(struct macro_engine *engine, struct macro_module *module,
              int run_final);


void
macro_engine_free(struct macro_engine *engine)
{
    size_t i;

    if (engine == NULL) {
        return;
    }

    /* The modules still loaded are unloaded, the newest first. */
    while (engine->modules != NULL) {
        struct macro_module *last = engine->modules;

        while (last->next != NULL) {
            last = last->next;
        }
        module_remove(engine, last, 1);
    }
    dead_free(engine);
    for (i = 0; i < NAME_BUCKETS; i++) {
        struct macro_name *name = engine->names[i];

        while (name != NULL) {
            struct macro_name *next = name->chain;

            if (name->func != NULL) {
                free(name->func->autoload_file);
                free(name->func);
            }
            free(name->name);
            free(name);
            name = next;
        }
    }
    macro_lib_cleanup(engine);
    free(engine);
}


void
macro_set_limits(struct macro_engine *engine,
                 const struct macro_limits *limits)
{
    engine->limits = *limits;
}


void
macro_set_loader(struct macro_engine *engine, macro_loader loader,
                 void *context)
{
    engine->loader = loader;
    engine->loader_context = context;
}


void
macro_set_message_sink(struct macro_engine *engine, macro_message_sink sink,
                       void *context)
{
    engine->sink = sink;
    engine->sink_context = context;
}


void
macro_set_refusal(struct macro_engine *engine,
                  unsigned long (*refusals)(void), const char *text)
{
    engine->refusals = refusals;
    engine->refusal_text = text;
    engine->refusal_handled = refusals != NULL ? refusals() : 0;
}


void
macro_set_user(struct macro_engine *engine, void *user)
{
    engine->user = user;
}


void
macro_error_format(const struct macro_error *error, char *text, size_t size)
{
    size_t used = 0;

    if (error->file[0] != '\0') {
        used = conv_size(snprintf(text, size, "%s:%d:%d: ", error->file,
                                  error->line, error->column));
    } else if (size > 0) {
        text[0] = '\0';
    }
    if (used < size) {
        snprintf(text + used, size - used, "%s", error->message);
    }
    used = strlen(text);
    if (error->function[0] != '\0' && used < size) {
        snprintf(text + used, size - used, " (in %s)", error->function);
    }
}


int
macro_vm_error(struct macro_engine *engine, struct macro_node *node,
               const char *format, ...)
{
    va_list args;

    if (engine->failed) {
        return 1;
    }
    memset(&engine->error, 0, sizeof engine->error);
    va_start(args, format);
    vsnprintf(engine->error.message, sizeof engine->error.message, format,
              args);
    va_end(args);
    if (node != NULL) {
        macro_error_file(&engine->error,
                         node->file != NULL ? node->file : "");
        engine->error.line = node->line;
        engine->error.column = node->column;
    }
    if (engine->frame != NULL && engine->frame->func != NULL &&
        engine->frame->func->full != NULL) {
        snprintf(engine->error.function, sizeof engine->error.function, "%s",
                 engine->frame->func->full);
    }
    engine->failed = 1;
    return 1;
}


static int
oom(struct macro_engine *e, struct macro_node *n)
{
    return macro_vm_error(e, n, "out of memory");
}


/* The table of names and the globals. */

static size_t
hash_name(const char *name)
{
    size_t h = 5381;

    while (*name != '\0') {
        h = h * 33 + conv_uchar(*name);
        name++;
    }
    return h % NAME_BUCKETS;
}


struct macro_name *
macro_find_name(const struct macro_engine *engine, const char *name)
{
    struct macro_name *entry = engine->names[hash_name(name)];

    while (entry != NULL && strcmp(entry->name, name) != 0) {
        entry = entry->chain;
    }
    return entry;
}


struct macro_module *
macro_find_module(const struct macro_engine *engine, const char *name)
{
    struct macro_module *module = engine->modules;

    while (module != NULL && strcmp(module->name, name) != 0) {
        module = module->next;
    }
    return module;
}


static const struct macro_decl *
find_decl(const struct macro_module *module, const char *name)
{
    size_t i;

    for (i = 0; i < module->decl_count; i++) {
        if (strcmp(module->decls[i].name, name) == 0) {
            return &module->decls[i];
        }
    }
    return NULL;
}


const struct macro_value *
macro_variable(const struct macro_engine *engine, const char *name)
{
    const char *colons = strstr(name, "::");
    char module_name[80];
    const struct macro_module *module;
    const struct macro_decl *decl;
    size_t length;

    if (colons == NULL) {
        return NULL;
    }
    length = conv_size(colons - name);
    if (length >= sizeof module_name) {
        return NULL;
    }
    memcpy(module_name, name, length);
    module_name[length] = '\0';
    module = macro_find_module(engine, module_name);
    if (module == NULL) {
        return NULL;
    }
    decl = find_decl(module, colons + 2);
    return decl == NULL ? NULL : &decl->var->value;
}


int
macro_exists(const struct macro_engine *engine, const char *name)
{
    const struct macro_name *entry = macro_find_name(engine, name);

    return entry != NULL && entry->func != NULL;
}


/* The primitives, for a check of the documentation: the name of the primitive
 * with the number "index" (in no particular order, but the same each time)
 * and its description of the arguments, or NULL if there are not so many. */
const char *
macro_primitive_at(const struct macro_engine *engine, size_t index,
                   const char **args)
{
    size_t bucket;

    for (bucket = 0; bucket < NAME_BUCKETS; bucket++) {
        const struct macro_name *entry;

        for (entry = engine->names[bucket]; entry != NULL;
             entry = entry->chain) {
            if (entry->func == NULL || entry->func->kind != FUNC_PRIMITIVE) {
                continue;
            }
            if (index == 0) {
                *args = entry->func->primitive.args;

                return entry->name;
            }
            index--;
        }
    }

    return NULL;
}


void
macro_names(const struct macro_engine *engine, macro_name_function function,
            void *context)
{
    size_t bucket;

    for (bucket = 0; bucket < NAME_BUCKETS; bucket++) {
        const struct macro_name *entry;

        for (entry = engine->names[bucket]; entry != NULL;
             entry = entry->chain) {
            int is_primitive;

            if (entry->func == NULL || entry->func->is_static != 0) {
                continue;
            }
            is_primitive = entry->func->kind == FUNC_PRIMITIVE;
            function(context, entry->name, is_primitive);
        }
    }
}


/* Values in the interpreter. */

static const char *
type_name(enum macro_type type)
{
    if (type == MACRO_INT) {
        return "int";
    }
    if (type == MACRO_STRING) {
        return "string";
    }
    if (type == MACRO_LIST) {
        return "list";
    }
    if (type == MACRO_BOOL) {
        return "bool";
    }
    if (type == MACRO_VOID) {
        return "void";
    }
    return "any";
}


/* Set a value to the zero of a type: 0, the empty string, the empty list. */
static int
zero_value(struct macro_value *value, enum macro_type type)
{
    macro_value_clear(value);
    if (type == MACRO_STRING) {
        return macro_value_set_string(value, "");
    }
    if (type == MACRO_LIST) {
        return macro_value_set_list(value);
    }
    if (type == MACRO_VOID) {
        return 0;
    }
    if (type == MACRO_BOOL) {
        macro_value_set_bool(value, false);
        return 0;
    }
    macro_value_set_int(value, 0);
    return 0;
}


/* Store a value in a variable, taking over the value. */
static int
assign_move(struct macro_engine *e, struct macro_node *n,
            struct macro_var *var, struct macro_value *value)
{
    if (value->type == MACRO_VOID) {
        macro_value_clear(value);
        return macro_vm_error(e, n, "a value which is void cannot be stored");
    }
    if (var->declared != MACRO_ANY && var->declared != value->type) {
        enum macro_type have = value->type;

        macro_value_clear(value);
        return macro_vm_error(e, n, "cannot assign %s to a variable of type "
                              "%s", type_name(have), type_name(var->declared));
    }
    macro_value_clear(&var->value);
    var->value = *value;
    memset(value, 0, sizeof *value);
    return 0;
}


int
macro_var_assign(struct macro_engine *engine, struct macro_node *node,
                 struct macro_var *var, const struct macro_value *value)
{
    struct macro_value copy;

    memset(&copy, 0, sizeof copy);
    if (macro_value_copy(&copy, value) != 0) {
        return oom(engine, node);
    }
    return assign_move(engine, node, var, &copy);
}


/*
 * Load the module of a name through the loader (autoload by the name of the
 * module): the file is NAME.cb.  Returns zero if the module is loaded after
 * it, else nonzero with the error set at the node.
 */
static int
load_module(struct macro_engine *e, struct macro_node *n, const char *name)
{
    struct macro_error error;
    char file[96];
    char text[sizeof error + 16];

    if (macro_find_module(e, name) != NULL) {
        return 0;
    }
    if (strlen(name) + 4 > sizeof file) {
        return macro_vm_error(e, n, "module name '%s' is too long", name);
    }
    snprintf(file, sizeof file, "%s.cb", name);
    if (macro_load_file(e, file, &error) != 0) {
        if (e->failed) {
            return 1;
        }
        macro_error_format(&error, text, sizeof text);
        return macro_vm_error(e, n, "module '%s' is not loaded and cannot be "
                              "loaded: %s", name, text);
    }
    return 0;
}


/* The cell of a variable of another module, named module::variable. */
static int
qualified_cell(struct macro_engine *e, struct macro_frame *f,
               struct macro_node *n, struct macro_var **out)
{
    const struct macro_module *module;
    const struct macro_decl *decl;

    if (load_module(e, n, n->qualifier) != 0) {
        return 1;
    }
    module = macro_find_module(e, n->qualifier);
    decl = module != NULL ? find_decl(module, n->text) : NULL;
    if (decl == NULL) {
        return macro_vm_error(e, n, "module '%s' has no variable '%s'",
                              n->qualifier, n->text);
    }
    if (decl->is_static && f->module != module) {
        return macro_vm_error(e, n, "variable '%s::%s' is static: it is "
                              "private to module '%s'", n->qualifier,
                              n->text, n->qualifier);
    }
    *out = decl->var;
    return 0;
}


static int
var_cell(struct macro_engine *e, struct macro_frame *f,
         struct macro_node *n, struct macro_var **out)
{
    if (n->kind == N_LOCAL) {
        *out = &f->locals[n->slot];
        return 0;
    }
    if (n->kind == N_UNITVAR) {
        *out = n->var;
        return 0;
    }
    if (n->kind == N_QVAR) {
        return qualified_cell(e, f, n, out);
    }
    return macro_vm_error(e, n, "internal error: '%s' is no variable",
                          n->text);
}


static int
check_length(struct macro_engine *e, struct macro_node *n, size_t length)
{
    if (length > e->limits.max_string) {
        return macro_vm_error(e, n, "string longer than %zu bytes",
                              e->limits.max_string);
    }
    return 0;
}


static const char *
op_text(int op)
{
    static const struct {
        int op;
        const char *text;
    } table[] = {
        { TOK_PLUS, "+" }, { TOK_MINUS, "-" }, { TOK_STAR, "*" },
        { TOK_SLASH, "/" }, { TOK_PERCENT, "%" }, { TOK_AMP, "&" },
        { TOK_PIPE, "|" }, { TOK_CARET, "^" }, { TOK_SHL, "<<" },
        { TOK_SHR, ">>" }, { TOK_EQ, "==" }, { TOK_NE, "!=" },
        { TOK_LT, "<" }, { TOK_GT, ">" }, { TOK_LE, "<=" },
        { TOK_GE, ">=" }, { TOK_BANG, "!" }, { TOK_TILDE, "~" }
    };
    size_t i;

    for (i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].op == op) {
            return table[i].text;
        }
    }
    return "?";
}


static int
int_binary(struct macro_engine *e, struct macro_node *n, int op,
           int64_t a, int64_t b, struct macro_value *out)
{
    uint64_t ua = macro_int_bits(a);
    uint64_t ub = macro_int_bits(b);
    int64_t r = 0;

    switch (op) {
    case TOK_PLUS:
        r = macro_int_from_bits(ua + ub);
        break;

    case TOK_MINUS:
        r = macro_int_from_bits(ua - ub);
        break;

    case TOK_STAR:
        r = macro_int_from_bits(ua * ub);
        break;

    case TOK_SLASH:
    case TOK_PERCENT:
        if (b == 0) {
            return macro_vm_error(e, n, "division by zero");
        }
        if (b == -1) {
            r = op == TOK_SLASH ? macro_int_from_bits(0u - ua) : 0;
        } else {
            r = op == TOK_SLASH ? a / b : a % b;
        }
        break;

    case TOK_AMP:
        r = a & b;
        break;

    case TOK_PIPE:
        r = a | b;
        break;

    case TOK_CARET:
        r = a ^ b;
        break;

    case TOK_SHL:
    case TOK_SHR:
        if (b < 0 || b > 63) {
            return macro_vm_error(e, n, "shift count %" PRId64 " is not "
                                  "from 0 to 63", b);
        }
        if (op == TOK_SHL) {
            r = macro_int_from_bits(ua << b);
        } else {
            /* An arithmetic shift, which the engine computes itself: the
             * shift of a negative number is implementation defined in C99,
             * but the complement of a negative number is not negative. */
            r = a >= 0 ? a >> b : ~(~a >> b);
        }
        break;

    case TOK_EQ:
        macro_value_set_bool(out, a == b);
        return 0;

    case TOK_NE:
        macro_value_set_bool(out, a != b);
        return 0;

    case TOK_LT:
        macro_value_set_bool(out, a < b);
        return 0;

    case TOK_GT:
        macro_value_set_bool(out, a > b);
        return 0;

    case TOK_LE:
        macro_value_set_bool(out, a <= b);
        return 0;

    case TOK_GE:
        macro_value_set_bool(out, a >= b);
        return 0;

    default:
        return macro_vm_error(e, n, "operator '%s' cannot be applied to int",
                              op_text(op));
    }
    macro_value_set_int(out, r);
    return 0;
}


static int
string_binary(struct macro_engine *e, struct macro_node *n, int op,
              const char *a, const char *b, struct macro_value *out)
{
    int order;

    if (op == TOK_PLUS) {
        size_t la = strlen(a);
        size_t lb = strlen(b);
        char *text;

        if (check_length(e, n, la + lb) != 0) {
            return 1;
        }
        text = malloc(la + lb + 1);
        if (text == NULL) {
            return oom(e, n);
        }
        memcpy(text, a, la);
        memcpy(text + la, b, lb + 1);
        macro_value_clear(out);
        out->type = MACRO_STRING;
        out->s = text;
        return 0;
    }
    order = strcmp(a, b);
    switch (op) {
    case TOK_EQ:
        macro_value_set_bool(out, order == 0);
        return 0;

    case TOK_NE:
        macro_value_set_bool(out, order != 0);
        return 0;

    case TOK_LT:
        macro_value_set_bool(out, order < 0);
        return 0;

    case TOK_GT:
        macro_value_set_bool(out, order > 0);
        return 0;

    case TOK_LE:
        macro_value_set_bool(out, order <= 0);
        return 0;

    case TOK_GE:
        macro_value_set_bool(out, order >= 0);
        return 0;

    default:
        break;
    }
    return macro_vm_error(e, n, "operator '%s' cannot be applied to strings",
                          op_text(op));
}


static int
list_binary(struct macro_engine *e, struct macro_node *n, int op,
            const struct macro_value *a, const struct macro_value *b,
            struct macro_value *out)
{
    struct macro_value result;
    size_t i;
    size_t extra = b->type == MACRO_LIST ? b->list->count : 1;

    if (op != TOK_PLUS) {
        return macro_vm_error(e, n, "operator '%s' cannot be applied to a "
                              "list", op_text(op));
    }
    if (b->type == MACRO_VOID) {
        return macro_vm_error(e, n, "a void value cannot be added to a list");
    }
    if (a->list->count + extra > e->limits.max_list) {
        return macro_vm_error(e, n, "list longer than %zu items",
                              e->limits.max_list);
    }
    memset(&result, 0, sizeof result);
    if (macro_value_copy(&result, a) != 0) {
        return oom(e, n);
    }
    if (b->type == MACRO_LIST) {
        for (i = 0; i < b->list->count; i++) {
            if (macro_value_list_append(&result, &b->list->items[i]) != 0) {
                macro_value_clear(&result);
                return oom(e, n);
            }
        }
    } else if (macro_value_list_append(&result, b) != 0) {
        macro_value_clear(&result);
        return oom(e, n);
    }
    macro_value_clear(out);
    *out = result;
    return 0;
}


static int
binary_op(struct macro_engine *e, struct macro_node *n, int op,
          const struct macro_value *a, const struct macro_value *b,
          struct macro_value *out)
{
    if (a->type == MACRO_INT && b->type == MACRO_INT) {
        return int_binary(e, n, op, a->i, b->i, out);
    }
    if (a->type == MACRO_STRING && b->type == MACRO_STRING) {
        return string_binary(e, n, op, a->s, b->s, out);
    }
    if (a->type == MACRO_BOOL && b->type == MACRO_BOOL &&
        (op == TOK_EQ || op == TOK_NE)) {
        macro_value_set_bool(out, op == TOK_EQ ? a->i == b->i : a->i != b->i);
        return 0;
    }
    if (a->type == MACRO_LIST) {
        return list_binary(e, n, op, a, b, out);
    }
    return macro_vm_error(e, n, "operator '%s' cannot be applied to %s and "
                          "%s", op_text(op), type_name(a->type),
                          type_name(b->type));
}


/* The operator of a compound assignment, as a plain operator. */
static int
plain_operator(int op)
{
    static const struct {
        int compound;
        int plain;
    } table[] = {
        { TOK_PLUSEQ, TOK_PLUS }, { TOK_MINUSEQ, TOK_MINUS },
        { TOK_STAREQ, TOK_STAR }, { TOK_SLASHEQ, TOK_SLASH },
        { TOK_PERCENTEQ, TOK_PERCENT }, { TOK_AMPEQ, TOK_AMP },
        { TOK_PIPEEQ, TOK_PIPE }, { TOK_CARETEQ, TOK_CARET },
        { TOK_SHLEQ, TOK_SHL }, { TOK_SHREQ, TOK_SHR }
    };
    size_t i;

    for (i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].compound == op) {
            return table[i].plain;
        }
    }
    return op;
}


/* Calls. */

static void
args_free(struct macro_arg *args, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        macro_value_clear(&args[i].value);
    }
    free(args);
}


/* Check the arguments of a primitive against its description.  Every
 * argument which the description names must be given. */
static int
check_args(struct macro_engine *e, struct macro_node *n,
           const struct macro_func *func, const struct macro_arg *args,
           size_t count)
{
    const char *name = func->primitive.name;
    const char *spec = func->primitive.args;
    size_t index = 0;
    int star = 0;

    while (*spec != '\0') {
        char kind;

        if (*spec == '*') {
            star = 1;
            break;
        }
        kind = *spec;
        spec++;
        if (index >= count) {
            return macro_vm_error(e, n, "too few arguments for '%s': "
                                  "argument %zu is required", name,
                                  index + 1);
        }
        if (kind == 'i' || kind == 's' || kind == 'l' || kind == 't') {
            enum macro_type want = kind == 'i' ? MACRO_INT :
                                   kind == 's' ? MACRO_STRING :
                                   kind == 't' ? MACRO_BOOL : MACRO_LIST;

            if (args[index].value.type != want) {
                return macro_vm_error(e, n, "argument %zu of '%s' must be "
                                      "%s, not %s", index + 1,
                                      name, type_name(want),
                                      type_name(args[index].value.type));
            }
        } else if (kind == 'v') {
            if (args[index].value.type == MACRO_VOID) {
                return macro_vm_error(e, n, "argument %zu of '%s' has no "
                                      "value", index + 1,
                                      name);
            }
        } else {
            enum macro_type want = kind == 'I' ? MACRO_INT :
                                   kind == 'S' ? MACRO_STRING :
                                   kind == 'T' ? MACRO_BOOL :
                                   kind == 'L' ? MACRO_LIST : MACRO_ANY;
            const struct macro_var *ref = args[index].ref;

            if (ref == NULL) {
                return macro_vm_error(e, n, "argument %zu of '%s' must be "
                                      "a variable", index + 1,
                                      name);
            }
            if (want != MACRO_ANY && ref->declared != MACRO_ANY &&
                ref->declared != want) {
                return macro_vm_error(e, n, "argument %zu of '%s' must be "
                                      "a variable of type %s",
                                      index + 1, name,
                                      type_name(want));
            }
            if (kind == 'L' && args[index].value.type != MACRO_LIST) {
                return macro_vm_error(e, n, "argument %zu of '%s' must be "
                                      "a list", index + 1,
                                      name);
            }
        }
        index++;
    }
    if (star) {
        for (; index < count; index++) {
            if (args[index].value.type == MACRO_VOID) {
                return macro_vm_error(e, n, "argument %zu of '%s' has no "
                                      "value", index + 1,
                                      name);
            }
        }
    } else if (count > index) {
        return macro_vm_error(e, n, "too many arguments for '%s': it takes "
                              "%zu", name, index);
    }
    return 0;
}


static int
call_primitive(struct macro_engine *e, struct macro_node *n,
               struct macro_func *func, struct macro_arg *args, size_t count,
               struct macro_value *out)
{
    struct macro_call call;
    unsigned long before = e->refusals != NULL ? e->refusals() : 0;
    unsigned long after;
    int rc;

    if (check_args(e, n, func, args, count) != 0) {
        return 1;
    }
    memset(&call, 0, sizeof call);
    call.engine = e;
    call.name = func->primitive.name;
    call.args = args;
    call.count = count;
    call.node = n;
    rc = func->primitive.function(&call);
    after = e->refusals != NULL ? e->refusals() : 0;
    if (after != before && after != e->refusal_handled) {
        /* A change was refused (a read only buffer): this is not an error
         * of the macro.  The primitive has the result zero (false when it
         * gives a bool), and run_end writes the message when the macro
         * ends. */
        int gives_bool = call.result.type == MACRO_BOOL;

        e->refusal_handled = after;
        e->refused_in_run = 1;
        e->failed = 0;
        memset(&e->error, 0, sizeof e->error);
        macro_value_clear(&call.result);
        if (gives_bool) {
            macro_value_set_bool(&call.result, false);
        } else {
            macro_value_set_int(&call.result, 0);
        }
        rc = 0;
    }
    if (rc != 0) {
        if (!e->failed) {
            macro_vm_error(e, n, "'%s' failed", func->primitive.name);
        }
        macro_value_clear(&call.result);
        return 1;
    }
    if (e->failed) {
        macro_value_clear(&call.result);
        return 1;
    }
    macro_value_clear(out);
    *out = call.result;
    return 0;
}


static int
call_user(struct macro_engine *e, struct macro_node *n,
          struct macro_func *func, struct macro_arg *args, size_t count,
          struct macro_value *out)
{
    struct macro_frame frame;
    size_t i;
    int rc = 1;
    enum exec ex;

    if (e->depth >= e->limits.max_depth) {
        return macro_vm_error(e, n, "calls nested more than %zu deep "
                              "(runaway recursion?) in '%s'",
                              e->limits.max_depth,
                              func->full);
    }
    if (count > func->param_count && !func->variadic) {
        return macro_vm_error(e, n, "too many arguments for '%s': it takes "
                              "%zu", func->full, func->param_count);
    }
    if (count < func->param_count) {
        return macro_vm_error(e, n, "too few arguments for '%s': it takes "
                              "%zu", func->full, func->param_count);
    }
    memset(&frame, 0, sizeof frame);
    frame.func = func;
    frame.module = func->module;
    frame.first = !func->called;
    func->called = 1;
    frame.args = args;
    frame.arg_count = count;
    frame.caller = e->frame;
    frame.locals = calloc(func->slot_count + 1, sizeof *frame.locals);
    if (frame.locals == NULL) {
        return oom(e, n);
    }
    for (i = 0; i < func->slot_count; i++) {
        frame.locals[i].declared = func->slot_types[i];
    }
    for (i = 0; i < func->param_count; i++) {
        const struct macro_param *param = &func->params[i];

        if (param->type != MACRO_ANY && param->type != args[i].value.type) {
            macro_vm_error(e, n, "argument %zu of '%s' must be %s, not "
                           "%s", i + 1, func->full,
                           type_name(param->type),
                           type_name(args[i].value.type));
            goto done;
        }
        if (args[i].value.type == MACRO_VOID) {
            macro_vm_error(e, n, "argument %zu of '%s' has no value",
                           i + 1, func->full);
            goto done;
        }
        if (macro_value_copy(&frame.locals[i].value, &args[i].value) != 0) {
            oom(e, n);
            goto done;
        }
    }
    e->frame = &frame;
    e->depth++;
    ex = exec(e, &frame, func->body);
    if (ex == EX_ERROR || e->failed) {
        goto done;
    }
    if (frame.result.type == MACRO_VOID && func->result_type != MACRO_ANY &&
        func->result_type != MACRO_VOID) {
        if (zero_value(&frame.result, func->result_type) != 0) {
            oom(e, n);
            goto done;
        }
    }
    if (frame.result.type != MACRO_VOID &&
        func->result_type != MACRO_ANY && func->result_type != MACRO_VOID &&
        frame.result.type != func->result_type) {
        macro_vm_error(e, n, "macro '%s' must return %s, not %s", func->full,
                       type_name(func->result_type),
                       type_name(frame.result.type));
        goto done;
    }
    macro_value_clear(out);
    *out = frame.result;
    memset(&frame.result, 0, sizeof frame.result);
    rc = 0;
done:
    if (e->frame == &frame) {
        e->depth--;
        e->frame = frame.caller;
    }
    for (i = 0; i < func->slot_count; i++) {
        macro_value_clear(&frame.locals[i].value);
    }
    free(frame.locals);
    free(frame.called_as);
    macro_value_clear(&frame.result);
    return rc;
}


static int
call_autoload(struct macro_engine *e, struct macro_node *n,
              struct macro_func *stub, struct macro_arg *args, size_t count,
              struct macro_value *out)
{
    struct macro_error error;
    char *file = malloc(strlen(stub->autoload_file) + 1);
    char *name = malloc(strlen(stub->primitive.name) + 1);
    struct macro_name *entry;
    int rc = 1;

    if (file == NULL || name == NULL) {
        free(file);
        free(name);
        return oom(e, n);
    }
    strcpy(file, stub->autoload_file);
    strcpy(name, stub->primitive.name);
    if (macro_load_file(e, file, &error) != 0) {
        macro_vm_error(e, n, "autoload of '%s' from '%s' failed: %s",
                       name, file, error.message);
    } else {
        entry = macro_find_name(e, name);
        if (entry == NULL || entry->func == NULL ||
            entry->func->kind == FUNC_AUTOLOAD) {
            macro_vm_error(e, n, "'%s' is not defined by '%s'", name, file);
        } else {
            rc = call_func(e, n, entry->func, args, count, out);
        }
    }
    free(file);
    free(name);
    return rc;
}


static int
call_func(struct macro_engine *e, struct macro_node *node,
          struct macro_func *func, struct macro_arg *args, size_t count,
          struct macro_value *out)
{
    if (func == NULL) {
        return macro_vm_error(e, node, "no macro to call");
    }
    if (func->kind == FUNC_PRIMITIVE) {
        return call_primitive(e, node, func, args, count, out);
    }
    if (func->kind == FUNC_AUTOLOAD) {
        return call_autoload(e, node, func, args, count, out);
    }
    return call_user(e, node, func, args, count, out);
}


struct macro_frame *
macro_current_frame(struct macro_engine *engine)
{
    return engine->frame;
}


/*
 * Say that a call found nothing.  A plain name which no macro of the module
 * and no primitive has gets the hint of the module which has a macro of that
 * name, when exactly one has.
 */
static int
not_found(struct macro_engine *e, struct macro_node *n,
          const struct macro_module *from, const char *text, int command)
{
    const struct macro_module *module;
    const struct macro_module *only = NULL;
    size_t count = 0;

    for (module = e->modules; module != NULL; module = module->next) {
        size_t i;

        for (i = 0; i < module->func_count; i++) {
            if (strcmp(module->funcs[i]->name, text) == 0 &&
                module->funcs[i]->is_static == 0 &&
                module->funcs[i] != module->init &&
                module->funcs[i] != module->final) {
                only = module;
                count++;
            }
        }
    }
    if (count == 1) {
        if (command != 0 || from == NULL) {
            return macro_vm_error(e, n, "'%s' is not a primitive, and a "
                                  "macro outside its module is named in "
                                  "full: module '%s' has it, write %s::%s",
                                  text, only->name, only->name, text);
        }
        return macro_vm_error(e, n, "macro '%s' is not defined in module "
                              "'%s' and is no primitive; module '%s' has a "
                              "macro of that name: write %s::%s", text,
                              from->name, only->name, only->name, text);
    }
    if (from != NULL && command == 0) {
        return macro_vm_error(e, n, "macro '%s' is not defined in module "
                              "'%s' and is no primitive", text, from->name);
    }
    return macro_vm_error(e, n, "'%s' is not a primitive; a macro is named "
                          "module::name", text);
}


/* The entry of the macro "text" of the module "module", or NULL. */
static struct macro_name *
find_in_module(const struct macro_engine *e, const char *module,
               const char *text)
{
    size_t module_length = strlen(module);
    size_t length = strlen(text);
    char *key = malloc(module_length + length + 3);
    struct macro_name *found;

    if (key == NULL) {
        return NULL;
    }
    memcpy(key, module, module_length);
    memcpy(key + module_length, "::", 2);
    memcpy(key + module_length + 2, text, length + 1);
    found = macro_find_name(e, key);
    free(key);
    return found;
}


/*
 * Find what a name stands for.  "from" is the module whose code makes the
 * call, or NULL outside any module.  In a command ("command" is nonzero) a
 * plain name is a primitive, never a macro.  The entry of the table is given
 * in "entry"; its function may be an autoload stub, and the function may
 * have gone (NULL) if a module was unloaded.
 */
static int
find_target(struct macro_engine *e, struct macro_node *n,
            const struct macro_module *from, enum name_scope scope,
            const char *qualifier, const char *text, int command,
            struct macro_name **entry)
{
    struct macro_name *found = NULL;

    if (scope == SCOPE_MODULE) {
        found = find_in_module(e, qualifier, text);
        if ((found == NULL || found->func == NULL) &&
            macro_find_module(e, qualifier) == NULL) {
            if (load_module(e, n, qualifier) != 0) {
                return 1;
            }
            found = find_in_module(e, qualifier, text);
        }
        if (found == NULL || found->func == NULL) {
            return macro_vm_error(e, n, "module '%s' has no macro '%s'",
                                  qualifier, text);
        }
    } else if (scope == SCOPE_PLAIN && from != NULL && command == 0) {
        found = find_in_module(e, from->name, text);
        if (found == NULL || found->func == NULL) {
            found = macro_find_name(e, text);
        }
        if (found == NULL || found->func == NULL) {
            return not_found(e, n, from, text, 0);
        }
    } else {
        found = macro_find_name(e, text);
        if (found == NULL || found->func == NULL ||
            found->func->kind != FUNC_PRIMITIVE) {
            if (scope == SCOPE_GLOBAL && command == 0) {
                return macro_vm_error(e, n, "'::%s' is not a primitive",
                                      text);
            }
            return not_found(e, n, from, text, 1);
        }
    }
    *entry = found;
    return 0;
}


/* Call the function of an entry, checking that it may be named from here. */
static int
call_entry(struct macro_engine *e, struct macro_node *n,
           const struct macro_module *from, struct macro_name *entry,
           struct macro_arg *args, size_t count, struct macro_value *out)
{
    struct macro_func *func = entry->func;

    if (func == NULL) {
        return macro_vm_error(e, n, "macro '%s' is not defined", entry->name);
    }
    if (func->kind == FUNC_USER && func->is_static && func->module != from) {
        return macro_vm_error(e, n, "macro '%s' is static: it is private to "
                              "module '%s'", func->full, func->module->name);
    }
    return call_func(e, n, func, args, count, out);
}


static int
eval_call(struct macro_engine *e, struct macro_frame *f,
          struct macro_node *n, struct macro_value *out)
{
    size_t count = n->slot;
    struct macro_arg *args = calloc(count + 1, sizeof *args);
    struct macro_node *arg = n->a;
    size_t i;
    int rc = 1;

    if (args == NULL) {
        return oom(e, n);
    }
    for (i = 0; i < count; i++, arg = arg->next) {
        if (eval(e, f, arg, &args[i].value) != 0) {
            goto done;
        }
        args[i].present = 1;
        if (arg->kind == N_LOCAL || arg->kind == N_UNITVAR ||
            arg->kind == N_QVAR) {
            if (var_cell(e, f, arg, &args[i].ref) != 0) {
                goto done;
            }
        }
    }
    if (n->name == NULL || n->name->func == NULL) {
        if (find_target(e, n, f->module, n->scope, n->qualifier, n->text, 0,
                        &n->name) != 0) {
            goto done;
        }
    }
    rc = call_entry(e, n, f->module, n->name, args, count, out);
done:
    args_free(args, count);
    return rc;
}


/* Expressions. */

/*
 * Remember that the condition at node "n" is an int, for the lint of
 * conditions.  The place is told once, through the message sink as a plain
 * message and, when the environment names a file in LMSB_CONDITION_LINT, as
 * a line of that file: "FILE:LINE: macro NAME: condition is an int".
 */
static void
lint_condition(struct macro_engine *e, struct macro_node *n)
{
    const char *file = n->file != NULL ? n->file : "";
    const char *macro = "";
    const char *path = getenv("LMSB_CONDITION_LINT");
    char text[sizeof e->error.message];
    size_t i;

    if (e->frame != NULL && e->frame->func != NULL &&
        e->frame->func->full != NULL) {
        macro = e->frame->func->full;
    }
    for (i = 0; i < e->lint_count; i++) {
        if (e->lint_seen[i].line == n->line &&
            strcmp(e->lint_seen[i].file, file) == 0) {
            return;
        }
    }
    if (e->lint_count < MAX_LINT_PLACES) {
        snprintf(e->lint_seen[e->lint_count].file,
                 sizeof e->lint_seen[e->lint_count].file, "%s", file);
        e->lint_seen[e->lint_count].line = n->line;
        e->lint_count++;
    }
    snprintf(text, sizeof text, "%s:%d: macro %s: condition is an int, not "
             "a bool", file, n->line, macro);
    if (path != NULL && path[0] != '\0') {
        FILE *stream = fopen(path, "a");

        if (stream != NULL) {
            fprintf(stream, "%s\n", text);
            fclose(stream);
        }
    }
    macro_engine_message(e, 0, text);
}


/*
 * Evaluate a condition: true or false.  An int is accepted in the modes
 * MACRO_CONDITION_LAX and MACRO_CONDITION_WARN (where it is reported by
 * lint_condition) and refused in MACRO_CONDITION_STRICT.
 */
static int
eval_condition(struct macro_engine *e, struct macro_frame *f,
               struct macro_node *n, int *truth)
{
    struct macro_value v;

    memset(&v, 0, sizeof v);
    if (eval(e, f, n, &v) != 0) {
        return 1;
    }
    if (v.type == MACRO_BOOL) {
        *truth = v.i != 0;
        return 0;
    }
    if (v.type != MACRO_INT || e->condition_mode == MACRO_CONDITION_STRICT) {
        enum macro_type have = v.type;

        macro_value_clear(&v);
        return macro_vm_error(e, n, "a condition must be true or false, "
                              "not %s", type_name(have));
    }
    if (e->condition_mode == MACRO_CONDITION_WARN) {
        lint_condition(e, n);
    }
    *truth = v.i != 0;
    return 0;
}


static int
eval_unary(struct macro_engine *e, struct macro_frame *f,
           struct macro_node *n, struct macro_value *out)
{
    struct macro_value v;
    int rc = 1;

    memset(&v, 0, sizeof v);
    if (eval(e, f, n->a, &v) != 0) {
        return 1;
    }
    if (n->op == TOK_BANG && v.type == MACRO_BOOL) {
        macro_value_set_bool(out, v.i == 0);
        rc = 0;
    } else if (v.type != MACRO_INT) {
        macro_vm_error(e, n, "operator '%s' needs %s, not %s",
                       op_text(conv_int(n->op)),
                       n->op == TOK_BANG ? "a bool" : "an int",
                       type_name(v.type));
    } else if (n->op == TOK_BANG && e->condition_mode ==
               MACRO_CONDITION_STRICT) {
        macro_vm_error(e, n, "operator '!' needs a bool, not int");
    } else {
        if (n->op == TOK_BANG && e->condition_mode == MACRO_CONDITION_WARN) {
            lint_condition(e, n);
        }
        uint64_t u = macro_int_bits(v.i);

        if (n->op == TOK_MINUS) {
            macro_value_set_int(out, macro_int_from_bits(0u - u));
        } else if (n->op == TOK_PLUS) {
            macro_value_set_int(out, v.i);
        } else if (n->op == TOK_BANG) {
            macro_value_set_bool(out, v.i == 0);
        } else {
            macro_value_set_int(out, ~v.i);
        }
        rc = 0;
    }
    macro_value_clear(&v);
    return rc;
}


static int
eval_logical(struct macro_engine *e, struct macro_frame *f,
             struct macro_node *n, struct macro_value *out)
{
    int left;
    int right;

    if (eval_condition(e, f, n->a, &left) != 0) {
        return 1;
    }
    if (n->kind == N_LOGAND && !left) {
        macro_value_set_bool(out, false);
        return 0;
    }
    if (n->kind == N_LOGOR && left) {
        macro_value_set_bool(out, true);
        return 0;
    }
    if (eval_condition(e, f, n->b, &right) != 0) {
        return 1;
    }
    macro_value_set_bool(out, right != 0);
    return 0;
}


static int
eval_assign(struct macro_engine *e, struct macro_frame *f,
            struct macro_node *n, struct macro_value *out)
{
    struct macro_value rhs;
    struct macro_var *var;

    memset(&rhs, 0, sizeof rhs);
    if (eval(e, f, n->b, &rhs) != 0 || var_cell(e, f, n->a, &var) != 0) {
        macro_value_clear(&rhs);
        return 1;
    }
    if (n->op != TOK_ASSIGN) {
        struct macro_value result;

        if (var->value.type == MACRO_VOID) {
            macro_value_clear(&rhs);
            return macro_vm_error(e, n, "variable '%s' is not initialized",
                                  n->a->text);
        }
        if (plain_operator(conv_int(n->op)) == TOK_PLUS &&
            var->value.type == MACRO_STRING && rhs.type == MACRO_STRING &&
            var->declared != MACRO_INT && var->declared != MACRO_LIST) {
            /* Append to the string in place when this is its only owner. */
            size_t extra = macro_string_length(&rhs);

            if (check_length(e, n, macro_string_length(&var->value) + extra) !=
                0) {
                macro_value_clear(&rhs);
                return 1;
            }
            if (macro_string_append(&var->value, rhs.s, extra) != 0) {
                macro_value_clear(&rhs);
                return oom(e, n);
            }
            macro_value_clear(&rhs);
            if (macro_value_copy(out, &var->value) != 0) {
                return oom(e, n);
            }
            return 0;
        }
        if (plain_operator(conv_int(n->op)) == TOK_PLUS &&
            var->value.type == MACRO_LIST &&
            (rhs.type == MACRO_INT || rhs.type == MACRO_STRING) &&
            var->declared != MACRO_INT && var->declared != MACRO_STRING) {
            /* Append to the list in place when this is its only owner. */
            if (var->value.list->count + 1 > e->limits.max_list) {
                macro_value_clear(&rhs);
                return macro_vm_error(e, n, "list longer than %zu items",
                                      e->limits.max_list);
            }
            if (macro_value_list_append(&var->value, &rhs) != 0) {
                macro_value_clear(&rhs);
                return oom(e, n);
            }
            macro_value_clear(&rhs);
            if (macro_value_copy(out, &var->value) != 0) {
                return oom(e, n);
            }
            return 0;
        }
        memset(&result, 0, sizeof result);
        if (binary_op(e, n, plain_operator(conv_int(n->op)), &var->value, &rhs,
                      &result) != 0) {
            macro_value_clear(&rhs);
            macro_value_clear(&result);
            return 1;
        }
        macro_value_clear(&rhs);
        rhs = result;
    }
    if (assign_move(e, n, var, &rhs) != 0) {
        return 1;
    }
    if (macro_value_copy(out, &var->value) != 0) {
        return oom(e, n);
    }
    return 0;
}


static int
eval_incdec(struct macro_engine *e, struct macro_frame *f,
            struct macro_node *n, struct macro_value *out)
{
    struct macro_var *var;
    int64_t old;
    uint64_t updated;

    if (var_cell(e, f, n->a, &var) != 0) {
        return 1;
    }
    if (var->value.type != MACRO_INT) {
        return macro_vm_error(e, n, "'%s' needs an int variable",
                              n->op == TOK_INC ? "++" : "--");
    }
    old = var->value.i;
    updated = macro_int_bits(old);
    updated = n->op == TOK_INC ? updated + 1u : updated - 1u;
    var->value.i = macro_int_from_bits(updated);
    macro_value_set_int(out, n->ival != 0 ? var->value.i : old);
    return 0;
}


static int
eval_list(struct macro_engine *e, struct macro_frame *f,
          struct macro_node *n, struct macro_value *out)
{
    struct macro_value list;
    struct macro_node *item;

    memset(&list, 0, sizeof list);
    if (macro_value_set_list(&list) != 0) {
        return oom(e, n);
    }
    for (item = n->a; item != NULL; item = item->next) {
        struct macro_value v;

        memset(&v, 0, sizeof v);
        if (eval(e, f, item, &v) != 0) {
            macro_value_clear(&list);
            return 1;
        }
        if (v.type != MACRO_INT && v.type != MACRO_STRING &&
            v.type != MACRO_BOOL) {
            macro_vm_error(e, item, "a list holds ints, strings and bools, "
                           "not %s",
                           type_name(v.type));
        } else if (list.list->count >= e->limits.max_list) {
            macro_vm_error(e, item, "list longer than %zu items",
                           e->limits.max_list);
        } else if (macro_list_append(list.list, &v) != 0) {
            oom(e, item);
        }
        macro_value_clear(&v);
        if (e->failed) {
            macro_value_clear(&list);
            return 1;
        }
    }
    macro_value_clear(out);
    *out = list;
    return 0;
}


/* The milliseconds of the monotonic clock. */
static long long
clock_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return conv_ll(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}


/*
 * Count one step and check the limits: the number of steps (not in a run
 * with a time budget), and every 4096 steps the stop request and the
 * wall clock.  Returns nonzero, with the error set, when the run must end.
 */
static int
step_over(struct macro_engine *e, struct macro_node *n)
{
    e->steps++;
    if (e->run_budget_ms == 0 && e->steps > e->limits.max_steps) {
        return macro_vm_error(e, n, "more than %lu steps (runaway macro?)",
                              e->limits.max_steps);
    }
    if ((e->steps & 4095u) != 0) {
        return 0;
    }
    if (e->stop_requested != 0) {
        e->stop_requested = 0;
        return macro_vm_error(e, n, "stopped");
    }
    if (e->deadline_ms != 0 && clock_ms() > e->deadline_ms) {
        if (e->run_budget_ms != 0) {
            return macro_vm_error(e, n, "slice budget of %lu ms exceeded",
                                  e->run_budget_ms);
        }
        return macro_vm_error(e, n, "more than %lu ms of run time "
                              "(runaway macro?)", e->limits.max_run_ms);
    }
    return 0;
}


static int
eval(struct macro_engine *e, struct macro_frame *f, struct macro_node *n,
     struct macro_value *out)
{
    int rc;

    if (step_over(e, n) != 0) {
        return 1;
    }
    switch (n->kind) {
    case N_INT:
        macro_value_set_int(out, n->ival);
        return 0;

    case N_BOOL:
        macro_value_set_bool(out, n->ival != 0);
        return 0;

    case N_STR: {
        if (check_length(e, n, n->length) != 0) {
            return 1;
        }
        if (macro_value_set_string(out, n->text) != 0) {
            return oom(e, n);
        }
        return 0;
    }

    case N_LOCAL:
    case N_UNITVAR:
    case N_QVAR: {
        struct macro_var *var;

        if (var_cell(e, f, n, &var) != 0) {
            return 1;
        }
        if (var->value.type == MACRO_VOID) {
            return macro_vm_error(e, n, "variable '%s' is not initialized",
                                  n->text);
        }
        if (macro_value_copy(out, &var->value) != 0) {
            return oom(e, n);
        }
        return 0;
    }

    case N_CALL:
        return eval_call(e, f, n, out);

    case N_RETURNS:
        macro_value_clear(&f->result);
        if (eval(e, f, n->a, &f->result) != 0) {
            return 1;
        }
        f->returning = 1;
        return 0;

    case N_UNARY:
        return eval_unary(e, f, n, out);

    case N_BINARY: {
        struct macro_value a;
        struct macro_value b;

        memset(&a, 0, sizeof a);
        memset(&b, 0, sizeof b);
        rc = eval(e, f, n->a, &a);
        if (rc == 0) {
            rc = eval(e, f, n->b, &b);
        }
        if (rc == 0) {
            rc = binary_op(e, n, conv_int(n->op), &a, &b, out);
        }
        macro_value_clear(&a);
        macro_value_clear(&b);
        return rc;
    }

    case N_LOGAND:
    case N_LOGOR:
        return eval_logical(e, f, n, out);

    case N_ASSIGN:
        return eval_assign(e, f, n, out);

    case N_INCDEC:
        return eval_incdec(e, f, n, out);

    case N_COND: {
        int truth;

        if (eval_condition(e, f, n->a, &truth) != 0) {
            return 1;
        }
        return eval(e, f, truth ? n->b : n->c, out);
    }

    case N_COMMA: {
        struct macro_value discard;

        memset(&discard, 0, sizeof discard);
        if (eval(e, f, n->a, &discard) != 0) {
            return 1;
        }
        macro_value_clear(&discard);
        return eval(e, f, n->b, out);
    }

    case N_LIST:
        return eval_list(e, f, n, out);

    case N_EXPR:
    case N_BLOCK:
    case N_IF:
    case N_WHILE:
    case N_DO:
    case N_LOOP:
    case N_SWITCH:
    case N_CASE:
    case N_DEFAULT:
    case N_BREAK:
    case N_RETURN:
    case N_DECL:
    case N_EMPTY:
    case N_NAME:
        break;
    default:
        break;
    }
    return macro_vm_error(e, n, "internal error: a statement was evaluated");
}


/* Statements. */

/* Run an expression for its effect. */
static int
eval_discard(struct macro_engine *e, struct macro_frame *f,
             struct macro_node *n)
{
    struct macro_value v;
    int rc;

    memset(&v, 0, sizeof v);
    rc = eval(e, f, n, &v);
    macro_value_clear(&v);
    return rc;
}


static enum exec
exec_loop(struct macro_engine *e, struct macro_frame *f,
          struct macro_node *n)
{
    int first = 1;

    for (;;) {
        enum exec r;
        int truth = 1;

        if (n->kind == N_WHILE || (n->kind == N_DO && !first)) {
            if (eval_condition(e, f, n->a, &truth) != 0) {
                return EX_ERROR;
            }
        }
        first = 0;
        if (!truth) {
            return EX_OK;
        }
        r = exec(e, f, n->b);
        if (r == EX_BREAK) {
            return EX_OK;
        }
        if (r == EX_RETURN || r == EX_ERROR) {
            return r;
        }
    }
}


static int
is_label(struct macro_node *n)
{
    return n->kind == N_CASE || n->kind == N_DEFAULT;
}


static enum exec
exec_switch(struct macro_engine *e, struct macro_frame *f,
            struct macro_node *n)
{
    struct macro_value subject;
    struct macro_node *item;
    struct macro_node *start = NULL;
    struct macro_node *fallback = NULL;
    enum exec r = EX_OK;

    memset(&subject, 0, sizeof subject);
    if (eval(e, f, n->a, &subject) != 0) {
        return EX_ERROR;
    }
    if (subject.type != MACRO_INT && subject.type != MACRO_STRING) {
        macro_vm_error(e, n, "switch needs an int or a string, not %s",
                       type_name(subject.type));
        macro_value_clear(&subject);
        return EX_ERROR;
    }
    for (item = n->b; item != NULL && start == NULL; item = item->next) {
        struct macro_value label;
        int same;

        if (item->kind == N_DEFAULT) {
            fallback = item;
        }
        if (item->kind != N_CASE) {
            continue;
        }
        memset(&label, 0, sizeof label);
        if (eval(e, f, item->a, &label) != 0) {
            macro_value_clear(&subject);
            return EX_ERROR;
        }
        if (label.type != subject.type) {
            macro_vm_error(e, item, "case value is %s but the switch is on "
                           "%s", type_name(label.type),
                           type_name(subject.type));
            macro_value_clear(&label);
            macro_value_clear(&subject);
            return EX_ERROR;
        }
        if (label.type == MACRO_INT) {
            same = label.i == subject.i;
        } else {
            same = strcmp(label.s, subject.s) == 0;
        }
        macro_value_clear(&label);
        if (same) {
            start = item;
        }
    }
    macro_value_clear(&subject);
    if (start == NULL) {
        start = fallback;
    }
    if (start == NULL) {
        return EX_OK;
    }
    item = start->next;
    while (item != NULL && is_label(item)) {
        item = item->next;
    }
    for (; item != NULL && !is_label(item); item = item->next) {
        r = exec(e, f, item);
        if (r != EX_OK) {
            break;
        }
    }
    if (r == EX_BREAK && n->ival == 0) {
        return EX_OK;
    }
    return r;
}


static enum exec
exec_decl(struct macro_engine *e, struct macro_frame *f,
          struct macro_node *n)
{
    struct macro_var *var = &f->locals[n->slot];
    struct macro_value v;

    memset(&v, 0, sizeof v);
    if (n->a != NULL) {
        if (eval(e, f, n->a, &v) != 0) {
            return EX_ERROR;
        }
    } else if (zero_value(&v, n->type) != 0) {
        oom(e, n);
        return EX_ERROR;
    }
    if (assign_move(e, n, var, &v) != 0) {
        return EX_ERROR;
    }
    return EX_OK;
}


static enum exec
exec(struct macro_engine *e, struct macro_frame *f, struct macro_node *n)
{
    if (step_over(e, n) != 0) {
        return EX_ERROR;
    }
    if (e->coverage != 0) {
        n->hits++;
    }
    switch (n->kind) {
    case N_EXPR:
        if (eval_discard(e, f, n->a) != 0) {
            return EX_ERROR;
        }
        return f->returning ? EX_RETURN : EX_OK;

    case N_BLOCK: {
        struct macro_node *s;

        for (s = n->a; s != NULL; s = s->next) {
            enum exec r = exec(e, f, s);

            if (r != EX_OK) {
                return r;
            }
        }
        return EX_OK;
    }

    case N_IF: {
        int truth;

        if (eval_condition(e, f, n->a, &truth) != 0) {
            return EX_ERROR;
        }
        if (truth) {
            return exec(e, f, n->b);
        }
        return n->c != NULL ? exec(e, f, n->c) : EX_OK;
    }

    case N_WHILE:
    case N_DO:
    case N_LOOP:
        return exec_loop(e, f, n);

    case N_SWITCH:
        return exec_switch(e, f, n);

    case N_BREAK:
        return EX_BREAK;

    case N_RETURN:
        macro_value_clear(&f->result);
        if (n->a != NULL && eval(e, f, n->a, &f->result) != 0) {
            return EX_ERROR;
        }
        f->returning = 1;
        return EX_RETURN;

    case N_DECL:
        return exec_decl(e, f, n);

    case N_EMPTY:
    case N_CASE:
    case N_DEFAULT:
        return EX_OK;

    case N_INT:
    case N_BOOL:
    case N_STR:
    case N_NAME:
    case N_LOCAL:
    case N_UNITVAR:
    case N_QVAR:
    case N_CALL:
    case N_RETURNS:
    case N_UNARY:
    case N_BINARY:
    case N_LOGAND:
    case N_LOGOR:
    case N_ASSIGN:
    case N_INCDEC:
    case N_COND:
    case N_COMMA:
    case N_LIST:
        break;
    default:
        break;
    }
    macro_vm_error(e, n, "internal error: an expression was run as a "
                   "statement");
    return EX_ERROR;
}


/* Loading. */

static void
run_begin(struct macro_engine *e)
{
    if (e->depth == 0) {
        e->steps = 0;
        e->stop_requested = 0;
        e->run_budget_ms = e->budget_ms;
        e->budget_ms = 0;
        if (e->run_budget_ms != 0) {
            e->deadline_ms = clock_ms() + conv_ll(conv_i64(e->run_budget_ms));
        } else if (e->limits.max_run_ms != 0) {
            e->deadline_ms = clock_ms() + conv_ll(conv_i64(e->limits.max_run_ms));
        } else {
            e->deadline_ms = 0;
        }
        e->failed = 0;
        e->refused_in_run = 0;
        e->refusal_last = 0;
        memset(&e->error, 0, sizeof e->error);
    }
}


static void
dead_free(struct macro_engine *engine)
{
    while (engine->dead != NULL) {
        struct macro_module *module = engine->dead;

        engine->dead = module->next;
        macro_module_free(module);
    }
}


void
macro_set_run_budget(struct macro_engine *engine, unsigned long ms)
{
    engine->budget_ms = ms;
}


void
macro_request_stop(struct macro_engine *engine)
{
    engine->stop_requested = 1;
}


static int
run_end(struct macro_engine *e, int rc, struct macro_error *error)
{
    if (e->depth == 0) {
        e->run_budget_ms = 0;
        e->deadline_ms = 0;
        dead_free(e);
    }

    /* A macro which was refused a change may have said something else
     * after it (a macro answers the result 0 with a message of its own);
     * the refusal is what the person must read last. */
    if (e->depth == 0 && e->refused_in_run != 0) {
        e->refused_in_run = 0;
        if (e->refusal_last == 0) {
            macro_engine_message(e, 1, e->refusal_text);
        }
    }
    if (rc != 0 && error != NULL) {
        if (e->failed) {
            *error = e->error;
        } else {
            macro_error_set(error, NULL, 0, 0, "the macro failed");
        }
    }
    return rc;
}


static struct macro_name *
get_name(struct macro_engine *engine, const char *name)
{
    struct macro_name *entry = macro_find_name(engine, name);
    size_t bucket;

    if (entry != NULL) {
        return entry;
    }
    entry = calloc(1, sizeof *entry);
    if (entry == NULL) {
        return NULL;
    }
    entry->name = malloc(strlen(name) + 1);
    if (entry->name == NULL) {
        free(entry);
        return NULL;
    }
    strcpy(entry->name, name);
    bucket = hash_name(name);
    entry->chain = engine->names[bucket];
    engine->names[bucket] = entry;
    return entry;
}


/* Run the _final of a module.  An error is written as an error message: the
 * unloading goes on, and the state of the running macro is not touched. */
static void
run_final(struct macro_engine *engine, struct macro_module *module)
{
    struct macro_value result;
    struct macro_error saved = engine->error;
    int was_failed = engine->failed;

    if (module->final == NULL) {
        return;
    }
    memset(&result, 0, sizeof result);
    if (engine->depth == 0) {
        engine->steps = 0;
    }
    engine->failed = 0;
    if (call_func(engine, NULL, module->final, NULL, 0, &result) != 0) {
        char text[sizeof engine->error + 64];

        macro_error_format(&engine->error, text, sizeof text);
        macro_engine_message(engine, 1, text);
    }
    macro_value_clear(&result);
    engine->failed = was_failed;
    engine->error = saved;
}


/* Take a module out of the engine without freeing it. */
static void
module_detach(struct macro_engine *engine, struct macro_module *module,
              int final)
{
    struct macro_module **link = &engine->modules;
    size_t i;

    if (final != 0) {
        run_final(engine, module);
    }
    while (*link != NULL && *link != module) {
        link = &(*link)->next;
    }
    if (*link == module) {
        *link = module->next;
    }
    for (i = 0; i < module->func_count; i++) {
        struct macro_name *entry = macro_find_name(engine,
                                                   module->funcs[i]->full);

        if (entry != NULL && entry->func == module->funcs[i]) {
            entry->func = NULL;
        }
    }
}


static void
module_remove(struct macro_engine *engine, struct macro_module *module,
              int final)
{
    module_detach(engine, module, final);
    macro_module_free(module);
}


int
macro_delete_module(struct macro_engine *engine, const char *name)
{
    struct macro_module *module = macro_find_module(engine, name);

    if (module == NULL || module->deleting != 0 || engine->loading != 0) {
        return 1;
    }
    module->deleting = 1;
    module_detach(engine, module, 1);
    module->next = engine->dead;
    engine->dead = module;
    if (engine->depth == 0) {
        dead_free(engine);
    }
    return 0;
}


int
macro_unload(struct macro_engine *engine, const char *name)
{
    struct macro_module *module = macro_find_module(engine, name);

    if (engine->depth > 0 || module == NULL) {
        return 1;
    }
    module_remove(engine, module, 1);
    return 0;
}


static struct macro_module *
module_by_file(const struct macro_engine *engine, const char *file)
{
    struct macro_module *module = engine->modules;

    while (module != NULL && strcmp(module->file, file) != 0) {
        module = module->next;
    }
    return module;
}


/* Put the macros of a module into the table, and the module at the end of
 * the list of modules. */
static int
install_module(struct macro_engine *e, struct macro_module *module,
               struct macro_error *error)
{
    struct macro_module **link = &e->modules;
    size_t i;

    for (i = 0; i < module->func_count; i++) {
        struct macro_func *f = module->funcs[i];
        struct macro_name *entry;

        if (f == module->init || f == module->final) {
            continue;
        }
        entry = get_name(e, f->full);
        if (entry == NULL) {
            macro_error_set(error, f->file, f->line, f->column,
                            "out of memory");
            return 1;
        }
        if (entry->func != NULL && entry->func->kind == FUNC_AUTOLOAD) {
            free(entry->func->autoload_file);
            free(entry->func);
            entry->func = NULL;
        }
        if (entry->func != NULL) {
            macro_error_set(error, f->file, f->line, f->column,
                            "macro '%s' is already defined", f->full);
            return 1;
        }
        entry->func = f;
    }
    while (*link != NULL) {
        link = &(*link)->next;
    }
    *link = module;
    module->next = NULL;
    return 0;
}


/* Run the initializers of the variables of a module. */
static int
run_decls(struct macro_engine *e, struct macro_module *module)
{
    struct macro_frame frame;
    size_t i;
    int rc = 0;

    memset(&frame, 0, sizeof frame);
    frame.caller = e->frame;
    frame.module = module;
    e->frame = &frame;
    for (i = 0; i < module->decl_count && rc == 0; i++) {
        struct macro_decl *d = &module->decls[i];
        struct macro_node at;
        struct macro_value v;

        memset(&at, 0, sizeof at);
        at.file = d->file;
        at.line = d->line;
        at.column = d->column;
        memset(&v, 0, sizeof v);
        if (d->init != NULL) {
            rc = eval(e, &frame, d->init, &v);
        } else if (zero_value(&v, d->type) != 0) {
            rc = oom(e, &at);
        }
        if (rc == 0) {
            rc = assign_move(e, &at, d->var, &v);
        } else {
            macro_value_clear(&v);
        }
    }
    e->frame = frame.caller;
    macro_value_clear(&frame.result);
    return rc;
}


/* Run the initializers and the _init of a module. */
static int
run_module_init(struct macro_engine *engine, struct macro_module *module)
{
    int rc = run_decls(engine, module);

    if (rc == 0 && module->init != NULL) {
        struct macro_value result;

        memset(&result, 0, sizeof result);
        rc = call_func(engine, NULL, module->init, NULL, 0, &result);
        macro_value_clear(&result);
    }
    return rc;
}


static int
variable_hint(void *context, const char *name, char *module, size_t size)
{
    const struct macro_engine *e = context;
    const struct macro_module *m;
    const struct macro_module *only = NULL;
    size_t count = 0;

    for (m = e->modules; m != NULL; m = m->next) {
        const struct macro_decl *d = find_decl(m, name);

        if (d != NULL && d->is_static == 0) {
            only = m;
            count++;
        }
    }
    if (count != 1) {
        return 0;
    }
    snprintf(module, size, "%s", only->name);
    return 1;
}


static struct macro_module *
module_new(const char *file)
{
    struct macro_module *module = calloc(1, sizeof *module);

    if (module == NULL) {
        return NULL;
    }
    module->file = malloc(strlen(file) + 1);
    if (module->file == NULL) {
        free(module);
        return NULL;
    }
    strcpy(module->file, file);
    return module;
}


/*
 * Give up a load which failed.  The first "linked" modules of "fresh" are in
 * the engine; the first "initialized" of them ran their _init, and get their
 * _final.  The others are only freed.
 */
static void
load_discard(struct macro_engine *engine, struct macro_module **fresh,
             size_t count, size_t linked, size_t initialized)
{
    size_t i;
    struct macro_error saved = engine->error;
    int was_failed = engine->failed;

    for (i = linked; i > 0; i--) {
        module_remove(engine, fresh[i - 1], i <= initialized);
    }
    for (i = linked; i < count; i++) {
        macro_module_free(fresh[i]);
    }
    free(fresh);
    engine->error = saved;
    engine->failed = was_failed;
}


/* Two modules of one name: the error names the file of the first. */
static int
module_conflict(struct macro_module **fresh, size_t count,
                const struct macro_engine *engine, struct macro_error *err)
{
    size_t i;
    size_t k;

    for (i = 0; i < count; i++) {
        const struct macro_module *other = macro_find_module(engine,
                                                             fresh[i]->name);

        for (k = 0; other == NULL && k < i; k++) {
            if (strcmp(fresh[k]->name, fresh[i]->name) == 0) {
                other = fresh[k];
            }
        }
        if (other != NULL) {
            macro_error_set(err, fresh[i]->file, fresh[i]->name_line,
                            fresh[i]->name_column, "module '%s' is already "
                            "defined in %s", fresh[i]->name, other->file);
            return 1;
        }
    }
    return 0;
}


int
macro_load_string(struct macro_engine *engine, const char *file,
                  const char *text, size_t length, struct macro_error *error)
{
    struct macro_error local;
    struct macro_error *err = error != NULL ? error : &local;
    struct macro_module *existing;
    struct macro_module *main_module;
    struct macro_module **fresh = NULL;
    struct macro_includes includes;
    struct macro_tokens tokens;
    struct macro_lex_env env;
    struct macro_parse_env penv;
    size_t count = 0;
    size_t linked = 0;
    size_t i;
    int rc;

    if (length > engine->limits.max_source) {
        macro_error_set(err, file, 1, 1, "source text longer than %zu "
                        "bytes", engine->limits.max_source);
        return 1;
    }
    existing = module_by_file(engine, file);
    if (existing != NULL) {
        if (engine->depth > 0) {
            macro_error_set(err, file, 1, 1, "cannot reload a module while "
                            "a macro runs");
            return 1;
        }
        module_remove(engine, existing, 1);
    }
    main_module = module_new(file);
    if (main_module == NULL) {
        macro_error_set(err, file, 1, 1, "out of memory");
        return 1;
    }
    memset(&includes, 0, sizeof includes);
    env.loader = engine->loader;
    env.loader_context = engine->loader_context;
    env.arena = &main_module->arena;
    env.limits = &engine->limits;
    env.includes = &includes;
    if (macro_lex(&env, file, text, length, &tokens, err) != 0) {
        macro_includes_free(&includes);
        macro_module_free(main_module);
        return 1;
    }
    penv.limits = &engine->limits;
    penv.context = engine;
    penv.variable_hint = variable_hint;
    fresh = calloc(includes.count + 1, sizeof *fresh);
    if (fresh == NULL) {
        macro_error_set(err, file, 1, 1, "out of memory");
        macro_tokens_free(&tokens);
        macro_includes_free(&includes);
        macro_module_free(main_module);
        return 1;
    }

    /* The included modules come first, then the module of this text. */
    rc = 0;
    for (i = 0; i < includes.count && rc == 0; i++) {
        struct macro_included *inc = includes.items[i];
        struct macro_module *module;
        size_t k;
        int known = module_by_file(engine, inc->file) != NULL;

        for (k = 0; k < count; k++) {
            known = known || strcmp(fresh[k]->file, inc->file) == 0;
        }
        if (known != 0) {
            continue;
        }
        module = module_new(inc->file);
        if (module == NULL) {
            macro_error_set(err, inc->file, 1, 1, "out of memory");
            rc = 1;
            break;
        }
        module->arena = inc->arena;
        memset(&inc->arena, 0, sizeof inc->arena);
        fresh[count] = module;
        count++;
        rc = macro_parse(&inc->tokens, module, &penv, err);
    }
    if (rc == 0) {
        fresh[count] = main_module;
        count++;
        rc = macro_parse(&tokens, main_module, &penv, err);
    } else {
        macro_module_free(main_module);
    }
    macro_tokens_free(&tokens);
    macro_includes_free(&includes);
    if (rc != 0 || module_conflict(fresh, count, engine, err) != 0) {
        load_discard(engine, fresh, count, 0, 0);
        return 1;
    }
    for (linked = 0; linked < count; linked++) {
        if (install_module(engine, fresh[linked], err) != 0) {
            load_discard(engine, fresh, count, linked, 0);
            return 1;
        }
    }
    run_begin(engine);
    rc = 0;
    engine->loading++;
    for (i = 0; i < count && rc == 0; i++) {
        rc = run_module_init(engine, fresh[i]);
    }
    engine->loading--;
    if (rc != 0) {
        run_end(engine, rc, err);
        load_discard(engine, fresh, count, linked, i - 1);
        return 1;
    }
    free(fresh);
    return 0;
}


int
macro_load_file(struct macro_engine *engine, const char *name,
                struct macro_error *error)
{
    char *text = NULL;
    size_t length = 0;
    int rc;

    if (engine->loader == NULL ||
        engine->loader(engine->loader_context, name, 0, &text, &length) != 0) {
        macro_error_set(error, name, 0, 0, "cannot open macro file '%s'",
                        name);
        return 1;
    }
    rc = macro_load_string(engine, name, text, length, error);
    free(text);
    return rc;
}


/* Whether the description of the arguments of a primitive is one of the
 * letters i s l v I S L V, with a star at the end if wanted.  There is no
 * mark for an optional argument. */
static int
valid_spec(const char *spec)
{
    while (*spec != '\0' && strchr("istTlvISLV", *spec) != NULL) {
        spec++;
    }
    return *spec == '\0' || (spec[0] == '*' && spec[1] == '\0');
}


int
macro_register_primitives(struct macro_engine *engine,
                          const struct macro_primitive *table, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        const struct macro_name *entry = macro_find_name(engine,
                                                         table[i].name);
        size_t k;

        if (entry != NULL && entry->func != NULL) {
            return 1;
        }
        if (strstr(table[i].name, "::") != NULL) {
            return 1;
        }
        for (k = 0; k < i; k++) {
            if (strcmp(table[k].name, table[i].name) == 0) {
                return 1;
            }
        }
        if (table[i].function == NULL || table[i].args == NULL ||
            valid_spec(table[i].args) == 0) {
            return 1;
        }
    }
    for (i = 0; i < count; i++) {
        struct macro_name *entry = get_name(engine, table[i].name);
        struct macro_func *func = calloc(1, sizeof *func);

        if (entry == NULL || func == NULL) {
            free(func);
            return 1;
        }
        func->kind = FUNC_PRIMITIVE;
        func->name = entry->name;
        func->full = entry->name;
        func->primitive = table[i];
        func->primitive.name = entry->name;
        func->result_type = MACRO_ANY;
        entry->func = func;
    }
    return 0;
}


int
macro_define_autoload(struct macro_engine *engine, const char *name,
                      const char *file)
{
    struct macro_name *entry = get_name(engine, name);
    struct macro_func *func;

    if (entry == NULL) {
        return 1;
    }
    if (entry->func != NULL && entry->func->kind != FUNC_AUTOLOAD) {
        return 0;
    }
    func = calloc(1, sizeof *func);
    if (func == NULL) {
        return 1;
    }
    func->autoload_file = malloc(strlen(file) + 1);
    if (func->autoload_file == NULL) {
        free(func);
        return 1;
    }
    strcpy(func->autoload_file, file);
    func->kind = FUNC_AUTOLOAD;
    func->name = entry->name;
    func->full = entry->name;
    func->primitive.name = entry->name;
    if (entry->func != NULL) {
        free(entry->func->autoload_file);
        free(entry->func);
    }
    entry->func = func;
    return 0;
}


/* Running macros from outside. */

/* Find the target of the name in a command or of macro_call: module::name,
 * ::name or the plain name of a primitive. */
static int
find_command_name(struct macro_engine *e, struct macro_node *node,
                  const struct macro_module *context, const char *name,
                  struct macro_name **entry)
{
    const char *colons = strstr(name, "::");
    char qualifier[96];
    size_t length;

    if (colons == NULL) {
        return find_target(e, node, context, SCOPE_PLAIN, NULL, name, 1,
                           entry);
    }
    if (colons == name) {
        return find_target(e, node, context, SCOPE_GLOBAL, NULL, name + 2, 1,
                           entry);
    }
    length = conv_size(colons - name);
    if (length >= sizeof qualifier) {
        return macro_vm_error(e, node, "the module name in '%s' is too long",
                              name);
    }
    memcpy(qualifier, name, length);
    qualifier[length] = '\0';
    return find_target(e, node, context, SCOPE_MODULE, qualifier, colons + 2,
                       1, entry);
}


int
macro_call(struct macro_engine *engine, const char *name,
           const struct macro_value *args, size_t count,
           struct macro_value *result, struct macro_error *error)
{
    struct macro_name *entry = NULL;
    struct macro_arg *list;
    struct macro_value local;
    size_t i;
    int rc;

    if (result == NULL) {
        memset(&local, 0, sizeof local);
        result = &local;
    }
    memset(result, 0, sizeof *result);
    run_begin(engine);
    if (find_command_name(engine, NULL, NULL, name, &entry) != 0) {
        return run_end(engine, 1, error);
    }
    list = calloc(count + 1, sizeof *list);
    if (list == NULL) {
        rc = oom(engine, NULL);
        return run_end(engine, rc, error);
    }
    for (i = 0; i < count; i++) {
        list[i].present = 1;
        if (macro_value_copy(&list[i].value, &args[i]) != 0) {
            args_free(list, count);
            rc = oom(engine, NULL);
            return run_end(engine, rc, error);
        }
    }
    rc = call_entry(engine, NULL, NULL, entry, list, count, result);
    args_free(list, count);
    if (result == &local) {
        macro_value_clear(&local);
    }
    return run_end(engine, rc, error);
}


/* Split the words of a command; the caller frees the values and the name. */
static int
parse_command(struct macro_engine *e, struct macro_node *node,
              const char *command, char **name, struct macro_arg **args,
              size_t *count)
{
    const char *p = command;
    size_t capacity = 8;
    struct macro_arg *list = calloc(capacity, sizeof *list);
    size_t used = 0;
    size_t length = 0;

    *name = NULL;
    *args = NULL;
    *count = 0;
    if (list == NULL) {
        return oom(e, node);
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    while (p[length] != '\0' && p[length] != ' ' && p[length] != '\t') {
        length++;
    }
    if (length == 0) {
        free(list);
        return macro_vm_error(e, node, "the command is empty");
    }
    *name = malloc(length + 1);
    if (*name == NULL) {
        free(list);
        return oom(e, node);
    }
    memcpy(*name, p, length);
    (*name)[length] = '\0';
    p += length;
    for (;;) {
        char *word;
        size_t n = 0;
        char *end;
        long long number;
        unsigned long long unsigned_number;
        const char *digits;

        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        word = malloc(strlen(p) + 1);
        if (word == NULL) {
            args_free(list, used);
            free(*name);
            *name = NULL;
            return oom(e, node);
        }
        if (*p == '"') {
            p++;
            while (*p != '"' && *p != '\0') {
                if (*p == '\\' && p[1] != '\0') {
                    p++;
                    word[n++] = *p == 'n' ? '\n' : *p == 't' ? '\t' : *p;
                } else {
                    word[n++] = *p;
                }
                p++;
            }
            if (*p != '"') {
                free(word);
                args_free(list, used);
                free(*name);
                *name = NULL;
                return macro_vm_error(e, node, "unterminated string in "
                                      "command");
            }
            p++;
            word[n] = '\0';
            macro_value_clear(&list[used].value);
            list[used].value.type = MACRO_STRING;
            list[used].value.s = word;
        } else {
            while (*p != ' ' && *p != '\t' && *p != '\0') {
                word[n++] = *p;
                p++;
            }
            word[n] = '\0';
            errno = 0;
            digits = word;
            if (word[0] == '0' && (word[1] == 'x' || word[1] == 'X')) {
                unsigned_number = strtoull(word, &end, 16);
                number = macro_int_from_bits(unsigned_number);
                digits = word + 2;
            } else {
                number = strtoll(word, &end, 0);
            }
            if (*end == '\0' && end != digits && errno == 0) {
                list[used].value.type = MACRO_INT;
                list[used].value.i = number;
                free(word);
            } else {
                list[used].value.type = MACRO_STRING;
                list[used].value.s = word;
            }
        }
        list[used].present = 1;
        used++;
        if (used == capacity) {
            struct macro_arg *bigger = realloc(list, capacity * 2 *
                                               sizeof *bigger);

            if (bigger == NULL) {
                args_free(list, used);
                free(*name);
                *name = NULL;
                return oom(e, node);
            }
            list = bigger;
            memset(list + capacity, 0, capacity * sizeof *list);
            capacity *= 2;
        }
    }
    *args = list;
    *count = used;
    return 0;
}


int
macro_run_command(struct macro_engine *engine, struct macro_node *node,
                  const struct macro_module *context, const char *command,
                  struct macro_arg *extra, size_t extra_count,
                  struct macro_value *result)
{
    char *name;
    struct macro_arg *args;
    struct macro_arg *all;
    size_t count;
    size_t i;
    struct macro_name *entry = NULL;
    int rc = 1;

    if (parse_command(engine, node, command, &name, &args, &count) != 0) {
        return 1;
    }
    all = calloc(count + extra_count + 1, sizeof *all);
    if (all == NULL) {
        args_free(args, count);
        free(name);
        return oom(engine, node);
    }
    for (i = 0; i < count; i++) {
        all[i] = args[i];
    }
    for (i = 0; i < extra_count; i++) {
        all[count + i].present = extra[i].present;
        all[count + i].ref = extra[i].ref;
        if (extra[i].present &&
            macro_value_copy(&all[count + i].value, &extra[i].value) != 0) {
            oom(engine, node);
            goto done;
        }
    }
    if (find_command_name(engine, node, context, name, &entry) != 0) {
        goto done;
    }
    rc = call_entry(engine, node, context, entry, all, count + extra_count,
                    result);
done:
    args_free(all, count + extra_count);
    free(args);
    free(name);
    return rc;
}


/* The word which stands for an argument of this kind in a usage line. */
static const char *
placeholder(char kind)
{
    switch (kind) {
    case 'i':
        return "NUMBER";
    case 's':
        return "STRING";
    case 'l':
        return "LIST";
    case 't':
        return "BOOL";
    case 'v':
        return "VALUE";
    default:
        return "VARIABLE";
    }
}


/* The kind (a letter of the descriptions of primitives) of argument "index"
 * of a macro or primitive; 0 when there is no such argument. */
static char
argument_kind(const struct macro_func *func, size_t index)
{
    if (func->kind != FUNC_USER) {
        const char *spec = func->primitive.args;
        size_t length = strcspn(spec, "*");

        return index < length ? spec[index] : '\0';
    }
    if (index >= func->param_count) {
        return '\0';
    }
    if (func->params[index].type == MACRO_INT) {
        return 'i';
    }
    if (func->params[index].type == MACRO_STRING) {
        return 's';
    }
    if (func->params[index].type == MACRO_LIST) {
        return 'l';
    }
    if (func->params[index].type == MACRO_BOOL) {
        return 't';
    }

    return 'v';
}


/* "Wrong arguments.  Usage: name NUMBER ..." */
static void
usage_text(const struct macro_func *func, const char *name, char *text,
           size_t size)
{
    int more = func->kind == FUNC_USER ? func->variadic :
        strchr(func->primitive.args, '*') != NULL;
    size_t used;
    size_t i;

    snprintf(text, size, "Wrong arguments.  Usage: %s", name);
    for (i = 0; argument_kind(func, i) != '\0'; i++) {
        used = strlen(text);
        snprintf(text + used, size - used, " %s",
                 placeholder(argument_kind(func, i)));
    }
    used = strlen(text);
    if (more != 0) {
        snprintf(text + used, size - used, " ...");
    } else if (i == 0) {
        snprintf(text + used, size - used, " (no arguments)");
    }
}


/* Compare the typed arguments with what the command takes; "text" gets the
 * sentence about the first thing which does not fit. */
static void
compare_arguments(const struct macro_func *func, const char *name,
                  const struct macro_arg *args, size_t count, char *text,
                  size_t size)
{
    size_t fixed = 0;
    size_t i;
    int more = func->kind == FUNC_USER ? func->variadic :
        strchr(func->primitive.args, '*') != NULL;

    while (argument_kind(func, fixed) != '\0') {
        fixed++;
    }
    if (count < fixed || (count > fixed && more == 0)) {
        usage_text(func, name, text, size);

        return;
    }
    for (i = 0; i < fixed; i++) {
        char kind = argument_kind(func, i);
        enum macro_type have = args[i].value.type;

        if (kind == 'i' && have != MACRO_INT) {
            snprintf(text, size, "%s: argument %zu must be a number.", name,
                     i + 1);
        } else if (kind == 's' && have != MACRO_STRING) {
            snprintf(text, size, "%s: argument %zu must be a string (put it "
                     "in quotes).", name, i + 1);
        } else if (kind == 't') {
            snprintf(text, size, "%s: argument %zu is a bool, which cannot be "
                     "typed.", name, i + 1);
        } else if (kind != 'i' && kind != 's' && kind != 'v') {
            snprintf(text, size, "%s: argument %zu is a %s, which cannot be "
                     "typed.", name, i + 1, kind == 'l' ? "list" :
                     "variable");
        } else {
            continue;
        }

        return;
    }
}


void
macro_command_problem(struct macro_engine *engine,
                      const struct macro_module *context, const char *command,
                      char *text, size_t size)
{
    struct macro_error saved = engine->error;
    int saved_failed = engine->failed;
    struct macro_name *entry = NULL;
    struct macro_arg *args = NULL;
    char *name = NULL;
    size_t count = 0;

    text[0] = '\0';
    engine->failed = 0;
    if (parse_command(engine, NULL, command, &name, &args, &count) != 0) {
        snprintf(text, size, "Wrong command: %s.", engine->error.message);
    } else if (find_command_name(engine, NULL, context, name, &entry) == 0 &&
               entry->func != NULL) {
        compare_arguments(entry->func, name, args, count, text, size);
    }
    args_free(args, count);
    free(name);
    engine->failed = saved_failed;
    engine->error = saved;
}


int
macro_execute(struct macro_engine *engine, const char *command,
              struct macro_value *result, struct macro_error *error)
{
    struct macro_value local;
    int rc;

    memset(&local, 0, sizeof local);
    if (result != NULL) {
        memset(result, 0, sizeof *result);
    }
    run_begin(engine);
    rc = macro_run_command(engine, NULL, NULL, command, NULL, 0,
                           result != NULL ? result : &local);
    macro_value_clear(&local);
    return run_end(engine, rc, error);
}


int
macro_fire_event(struct macro_engine *engine, int event,
                 struct macro_error *error)
{
    size_t i;
    int rc = 0;

    if (event < 0 || event >= MACRO_EVENTS) {
        macro_error_set(error, NULL, 0, 0, "bad event number %d", event);
        return 1;
    }
    run_begin(engine);
    for (i = engine->registered_count[event]; i > 0 && rc == 0; i--) {
        struct macro_value result;
        const struct macro_command *registered =
            &engine->registered[event][i - 1];

        memset(&result, 0, sizeof result);
        rc = macro_run_command(engine, NULL,
                               registered->module != NULL ?
                               macro_find_module(engine, registered->module) :
                               NULL, registered->command, NULL, 0, &result);
        macro_value_clear(&result);
    }
    return run_end(engine, rc, error);
}


int
macro_key_execute(struct macro_engine *engine, const char *key,
                  struct macro_value *result, struct macro_error *error)
{
    struct macro_value local;
    const struct macro_command *command = NULL;
    size_t i;
    int rc;

    memset(&local, 0, sizeof local);
    if (result != NULL) {
        memset(result, 0, sizeof *result);
    }
    for (i = 0; i < engine->key_count; i++) {
        if (strcmp(engine->keys[i].key, key) == 0) {
            command = &engine->keys[i].command;
        }
    }
    run_begin(engine);
    if (command == NULL) {
        rc = macro_vm_error(engine, NULL, "key '%s' has no command", key);
        return run_end(engine, rc, error);
    }
    rc = macro_run_command(engine, NULL,
                           command->module != NULL ?
                           macro_find_module(engine, command->module) : NULL,
                           command->command, NULL, 0,
                           result != NULL ? result : &local);
    macro_value_clear(&local);
    return run_end(engine, rc, error);
}


int
macro_execute_in(struct macro_engine *engine, const char *module,
                 const char *command, struct macro_value *result,
                 struct macro_error *error)
{
    struct macro_value local;
    struct macro_error saved;
    int saved_failed = engine->failed;
    int nested = engine->depth > 0;
    int rc;

    memset(&local, 0, sizeof local);
    saved = engine->error;
    if (result != NULL) {
        memset(result, 0, sizeof *result);
    }
    run_begin(engine);
    rc = macro_run_command(engine, NULL,
                           module != NULL ? macro_find_module(engine, module) :
                           NULL, command, NULL, 0,
                           result != NULL ? result : &local);
    macro_value_clear(&local);
    rc = run_end(engine, rc, error);
    if (nested != 0) {
        /* A command run by a primitive (a key of a keystroke macro) which
         * fails does not make the macro which called the primitive fail. */
        engine->failed = saved_failed;
        engine->error = saved;
    }
    return rc;
}


int
macro_execute_args(struct macro_engine *engine, const char *module,
                   const char *command, const struct macro_value *args,
                   size_t count, struct macro_value *result,
                   struct macro_error *error)
{
    struct macro_value local;
    struct macro_arg *extra = calloc(count + 1, sizeof *extra);
    struct macro_error saved;
    int saved_failed;
    int nested;
    size_t i;
    int rc;

    if (extra == NULL) {
        macro_error_set(error, NULL, 0, 0, "out of memory");
        return 1;
    }
    for (i = 0; i < count; i++) {
        extra[i].present = 1;
        if (macro_value_copy(&extra[i].value, &args[i]) != 0) {
            args_free(extra, count);
            macro_error_set(error, NULL, 0, 0, "out of memory");
            return 1;
        }
    }
    memset(&local, 0, sizeof local);
    if (result != NULL) {
        memset(result, 0, sizeof *result);
    }
    saved = engine->error;
    saved_failed = engine->failed;
    nested = engine->depth > 0;
    run_begin(engine);
    rc = macro_run_command(engine, NULL,
                           module != NULL ? macro_find_module(engine, module) :
                           NULL, command, extra, count,
                           result != NULL ? result : &local);
    macro_value_clear(&local);
    args_free(extra, count);
    rc = run_end(engine, rc, error);
    if (nested != 0) {
        /* The command of an event which runs while a primitive waits for
         * the person (core->modal) must not make that macro fail. */
        engine->failed = saved_failed;
        engine->error = saved;
    }
    return rc;
}


int
macro_running(const struct macro_engine *engine)
{
    return engine->depth > 0;
}


/* For primitives. */

void *
macro_call_user(const struct macro_call *call)
{
    return call->engine->user;
}


size_t
macro_call_count(const struct macro_call *call)
{
    return call->count;
}


int
macro_arg_present(const struct macro_call *call, size_t n)
{
    return n < call->count && call->args[n].present;
}


int64_t
macro_arg_int(const struct macro_call *call, size_t n)
{
    return macro_arg_present(call, n) ? call->args[n].value.i : 0;
}


bool
macro_arg_bool(const struct macro_call *call, size_t n)
{
    return macro_arg_present(call, n) && call->args[n].value.i != 0;
}


const char *
macro_arg_string(const struct macro_call *call, size_t n)
{
    if (macro_arg_present(call, n) && call->args[n].value.s != NULL) {
        return call->args[n].value.s;
    }
    return "";
}


const struct macro_list *
macro_arg_list(const struct macro_call *call, size_t n)
{
    return macro_arg_present(call, n) ? call->args[n].value.list : NULL;
}


const struct macro_value *
macro_arg_value(const struct macro_call *call, size_t n)
{
    return macro_arg_present(call, n) ? &call->args[n].value : NULL;
}


int
macro_out_value(struct macro_call *call, size_t n,
                const struct macro_value *value)
{
    if (!macro_arg_present(call, n) || call->args[n].ref == NULL) {
        return 0;
    }
    return macro_var_assign(call->engine, call->node, call->args[n].ref,
                            value);
}


int
macro_out_list_open(struct macro_call *call, size_t n,
                    struct macro_list **list)
{
    struct macro_var *var;

    *list = NULL;
    if (!macro_arg_present(call, n) || call->args[n].ref == NULL) {
        return 0;
    }
    var = call->args[n].ref;
    macro_value_clear(&call->args[n].value);
    if (var->value.type != MACRO_LIST) {
        return macro_fail(call, "the argument is not a list");
    }
    if (macro_list_unshare(&var->value) != 0) {
        return macro_fail(call, "out of memory");
    }
    *list = var->value.list;
    return 0;
}


int
macro_out_list_append(struct macro_call *call, size_t n,
                      const struct macro_value *item)
{
    struct macro_list *list;

    if (macro_out_list_open(call, n, &list) != 0 || list == NULL) {
        return list == NULL ? 0 : 1;
    }
    if (list->count + 1 > call->engine->limits.max_list) {
        return macro_fail(call, "list longer than %zu items",
                          call->engine->limits.max_list);
    }
    if (macro_list_append(list, item) != 0) {
        return macro_fail(call, "out of memory");
    }
    return 0;
}


int
macro_out_int(struct macro_call *call, size_t n, int64_t number)
{
    struct macro_value v;

    memset(&v, 0, sizeof v);
    macro_value_set_int(&v, number);
    return macro_out_value(call, n, &v);
}


int
macro_out_bool(struct macro_call *call, size_t n, bool truth)
{
    struct macro_value v;

    memset(&v, 0, sizeof v);
    macro_value_set_bool(&v, truth);
    return macro_out_value(call, n, &v);
}


int
macro_out_string(struct macro_call *call, size_t n, const char *text)
{
    struct macro_value v;
    int rc;

    memset(&v, 0, sizeof v);
    if (macro_value_set_string(&v, text) != 0) {
        return macro_fail(call, "out of memory");
    }
    rc = macro_out_value(call, n, &v);
    macro_value_clear(&v);
    return rc;
}


int
macro_return_value(struct macro_call *call, const struct macro_value *value)
{
    macro_value_clear(&call->result);
    if (macro_value_copy(&call->result, value) != 0) {
        return macro_fail(call, "out of memory");
    }
    return 0;
}


int
macro_return_int(struct macro_call *call, int64_t number)
{
    macro_value_set_int(&call->result, number);
    return 0;
}


int
macro_return_bool(struct macro_call *call, bool truth)
{
    macro_value_set_bool(&call->result, truth);
    return 0;
}


int
macro_return_string(struct macro_call *call, const char *text)
{
    if (macro_value_set_string(&call->result, text) != 0) {
        return macro_fail(call, "out of memory");
    }
    return 0;
}


int
macro_fail(struct macro_call *call, const char *format, ...)
{
    va_list args;
    char text[sizeof call->engine->error.message];

    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    macro_vm_error(call->engine, call->node, "%s", text);
    return 1;
}
