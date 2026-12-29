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
 * The static check of the types of the macros.  It walks the trees which the
 * parser made, and it reports every expression, argument, return, condition
 * and assignment whose types are known and do not agree.  No macro is run.
 * A type which is not known (a value of a primitive, a variable of another
 * module) is never reported.
 */

#include "buildtype.h"
#include "macro_vm.h"
#include "macro_parse.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* The state of the check of one file. */
struct checker {
    struct macro_engine *engine;
    const struct macro_module *module;
    const struct macro_func *func;
    const char *file;
    macro_finding_sink sink;
    void *context;
};


static enum macro_type check_node(struct checker *c,
                                  const struct macro_node *n);


/*
 * The primitives which give a bool.  The table of the primitives has no type
 * of result, so the check would take their value as unknown; this list lets
 * it find a bool used as an int (a comparison with 0, an addition).  The list
 * is sorted.  tests/check_macro_types.py checks it against the source of the
 * primitives: a primitive which returns only bool is in it, and no other.
 */
static const char *const bool_primitives[] = {
    "ask_cancel", "askpass_start", "askpass_was_cancelled", "attach_buffer",
    "break_line", "buffer_append_hex", "buffer_cursor", "buffer_end",
    "buffer_goto", "buffer_mark_clear", "buffer_mark_saved", "buffer_mark_set",
    "buffer_position_ok", "buffer_range_ok", "buffer_read_file",
    "buffer_read_hex", "buffer_set_listed", "buffer_unwatch", "buffer_watch",
    "buffer_write_file", "cd", "chmod_file", "color_contrast", "color_get",
    "color_name", "color_palette", "color_role_list", "color_role_set",
    "color_scheme", "color_scheme_name", "color_set", "color_set_role",
    "color_style", "color_style_get", "color_syntax_role", "color_table",
    "color_table_set", "column_offset",
    "config_get", "config_path", "config_save", "config_set", "config_unknown",
    "control_type_define", "copy_file", "del", "delete_block", "delete_buffer",
    "delete_buffer_ask", "delete_curr_buffer", "delete_file", "delete_macro",
    "delete_window", "dialog_caption", "dialog_control_size",
    "dialog_has_control", "dialog_paint", "dialog_paint_colors",
    "dialog_palette", "dialog_run", "dialog_set", "dialog_set_focus",
    "dialog_set_int", "dialog_state_set", "dir_match", "dircache_has",
    "dircache_put", "edit_file", "event_post", "event_register",
    "event_unregister", "exist", "exit", "file_handler_register",
    "file_handler_unregister", "file_mtime", "file_op_dir", "file_op_done",
    "file_op_identity", "file_op_name", "file_op_text", "file_op_text_hex",
    "file_stat", "find_file", "first_time", "get_parm", "getwd",
    "goto_old_line", "hex_decode_ok", "highlight_inq", "highlight_set",
    "idle_cancel", "inq_buffer_info", "inq_cwd", "inq_dir_error", "inq_font",
    "inq_message", "inq_message_error", "inq_mode", "inq_modified", "inq_mouse",
    "inq_read_only", "inq_scrap", "inq_scrap_text", "inq_screen_size",
    "inq_search_match", "inq_search_pattern", "inq_search_tag", "inq_system",
    "inq_window_info", "inq_window_size", "int_to_bool", "is_remote_name",
    "job_close_input",
    "job_kill", "job_wait", "json_free", "json_remove", "json_set",
    "json_set_hex", "json_set_kind", "key_send", "key_times", "keyboard_push",
    "language_notes", "language_param", "layer_fill", "layer_mouse",
    "layer_pop", "layer_text", "layer_wait", "line_electric",
    "line_keeps_indent", "make_directory", "map_has", "map_remove", "mark",
    "mouse_paste", "mouse_press", "mouse_view_at", "open_buffer", "output_file",
    "page_down", "page_up", "paste", "path_expand", "pid_alive", "process_step",
    "prompt_read", "push_back", "raise_anchor", "read_data_text", "read_string",
    "reapply_language", "remove_user_key", "rename_file", "reset_user_key",
    "restore_position", "save_user_key", "set_buffer", "set_buffer_name",
    "set_calling_name", "set_cwd", "set_font", "set_indent", "set_language",
    "set_window", "socket_close", "socket_write", "state_bookmark_clear",
    "state_bookmark_get", "state_bookmark_set", "state_dir", "state_file_get",
    "state_file_put", "state_history_add", "state_history_get", "state_path",
    "state_restore", "state_save", "state_scrap_get", "state_scrap_set",
    "state_search_get", "state_search_set", "state_section_get",
    "state_section_set", "string_unquote", "swap_anchor", "tabs", "term_close",
    "term_copy", "term_live", "term_paste", "term_paste_marked",
    "term_scrollback", "term_send", "term_set_prefix", "term_title",
    "timer_cancel", "transfer", "window_info", "window_terminal", "write_block",
    "write_buffer", "write_file_lines", "zoom_window",
};


/* The type which a primitive gives, as far as the check knows it. */
static enum macro_type
primitive_result(const char *name)
{
    size_t low = 0;
    size_t high = sizeof bool_primitives / sizeof bool_primitives[0];

    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = strcmp(name, bool_primitives[middle]);

        if (order == 0) {
            return MACRO_BOOL;
        }
        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }

    return MACRO_ANY;
}


static void
check_chain(struct checker *c, const struct macro_node *first)
{
    const struct macro_node *n;

    for (n = first; n != NULL; n = n->next) {
        check_node(c, n);
    }
}


static const char *
type_text(enum macro_type type)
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


/* Whether a type is known: neither any nor void. */
static int
is_known(enum macro_type type)
{
    return type != MACRO_ANY && type != MACRO_VOID;
}


static const char *
op_text(enum macro_tok op)
{
    if (op == TOK_EQ) {
        return "==";
    }
    if (op == TOK_NE) {
        return "!=";
    }
    if (op == TOK_LT) {
        return "<";
    }
    if (op == TOK_GT) {
        return ">";
    }
    if (op == TOK_LE) {
        return "<=";
    }
    if (op == TOK_GE) {
        return ">=";
    }
    if (op == TOK_PLUS) {
        return "+";
    }
    if (op == TOK_MINUS) {
        return "-";
    }
    if (op == TOK_STAR) {
        return "*";
    }
    if (op == TOK_SLASH) {
        return "/";
    }
    if (op == TOK_PERCENT) {
        return "%";
    }
    if (op == TOK_ANDAND) {
        return "&&";
    }
    if (op == TOK_OROR) {
        return "||";
    }
    if (op == TOK_BANG) {
        return "!";
    }
    return "?";
}


/* Whether an operator compares its two operands for equality or order. */
static int
is_comparison(enum macro_tok op)
{
    return op == TOK_EQ || op == TOK_NE || op == TOK_LT || op == TOK_GT ||
           op == TOK_LE || op == TOK_GE;
}


/* Whether an operator works on ints only (or on strings for +). */
static int
is_arithmetic(enum macro_tok op)
{
    return op == TOK_MINUS || op == TOK_STAR || op == TOK_SLASH ||
           op == TOK_PERCENT || op == TOK_AMP || op == TOK_PIPE ||
           op == TOK_CARET || op == TOK_SHL || op == TOK_SHR;
}


static void
report(struct checker *c, const struct macro_node *n, const char *format,
       ...)
{
    char text[200];
    va_list ap;

    va_start(ap, format);
    vsnprintf(text, sizeof text, format, ap);
    va_end(ap);
    c->sink(c->context, c->file, n->line, n->column, text);
}


/* A condition must be bool: an int or a string is reported. */
static void
check_condition(struct checker *c, const struct macro_node *cond)
{
    enum macro_type have = check_node(c, cond);

    if (is_known(have) && have != MACRO_BOOL) {
        report(c, cond, "a condition must be true or false, not %s",
               type_text(have));
    }
}


/* The function of a call, or NULL if it is not known statically. */
static const struct macro_func *
resolve_call(struct checker *c, const struct macro_node *n)
{
    const struct macro_module *module = c->module;
    struct macro_name *entry;
    size_t i;

    if (n->scope == SCOPE_MODULE) {
        module = macro_find_module(c->engine, n->qualifier);
    }
    if (module != NULL && n->scope != SCOPE_GLOBAL) {
        for (i = 0; i < module->func_count; i++) {
            const struct macro_func *func = module->funcs[i];

            if (strlen(func->name) == n->length &&
                strncmp(func->name, n->text, n->length) == 0) {
                return func;
            }
        }
    }
    if (n->scope == SCOPE_MODULE) {
        return NULL;
    }
    entry = macro_find_name(c->engine, n->text);
    if (entry != NULL && entry->func != NULL &&
        entry->func->kind == FUNC_PRIMITIVE) {
        return entry->func;
    }
    return NULL;
}


/*
 * One argument of a primitive, described by "kind" (a letter of the
 * description).  "index" counts from zero.
 */
static void
check_primitive_arg(struct checker *c, const char *name,
                    const struct macro_node *arg, char kind, size_t index,
                    enum macro_type have)
{
    enum macro_type want = MACRO_ANY;

    if (kind == 'i') {
        want = MACRO_INT;
    } else if (kind == 's') {
        want = MACRO_STRING;
    } else if (kind == 't') {
        want = MACRO_BOOL;
    } else if (kind == 'l') {
        want = MACRO_LIST;
    }
    if (want != MACRO_ANY && is_known(have) && have != want) {
        report(c, arg, "argument %zu of '%s' must be %s, not %s", index + 1,
               name, type_text(want), type_text(have));
    }
    if (kind == 'I' || kind == 'S' || kind == 'T' || kind == 'L') {
        int variable = arg->kind == N_LOCAL || arg->kind == N_UNITVAR;

        if (variable == 0) {
            report(c, arg, "argument %zu of '%s' must be a variable",
                   index + 1, name);
        } else if (kind == 'I' && arg->type != MACRO_INT) {
            report(c, arg, "argument %zu of '%s' must be a variable of "
                   "type int", index + 1, name);
        }
    }
}


/* The arguments of a call of a macro of the language. */
static void
check_macro_arg(struct checker *c, const struct macro_func *callee,
                const struct macro_node *arg, size_t index,
                enum macro_type have)
{
    enum macro_type want;

    if (index >= callee->param_count) {
        return;
    }
    want = callee->params[index].type;
    if (want != MACRO_ANY && is_known(have) && have != want) {
        report(c, arg, "argument %zu of '%s' must be %s, not %s", index + 1,
               callee->full, type_text(want), type_text(have));
    }
}


/*
 * The arguments of a call.  A primitive is checked against its description,
 * a macro against the types of its parameters.
 */
static enum macro_type
check_call(struct checker *c, const struct macro_node *n)
{
    const struct macro_func *callee = resolve_call(c, n);
    const struct macro_node *arg;
    const char *spec = NULL;
    const char *name = n->text;
    size_t required = 0;
    size_t index = 0;

    if (callee != NULL && callee->kind == FUNC_PRIMITIVE) {
        spec = callee->primitive.args;
        name = callee->primitive.name;
        while (spec[required] != '\0' && spec[required] != '*') {
            required++;
        }
    }
    for (arg = n->a; arg != NULL; arg = arg->next) {
        enum macro_type have = check_node(c, arg);

        if (spec != NULL) {
            if (index < required) {
                check_primitive_arg(c, name, arg, spec[index], index, have);
            }
        } else if (callee != NULL) {
            check_macro_arg(c, callee, arg, index, have);
        }
        index++;
    }
    if (spec != NULL) {
        if (index < required) {
            report(c, n, "too few arguments for '%s': argument %zu is "
                   "required", name, index + 1);
        } else if (index > required && strchr(spec, '*') == NULL) {
            report(c, n, "too many arguments for '%s': it takes %zu",
                   name, required);
        }
        return primitive_result(name);
    }
    if (callee == NULL) {
        return MACRO_ANY;
    }
    if (callee->variadic == 0 && index != callee->param_count) {
        report(c, n, "'%s' takes %zu arguments, not %zu", callee->full,
               callee->param_count, index);
    }
    return callee->result_type;
}


/* A binary operator: both operands are checked, and their types. */
static enum macro_type
check_binary(struct checker *c, const struct macro_node *n)
{
    enum macro_type left = check_node(c, n->a);
    enum macro_type right = check_node(c, n->b);

    if (is_comparison(n->op)) {
        if (is_known(left) && is_known(right) && left != right) {
            report(c, n, "operator '%s' cannot be applied to %s and %s",
                   op_text(n->op), type_text(left), type_text(right));
        }
        return MACRO_BOOL;
    }
    if (left == MACRO_BOOL || right == MACRO_BOOL) {
        if (is_arithmetic(n->op) || n->op == TOK_PLUS) {
            report(c, n, "operator '%s' cannot be applied to bool",
                   op_text(n->op));
        }
    }
    if (n->op == TOK_PLUS) {
        if (left == MACRO_STRING || right == MACRO_STRING) {
            return MACRO_STRING;
        }
        if (left == MACRO_INT && right == MACRO_INT) {
            return MACRO_INT;
        }
        return MACRO_ANY;
    }
    if (is_arithmetic(n->op)) {
        return MACRO_INT;
    }
    return MACRO_ANY;
}


/* The logical operators && and ||: both operands must be bool. */
static enum macro_type
check_logical(struct checker *c, const struct macro_node *n)
{
    enum macro_type left = check_node(c, n->a);
    enum macro_type right = check_node(c, n->b);

    if (is_known(left) && left != MACRO_BOOL) {
        report(c, n->a, "operator '%s' needs bool, not %s", op_text(n->op),
               type_text(left));
    }
    if (is_known(right) && right != MACRO_BOOL) {
        report(c, n->b, "operator '%s' needs bool, not %s", op_text(n->op),
               type_text(right));
    }
    return MACRO_BOOL;
}


static enum macro_type
check_unary(struct checker *c, const struct macro_node *n)
{
    enum macro_type have = check_node(c, n->a);

    if (n->op == TOK_BANG) {
        if (is_known(have) && have != MACRO_BOOL) {
            report(c, n, "operator '!' needs a bool, not %s", type_text(have));
        }
        return MACRO_BOOL;
    }
    return MACRO_INT;
}


static enum macro_type
check_assign(struct checker *c, const struct macro_node *n)
{
    enum macro_type target = check_node(c, n->a);
    enum macro_type value = check_node(c, n->b);

    if (n->op == TOK_ASSIGN && is_known(target) && is_known(value) &&
        target != value) {
        report(c, n->b, "cannot assign %s to %s", type_text(value),
               type_text(target));
    }
    return target;
}


static enum macro_type
check_return(struct checker *c, const struct macro_node *n)
{
    enum macro_type want = c->func->result_type;
    enum macro_type have = MACRO_VOID;

    if (n->a != NULL) {
        have = check_node(c, n->a);
    }
    if (is_known(want) && is_known(have) && want != have) {
        report(c, n, "macro '%s' must return %s, not %s", c->func->full,
               type_text(want), type_text(have));
    }
    return MACRO_VOID;
}


/* The type of a node, reporting every error which it has inside. */
static enum macro_type
check_node(struct checker *c, const struct macro_node *n)
{
    enum macro_type type = MACRO_VOID;

    if (n == NULL) {
        return MACRO_VOID;
    }
    switch (n->kind) {
    case N_INT:
        type = MACRO_INT;
        break;

    case N_BOOL:
        type = MACRO_BOOL;
        break;

    case N_STR:
        type = MACRO_STRING;
        break;

    case N_LOCAL:
    case N_UNITVAR:
        type = n->type;
        break;

    case N_NAME:
    case N_QVAR:
        type = MACRO_ANY;
        break;

    case N_CALL:
        type = check_call(c, n);
        break;

    case N_RETURNS:
        check_node(c, n->a);
        type = MACRO_ANY;
        break;

    case N_UNARY:
        type = check_unary(c, n);
        break;

    case N_BINARY:
        type = check_binary(c, n);
        break;

    case N_LOGAND:
    case N_LOGOR:
        type = check_logical(c, n);
        break;

    case N_ASSIGN:
        type = check_assign(c, n);
        break;

    case N_INCDEC:
        check_node(c, n->a);
        type = MACRO_INT;
        break;

    case N_COND:
        check_condition(c, n->a);
        check_node(c, n->b);
        check_node(c, n->c);
        type = MACRO_ANY;
        break;

    case N_COMMA:
        check_node(c, n->a);
        type = check_node(c, n->b);
        break;

    case N_LIST:
        check_chain(c, n->a);
        type = MACRO_LIST;
        break;

    case N_EXPR:
        check_node(c, n->a);
        break;

    case N_BLOCK:
        check_chain(c, n->a);
        break;

    case N_IF:
        check_condition(c, n->a);
        check_node(c, n->b);
        check_node(c, n->c);
        break;

    case N_WHILE:
        check_condition(c, n->a);
        check_node(c, n->b);
        break;

    case N_DO:
        check_node(c, n->b);
        check_condition(c, n->a);
        break;

    case N_LOOP:
        check_node(c, n->b);
        break;

    case N_SWITCH:
        check_node(c, n->a);
        check_chain(c, n->b);
        break;

    case N_CASE:
        check_node(c, n->a);
        break;

    case N_DEFAULT:
    case N_BREAK:
    case N_EMPTY:
        break;

    case N_RETURN:
        type = check_return(c, n);
        break;

    case N_DECL:
        check_node(c, n->a);
        break;
    default:
        break;
    }
    return type;
}


/* Check every macro of a module, and every initializer of a variable. */
static void
check_module(struct checker *c, const struct macro_module *module,
             size_t *macros)
{
    size_t i;

    c->module = module;
    for (i = 0; i < module->func_count; i++) {
        const struct macro_func *func = module->funcs[i];

        if (func->kind != FUNC_USER || func->body == NULL) {
            continue;
        }
        c->func = func;
        check_node(c, func->body);
        (*macros)++;
    }
    for (i = 0; i < module->decl_count; i++) {
        const struct macro_decl *decl = &module->decls[i];

        c->func = NULL;
        check_node(c, decl->init);
    }
}


int
macro_check_types(struct macro_engine *engine, const char *file,
                  macro_finding_sink sink, void *context, size_t *macros)
{
    struct macro_module *module;
    struct checker c;
    int loaded = 0;

    *macros = 0;

    memset(&c, 0, sizeof c);
    c.engine = engine;
    c.file = file;
    c.sink = sink;
    c.context = context;
    for (module = engine->modules; module != NULL; module = module->next) {
        if (strcmp(module->file, file) == 0) {
            loaded = 1;
            check_module(&c, module, macros);
        }
    }
    return loaded == 0 ? 1 : 0;
}


/* The lines with a statement of one macro, and whether any of them ran. */
struct cover_line {
    int line;
    int ran;
};


struct cover {
    struct cover_line *lines;
    size_t count;
    size_t capacity;
    int failed;
};


/* Note that a statement on a line ran, or not, and keep the line once. */
static void
cover_add(struct cover *v, int line, int ran)
{
    size_t i;

    for (i = 0; i < v->count; i++) {
        if (v->lines[i].line == line) {
            v->lines[i].ran = v->lines[i].ran != 0 || ran != 0;
            return;
        }
    }
    if (v->count == v->capacity) {
        size_t capacity = v->capacity == 0 ? 16 : v->capacity * 2;
        struct cover_line *grown = realloc(v->lines,
                                           capacity * sizeof *grown);

        if (grown == NULL) {
            v->failed = 1;
            return;
        }
        v->lines = grown;
        v->capacity = capacity;
    }
    v->lines[v->count].line = line;
    v->lines[v->count].ran = ran != 0;
    v->count++;
}


/* Walk the statements of a macro, which are the nodes that exec runs. */
static void
cover_walk(struct cover *v, const struct macro_node *n)
{
    const struct macro_node *s;

    if (n == NULL) {
        return;
    }
    switch (n->kind) {
    case N_BLOCK:
        cover_add(v, n->line, n->hits != 0);
        for (s = n->a; s != NULL; s = s->next) {
            cover_walk(v, s);
        }
        break;

    case N_IF:
        cover_add(v, n->line, n->hits != 0);
        cover_walk(v, n->b);
        cover_walk(v, n->c);
        break;

    case N_WHILE:
    case N_DO:
    case N_LOOP:
        cover_add(v, n->line, n->hits != 0);
        cover_walk(v, n->b);
        break;

    case N_SWITCH:
        cover_add(v, n->line, n->hits != 0);
        for (s = n->b; s != NULL; s = s->next) {
            cover_walk(v, s);
        }
        break;

    case N_EXPR:
    case N_DECL:
    case N_RETURN:
    case N_BREAK:
    case N_EMPTY:
        cover_add(v, n->line, n->hits != 0);
        break;

    case N_INT:
    case N_BOOL:
    case N_STR:
    case N_LOCAL:
    case N_UNITVAR:
    case N_NAME:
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
    case N_CASE:
    case N_DEFAULT:
    default:
        break;
    }
}


void
macro_coverage_note_free(const struct macro_module *module)
{
    const char *path = lmsb_debug ? getenv("LMSB_COVERAGE_OUT") : NULL;
    FILE *stream;
    size_t i;

    if (path == NULL || path[0] == '\0' || module == NULL) {
        return;
    }
    stream = fopen(path, "a");
    if (stream == NULL) {
        return;
    }
    for (i = 0; i < module->func_count; i++) {
        const struct macro_func *func = module->funcs[i];
        struct cover v;
        size_t k;

        if (func->kind != FUNC_USER || func->body == NULL) {
            continue;
        }
        memset(&v, 0, sizeof v);
        cover_walk(&v, func->body);
        if (v.failed == 0) {
            for (k = 0; k < v.count; k++) {
                if (v.lines[k].ran != 0) {
                    fprintf(stream, "%s:%d: ran\n", func->full,
                            v.lines[k].line);
                }
            }
        }
        free(v.lines);
    }
    fclose(stream);
}


void
macro_coverage_flush(struct macro_engine *engine)
{
    const struct macro_module *module;

    for (module = engine->modules; module != NULL; module = module->next) {
        macro_coverage_note_free(module);
    }
}


int
macro_coverage_report(struct macro_engine *engine, const char *file,
                      macro_coverage_sink sink, void *context,
                      size_t *macros)
{
    struct macro_module *module;
    int loaded = 0;

    *macros = 0;
    for (module = engine->modules; module != NULL; module = module->next) {
        size_t i;

        if (file != NULL && strcmp(module->file, file) != 0) {
            continue;
        }
        loaded = 1;
        for (i = 0; i < module->func_count; i++) {
            const struct macro_func *func = module->funcs[i];
            struct cover v;
            size_t k;

            if (func->kind != FUNC_USER || func->body == NULL) {
                continue;
            }
            memset(&v, 0, sizeof v);
            cover_walk(&v, func->body);
            if (v.failed != 0) {
                free(v.lines);
                return 2;
            }
            for (k = 0; k < v.count; k++) {
                sink(context, func->full, v.lines[k].line, v.lines[k].ran);
            }
            free(v.lines);
            *macros += 1;
        }
    }
    return loaded == 0 ? 1 : 0;
}
