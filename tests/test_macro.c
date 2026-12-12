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
 * Unit test of the macro language: the lexer and preprocessor, the parser,
 * the interpreter, the primitive registry, the library of primitives, and the
 * primitives which act on a real buffer and view.  No display is needed.
 *
 * The macro in test_real_macro is written in the style of the shipped CBRIEF
 * sources (the sources themselves are not in this tree): the constructs are
 * those counted in the macro inventory.
 */

#define _POSIX_C_SOURCE 200809L

#include "buildtype.h"
#include "check.h"
#include "cursor.h"
#include "macro.h"
#include "macro_edit.h"
#include "macro_lex.h"
#include "macro_system.h"
#include "version.h"
#include "conv.h"
#include "unused.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int checks = 0;

#undef CHECK
#define CHECK(condition)                                                  \
    do {                                                                  \
        checks++;                                                         \
        if (!(condition)) {                                               \
            printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define CHECK_INT(actual, expected)                                       \
    do {                                                                  \
        long got_ = (long) (actual);                                      \
        long want_ = (long) (expected);                                   \
                                                                          \
        checks++;                                                         \
        if (got_ != want_) {                                              \
            printf("FAILED %s:%d: got %ld, wanted %ld (%s)\n", __FILE__,  \
                   __LINE__, got_, want_, #actual);                       \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define CHECK_BOOL(actual, expected)                                      \
    do {                                                                  \
        int got_ = (actual);                                              \
        int want_ = (expected) ? 1 : 0;                                   \
                                                                          \
        checks++;                                                         \
        if (got_ != want_) {                                              \
            printf("FAILED %s:%d: got %d, wanted %d (%s)\n", __FILE__,    \
                   __LINE__, got_, want_, #actual);                       \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define CHECK_STR(actual, expected)                                       \
    do {                                                                  \
        const char *got_ = (actual);                                      \
                                                                          \
        checks++;                                                         \
        if (got_ == NULL || strcmp(got_, (expected)) != 0) {              \
            printf("FAILED %s:%d: got \"%s\", wanted \"%s\"\n", __FILE__, \
                   __LINE__, got_ == NULL ? "(null)" : got_, (expected)); \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define BIG_INT_MIN (-9223372036854775807L - 1)

/*
 * The macros of most tests are written as the body of the module t, in a
 * file t.cb: the text is put between "module t { " and "}" before it is
 * loaded, on the same line, so that the lines of the text stay the lines of
 * the file, and a column on the first line moves by the length of the
 * prefix, which expect_error takes away again.
 */
#define MODULE_PREFIX "module t { "
#define MODULE_PREFIX_LENGTH 11


/* Helpers. */

static struct macro_engine *
new_engine(void)
{
    struct macro_engine *engine = macro_engine_new();

    CHECK(engine != NULL);
    CHECK(macro_lib_register(engine) == 0);

    /* The tests of the language use ints as conditions in many places; the
     * mode strict is tested in test_bool. */
    macro_set_condition_mode(engine, MACRO_CONDITION_LAX);
    return engine;
}


/* Make the text of a module of the base name of the file from its body. */
static void
wrap_module(const char *unit, const char *body, char *text, size_t size)
{
    char base[80];
    const char *dot = strrchr(unit, '.');
    size_t length = dot != NULL ? conv_size(dot - unit) : strlen(unit);

    if (length >= sizeof base) {
        length = sizeof base - 1;
    }
    memcpy(base, unit, length);
    base[length] = '\0';
    snprintf(text, size, "module %s { %s\n}\n", base, body);
}


/* Load the body of a module as the file "unit" (module name from the file);
 * on a failure print why, and return nonzero. */
static int
load(struct macro_engine *engine, const char *unit, const char *source)
{
    struct macro_error error;
    char text[8192];
    int rc;

    wrap_module(unit, source, text, sizeof text);
    rc = macro_load_string(engine, unit, text, strlen(text), &error);

    if (rc != 0) {
        char message[400];

        macro_error_format(&error, message, sizeof message);
        printf("  load of %s failed: %s\n", unit, message);
    }
    return rc;
}


/* Load the body of a module which must fail, without a message. */
static int
load_fails(struct macro_engine *engine, const char *unit, const char *source)
{
    struct macro_error error;
    char text[8192];

    wrap_module(unit, source, text, sizeof text);
    return macro_load_string(engine, unit, text, strlen(text), &error);
}


/* Load a whole file of the module language, as it stands. */
static int
load_raw(struct macro_engine *engine, const char *unit, const char *source,
         struct macro_error *error)
{
    return macro_load_string(engine, unit, source, strlen(source), error);
}


/* Load "source" as the body of the module t, in the file t.cb, and call the
 * macro t::t; the result is returned in "result", which the caller clears.
 * Returns the status of the call. */
static int
call_t(struct macro_engine *engine, const char *source,
       struct macro_value *result, struct macro_error *error)
{
    char text[8192];

    memset(result, 0, sizeof *result);
    memset(error, 0, sizeof *error);
    snprintf(text, sizeof text, "%s%s\n}\n", MODULE_PREFIX, source);
    if (macro_load_string(engine, "t.cb", text, strlen(text), error) != 0) {
        return 2;
    }
    return macro_call(engine, "t::t", NULL, 0, result, error);
}


/* Run a macro text which defines t and returns an int. */
static int64_t
run_int(struct macro_engine *engine, const char *source)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999999;

    if (call_t(engine, source, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        printf("  run failed: %s\n", text);
    } else if (result.type != MACRO_INT) {
        printf("  run gave type %d, not an int\n", conv_int(result.type));
    } else {
        value = result.i;
    }
    macro_value_clear(&result);
    return value;
}


/* Run a macro text which defines t and returns a bool: 1 for true, 0 for
 * false, -1 when the macro failed or gave another type. */
static int
run_bool(struct macro_engine *engine, const char *source)
{
    struct macro_value result;
    struct macro_error error;
    int value = -1;

    if (call_t(engine, source, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        printf("  run failed: %s\n", text);
    } else if (result.type != MACRO_BOOL) {
        printf("  run gave type %d, not a bool\n", conv_int(result.type));
    } else {
        value = result.i != 0 ? 1 : 0;
    }
    macro_value_clear(&result);
    return value;
}


static int
expr_bool(struct macro_engine *engine, const char *expression)
{
    char source[400];

    snprintf(source, sizeof source, "bool t() { return %s; }", expression);
    return run_bool(engine, source);
}


static int64_t
expr_int(struct macro_engine *engine, const char *expression)
{
    char source[400];

    snprintf(source, sizeof source, "int t() { return %s; }", expression);
    return run_int(engine, source);
}


static void
run_string(struct macro_engine *engine, const char *source, char *out,
           size_t size)
{
    struct macro_value result;
    struct macro_error error;

    snprintf(out, size, "(failed)");
    if (call_t(engine, source, &result, &error) != 0) {
        char text[400];

        macro_error_format(&error, text, sizeof text);
        printf("  run failed: %s\n", text);
    } else if (result.type != MACRO_STRING) {
        printf("  run gave type %d, not a string\n", conv_int(result.type));
    } else {
        snprintf(out, size, "%s", result.s);
    }
    macro_value_clear(&result);
}


/* The message of the error which the body of the module t gives (static, so
 * it is good until the next call). */
static const char *
call_error_message(struct macro_engine *engine, const char *source)
{
    static struct macro_error error;
    struct macro_value result;

    call_t(engine, source, &result, &error);
    macro_value_clear(&result);
    return error.message;
}


/*
 * Check an error: "part" is in the message, and the place and the macro are
 * those wanted (a zero line or column, or a NULL function, skips the check).
 */
static void
check_error(const struct macro_error *error, const char *source,
            const char *part, int line, int column, const char *function)
{
    if (strstr(error->message, part) == NULL) {
        printf("  message \"%s\" lacks \"%s\"\n", error->message, part);
        failures++;
    }
    if ((line != 0 && error->line != line) ||
        (column != 0 && error->column != column) ||
        (function != NULL && strcmp(error->function, function) != 0)) {
        printf("  source: %s\n  error at %d:%d in \"%s\", wanted %d:%d: "
               "%s\n", source, error->line, error->column, error->function,
               line, column, error->message);
    }
    if (line != 0) {
        CHECK_INT(error->line, line);
    }
    if (column != 0) {
        CHECK_INT(error->column, column);
    }
    if (function != NULL) {
        CHECK_STR(error->function, function);
    }
}


/*
 * The source (the body of the module t) must fail, at load or at the call
 * of t::t, with "part" in the message and at the line and column of the
 * body.  The macro "function" is given by its short name: it is in t.
 */
static void
expect_error(struct macro_engine *engine, const char *source, const char *part,
             int line, int column, const char *function)
{
    struct macro_value result;
    struct macro_error error;
    int rc = call_t(engine, source, &result, &error);
    char full[100];

    macro_value_clear(&result);
    CHECK(rc != 0);
    if (rc == 0) {
        return;
    }
    if (error.line == 1 && strcmp(error.file, "t.cb") == 0 &&
        error.column > MODULE_PREFIX_LENGTH) {
        error.column -= MODULE_PREFIX_LENGTH;
    }
    snprintf(full, sizeof full, "t::%s", function != NULL ? function : "");
    check_error(&error, source, part, line, column,
                function != NULL ? full : NULL);
}


/* A whole file (not the body of a module) must fail to load. */
static void
expect_load_error(struct macro_engine *engine, const char *unit,
                  const char *source, const char *part, int line, int column)
{
    struct macro_error error;

    memset(&error, 0, sizeof error);
    CHECK(load_raw(engine, unit, source, &error) != 0);
    check_error(&error, source, part, line, column, NULL);
}


/* The lexer and the preprocessor. */

struct lexed {
    struct macro_arena arena;
    struct macro_tokens tokens;
    struct macro_error error;
    struct macro_limits limits;
    int rc;
};


static int system_flag_seen = -1;
static int loader_calls = 0;

struct loader_file {
    const char *name;
    const char *text;
};

/* The files which the loader of the tests knows. */
static const struct loader_file loader_files[] = {
    { "a.h", "int from_a;\n#include \"b.h\"\n" },
    { "b.h", "int from_b;\n" },
    { "loop.h", "#include \"loop.h\"\n" },
    { "sys.h", "#define SYS 42\n" },
    { "indent.h", "#ifndef INDENT_H\n#define INDENT_H\n#define TAB 9\n"
      "#endif\n" },
    { "auto.cb", "module auto { int fromauto(int x) { return x * 2; } }\n" },
    { "auto2.cb", "module auto2 { int g() { return 7; } "
      "static int hidden() { return 8; } int callhidden() "
      "{ return hidden(); } }\n" },
    { "nomatch.cb", "module other { int g() { return 1; } }\n" },
    { "incm.cb", "module incm {\n    int hits;\n    int val() { return 41; }\n"
      "    void hit() { hits++; }\n}\n" },
    { "incm2.cb", "#include \"incm\"\nmodule incm2 {\n"
      "    int val() { return incm::val() + 1; }\n}\n" },
    { "dup/incm.cb", "module incm { int val() { return 0; } }\n" },
    { "cyc_a.cb", "#include \"cyc_b\"\nmodule cyc_a { }\n" },
    { "cyc_b.cb", "#include \"cyc_a\"\nmodule cyc_b { }\n" },
    { "ord_a.cb", "module ord_a {\n    void _init() { message(\"init a\"); }\n"
      "    void _final() { message(\"final a\"); }\n}\n" },
    { "ord_b.cb", "#include \"ord_a\"\nmodule ord_b {\n"
      "    void _init() { message(\"init b\"); }\n"
      "    void _final() { message(\"final b\"); }\n}\n" },
    { "ord_c.cb", "#include \"ord_b\"\nmodule ord_c {\n"
      "    void _init() { message(\"init c\"); error(\"x\" + 1); }\n"
      "    void _final() { message(\"final c\"); }\n}\n" },
    { "bad_inc.cb", "module bad_inc { int f( { }\n" },
    { "good_inc.cb", "module good_inc { int f() { return 1; } }\n" },
    { "header_only.h", "int x;\n" },
    { "lev1.h", "#include \"lev2.h\"\n#define LEV1 1\n" },
    { "lev2.h", "#include \"lev3.h\"\n#define LEV2 2\n" },
    { "lev3.h", "#define LEV3 3\n" },
    { "cmt.cb", "// a leading comment\n/* and a block\n   comment */\n"
      "#define LEADING 1\nmodule cmt { int v() { return 5; } }\n" }
};


static int
test_loader(void *context, const char *name, int system, char **text,
            size_t *length)
{
    const char *found = NULL;
    size_t i;

    LMSB_UNUSED(context);
    loader_calls++;
    for (i = 0; i < sizeof loader_files / sizeof loader_files[0]; i++) {
        if (strcmp(name, loader_files[i].name) == 0) {
            found = loader_files[i].text;
        }
    }
    if (strcmp(name, "sys.h") == 0) {
        system_flag_seen = system;
    }
    if (found == NULL) {
        return 1;
    }
    *length = strlen(found);
    *text = malloc(*length + 1);
    memcpy(*text, found, *length + 1);
    return 0;
}


static void
lex_text_depth(struct lexed *lx, const char *source, size_t include_depth)
{
    struct macro_lex_env env;

    memset(lx, 0, sizeof *lx);
    macro_limits_default(&lx->limits);
    lx->limits.max_include_depth = include_depth;
    env.loader = test_loader;
    env.loader_context = NULL;
    env.arena = &lx->arena;
    env.limits = &lx->limits;
    env.includes = NULL;
    lx->rc = macro_lex(&env, "x.cb", source, strlen(source), &lx->tokens,
                       &lx->error);
}


static void
lex_text(struct lexed *lx, const char *source)
{
    lex_text_depth(lx, source, 16);
}


static void
lex_done(struct lexed *lx)
{
    macro_tokens_free(&lx->tokens);
    macro_arena_free(&lx->arena);
}


static void
test_lexer(void)
{
    struct lexed lx;

    /* Keywords, names (also with a period), numbers and punctuation. */
    lex_text(&lx, "int .c_indent default NULL x1 _y 0x1F 'a' ;");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 10);
    CHECK(lx.tokens.items[0].kind == TOK_KW_INT);
    CHECK(lx.tokens.items[1].kind == TOK_IDENT);
    CHECK_STR(lx.tokens.items[1].text, ".c_indent");
    CHECK(lx.tokens.items[2].kind == TOK_KW_DEFAULT);
    CHECK(lx.tokens.items[3].kind == TOK_IDENT);
    CHECK_STR(lx.tokens.items[3].text, "NULL");
    CHECK_STR(lx.tokens.items[4].text, "x1");
    CHECK_STR(lx.tokens.items[5].text, "_y");
    CHECK(lx.tokens.items[6].kind == TOK_INT);
    CHECK_INT(lx.tokens.items[6].value, 31);
    lex_done(&lx);
    lex_text(&lx, "0xff 0xaF 0xBc 0Xe 0x0a");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.items[0].value, 255);
    CHECK_INT(lx.tokens.items[1].value, 175);
    CHECK_INT(lx.tokens.items[2].value, 188);
    CHECK_INT(lx.tokens.items[3].value, 14);
    CHECK_INT(lx.tokens.items[4].value, 10);
    lex_done(&lx);
    lex_text(&lx, "int .c_indent default NULL x1 _y 0x1F 'a' ;");
    CHECK_INT(lx.tokens.items[7].value, 'a');
    CHECK(lx.tokens.items[8].kind == TOK_SEMI);
    lex_done(&lx);

    /* The new words are keywords, the removed ones are plain names, and for
     * and continue are reserved. */
    lex_text(&lx, "static module loop for continue extern global replacement"
             " NULL int string void list if else while do switch case"
             " default break return");
    CHECK(lx.rc == 0);
    CHECK(lx.tokens.items[0].kind == TOK_KW_STATIC);
    CHECK(lx.tokens.items[1].kind == TOK_KW_MODULE);
    CHECK(lx.tokens.items[2].kind == TOK_KW_LOOP);
    CHECK(lx.tokens.items[3].kind == TOK_KW_FOR);
    CHECK(lx.tokens.items[4].kind == TOK_KW_CONTINUE);
    CHECK(lx.tokens.items[5].kind == TOK_IDENT);
    CHECK(lx.tokens.items[6].kind == TOK_IDENT);
    CHECK(lx.tokens.items[7].kind == TOK_IDENT);
    CHECK(lx.tokens.items[8].kind == TOK_IDENT);
    CHECK(lx.tokens.items[9].kind == TOK_KW_INT);
    CHECK(lx.tokens.items[10].kind == TOK_KW_STRING);
    CHECK(lx.tokens.items[11].kind == TOK_KW_VOID);
    CHECK(lx.tokens.items[12].kind == TOK_KW_LIST);
    CHECK(lx.tokens.items[13].kind == TOK_KW_IF);
    CHECK(lx.tokens.items[14].kind == TOK_KW_ELSE);
    CHECK(lx.tokens.items[15].kind == TOK_KW_WHILE);
    CHECK(lx.tokens.items[16].kind == TOK_KW_DO);
    CHECK(lx.tokens.items[17].kind == TOK_KW_SWITCH);
    CHECK(lx.tokens.items[18].kind == TOK_KW_CASE);
    CHECK(lx.tokens.items[19].kind == TOK_KW_DEFAULT);
    CHECK(lx.tokens.items[20].kind == TOK_KW_BREAK);
    CHECK(lx.tokens.items[21].kind == TOK_KW_RETURN);
    lex_done(&lx);
    lex_text(&lx, "module2 loops statics forx _module");
    CHECK(lx.rc == 0);
    CHECK(lx.tokens.items[0].kind == TOK_IDENT);
    CHECK(lx.tokens.items[1].kind == TOK_IDENT);
    CHECK(lx.tokens.items[2].kind == TOK_IDENT);
    CHECK(lx.tokens.items[3].kind == TOK_IDENT);
    CHECK(lx.tokens.items[4].kind == TOK_IDENT);
    lex_done(&lx);

    /* The scope designator is one token; two separate colons are two. */
    lex_text(&lx, "a::b ::c d: :e f ? g : h .x::.y");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 18);
    CHECK(lx.tokens.items[0].kind == TOK_IDENT);
    CHECK(lx.tokens.items[1].kind == TOK_SCOPE);
    CHECK_STR(lx.tokens.items[1].text, "::");
    CHECK_INT(lx.tokens.items[1].column, 2);
    CHECK(lx.tokens.items[2].kind == TOK_IDENT);
    CHECK(lx.tokens.items[3].kind == TOK_SCOPE);
    CHECK_INT(lx.tokens.items[3].column, 6);
    CHECK(lx.tokens.items[4].kind == TOK_IDENT);
    CHECK(lx.tokens.items[5].kind == TOK_IDENT);
    CHECK(lx.tokens.items[6].kind == TOK_COLON);
    CHECK(lx.tokens.items[7].kind == TOK_COLON);
    CHECK(lx.tokens.items[8].kind == TOK_IDENT);
    CHECK(lx.tokens.items[10].kind == TOK_QUESTION);
    CHECK(lx.tokens.items[12].kind == TOK_COLON);
    CHECK(lx.tokens.items[14].kind == TOK_IDENT);
    CHECK_STR(lx.tokens.items[14].text, ".x");
    CHECK(lx.tokens.items[15].kind == TOK_SCOPE);
    CHECK_STR(lx.tokens.items[16].text, ".y");
    lex_done(&lx);
    lex_text(&lx, "a:::b");
    CHECK(lx.rc == 0);
    CHECK(lx.tokens.items[1].kind == TOK_SCOPE);
    CHECK(lx.tokens.items[2].kind == TOK_COLON);
    lex_done(&lx);

    /* The last token is the end of the text; char is not a keyword. */
    lex_text(&lx, "char");
    CHECK_INT(lx.tokens.count, 2);
    CHECK(lx.tokens.items[0].kind == TOK_IDENT);
    CHECK(lx.tokens.items[1].kind == TOK_EOF);
    lex_done(&lx);

    /* Operators are taken greedily. */
    lex_text(&lx, "a<<=b>>c<=d==e!=f&&g||h++ i-- j+=k-=l*=m/=n%=o|=p&=q^=r...");
    CHECK(lx.rc == 0);
    {
        static const enum macro_tok want[] = {
            TOK_SHLEQ, TOK_SHR, TOK_LE, TOK_EQ, TOK_NE, TOK_ANDAND,
            TOK_OROR, TOK_INC, TOK_DEC, TOK_PLUSEQ, TOK_MINUSEQ,
            TOK_STAREQ, TOK_SLASHEQ, TOK_PERCENTEQ, TOK_PIPEEQ, TOK_AMPEQ,
            TOK_CARETEQ, TOK_ELLIPSIS
        };
        size_t i;

        for (i = 0; i < sizeof want / sizeof want[0]; i++) {
            CHECK(lx.tokens.items[2 * i + 1].kind == want[i]);
        }
    }
    lex_done(&lx);

    /* Comments: both forms, and a second opening mark inside a block. */
    lex_text(&lx, "a // line b\n/* c /* d */ e /* f\n g */ h");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 4);
    CHECK_STR(lx.tokens.items[0].text, "a");
    CHECK_STR(lx.tokens.items[1].text, "e");
    CHECK_STR(lx.tokens.items[2].text, "h");
    CHECK_INT(lx.tokens.items[2].line, 3);
    CHECK_INT(lx.tokens.items[2].column, 7);
    lex_done(&lx);

    /* A comment may be followed at once by another, or by a slash. */
    lex_text(&lx, "a /**/ b /***/ c /* x *//* y */ d /* z */// w\n"
             "e /* q */ / f");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 8);
    CHECK_STR(lx.tokens.items[3].text, "d");
    CHECK_STR(lx.tokens.items[4].text, "e");
    CHECK(lx.tokens.items[5].kind == TOK_SLASH);
    CHECK_STR(lx.tokens.items[6].text, "f");
    lex_done(&lx);

    /* Strings and their escapes; the sources use \; in a character. */
    lex_text(&lx, "\"a\\tb\\\\c\\\"d\\x41\\x7e\\n\" '\\;' '\\x41' "
             "'\\n' '\\\\'");
    CHECK(lx.rc == 0);
    CHECK_STR(lx.tokens.items[0].text, "a\tb\\c\"dA~\n");
    CHECK_INT(lx.tokens.items[0].length, 10);
    CHECK_INT(lx.tokens.items[1].value, ';');
    CHECK_INT(lx.tokens.items[2].value, 'A');
    CHECK_INT(lx.tokens.items[3].value, '\n');
    CHECK_INT(lx.tokens.items[4].value, '\\');
    lex_done(&lx);

    /* Bytes above 127 pass through a string untouched. */
    lex_text(&lx, "\"\xc3\xa9\xfb\"");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.items[0].length, 3);
    CHECK_INT(conv_uchar(lx.tokens.items[0].text[2]), 0xfb);
    lex_done(&lx);

    /* Numbers: the largest decimal; hex numbers fill 64 bits, so that the
     * one with all bits set is -1 and the one of 32 bits is positive. */
    lex_text(&lx, "9223372036854775807 0xFFFFFFFFFFFFFFFF 0 0xFFFFFFFF "
             "0x7FFFFFFFFFFFFFFF 0x8000000000000000 2147483648 "
             "0x0000000000000000000FF 18446744073709551615 ");
    CHECK(lx.rc != 0);
    CHECK(strstr(lx.error.message, "too large") != NULL);
    lex_done(&lx);
    lex_text(&lx, "9223372036854775807 0xFFFFFFFFFFFFFFFF 0 0xFFFFFFFF "
             "0x7FFFFFFFFFFFFFFF 0x8000000000000000 2147483648 "
             "0x0000000000000000000FF");
    CHECK(lx.rc == 0);
    CHECK(lx.tokens.items[0].value == INT64_MAX);
    CHECK_INT(lx.tokens.items[1].value, -1);
    CHECK_INT(lx.tokens.items[2].value, 0);
    CHECK(lx.tokens.items[3].value == 4294967295L);
    CHECK(lx.tokens.items[4].value == INT64_MAX);
    CHECK(lx.tokens.items[5].value == INT64_MIN);
    CHECK(lx.tokens.items[6].value == 2147483648L);
    CHECK_INT(lx.tokens.items[7].value, 255);
    lex_done(&lx);

    /* Positions. */
    lex_text(&lx, "ab\n  cd");
    CHECK_INT(lx.tokens.items[1].line, 2);
    CHECK_INT(lx.tokens.items[1].column, 3);
    lex_done(&lx);

    /* Define: replaced, nested, never recursive. */
    lex_text(&lx, "#define N 5\n#define M N\n#define A A\nint x = M; A");
    CHECK(lx.rc == 0);
    CHECK(lx.tokens.items[0].kind == TOK_KW_INT);
    CHECK(lx.tokens.items[3].kind == TOK_INT);
    CHECK_INT(lx.tokens.items[3].value, 5);
    CHECK_INT(lx.tokens.items[3].line, 4);
    CHECK(lx.tokens.items[5].kind == TOK_IDENT);
    CHECK_STR(lx.tokens.items[5].text, "A");
    CHECK_INT(lx.tokens.count, 7);
    lex_done(&lx);

    /* A define may be several tokens and continue on the next line. */
    lex_text(&lx, "#define TWO 1 + \\\n 1\nTWO");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 4);
    CHECK(lx.tokens.items[1].kind == TOK_PLUS);
    lex_done(&lx);

    /* The conditions ifdef, ifndef, else, endif and undef select the text. */
    lex_text(&lx, "#ifndef X\nint a;\n#else\nint zz;\n#endif\n"
             "#define X\n#ifndef X\nint b;\n#else\nint c;\n#endif\n"
             "#ifdef X\nint d;\n#endif\n#undef X\n#ifdef X\nint e;\n#endif\n");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 10);
    CHECK_STR(lx.tokens.items[1].text, "a");
    CHECK_STR(lx.tokens.items[4].text, "c");
    CHECK_STR(lx.tokens.items[7].text, "d");
    lex_done(&lx);

    /* Nested conditions inside a skipped one stay skipped. */
    lex_text(&lx, "#ifdef NO\n#ifndef NO\nint a;\n#else\nint b;\n#endif\n"
             "#endif\nint z;");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 4);
    CHECK_STR(lx.tokens.items[1].text, "z");
    lex_done(&lx);

    /* Include: nested, with the file names in the tokens. */
    lex_text(&lx, "#include \"a.h\"\nint main_x;\n");
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 10);
    CHECK_STR(lx.tokens.items[1].text, "from_a");
    CHECK_STR(lx.tokens.items[1].file, "a.h");
    CHECK_STR(lx.tokens.items[4].text, "from_b");
    CHECK_STR(lx.tokens.items[4].file, "b.h");
    CHECK_INT(lx.tokens.items[4].line, 1);
    CHECK_STR(lx.tokens.items[7].text, "main_x");
    CHECK_STR(lx.tokens.items[7].file, "x.cb");
    CHECK_INT(lx.tokens.items[7].line, 2);
    CHECK_STR(lx.tokens.items[5].file, "b.h");
    lex_done(&lx);

    /* Includes are nested to the limit of the depth, and no further. */
    lex_text_depth(&lx, "#include \"lev1.h\"\nLEV1 LEV2 LEV3", 3);
    CHECK(lx.rc == 0);
    CHECK_INT(lx.tokens.count, 4);
    CHECK_INT(lx.tokens.items[2].value, 3);
    lex_done(&lx);
    lex_text_depth(&lx, "#include \"lev1.h\"\n", 2);
    CHECK(lx.rc != 0);
    CHECK(strstr(lx.error.message, "includes nested too deeply") != NULL);
    CHECK_INT(lx.error.line, 1);
    CHECK_INT(lx.error.column, 1);
    CHECK_STR(lx.error.file, "lev2.h");
    lex_done(&lx);
    lex_text_depth(&lx, "#include \"lev2.h\"\n", 2);
    CHECK(lx.rc == 0);
    lex_done(&lx);
    lex_text_depth(&lx, "#include \"lev3.h\"\n", 0);
    CHECK(lx.rc != 0);
    lex_done(&lx);

    /* The angle bracket form tells the loader that it is a system file. */
    system_flag_seen = -1;
    lex_text(&lx, "#include <sys.h>\nSYS");
    CHECK(lx.rc == 0);
    CHECK_INT(system_flag_seen, 1);
    CHECK_INT(lx.tokens.items[0].value, 42);
    lex_done(&lx);
    system_flag_seen = -1;
    lex_text(&lx, "#include \"sys.h\"\n");
    CHECK_INT(system_flag_seen, 0);
    lex_done(&lx);
}


static void
expect_lex_error(const char *source, const char *part, int line, int column)
{
    struct lexed lx;

    lex_text(&lx, source);
    CHECK(lx.rc != 0);
    CHECK_INT(lx.tokens.count, 0);
    CHECK(strstr(lx.error.message, part) != NULL);
    if (strstr(lx.error.message, part) == NULL) {
        printf("  message \"%s\" lacks \"%s\"\n", lx.error.message, part);
    }
    CHECK_INT(lx.error.line, line);
    CHECK_INT(lx.error.column, column);
    lex_done(&lx);
}


static void
test_lexer_errors(void)
{
    expect_lex_error("int a;\n  \"abc\n", "unterminated string", 2, 3);
    expect_lex_error("x /* open", "unterminated comment", 1, 3);
    expect_lex_error("a @ b", "unexpected character", 1, 3);
    expect_lex_error("int a = 9223372036854775808;", "too large", 1, 9);
    expect_lex_error("int a = 18446744073709551616;", "too large", 1, 9);
    expect_lex_error("int a = 99999999999999999999;", "too large", 1, 9);
    expect_lex_error("int a = 18446744073709551615;", "too large", 1, 9);
    expect_lex_error("int a = 0x;", "no digits", 1, 9);
    expect_lex_error("int a = 0x10000000000000000;", "too large", 1, 9);
    expect_lex_error("int a = 0x1FFFFFFFFFFFFFFFF;", "too large", 1, 9);
    expect_lex_error("int a = 12ab;", "invalid number", 1, 9);
    expect_lex_error("'ab'", "character constant", 1, 1);
    expect_lex_error("''", "character constant", 1, 1);
    expect_lex_error("\"a\\x00b\"", "zero byte", 1, 1);
    expect_lex_error("\"a\\xZ\"", "no hex digits", 1, 1);
    expect_lex_error("#include \"nosuch.h\"\n", "cannot open include", 1, 1);
    expect_lex_error("#include a.h\n", "#include needs", 1, 1);
    expect_lex_error("#include \"loop.h\"\n", "nested too deeply", 1, 1);
    expect_lex_error("#foo\n", "unknown directive #foo", 1, 1);
    expect_lex_error("#define\n", "needs a name", 1, 1);
    expect_lex_error("#define F(x) x\n", "parameters", 1, 1);
    expect_lex_error("#ifndef\n", "needs a name", 1, 1);
    expect_lex_error("#ifndef X\nint a;\n", "unterminated #if", 3, 1);
    expect_lex_error("#endif\n", "without #if", 1, 1);
    expect_lex_error("#else\n", "without #if", 1, 1);
    expect_lex_error("int a;\n#ifdef X\n#include \"a.h\"\n#endif\n"
                     "#ifdef Y\n", "unterminated #if", 6, 1);
}


/* The parser. */

static void
test_parser_errors(void)
{
    struct macro_engine *e = new_engine();
    struct macro_limits limits;
    char deep[1200];
    size_t i;

    expect_error(e, "int t()\n{\n    int a\n    return a;\n}\n",
                 "expected ';'", 4, 5, NULL);
    expect_load_error(e, "t.cb", "module t {\nint t()\n{\n    return 1;\n",
                      "never closed", 3, 1);
    expect_load_error(e, "t.cb", "module t { int t() { return 1; }\n",
                      "this '{' of the module is never closed", 1, 10);
    expect_error(e, "int t() { break; }", "break outside", 1, 11, NULL);
    expect_error(e, "int t() { while (1) { } break; }", "break outside", 1,
                 25, NULL);
    expect_error(e, "int t() { if (1) { break; } }", "break outside", 1, 20,
                 NULL);

    /* The words for and continue are reserved, and there is no statement
     * which starts with them: a plain syntax error. */
    expect_error(e, "int t() { continue; }", "expected an expression before "
                 "'continue'", 1, 11, NULL);
    expect_error(e, "int t() { while (1) { continue; } }", "expected an "
                 "expression before 'continue'", 1, 23, NULL);
    expect_error(e, "int t() { switch (1) { case 1: continue; } }",
                 "expected an expression before 'continue'", 1, 32, NULL);
    expect_error(e, "int t() { int i; for (i = 0; i < 3; i++) { } return 1; }",
                 "expected an expression before 'for'", 1, 18, NULL);
    expect_error(e, "int t() { for (;;) { break; } return 1; }",
                 "expected an expression before 'for'", 1, 11, NULL);
    expect_error(e, "int for() { return 1; }", "expected", 1, 5, NULL);
    expect_error(e, "int continue;", "expected", 1, 5, NULL);

    /* The words extern, global and replacement are no longer special: used
     * as the old keywords they are plain syntax errors, and they can be
     * names. */
    expect_error(e, "extern int f() { return 1; }", "expected a type or a "
                 "macro definition", 1, 1, NULL);
    expect_error(e, "global int g;", "expected a type or a macro definition",
                 1, 1, NULL);
    expect_error(e, "replacement int t() { return 1; }", "expected a type or "
                 "a macro definition", 1, 1, NULL);
    expect_error(e, "int t() { extern int x; return 1; }", "expected ';'", 1,
                 18, NULL);
    expect_error(e, "int t() { global int x; return 1; }", "expected ';'", 1,
                 18, NULL);
    expect_error(e, "int t() { replacement int x; return 1; }", "expected "
                 "';'", 1, 23, NULL);
    CHECK_INT(run_int(e, "int global = 4; int extern() { return global; }"
                      " int replacement() { return extern() + 1; }"
                      " int t() { return replacement(); }"), 5);
    CHECK_INT(run_int(e, "int t() { int NULL = 3; return NULL; }"), 3);
    expect_error(e, "int t() { return NULL; }", "'NULL' is not declared", 1,
                 18, NULL);
    expect_error(e, "int t() { int a; int a; return 1; }", "already declared",
                 1, 22, NULL);
    expect_error(e, "int t() { int a = \"x\"; return 1; }",
                 "cannot assign string to int", 1, 17, NULL);
    expect_error(e, "int t() { string s; s = 5; return 1; }",
                 "cannot assign int to string", 1, 23, NULL);
    expect_error(e, "int t() { 1 = 2; return 1; }", "not a variable", 1, 13,
                 NULL);
    expect_error(e, "int t() { int a; (a + 1)++; return 1; }",
                 "cannot be changed", 1, 25, NULL);
    expect_error(e, "int t() { returns(); }", "returns takes one", 1, 11, NULL);
    expect_error(e, "int t() { returns(1, 2); }", "returns takes one", 1, 11,
                 NULL);
    expect_error(e, "int t() { case 1: return 1; }", "case outside", 1, 11,
                 NULL);
    expect_error(e, "int t() { default: return 1; }", "default outside", 1, 11,
                 NULL);
    expect_error(e, "int t() { void v; return 1; }", "cannot be void", 1, 11,
                 NULL);
    expect_error(e, "int t() { return 1; } int t() { return 2; }",
                 "macro 't' is defined twice in module 't'", 1, 27, NULL);
    expect_error(e, "int t() { return 1; } int a; int a;", "'a' is declared "
                 "twice", 1, 34, NULL);
    expect_error(e, "int t() { return 1; } int t;", "cannot also be a "
                 "variable", 1, 27, NULL);
    expect_error(e, "int a; int a() { return 1; }", "cannot also be a macro",
                 1, 12, NULL);
    expect_error(e, "foo;", "expected a type or a macro", 1, 1, NULL);
    expect_error(e, "static foo;", "expected a type or a macro", 1, 1, NULL);
    expect_error(e, "int 5;", "expected a name", 1, 5, NULL);
    expect_error(e, "int t( { }", "a parameter", 1, 8, NULL);
    expect_error(e, "int t() { if (1) }", "expected an expression", 1, 18,
                 NULL);
    expect_error(e, "int t() { return (1; }", "expected ')'", 1, 20, NULL);
    expect_error(e, "int t() { do { } (1); }", "expected 'while'", 1, 18, NULL);
    expect_error(e, "int t() { return 1 ? 2; }", "expected ':'", 1, 23, NULL);
    expect_error(e, "int t() { return [1, 2; }", "expected ',' or ']'", 1, 23,
                 NULL);
    expect_load_error(e, "t.cb", "module t { int t() { switch (1) { case 1: "
                      "return 1; ", "never closed", 1, 33);
    expect_load_error(e, "t.cb", "module t { int t() { switch (1) { case 1: "
                      "return 1; }", "never closed", 1, 20);
    expect_error(e, "int t() { f(1 2); }", "expected ',' or ')'", 1, 15, NULL);
    expect_error(e, "int x, ;", "expected a variable name", 1, 8, NULL);
    expect_error(e, "void v;", "cannot be void", 1, 6, NULL);
    expect_error(e, "int t(void x) { }", "cannot be void", 1, 7, NULL);

    /* Expression and statement nesting is limited, so that a hostile text
     * cannot overflow the stack of the parser. */
    macro_limits_default(&limits);
    limits.max_parse_depth = 50;
    macro_set_limits(e, &limits);
    snprintf(deep, sizeof deep, "int t() { return ");
    for (i = 0; i < 100; i++) {
        strcat(deep, "(");
    }
    strcat(deep, "1");
    for (i = 0; i < 100; i++) {
        strcat(deep, ")");
    }
    strcat(deep, "; }");
    expect_error(e, deep, "nested more than 50", 1, 0, NULL);
    snprintf(deep, sizeof deep, "int t() { return ");
    for (i = 0; i < 20; i++) {
        strcat(deep, "(");
    }
    strcat(deep, "1");
    for (i = 0; i < 20; i++) {
        strcat(deep, ")");
    }
    strcat(deep, "; }");
    CHECK_INT(run_int(e, deep), 1);
    snprintf(deep, sizeof deep, "int t() { ");
    for (i = 0; i < 100; i++) {
        strcat(deep, "{ ");
    }
    for (i = 0; i < 100; i++) {
        strcat(deep, "} ");
    }
    strcat(deep, "return 1; }");
    expect_error(e, deep, "nested more than 50", 1, 0, NULL);

    /* A failed load defines nothing and leaves the engine usable. */
    macro_limits_default(&limits);
    macro_set_limits(e, &limits);
    CHECK(load(e, "good.cb", "int good() { return 1; }") == 0);
    CHECK(macro_exists(e, "good::good"));
    CHECK(macro_exists(e, "t::t") == 0);
    {
        struct macro_error error;

        CHECK(load_raw(e, "bad.cb", "module bad { int first() { return 1; } "
                       "int second( { }", &error) != 0);
        CHECK(macro_exists(e, "bad::first") == 0);
        CHECK_STR(error.file, "bad.cb");
    }
    macro_engine_free(e);
}


/* The interpreter. */

static void
test_arithmetic(void)
{
    struct macro_engine *e = new_engine();

    CHECK_INT(expr_int(e, "1 + 2 * 3"), 7);
    CHECK_INT(expr_int(e, "(1 + 2) * 3"), 9);
    CHECK_INT(expr_int(e, "10 - 2 - 3"), 5);
    CHECK_INT(expr_int(e, "2 * 3 % 4"), 2);
    CHECK_INT(expr_int(e, "100 / 7"), 14);
    CHECK_INT(expr_int(e, "-7 / 2"), -3);
    CHECK_INT(expr_int(e, "-7 % 3"), -1);
    CHECK_INT(expr_int(e, "7 % -3"), 1);
    CHECK_INT(expr_int(e, "1 - -1"), 2);
    CHECK_INT(expr_int(e, "- -4"), 4);
    CHECK_INT(expr_int(e, "+5"), 5);
    CHECK_INT(run_int(e, "int t() { int a = 5; return -a; }"), -5);
    CHECK_INT(run_int(e, "int t() { int a = -5; return -a + -(a); }"), 10);
    CHECK_INT(run_int(e, "int t() { int a = 6; return ~a; }"), -7);
    CHECK_INT(run_int(e, "int t() { int a = 0; return bool_to_int(!a) + "
                      "bool_to_int(!!a); }"), 1);
    CHECK_INT(expr_int(e, "1 << 4"), 16);
    CHECK_INT(expr_int(e, "-16 >> 2"), -4);
    CHECK_BOOL(expr_bool(e, "1 << 31 == 2147483648"), true);
    CHECK_INT(expr_int(e, "0xFF & 0x0F"), 15);
    CHECK_INT(expr_int(e, "0xF0 | 0x0F"), 255);
    CHECK_INT(expr_int(e, "5 ^ 3"), 6);
    CHECK_INT(expr_int(e, "~0"), -1);
    CHECK_BOOL(expr_bool(e, "!0"), true);
    CHECK_BOOL(expr_bool(e, "!5"), false);
    CHECK_BOOL(expr_bool(e, "!!7"), true);
    CHECK_INT(expr_int(e, "4 | (2 == 2 ? 1 : 0)"), 5);
    expect_error(e, "int t() { return 4 | 2 == 2; }", "operator '|' cannot be "
                 "applied to int and bool", 1, 20, "t");
    CHECK_BOOL(expr_bool(e, "1 + 2 == 3"), true);
    CHECK_BOOL(expr_bool(e, "1 < 2 && 2 < 3"), true);
    CHECK_BOOL(expr_bool(e, "1 < 2 && 3 < 2"), false);
    CHECK_BOOL(expr_bool(e, "0 || 3 < 2"), false);
    CHECK_BOOL(expr_bool(e, "0 || 5"), true);
    CHECK_BOOL(expr_bool(e, "3 <= 3"), true);
    CHECK_BOOL(expr_bool(e, "3 >= 4"), false);
    CHECK_BOOL(expr_bool(e, "3 != 4"), true);
    CHECK_INT(expr_int(e, "1 ? 10 : 20"), 10);
    CHECK_INT(expr_int(e, "0 ? 10 : 20"), 20);
    CHECK_INT(expr_int(e, "0 ? 1 : 0 ? 2 : 3"), 3);
    CHECK_INT(expr_int(e, "(1, 2)"), 2);
    CHECK_INT(expr_int(e, "'A'"), 65);
    CHECK_INT(expr_int(e, "'\\n'"), 10);
    CHECK_INT(expr_int(e, "0x7FFFFFFF"), 2147483647);

    /* The int has 64 bits: 32 bit values do not wrap. */
    CHECK_INT(expr_int(e, "2147483647 + 1"), 2147483648L);
    CHECK_INT(expr_int(e, "-2147483647 - 2"), -2147483649L);
    CHECK_INT(expr_int(e, "65536 * 65536"), 4294967296L);
    CHECK_INT(expr_int(e, "46341 * 46341"), 2147488281L);
    CHECK_INT(expr_int(e, "0xFFFFFFFF"), 4294967295L);
    CHECK_INT(expr_int(e, "0xFFFFFFFFFFFFFFFF"), -1);
    CHECK_INT(expr_int(e, "0x8000000000000000"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "9223372036854775807"), 9223372036854775807L);
    CHECK_INT(expr_int(e, "-9223372036854775807 - 1"), BIG_INT_MIN);

    /* The arithmetic wraps around at 64 bits, with no error. */
    CHECK_BOOL(expr_bool(e, "9223372036854775807 + 1 == "
                       "-9223372036854775807 - 1"), 1);
    CHECK_INT(expr_int(e, "-9223372036854775807 - 2"), 9223372036854775807L);
    CHECK_INT(expr_int(e, "4294967296 * 4294967296"), 0);
    CHECK_INT(expr_int(e, "3037000500 * 3037000500"), BIG_INT_MIN + 145474192L);
    CHECK_INT(expr_int(e, "(-9223372036854775807 - 1) / -1"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "(-9223372036854775807 - 1) % -1"), 0);
    CHECK_INT(expr_int(e, "-(-9223372036854775807 - 1)"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "(-9223372036854775807 - 1) - 1"),
              9223372036854775807L);
    CHECK_INT(expr_int(e, "(-9223372036854775807 - 1) * -1"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "9223372036854775807 * 2"), -2);
    CHECK_INT(expr_int(e, "~9223372036854775807"), BIG_INT_MIN);

    /* Shifts: the count is from 0 to 63.  Shifting left wraps; shifting right
     * copies the sign bit (an arithmetic shift) and so keeps the sign. */
    CHECK_INT(expr_int(e, "1 << 63"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "1 << 62"), 4611686018427387904L);
    CHECK_INT(expr_int(e, "3 << 63"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "1 << 0"), 1);
    CHECK_INT(expr_int(e, "-1 << 63"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "-1 >> 63"), -1);
    CHECK_INT(expr_int(e, "-1 >> 1"), -1);
    CHECK_INT(expr_int(e, "-1 >> 0"), -1);
    CHECK_INT(expr_int(e, "-16 >> 2"), -4);
    CHECK_INT(expr_int(e, "-8 >> 1"), -4);
    CHECK_INT(expr_int(e, "-7 >> 1"), -4);
    CHECK_INT(expr_int(e, "-9223372036854775807 - 1 >> 63"), -1);
    CHECK_INT(expr_int(e, "(-9223372036854775807 - 1) >> 62"), -2);
    CHECK_INT(expr_int(e, "16 >> 2"), 4);
    CHECK_INT(expr_int(e, "9223372036854775807 >> 62"), 1);
    CHECK_INT(expr_int(e, "9223372036854775807 >> 63"), 0);
    CHECK_INT(expr_int(e, "1 >> 1"), 0);
    CHECK_INT(run_int(e, "int t() { int a = -16; a >>= 2; return a; }"), -4);
    CHECK_INT(run_int(e, "int t() { int a = 1; a <<= 63; return a; }"),
              BIG_INT_MIN);
    CHECK_INT(run_int(e, "int t() { int a = 1; int n = 63; return a << n; }"),
              BIG_INT_MIN);
    CHECK_INT(run_int(e, "int t() { int a = -256; int n = 4; return a >> n; }"),
              -16);

    /* Short circuit: the right side is not run. */
    CHECK_BOOL(expr_bool(e, "1 || 1 / 0"), true);
    CHECK_BOOL(expr_bool(e, "0 && 1 / 0"), false);
    CHECK_INT(run_int(e, "int c = 0; int bump() { c++; return 1; }"
                      "int t() { 0 && bump(); 1 || bump(); 1 && bump();"
                      "0 || bump(); return c; }"), 2);
    CHECK_INT(run_int(e, "int t() { int a = 0; 1 ? (a = 1) : (a = 2);"
                      " return a; }"), 1);

    /* Assignments and the operators of assignment. */
    CHECK_INT(run_int(e, "int t() { int a = 5; a += 3; a *= 2; a -= 1;"
                      " a /= 3; a %= 4; return a; }"), 1);
    CHECK_INT(run_int(e, "int t() { int a = 1; a <<= 3; a |= 1; a &= 12;"
                      " a ^= 5; a >>= 1; return a; }"), 6);
    CHECK_INT(run_int(e, "int t() { int a = 5; int b = a++; int c = ++a;"
                      " return b * 100 + c * 10 + a; }"), 577);
    CHECK_INT(run_int(e, "int t() { int a = 5; int b = a--; int c = --a;"
                      " return b * 100 + c * 10 + a; }"), 533);
    CHECK_INT(run_int(e, "int t() { int a; int b; a = b = 4; return a + b; }"),
              8);
    CHECK_INT(run_int(e, "int t() { int a = 3; return (a = a + 1) * 2; }"), 8);
    CHECK_INT(run_int(e, "int t() { int a = 9223372036854775807; a++;"
                      " return a; }"), BIG_INT_MIN);
    CHECK_INT(run_int(e, "int t() { int a = -9223372036854775807 - 1; a--;"
                      " return a; }"), 9223372036854775807L);
    CHECK_INT(run_int(e, "int t() { int a = 2147483647; a++; return a; }"),
              2147483648L);

    /* A variable which is not given a value is zero. */
    CHECK_INT(run_int(e, "int t() { int a; return a; }"), 0);
    CHECK_INT(run_int(e, "int t() { int a, b = 4, c; return a + b + c; }"), 4);

    /* Errors, with their places. */
    expect_error(e, "int t()\n{\n    int z = 0;\n    return 1 / z;\n}\n",
                 "division by zero", 4, 14, "t");
    expect_error(e, "int t() { int z = 0; return 1 % z; }", "division by zero",
                 1, 31, "t");
    expect_error(e, "int t() { string s = \"a\"; s++; return 1; }",
                 "needs an int variable", 1, 28, "t");
    expect_error(e, "int t() { string s = \"a\"; --s; return 1; }",
                 "needs an int variable", 1, 27, "t");
    expect_error(e, "int t() { return 1 << 64; }", "shift count 64 is not "
                 "from 0 to 63", 1, 20, "t");
    expect_error(e, "int t() { return 1 >> 64; }", "shift count 64", 1, 20,
                 "t");
    expect_error(e, "int t() { return 1 >> -1; }", "shift count -1 is not "
                 "from 0 to 63", 1, 20, "t");
    expect_error(e, "int t() { return 1 << -1; }", "shift count -1", 1, 20,
                 "t");
    expect_error(e, "int t() { return -1 >> 100; }", "shift count 100", 1, 21,
                 "t");
    expect_error(e, "int t() { int a = 1; a <<= 64; return a; }",
                 "shift count 64", 1, 24, "t");
    expect_error(e, "int t() { int a = 1; a >>= -1; return a; }",
                 "shift count -1", 1, 24, "t");
    macro_engine_free(e);
}


/* The type bool: the literals, the operators, the declarations, the
 * conversions, the lists and maps, the output and the errors. */
static void
test_bool(void)
{
    struct macro_engine *e = new_engine();
    char out[200];

    /* The literals and the operators which give a bool. */
    CHECK_BOOL(expr_bool(e, "true"), true);
    CHECK_BOOL(expr_bool(e, "false"), false);
    CHECK_BOOL(expr_bool(e, "!true"), false);
    CHECK_BOOL(expr_bool(e, "!false"), true);
    CHECK_BOOL(expr_bool(e, "true && false"), false);
    CHECK_BOOL(expr_bool(e, "true || false"), true);
    CHECK_BOOL(expr_bool(e, "false || false && true"), false);
    CHECK_BOOL(expr_bool(e, "1 < 2"), true);
    CHECK_BOOL(expr_bool(e, "\"a\" == \"a\""), true);
    CHECK_BOOL(expr_bool(e, "true == true"), true);
    CHECK_BOOL(expr_bool(e, "true != false"), true);
    CHECK_BOOL(expr_bool(e, "(1 < 2) == (3 < 4)"), true);
    CHECK_BOOL(expr_bool(e, "false == (1 > 2)"), true);
    CHECK_BOOL(expr_bool(e, "true && (false || !false)"), true);

    /* A bool and an int are different types: the conversion is a function. */
    CHECK_INT(expr_int(e, "bool_to_int(true)"), 1);
    CHECK_INT(expr_int(e, "bool_to_int(false)"), 0);
    CHECK_BOOL(expr_bool(e, "int_to_bool(0)"), false);
    CHECK_BOOL(expr_bool(e, "int_to_bool(5)"), true);
    CHECK_BOOL(expr_bool(e, "int_to_bool(-1)"), true);
    expect_error(e, "int t() { return true + 1; }", "operator '+' cannot be "
                 "applied to bool and int", 1, 0, "t");
    expect_error(e, "int t() { return 1 == true; }", "operator '==' cannot "
                 "be applied to int and bool", 1, 0, "t");
    expect_error(e, "int t() { return -true; }", "operator '-' needs an int, "
                 "not bool", 1, 0, "t");
    expect_error(e, "bool t() { return true < false; }", "operator '<' "
                 "cannot be applied to bool and bool", 1, 0, "t");
    expect_error(e, "int t() { int n = true; return n; }", "cannot assign "
                 "bool to int", 1, 0, NULL);
    expect_error(e, "bool t() { bool b = 1; return b; }", "cannot assign "
                 "int to bool", 1, 0, NULL);
    expect_error(e, "bool t() { return 1; }", "must return bool, not int", 0,
                 0, "t");
    expect_error(e, "int t() { return true; }", "must return int, not bool",
                 0, 0, "t");
    expect_error(e, "int t() { return bool_to_int(1); }", "argument 1 of "
                 "'bool_to_int' must be bool, not int", 1, 0, "t");
    expect_error(e, "int t() { return int_to_bool(true); }", "argument 1 of "
                 "'int_to_bool' must be int, not bool", 1, 0, "t");

    /* The declarations, the parameters and the return type. */
    CHECK_BOOL(run_bool(e, "bool t() { bool b; return b; }"), false);
    CHECK_BOOL(run_bool(e, "bool t() { bool b = true; b = !b; return b; }"),
               false);
    CHECK_BOOL(run_bool(e, "bool t() { bool a = true, b = false; "
                        "return a && !b; }"), true);
    CHECK_BOOL(run_bool(e, "bool both(bool a, bool b) { return a && b; } "
                        "bool t() { return both(true, true) && "
                        "!both(true, false); }"), true);
    expect_error(e, "bool both(bool a, bool b) { return a && b; } "
                 "bool t() { return both(true, 1); }", "must be bool, not "
                 "int", 1, 0, "t");
    CHECK_BOOL(run_bool(e, "bool t() { bool b = false; b = b || 2 > 1; "
                        "return b; }"), true);

    /* The conditions take a bool. */
    CHECK_INT(run_int(e, "int t() { if (true) { return 1; } return 2; }"), 1);
    CHECK_INT(run_int(e, "int t() { bool b = false; if (b) { return 1; } "
                      "return 2; }"), 2);
    CHECK_INT(run_int(e, "int t() { int n = 0; bool go = true; while (go) { "
                      "n++; go = n < 5; } return n; }"), 5);
    CHECK_INT(run_int(e, "int t() { int n = 0; do { n++; } while (n < 3); "
                      "return n; }"), 3);
    CHECK_INT(run_int(e, "int t() { int n = 0; int i = 0; while (i < 4) { "
                      "i++; n += 2; } return n; }"), 8);
    CHECK_INT(run_int(e, "int t() { bool b = true; return b ? 10 : 20; }"),
              10);

    /* A list and a map hold a bool. */
    CHECK_BOOL(run_bool(e, "bool t() { list l = [true, 1, \"s\"]; "
                        "return list_get(l, 1); }"), true);
    CHECK_BOOL(run_bool(e, "bool t() { list l; list_append(l, false); "
                        "return list_get(l, 1) == false; }"), true);
    CHECK_INT(run_int(e, "int t() { list l = [1, true, false]; "
                      "return list_find(l, false); }"), 3);
    CHECK_INT(run_int(e, "int t() { list l = [1, true]; "
                      "return list_find(l, 1); }"), 1);
    CHECK_BOOL(run_bool(e, "bool t() { list l = [false] + true; "
                        "return list_get(l, 2); }"), true);
    run_string(e, "string t() { list l = [1, true, \"x\", false]; "
               "return list_join(l, \",\"); }", out, sizeof out);
    CHECK_STR(out, "1,true,x,false");

    /* A bool is true or false in text. */
    run_string(e, "string t() { string s; sprintf(s, \"%s-%s\", 1 < 2, "
               "2 < 1); return s; }", out, sizeof out);
    CHECK_STR(out, "true-false");
    run_string(e, "string t() { string s; sprintf(s, \"[%5s]\", true); "
               "return s; }", out, sizeof out);
    CHECK_STR(out, "[ true]");
    expect_error(e, "string t() { string s; sprintf(s, \"%d\", true); "
                 "return s; }", "%d needs an int argument", 1, 0, "t");
    macro_message_clear(e);
    CHECK_INT(run_int(e, "int t() { message(\"%s\", 3 > 2); return 0; }"),
              0);
    CHECK_STR(macro_message_text(e, 0, NULL), "true");

    /* The condition mode: an engine of the program refuses an int, and the
     * mode lax accepts it. */
    {
        struct macro_engine *plain = macro_engine_new();
        struct macro_value result;
        struct macro_error error;

        CHECK(plain != NULL);
        CHECK(macro_lib_register(plain) == 0);
        CHECK(call_t(plain, "int t() { if (1) { return 7; } return 8; }",
                     &result, &error) != 0);
        CHECK(strstr(error.message, "a condition must be true or false") !=
              NULL);
        macro_value_clear(&result);
        macro_engine_free(plain);
    }
    CHECK_INT(run_int(e, "int t() { if (1) { return 7; } return 8; }"), 7);
    macro_set_condition_mode(e, MACRO_CONDITION_STRICT);
    expect_error(e, "int t() { if (1) { return 7; } return 8; }",
                 "a condition must be true or false, not int", 1, 0, "t");
    expect_error(e, "int t() { int n = 1; while (n) { n = 0; } return 0; }",
                 "a condition must be true or false, not int", 1, 0, "t");
    expect_error(e, "bool t() { return !3; }", "operator '!' needs a bool, "
                 "not int", 1, 0, "t");
    expect_error(e, "bool t() { return 1 && true; }", "a condition must be "
                 "true or false, not int", 1, 0, "t");
    expect_error(e, "int t() { return 1 ? 1 : 2; }", "a condition must be "
                 "true or false, not int", 1, 0, "t");
    CHECK_INT(run_int(e, "int t() { if (1 < 2) { return 7; } return 8; }"),
              7);
    CHECK_BOOL(expr_bool(e, "!false && true"), true);

    /* The warning mode accepts an int and tells the place once. */
    macro_set_condition_mode(e, MACRO_CONDITION_WARN);
    macro_message_clear(e);
    CHECK_INT(run_int(e, "int t() { int n = 0; int i = 3; "
                      "while (i) { i--; n++; } return n; }"), 3);
    CHECK_INT(macro_message_count(e), 1);
    CHECK(macro_message_text(e, 0, NULL) != NULL &&
          strstr(macro_message_text(e, 0, NULL), "t.cb:1:") != NULL &&
          strstr(macro_message_text(e, 0, NULL), "macro t::t: condition is "
                 "an int") != NULL);

    /* The same place is told again to nobody, and the file named by the
     * environment gets one line for each new place. */
    {
        const char *home = getenv("HOME");
        char path[400];
        char line[400];
        FILE *stream;

        CHECK(home != NULL);
        snprintf(path, sizeof path, "%s/condition-lint.txt",
                 home != NULL ? home : ".");
        remove(path);
        struct macro_engine *fresh = new_engine();

        macro_set_condition_mode(fresh, MACRO_CONDITION_WARN);
        CHECK(setenv("LMSB_CONDITION_LINT", path, 1) == 0);
        CHECK_INT(run_int(fresh, "int t() { int i = 2; while (i) { i--; } "
                          "return 5; }"), 5);
        macro_engine_free(fresh);
        CHECK(unsetenv("LMSB_CONDITION_LINT") == 0);
        stream = fopen(path, "r");
        CHECK(stream != NULL);
        if (stream != NULL) {
            CHECK(fgets(line, sizeof line, stream) != NULL);
            CHECK(strstr(line, "t.cb:1: macro t::t: condition is an int") !=
                  NULL);
            CHECK(fgets(line, sizeof line, stream) == NULL);
            fclose(stream);
        }
        remove(path);
    }
    macro_engine_free(e);
}


static void
test_strings(void)
{
    struct macro_engine *e = new_engine();
    char out[200];

    run_string(e, "string t() { return \"ab\" + \"cd\"; }", out, sizeof out);
    CHECK_STR(out, "abcd");
    run_string(e, "string t() { string s = \"x\"; s += \"y\"; s += s;"
               " return s; }", out, sizeof out);
    CHECK_STR(out, "xyxy");
    run_string(e, "string t() { string s; return s; }", out, sizeof out);
    CHECK_STR(out, "");
    CHECK_BOOL(expr_bool(e, "\"abc\" == \"abc\""), true);
    CHECK_BOOL(expr_bool(e, "\"abc\" != \"abc\""), false);
    CHECK_BOOL(expr_bool(e, "\"a\" == \"b\""), false);
    CHECK_BOOL(expr_bool(e, "\"a\" != \"b\""), true);
    CHECK_BOOL(expr_bool(e, "\"a\" < \"a\""), false);
    CHECK_BOOL(expr_bool(e, "\"a\" > \"a\""), false);
    CHECK_BOOL(expr_bool(e, "\"b\" < \"a\""), false);
    CHECK_BOOL(expr_bool(e, "\"a\" > \"b\""), false);
    CHECK_BOOL(expr_bool(e, "\"b\" <= \"a\""), false);
    CHECK_BOOL(expr_bool(e, "\"a\" >= \"a\""), true);
    CHECK_BOOL(expr_bool(e, "\"abc\" < \"abd\""), true);
    CHECK_BOOL(expr_bool(e, "\"abc\" < \"ab\""), false);
    CHECK_BOOL(expr_bool(e, "\"b\" > \"a\""), true);
    CHECK_BOOL(expr_bool(e, "\"a\" <= \"a\""), true);
    CHECK_BOOL(expr_bool(e, "\"a\" >= \"b\""), false);
    CHECK_BOOL(expr_bool(e, "\"Z\" < \"a\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\xe9\" > \"z\""), true);

    /* The order is that of the bytes, each taken as an unsigned number: the
     * byte 0x7F comes before 0x80, and an ASCII letter before the bytes of an
     * accented one. */
    CHECK_BOOL(expr_bool(e, "\"\\x7f\" < \"\\x80\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\x80\" < \"\\x7f\""), false);
    CHECK_BOOL(expr_bool(e, "\"\\x7f\" > \"\\x80\""), false);
    CHECK_BOOL(expr_bool(e, "\"\\x80\" > \"\\x7f\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\x7f\" <= \"\\x80\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\xff\" > \"\\x01\""), true);
    CHECK_BOOL(expr_bool(e, "\"a\" < \"\\xc3\\xa9\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\xc3\\xa9\" < \"a\""), false);
    CHECK_BOOL(expr_bool(e, "\"z\" < \"\\xc3\\xa9\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\xc3\\xa9\" < \"\\xe2\\x82\\xac\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\xc3\\xa9\" == \"\\xc3\\xa9\""), true);
    CHECK_BOOL(expr_bool(e, "\"\\xc3\\xa9\" == \"\\xc3\\xa8\""), false);
    CHECK_BOOL(expr_bool(e, "\"a\\x80\" > \"a\\x7f\""), true);
    CHECK_INT(expr_int(e, "strlen(\"hello\")"), 5);
    CHECK_INT(expr_int(e, "strlen(\"\")"), 0);
    CHECK_INT(expr_int(e, "index(\"hello\", \"l\")"), 3);
    CHECK_INT(expr_int(e, "index(\"hello\", \"lo\")"), 4);
    CHECK_INT(expr_int(e, "index(\"hello\", \"z\")"), 0);
    CHECK_INT(expr_int(e, "index(\"hello\", \"hello!\")"), 0);
    CHECK_INT(expr_int(e, "index(\"hello\", \"\")"), 0);
    CHECK_INT(expr_int(e, "rindex(\"hello\", \"l\")"), 4);
    CHECK_INT(expr_int(e, "rindex(\"hello\", \"h\")"), 1);
    CHECK_INT(expr_int(e, "rindex(\"hello\", \"o\")"), 5);
    CHECK_INT(expr_int(e, "rindex(\"hello\", \"x\")"), 0);
    run_string(e, "string t() { return substr(\"hello\", 2, 3); }", out,
               sizeof out);
    CHECK_STR(out, "ell");
    run_string(e, "string t() { return substr(\"hello\", 4, 2); }", out,
               sizeof out);
    CHECK_STR(out, "lo");
    run_string(e, "string t() { return substr(\"hello\", 4,"
               " 9223372036854775807); }", out, sizeof out);
    CHECK_STR(out, "lo");
    run_string(e, "string t() { return substr(\"hello\", 4, 10); }", out,
               sizeof out);
    CHECK_STR(out, "lo");
    run_string(e, "string t() { return substr(\"hello\", 9, 2); }", out,
               sizeof out);
    CHECK_STR(out, "");
    run_string(e, "string t() { return substr(\"hello\", 1, 0); }", out,
               sizeof out);
    CHECK_STR(out, "");
    run_string(e, "string t() { return \"[\" + trim(\"  a b \\t\\n\") +"
               " \"]\"; }", out, sizeof out);
    CHECK_STR(out, "[  a b]");
    run_string(e, "string t() { return \"[\" + ltrim(\"  a b \") + \"]\"; }",
               out, sizeof out);
    CHECK_STR(out, "[a b ]");
    run_string(e, "string t() { return \"[\" + strip(\" \\t a b \\n\") + "
               "\"]\"; }", out, sizeof out);
    CHECK_STR(out, "[a b]");
    run_string(e, "string t() { return upper(\"aBc1-\"); }", out, sizeof out);
    CHECK_STR(out, "ABC1-");
    run_string(e, "string t() { return lower(\"aBc1-\"); }", out, sizeof out);
    CHECK_STR(out, "abc1-");
    CHECK_INT(expr_int(e, "atoi(\"123\", 10)"), 123);
    CHECK_INT(expr_int(e, "atoi(\"  -45xyz\", 10)"), -45);
    CHECK_INT(expr_int(e, "atoi(\"abc\", 10)"), 0);
    CHECK_INT(expr_int(e, "atoi(\"0x1F\", 0)"), 31);
    CHECK_INT(expr_int(e, "atoi(\"ff\", 16)"), 255);
    CHECK_INT(expr_int(e, "atoi(\"0xff\", 16)"), 255);
    CHECK_INT(expr_int(e, "atoi(\"017\", 0)"), 15);
    CHECK_INT(expr_int(e, "atoi(\"017\", 10)"), 17);
    CHECK_INT(expr_int(e, "atoi(\"+7\", 10)"), 7);
    CHECK_INT(expr_int(e, "atoi(\"zz\", 36)"), 1295);
    CHECK_INT(expr_int(e, "atoi(\"0x\", 0)"), 0);
    CHECK_INT(expr_int(e, "atoi(\"99999999999\", 10)"), 99999999999L);
    CHECK_INT(expr_int(e, "atoi(\"9223372036854775807\", 10)"),
              9223372036854775807L);
    CHECK_INT(expr_int(e, "atoi(\"9223372036854775808\", 10)"),
              9223372036854775807L);
    CHECK_INT(expr_int(e, "atoi(\"99999999999999999999999\", 10)"),
              9223372036854775807L);
    CHECK_INT(expr_int(e, "atoi(\"-9223372036854775808\", 10)"), BIG_INT_MIN);
    CHECK_INT(expr_int(e, "atoi(\"-9223372036854775809\", 10)"), BIG_INT_MIN);

    /* Formats. */
    run_string(e, "string t() { string s; sprintf(s, \"%d-%s-%c-%x-%5d|%-5d|"
               "%05d|%+d|%%\", 42, \"ab\", 'z', 255, 7, 7, 7, 7);"
               " return s; }", out, sizeof out);
    CHECK_STR(out, "42-ab-z-ff-    7|7    |00007|+7|%");
    run_string(e, "string t() { string s; sprintf(s, \"%5.2s|%-4s|%.3d|"
               "%u|%o|%X|%i|% d|%-3c|\", \"abcdef\", \"x\", 5, -1, 8, 255,"
               " -3, 4, 'q'); return s; }", out, sizeof out);
    CHECK_STR(out, "   ab|x   |005|18446744073709551615|10|FF|-3| 4|q  |");
    run_string(e, "string t() { string s; sprintf(s, \"%08d|%-8d|%3d\", -42,"
               " -42, 12345); return s; }", out, sizeof out);
    CHECK_STR(out, "-0000042|-42     |12345");
    run_string(e, "string t() { string s; sprintf(s, \"%d\", -2147483647 - 1);"
               " return s; }", out, sizeof out);
    CHECK_STR(out, "-2147483648");
    run_string(e, "string t() { string s; sprintf(s, \"%d|%d|%x|%u\","
               " 9223372036854775807, -9223372036854775807 - 1, -1, -1);"
               " return s; }", out, sizeof out);
    CHECK_STR(out, "9223372036854775807|-9223372036854775808|"
              "ffffffffffffffff|18446744073709551615");

    /* Errors of types and of formats. */
    expect_error(e, "int t() { return \"a\" + 1; }", "cannot be applied to "
                 "string and int", 1, 22, "t");
    expect_error(e, "int t() { return 1 + \"a\"; }", "cannot be applied to int "
                 "and string", 1, 20, "t");
    expect_error(e, "int t() { return \"a\" - \"b\"; }", "cannot be applied to "
                 "strings", 1, 22, "t");
    expect_error(e, "int t() { string s = \"a\"; return s * 2; }",
                 "cannot be applied", 1, 36, "t");
    expect_error(e, "int t() { return -\"a\"; }", "needs an int", 1, 18, "t");
    expect_error(e, "int t() { if (\"a\") { return 1; } return 0; }",
                 "a condition must be true or false, not string", 1, 15, "t");
    expect_error(e, "int t() { string s; sprintf(s, \"%d\", \"x\");"
                 " return 0; }", "%d needs an int", 1, 21, "t");
    expect_error(e, "int t() { string s; sprintf(s, \"%s\", 5); return 0; }",
                 "%s needs a string", 1, 21, "t");
    expect_error(e, "int t() { string s; sprintf(s, \"%d\"); return 0; }",
                 "needs more arguments", 1, 21, "t");
    expect_error(e, "int t() { string s; sprintf(s, \"%z\", 1); return 0; }",
                 "bad conversion", 1, 21, "t");
    expect_error(e, "int t() { string s; sprintf(s, \"%c\", 0); return 0; }",
                 "%c needs a character", 1, 21, "t");
    expect_error(e, "int t() { return substr(\"abc\", 0, 1); }", "starts at 1",
                 1, 18, "t");
    expect_error(e, "int t() { return substr(\"abc\", 1, -1); }",
                 "length -1 is negative", 1, 18, "t");
    expect_error(e, "int t() { return substr(\"abc\", 1); }", "too few "
                 "arguments for 'substr': argument 3 is required", 1, 18,
                 "t");
    expect_error(e, "int t() { return atoi(\"1\"); }", "too few arguments for "
                 "'atoi'", 1, 18, "t");
    expect_error(e, "int t() { return atoi(\"1\", 99); }", "base", 1, 18, "t");
    expect_error(e, "int t() { return atoi(\"1\", 1); }", "base 1", 1, 18, "t");
    expect_error(e, "int t() { int a; a = substr(\"abc\", 1, 1); return a; }",
                 "cannot assign string to a variable of type int", 1, 20,
                 "t");
    macro_engine_free(e);
}


static void
test_lists(void)
{
    struct macro_engine *e = new_engine();
    char out[200];

    CHECK_INT(run_int(e, "int t() { list l = [1, \"two\", 3]; l += 4;"
                      " l += [\"a\", \"b\"]; return list_count(l); }"), 6);
    CHECK_INT(run_int(e, "int t() { list l; return list_count(l); }"), 0);
    CHECK_INT(run_int(e, "int t() { return list_count([]); }"), 0);
    CHECK_INT(run_int(e, "int t() { return list_count([1, 2, ]); }"), 2);
    run_string(e, "string t() { list l = [\"x\", \"y\"]; list_append(l, \"z\");"
               " return list_join(l, \",\"); }", out, sizeof out);
    CHECK_STR(out, "x,y,z");
    run_string(e, "string t() { list l = [1, \"b\", -3];"
               " return list_join(l, \"; \"); }", out, sizeof out);
    CHECK_STR(out, "1; b; -3");
    run_string(e, "string t() { list l = [\"a\", \"c\"]; list_insert(l, 2,"
               " \"b\"); list_insert(l, 1, \"0\"); list_insert(l, 5, \"e\");"
               " return list_join(l, \"\"); }", out, sizeof out);
    CHECK_STR(out, "0abce");
    run_string(e, "string t() { list l = [\"a\", \"b\", \"c\"];"
               " list_remove(l, 2); return list_join(l, \"\"); }", out,
               sizeof out);
    CHECK_STR(out, "ac");
    run_string(e, "string t() { list l = [\"a\", \"b\", \"c\"];"
               " list_set(l, 3, \"z\"); list_set(l, 1, \"y\");"
               " return list_join(l, \"\"); }", out, sizeof out);
    CHECK_STR(out, "ybz");
    CHECK_INT(run_int(e, "int t() { list l = [5, \"x\", 7]; return"
                      " list_get(l, 1) * 10 + list_get(l, 3); }"), 57);
    run_string(e, "string t() { list l = [5, \"x\", 7]; return list_get(l, 2);"
               " }", out, sizeof out);
    CHECK_STR(out, "x");
    CHECK_INT(run_int(e, "int t() { list l = [5, \"x\", 7];"
                      " return list_find(l, \"x\") * 10 + list_find(l, 7); }"),
              23);
    CHECK_INT(run_int(e, "int t() { list l = [5, \"5\"];"
                      " return list_find(l, \"5\"); }"), 2);
    CHECK_INT(run_int(e, "int t() { list l = [5]; return list_find(l, 6); }"),
              0);
    CHECK_INT(run_int(e, "int t() { list l = list_split(\"a,b,,c\", \",\");"
                      " return list_count(l); }"), 4);
    run_string(e, "string t() { list l = list_split(\"a,b,,c\", \",\");"
               " return list_get(l, 3) + \"|\" + list_get(l, 4); }", out,
               sizeof out);
    CHECK_STR(out, "|c");
    CHECK_INT(run_int(e, "int t() { return list_count(list_split(\"abc\","
                      " \"\")); }"), 1);
    run_string(e, "string t() { list l = list_split(\"a,b,\", \",\");"
               " string n; sprintf(n, \"%d\", list_count(l));"
               " return list_get(l, 3) + \"|\" + n; }", out, sizeof out);
    CHECK_STR(out, "|3");
    run_string(e, "string t() { list l = list_split(\",\", \",\");"
               " string n; sprintf(n, \"%d\", list_count(l));"
               " return list_get(l, 1) + \"|\" + list_get(l, 2) + \"|\" + n;"
               " }", out, sizeof out);
    CHECK_STR(out, "||2");
    CHECK_INT(run_int(e, "int t() { return list_count(list_split(\"\","
                      " \",\")); }"), 1);

    /* A list is a value: a copy does not share. */
    CHECK_INT(run_int(e, "int t() { list a = [1]; list b = a;"
                      " list_append(b, 2); return list_count(a) * 10 +"
                      " list_count(b); }"), 12);
    CHECK_INT(run_int(e, "int f(list x) { list_append(x, 9); return"
                      " list_count(x); } int t() { list a = [1];"
                      " int n = f(a); return n * 10 + list_count(a); }"), 21);

    /* Errors. */
    expect_error(e, "int t() { list l = [1]; return list_get(l, 0); }",
                 "list index 0", 1, 32, "t");
    expect_error(e, "int t() { list l = [1]; return list_get(l, 2); }",
                 "list index 2", 1, 32, "t");
    expect_error(e, "int t() { list l = [1]; list_remove(l, 3); return 1; }",
                 "list index 3", 1, 25, "t");
    expect_error(e, "int t() { list l = [1]; list_insert(l, 3, 1); return 1; }",
                 "list index 3", 1, 25, "t");
    expect_error(e, "int t() { list l = [[1]]; return 1; }",
                 "ints, strings and bools", 1, 21, "t");
    expect_error(e, "int t() { list l; list_append(l, [1]); return 1; }",
                 "ints, strings and bools", 1, 19, "t");
    expect_error(e, "int t() { list_append(5, 1); return 1; }", "must be a "
                 "variable", 1, 11, "t");
    expect_error(e, "int t() { int n; list_append(n, 1); return 1; }",
                 "must be a variable of type list", 1, 18, "t");
    expect_error(e, "int t() { list l; return l - 1; }", "cannot be applied "
                 "to a list", 1, 28, "t");
    expect_error(e, "int t() { list l; int n = 1; return n + l; }", "cannot "
                 "be applied to int and list", 1, 39, "t");
    expect_error(e, "int t() { list l; return l == l; }", "cannot be applied",
                 1, 28, "t");
    expect_error(e, "int t() { list l = 5; return 1; }", "cannot assign int "
                 "to list", 1, 18, NULL);
    macro_engine_free(e);
}


static void
test_control_flow(void)
{
    struct macro_engine *e = new_engine();
    static const char *sw =
        "int sw(int n) { int r = 0; switch (n) { case 1: r = 10;"
        " case 2: r = 20; case 3: case 4: r = 34; break; default: r = 99; }"
        " return r; }\n";
    char source[600];
    int n;
    static const int want[] = { 99, 10, 20, 34, 34, 99 };

    CHECK_INT(run_int(e, "int t() { int r = 0; if (1) { r = 1; } else"
                      " { r = 2; } return r; }"), 1);
    CHECK_INT(run_int(e, "int t() { int r = 0; if (0) { r = 1; } else"
                      " { r = 2; } return r; }"), 2);
    CHECK_INT(run_int(e, "int t() { int r = 0; if (0) r = 1; else if (0)"
                      " r = 2; else r = 3; return r; }"), 3);
    CHECK_INT(run_int(e, "int t() { int r = 7; if (0) r = 1; return r; }"), 7);
    CHECK_INT(run_int(e, "int t() { int i = 0; int s = 0; while (i < 5)"
                      " { s += i; i++; } return s; }"), 10);
    CHECK_INT(run_int(e, "int t() { int n = 0; while (0) { n++; }"
                      " return n; }"), 0);
    CHECK_INT(run_int(e, "int t() { int n = 0; do { n++; } while (0);"
                      " return n; }"), 1);
    CHECK_INT(run_int(e, "int t() { int n = 0; do { n++; } while (n < 5);"
                      " return n; }"), 5);
    CHECK_INT(run_int(e, "int t() { int i = 0; int s = 0; while (i < 6)"
                      " { i++; if (i % 2 != 0) { s += i; } } return s; }"),
              9);
    CHECK_INT(run_int(e, "int t() { int i = 0; do { i++; if (i >= 3)"
                      " { break; } } while (1); return i; }"), 3);
    CHECK_INT(run_int(e, "int t() { int i = 0; int j; int n = 0; while"
                      " (i < 3) { j = 0; while (j < 10) { if (j == 2)"
                      " { break; } n++; j++; } i++; } return n; }"), 6);
    CHECK_INT(run_int(e, "int t() { int i = 0; while (1) { if (i++ >= 3)"
                      " { break; } } return i; }"), 4);
    CHECK_INT(run_int(e, "int t() { int i = 0; int s = 100; while (i < 3)"
                      " { i++, s++; } return s; }"), 103);

    /* The loop statement runs until a break; break leaves the innermost
     * loop of any kind: loop, while or do while. */
    CHECK_INT(run_int(e, "int t() { int i = 0; loop { i++; if (i == 7)"
                      " { break; } } return i; }"), 7);
    CHECK_INT(run_int(e, "int t() { int i = 0; loop { i++; break; i += 100; }"
                      " return i; }"), 1);
    CHECK_INT(run_int(e, "int t() { int n = 0; loop { break; }"
                      " return n + 5; }"), 5);
    CHECK_INT(run_int(e, "int t() { int i = 0; int n = 0; loop { i++; int j ="
                      " 0; while (1) { j++; n++; if (j == 3) { break; } }"
                      " if (i == 2) { break; } } return i * 100 + n; }"), 206);
    CHECK_INT(run_int(e, "int t() { int i = 0; int n = 0; while (i < 3)"
                      " { i++; loop { n++; break; } n += 10; } return n; }"),
              33);
    CHECK_INT(run_int(e, "int t() { int i = 0; int n = 0; do { i++; loop"
                      " { n += 2; break; } if (i == 2) { break; } n += 100; }"
                      " while (1); return n; }"), 104);
    CHECK_INT(run_int(e, "int t() { int i = 0; loop { do { i++; break; } while"
                      " (1); if (i == 4) { break; } } return i; }"), 4);
    CHECK_INT(run_int(e, "int t() { int i = 0; loop { while (1) { i++; break;"
                      " } if (i == 4) { break; } } return i; }"), 4);
    CHECK_INT(run_int(e, "int t() { loop { return 8; } }"), 8);
    CHECK_INT(run_int(e, "int t() { int i = 0; loop { loop { i++; if (i > 2)"
                      " { break; } } break; } return i; }"), 3);

    /* Blocks have their own variables. */
    CHECK_INT(run_int(e, "int t() { int a = 1; { int a = 2; a++; } return a;"
                      " }"), 1);
    CHECK_INT(run_int(e, "int t() { int n = 0; int i = 0; while (i < 3)"
                      " { int x; x += 5; n += x; i++; } return n; }"), 15);

    /* Switch on ints: no fall through, labels may share a group. */
    for (n = 0; n < 6; n++) {
        snprintf(source, sizeof source, "%s int t() { return sw(%d); }", sw,
                 n);
        CHECK_INT(run_int(e, source), want[n]);
    }
    CHECK_INT(run_int(e, "int sw(int n) { int r = 0; switch (n) { default:"
                      " r = 5; case 1: r = 1; } return r; }"
                      " int t() { return sw(1) * 10 + sw(9); }"), 15);
    CHECK_INT(run_int(e, "int t() { int r = 3; switch (7) { case 1: r = 1; }"
                      " return r; }"), 3);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (2) { case 1: case 2:"
                      " case 3: r = 8; case 4: r = 9; } return r; }"), 8);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (1) { case 1: r = 1;"
                      " case 1: r = 2; } return r; }"), 1);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (-1) { case -1: r = 4; }"
                      " return r; }"), 4);
    CHECK_INT(run_int(e, "int five() { return 5; } int t() { int r = 0;"
                      " switch (5) { case five(): r = 6; } return r; }"), 6);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (1 + 1) { case 'a': r ="
                      " 1; case 2: r = 2; } return r; }"), 2);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (3) { case 3: { int x"
                      " = 4; r = x; } } return r; }"), 4);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (2) { case 1: int x = 5;"
                      " case 2: x = 6; r = x; } return r; }"), 6);

    /* Switch on strings. */
    CHECK_INT(run_int(e, "int sw(string s) { int r = 0; switch (s) { case"
                      " \"a\": r = 1; case \"b\": r = 2; break; case \"ab\":"
                      " r = 3; default: r = 4; } return r; }"
                      " int t() { return sw(\"a\") * 1000 + sw(\"b\") * 100 +"
                      " sw(\"ab\") * 10 + sw(\"zz\"); }"), 1234);

    /* A break in a switch which is in a loop leaves the loop, whatever
     * kind of loop it is.  A break in a switch which is in no loop leaves
     * the switch. */
    CHECK_INT(run_int(e, "int t() { int i = 0; int total = 0; while (i < 10)"
                      " { i++; switch (i) { case 3: break; default: total +="
                      " 1; } } return total * 100 + i; }"), 203);
    CHECK_INT(run_int(e, "int t() { int i = 0; int total = 0; loop"
                      " { i++; switch (i) { case 3: break; default: total +="
                      " 1; } } return total * 100 + i; }"), 203);
    CHECK_INT(run_int(e, "int t() { int i = 0; int total = 0; do"
                      " { i++; switch (i) { case 3: break; default: total +="
                      " 1; } } while (i < 10); return total * 100 + i; }"),
              203);
    CHECK_INT(run_int(e, "int t() { int r = 0; switch (1) { case 1: r = 1;"
                      " break; r = 5; } return r + 10; }"), 11);
    CHECK_INT(run_int(e, "int t() { int i = 0; int n = 0; while (i < 4)"
                      " { switch (i) { case 1: n += 1; default: n += 10; }"
                      " i++; } return n; }"), 31);
    CHECK_INT(run_int(e, "int t() { int i = 0; int n = 0; while (i < 4)"
                      " { switch (i) { case 1: switch (2) { case 2: break; }"
                      " n += 100; } n += 1; i++; } return n; }"), 1);
    CHECK_INT(run_int(e, "int t() { int n = 0; switch (1) { case 1: switch (2)"
                      " { case 2: n = 1; break; n = 2; } n += 10; } return n;"
                      " }"), 11);
    CHECK_INT(run_int(e, "int t() { int n = 0; loop { switch (1) { case 1:"
                      " switch (2) { case 2: n = 1; break; } n += 10; } break;"
                      " } return n; }"), 1);
    CHECK_INT(run_int(e, "int t() { int n = 0; loop { switch (1) { case 1:"
                      " n += 1; break; } n += 100; } return n; }"), 1);

    /* Errors. */
    expect_error(e, "int t() { switch (1) { default: return 1; default:"
                 " return 2; } }", "only one default", 1, 43, NULL);
    expect_error(e, "int t() { int r = 0; switch (2) { case 1: int x = 5;"
                 " case 2: r = x; } return r; }", "variable 'x' is not "
                 "initialized", 1, 66, "t");
    expect_error(e, "int t() { switch (1) { case \"a\": return 1; } return 0;"
                 " }", "case value is string but the switch is on int", 1, 24,
                 "t");
    expect_error(e, "int t() { string s = \"a\"; switch (s) { case 1: return 1;"
                 " } return 0; }", "case value is int", 1, 40, "t");
    expect_error(e, "int t() { list l; switch (l) { default: return 1; } }",
                 "switch needs an int or a string", 1, 19, "t");
    macro_engine_free(e);
}


static void
test_functions(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value args[2];
    struct macro_value result;
    struct macro_error error;

    CHECK_INT(run_int(e, "int add(int a, int b) { return a + b; }"
                      " int t() { return add(3, 4); }"), 7);
    CHECK_INT(run_int(e, "int fact(int n) { if (n <= 1) { return 1; }"
                      " return n * fact(n - 1); }"
                      " int t() { return fact(10); }"), 3628800);
    CHECK_INT(run_int(e, "int even(int n); int odd(int n) { if (n == 0)"
                      " { return 0; } return even(n - 1); }"
                      " int even(int n) { if (n == 0) { return 1; }"
                      " return odd(n - 1); }"
                      " int t() { return even(10) * 10 + odd(7); }"), 11);
    CHECK_INT(run_int(e, "int fib(int n) { if (n < 2) { return n; }"
                      " return fib(n - 1) + fib(n - 2); }"
                      " int t() { return fib(15); }"), 610);

    /* The primitive returns ends the macro with a value, as return does. */
    CHECK_INT(run_int(e, "int t() { returns(5); return 6; }"), 5);
    CHECK_INT(run_int(e, "int t() { if (1) { returns(5); } return 6; }"), 5);
    CHECK_INT(run_int(e, "int t() { int i = 0; while (i < 9) { if"
                      " (i == 4) { returns(i); } i++; } return 99; }"), 4);
    CHECK_INT(run_int(e, "int t() { int i = 0; while (1) { switch (i) { case"
                      " 3: returns(30); } i++; } }"), 30);
    CHECK_INT(run_int(e, "int t() { }"), 0);
    CHECK_INT(run_int(e, "int t() { return; }"), 0);
    CHECK_INT(run_int(e, "t() { returns(8); }"), 8);

    /* Parameters: all are required; untyped, unnamed and void ones. */
    CHECK_INT(run_int(e, "int mid(int a, int b, int c) { return a * 100 +"
                      " b * 10 + c; } int t() { return mid(1, 2, 3); }"), 123);
    CHECK_INT(run_int(e, "int any(x) { return x + 1; } int t() { return"
                      " any(4); }"), 5);
    CHECK_INT(run_int(e, "int none(void) { return 3; } int t() { return"
                      " none(); }"), 3);
    CHECK_INT(run_int(e, "int proto(int a); int t() { return 1; }"), 1);
    CHECK_INT(run_int(e, "int u(int unused, string) { return 1; }"
                      " int t() { return u(1, \"a\"); } "), 1);
    CHECK_INT(run_int(e, "void noop() { } int t() { noop(); return 1; }"), 1);

    /* No optional parameters, no left out arguments, no NULL. */
    expect_error(e, "int mid(int a, ~int b, int c) { return 1; }"
                 " int t() { return 1; }", "expected a parameter", 1, 16,
                 NULL);
    expect_error(e, "int mid(int a, int b, int c) { return a; }"
                 " int t() { return mid(1, , 3); }", "expected an expression "
                 "before ','", 1, 68, NULL);
    expect_error(e, "int mid(int a, int b) { return a; }"
                 " int t() { return mid(1, ); }", "expected an expression "
                 "before ')'", 1, 61, NULL);
    expect_error(e, "int mid(int a, int b) { return a; }"
                 " int t() { return mid(, ); }", "expected an expression "
                 "before ','", 1, 58, NULL);
    expect_error(e, "int mid(int a, int b) { return a; }"
                 " int t() { return mid(NULL, 2); }", "'NULL' is not "
                 "declared", 1, 58, NULL);
    expect_error(e, "int mid(int a, int b) { return a; }"
                 " int t() { return mid(1); }", "too few arguments for "
                 "'t::mid': it takes 2", 1, 54, "t");
    expect_error(e, "int mid(int a, int b) { return a; }"
                 " int t() { return mid(); }", "too few arguments for "
                 "'t::mid'", 1, 54, "t");
    expect_error(e, "int opt(int a) { return a; } int t() { return opt(); }",
                 "too few arguments", 1, 47, "t");

    /* Arguments by number, and put_parm. */
    CHECK_INT(run_int(e, "int sum(...) { int total = 0; int i = 0; int v;"
                      " while (get_parm(i, v)) { total += v; i++; }"
                      " return total; } int t() { return sum(1, 2, 3, 4); }"),
              10);
    CHECK_INT(run_int(e, "int sum(...) { int i = 0; int v; while"
                      " (get_parm(i, v)) { i++; } return i; }"
                      " int t() { return sum() * 10 + sum(5); }"), 1);
    CHECK_INT(run_int(e, "int more(int a, ...) { int i = 0; int v;"
                      " while (get_parm(i, v)) { i++; } return i; }"
                      " int t() { return more(7) * 10 + more(7, 8, 9); }"),
              13);
    expect_error(e, "int more(int a, ...) { return a; } int t() { return"
                 " more(); }", "too few arguments for 't::more'", 1, 53,
                 "t");
    CHECK_INT(run_int(e, "void setit(int a) { put_parm(0, 99); }"
                      " int t() { int x = 1; setit(x); return x; }"), 99);
    CHECK_INT(run_int(e, "void setit(int a) { put_parm(0, 99); }"
                      " int t() { int x = 1; setit(x + 0); return x; }"), 1);
    CHECK_INT(run_int(e, "void twice(int a, string s) { put_parm(0, a * 2);"
                      " put_parm(1, s + s); }"
                      " int t() { int x = 4; string y = \"ab\"; twice(x, y);"
                      " return x * 10 + strlen(y); }"), 84);
    CHECK_INT(run_int(e, "int pass(int a) { return a; }"
                      " int t() { int x = 3; pass(x); return x; }"), 3);
    CHECK_INT(run_int(e, "int t(void) { int v = 0; return"
                      " bool_to_int(get_parm(0, v)) * 10 +"
                      " bool_to_int(get_parm(1, v)); }"), 0);
    expect_error(e, "int t() { int v; return get_parm(0, v, \"Name: \"); }",
                 "too many arguments for 'get_parm': it takes 2", 1, 25, "t");
    expect_error(e, "int t() { return get_parm(0); }", "too few arguments "
                 "for 'get_parm'", 1, 18, "t");
    expect_error(e, "int t() { return get_parm(0, 5); }", "must be a "
                 "variable", 1, 18, "t");

    /* Calls from C, with values. */
    CHECK(load(e, "c.cb", "int mul(int a, int b) { return a * b; }"
               " string cat(string a, string b) { return a + b; }"
               " void quiet() { }") == 0);
    memset(args, 0, sizeof args);
    macro_value_set_int(&args[0], 6);
    macro_value_set_int(&args[1], 7);
    memset(&result, 0, sizeof result);
    CHECK(macro_call(e, "c::mul", args, 2, &result, &error) == 0);
    CHECK(result.type == MACRO_INT);
    CHECK_INT(result.i, 42);
    macro_value_clear(&result);
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);
    CHECK(macro_value_set_string(&args[0], "ab") == 0);
    CHECK(macro_value_set_string(&args[1], "cd") == 0);
    CHECK(macro_call(e, "c::cat", args, 2, &result, &error) == 0);
    CHECK(result.type == MACRO_STRING);
    CHECK_STR(result.s, "abcd");
    macro_value_clear(&result);
    CHECK(macro_call(e, "c::cat", args, 1, &result, &error) != 0);
    CHECK(strstr(error.message, "too few arguments for 'c::cat'") != NULL);
    CHECK(macro_call(e, "c::mul", args, 2, &result, &error) != 0);
    CHECK(strstr(error.message, "must be int, not string") != NULL);
    CHECK(macro_call(e, "c::quiet", NULL, 0, &result, &error) == 0);
    CHECK(result.type == MACRO_VOID);
    CHECK(macro_call(e, "c::nosuch", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "module 'c' has no macro 'nosuch'") != NULL);
    CHECK(macro_call(e, "c::quiet", NULL, 0, NULL, &error) == 0);
    CHECK(macro_call(e, "mul", args, 2, &result, &error) != 0);
    CHECK(strstr(error.message, "module 'c' has it, write c::mul") != NULL);
    macro_value_clear(&args[0]);
    macro_value_clear(&args[1]);

    /* Errors of calls. */
    expect_error(e, "int f(int a) { return a; } int t() { return f(); }",
                 "too few arguments for 't::f'", 1, 45, "t");
    expect_error(e, "int f(int a) { return a; } int t() { return f(1, 2); }",
                 "too many arguments for 't::f'", 1, 45, "t");
    expect_error(e, "int f(int a) { return a; } int t() { return f(\"x\"); }",
                 "argument 1 of 't::f' must be int, not string", 1, 45, "t");
    expect_error(e, "int t() { return nosuch(1); }", "macro 'nosuch' is not "
                 "defined in module 't' and is no primitive", 1, 18, "t");
    expect_error(e, "int t() { return nosuch; }", "'nosuch' is not declared",
                 1, 18, NULL);
    expect_error(e, "void v() { } int t() { return v() + 1; }",
                 "cannot be applied to void and int", 1, 35, "t");
    expect_error(e, "void v() { } int t() { int a = v(); return a; }",
                 "void", 1, 28, "t");
    expect_error(e, "int f() { return \"x\"; } int t() { return f(); }",
                 "macro 't::f' must return int, not string", 1, 42, "f");

    /* The error names the macro in which it happened, not the caller. */
    expect_error(e, "int inner()\n{\n  return 1 / 0;\n}\nint t()\n{\n"
                 "  return inner();\n}\n", "division by zero", 3, 12, "inner");
    macro_engine_free(e);
}


static void
test_variables(void)
{
    struct macro_engine *e = new_engine();
    const struct macro_value *g;
    struct macro_value result;
    struct macro_error error;

    /* Variables of the module keep their value between calls. */
    CHECK(load(e, "v.cb", "int counter = 10; string name = \"x\" + \"y\";"
               " int bump() { counter++; return counter; }"
               " string get() { return name; }") == 0);
    memset(&result, 0, sizeof result);
    CHECK(macro_call(e, "v::bump", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 11);
    CHECK(macro_call(e, "v::bump", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 12);
    CHECK(macro_call(e, "v::get", NULL, 0, &result, &error) == 0);
    CHECK_STR(result.s, "xy");
    macro_value_clear(&result);

    /* A variable of a module is the module's own, found by its plain name:
     * another module has its own variable of the same name. */
    CHECK(load(e, "w.cb", "int counter = 500;"
               " int bump2() { counter += 100; return counter; }") == 0);
    CHECK(macro_call(e, "w::bump2", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 600);
    CHECK(macro_call(e, "v::bump", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 13);
    g = macro_variable(e, "v::counter");
    CHECK(g != NULL && g->type == MACRO_INT && g->i == 13);
    g = macro_variable(e, "w::counter");
    CHECK(g != NULL && g->type == MACRO_INT && g->i == 600);
    g = macro_variable(e, "v::name");
    CHECK(g != NULL && g->type == MACRO_STRING);
    CHECK(macro_variable(e, "v::nosuch") == NULL);
    CHECK(macro_variable(e, "nomodule::counter") == NULL);
    CHECK(macro_variable(e, "counter") == NULL);

    /* A variable of another module is used by its full name, module::name,
     * to read and to write, with the operators of assignment, with ++ and as
     * an out argument of a primitive. */
    CHECK_INT(run_int(e, "int t() { v::counter = 40; v::counter += 2;"
                      " return v::counter; }"), 42);
    CHECK_INT(macro_variable(e, "v::counter")->i, 42);
    CHECK_INT(run_int(e, "int t() { v::counter++; ++v::counter;"
                      " return v::counter--; }"), 44);
    CHECK_INT(macro_variable(e, "v::counter")->i, 43);
    CHECK_INT(run_int(e, "int t() { string s; sprintf(v::name, \"%d\", 7);"
                      " return strlen(v::name); }"), 1);
    CHECK_STR(macro_variable(e, "v::name")->s, "7");
    CHECK_INT(run_int(e, "int t() { return v::counter + w::counter; }"),
              643);

    /* A plain name is a local variable or a variable of the module and
     * nothing else: a variable of another module is not found by its plain
     * name, and the error says which module has it. */
    expect_error(e, "int t() { return counter; }", "'counter' is not declared "
                 "in module 't'", 1, 18, NULL);
    CHECK(strstr(call_error_message(e, "int t() { return counter; }"),
                 "write") == NULL);
    expect_error(e, "int t() { return name; }", "the module 'v' has a "
                 "variable of that name: write v::name", 1, 18, NULL);
    expect_error(e, "int t() { return nosuchvar; }", "'nosuchvar' is not "
                 "declared", 1, 18, NULL);
    expect_error(e, "int t() { return v::nosuch; }", "module 'v' has no "
                 "variable 'nosuch'", 1, 18, "t");
    expect_error(e, "int t() { return nomod::x; }", "module 'nomod' is not "
                 "loaded and cannot be loaded", 1, 18, "t");

    /* The type of a variable of another module is kept. */
    expect_error(e, "int t() { v::counter = \"x\"; return 1; }",
                 "cannot assign string to a variable of type int", 1, 22,
                 "t");

    /* A variable of the module may be used before its declaration, because
     * the whole module is read first; a local variable hides it. */
    CHECK_INT(run_int(e, "int use() { return late + 1; } int late = 5;"
                      " int t() { return use(); }"), 6);
    CHECK_INT(run_int(e, "int x = 3; int t() { int x = 4; return x; }"), 4);
    CHECK_INT(run_int(e, "int x = 3; int t() { { int x = 4; x++; }"
                      " return x; }"), 3);

    /* There are no global variables: global and extern are syntax errors. */
    expect_error(e, "global int shared = 3;", "expected a type or a macro "
                 "definition", 1, 1, NULL);
    expect_error(e, "extern int shared;", "expected a type or a macro "
                 "definition", 1, 1, NULL);
    expect_error(e, "int t() { global string shared; return 1; }", "expected "
                 "';'", 1, 18, NULL);
    CHECK(macro_variable(e, "shared") == NULL);

    /* An initializer which fails undoes the load. */
    CHECK(load_fails(e, "bad.cb", "int x = 1 / 0; int f() { return 1; }") != 0);
    CHECK(macro_exists(e, "bad::f") == 0);
    CHECK(macro_variable(e, "bad::x") == NULL);
    CHECK(load_fails(e, "bad2.cb", "int y = nosuch(); int f2() "
                     "{ return 1; }") != 0);
    CHECK(macro_exists(e, "bad2::f2") == 0);

    /* The initializers run in the order of the declarations. */
    CHECK(load(e, "ord.cb", "int a = 3; int b = a * 2; int c = a + b;") == 0);
    CHECK_INT(macro_variable(e, "ord::b")->i, 6);
    CHECK_INT(macro_variable(e, "ord::c")->i, 9);
    CHECK(load_fails(e, "ord2.cb", "int b = a * 2; int a = 3;") != 0);

    /* An initializer may call a macro of the module and a primitive. */
    CHECK(load(e, "ini.cb", "int base() { return 4; } int a = base() * 2;"
               " int n = strlen(\"abc\");") == 0);
    CHECK_INT(macro_variable(e, "ini::a")->i, 8);
    CHECK_INT(macro_variable(e, "ini::n")->i, 3);

    /* The type of a variable is kept. */
    expect_error(e, "int t() { int a = 1; string s = \"x\"; a = strlen(s);"
                 " s = a; return 1; }", "cannot assign int to string", 1, 55,
                 NULL);
    CHECK(load_fails(e, "any.cb", "anyv; int usea() { anyv = 1; anyv = "
                     "\"s\"; return 1; } void nov() { }") != 0);
    CHECK(load(e, "any.cb", "int usea() { int anyv; anyv = 1; return 1; }"
               " void nov() { } int usev() { int anyv; anyv = nov();"
               " return 1; }") == 0);
    CHECK(macro_call(e, "any::usev", NULL, 0, NULL, &error) != 0);
    CHECK(strstr(error.message, "void cannot be stored") != NULL);
    CHECK(macro_call(e, "any::usea", NULL, 0, NULL, &error) == 0);
    macro_engine_free(e);
}


/* The text which the message sink collected, for the tests of the order. */
static char sink_log[600];
static int sink_flag_errors = 0;


static void
log_sink(void *context, int is_error, const char *text)
{
    size_t used = strlen(sink_log);

    LMSB_UNUSED(context);
    sink_flag_errors += is_error;
    snprintf(sink_log + used, sizeof sink_log - used, "%s;", text);
}


static void
log_reset(struct macro_engine *e)
{
    sink_log[0] = '\0';
    sink_flag_errors = 0;
    macro_set_message_sink(e, log_sink, NULL);
}


/* Modules: the form of a macro file. */

static void
test_module_form(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;

    /* One module, with the name of the file. */
    CHECK(load_raw(e, "m1.cb", "module m1 { int f() { return 1; } }", &error)
          == 0);
    CHECK(macro_call(e, "m1::f", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 1);
    CHECK(macro_exists(e, "m1::f"));
    CHECK(macro_exists(e, "f") == 0);

    /* Preprocessor lines and comments may stand outside the block. */
    CHECK(load_raw(e, "m2.cb", "/* a comment */\n#define X 5\n// another\n"
                   "module m2 { int f() { return X; } }\n/* the end */\n"
                   "#ifdef Y\n#endif\n", &error) == 0);
    CHECK(macro_call(e, "m2::f", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 5);

    /* The name of the module is the base name of the file. */
    CHECK(load_raw(e, "dir/sub/p1.cb", "module p1 { int f() { return 2; } }",
                   &error) == 0);
    CHECK(macro_exists(e, "p1::f"));
    CHECK(load_raw(e, "noext", "module noext { }", &error) == 0);
    CHECK(load_raw(e, "two.dots.cb", "module two.dots { }", &error) != 0);

    /* No module block: the file is empty, or has only comments or only
     * preprocessor lines. */
    expect_load_error(e, "e1.cb", "", "the file defines no module", 1, 1);
    expect_load_error(e, "e2.cb", "// nothing\n/* here */\n",
                      "the file defines no module", 3, 1);
    expect_load_error(e, "e3.cb", "#define A 1\n", "the file defines no "
                      "module", 2, 1);

    /* The old form, macros at file level, is not accepted. */
    expect_load_error(e, "o1.cb", "int f() { return 1; }", "stands outside "
                      "it", 1, 1);
    expect_load_error(e, "o2.cb", "\n  void f() { }\nmodule o2 { }\n",
                      "'void' stands outside it", 2, 3);
    expect_load_error(e, "o3.cb", "int x; module o3 { }", "stands outside it",
                      1, 1);

    /* Text after the block. */
    expect_load_error(e, "a1.cb", "module a1 { } int x;", "only preprocessor "
                      "lines and comments may stand outside the module "
                      "block", 1, 15);
    expect_load_error(e, "a2.cb", "module a2 { }\n;\n", "only preprocessor "
                      "lines and comments", 2, 1);

    /* Two blocks: the same module twice, or two modules. */
    expect_load_error(e, "b1.cb", "module b1 { }\nmodule b1 { }\n", "exactly "
                      "one module; a second module starts here", 2, 1);
    expect_load_error(e, "b2.cb", "module b2 { } module other { }", "exactly "
                      "one module", 1, 15);

    /* Modules do not nest. */
    expect_load_error(e, "n1.cb", "module n1 {\n    module n1 { }\n}\n",
                      "modules do not nest", 2, 5);
    expect_load_error(e, "n2.cb", "module n2 { int f() { module x { } } }",
                      "expected an expression before 'module'", 1, 23);

    /* The name must be the name of the file. */
    expect_load_error(e, "x1.cb", "module y1 { }", "the module is named 'y1' "
                      "but its file 'x1.cb' is named for 'x1'", 1, 8);
    expect_load_error(e, "dir/x2.cb", "\n\nmodule X2 { }", "the module is "
                      "named 'X2'", 3, 8);
    expect_load_error(e, "x1.cb", "module x1extra { }", "the module is named "
                      "'x1extra' but its file 'x1.cb' is named for 'x1'", 1,
                      8);
    expect_load_error(e, "x3.cb", "module { }", "expected the name of the "
                      "module before '{'", 1, 8);
    expect_load_error(e, "x4.cb", "module int { }", "expected the name of the "
                      "module before 'int'", 1, 8);
    expect_load_error(e, "x5.cb", "module x5", "expected '{'", 1, 10);
    expect_load_error(e, "x6.cb", "module x6 { int f() { }", "this '{' of "
                      "the module is never closed", 1, 11);

    /* The static keyword goes before a macro or a variable; the module and
     * static are keywords, so they cannot be names. */
    expect_error(e, "int module() { return 1; }", "expected a name", 1, 5,
                 NULL);
    expect_error(e, "int static;", "expected a name", 1, 5, NULL);
    expect_error(e, "int loop() { return 1; }", "expected a name", 1, 5, NULL);
    CHECK_INT(run_int(e, "static int a = 3; static int f() { return a; }"
                      " int t() { return f(); }"), 3);

    /* A failed load defines nothing. */
    CHECK(macro_exists(e, "o1::f") == 0);
    CHECK(macro_exists(e, "x1::f") == 0);
    CHECK(macro_exists(e, "y1::f") == 0);

    /* Loading the file again replaces its module. */
    CHECK(load_raw(e, "m1.cb", "module m1 { int f() { return 11; } "
                   "int g() { return 12; } }", &error) == 0);
    CHECK(macro_call(e, "m1::f", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 11);
    CHECK(macro_exists(e, "m1::g"));
    CHECK(load_raw(e, "m1.cb", "module m1 { int f() { return 13; } }",
                   &error) == 0);
    CHECK(macro_exists(e, "m1::g") == 0);

    /* A module is known by its name, once. */
    CHECK(load_raw(e, "other_dir/m1.cb", "module m1 { }", &error) != 0);
    CHECK(strstr(error.message, "module 'm1' is already defined in m1.cb") !=
          NULL);
    CHECK_STR(error.file, "other_dir/m1.cb");
    CHECK_INT(error.line, 1);
    CHECK_INT(error.column, 8);
    CHECK(macro_call(e, "m1::f", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 13);

    /* A module is unloaded by its name. */
    CHECK(macro_unload(e, "m1") == 0);
    CHECK(macro_exists(e, "m1::f") == 0);
    CHECK(macro_unload(e, "m1") != 0);
    CHECK(macro_unload(e, "m1.cb") != 0);
    CHECK(macro_unload(e, "nosuch") != 0);

    /* The messages say which macro, as module::name. */
    expect_error(e, "int f() { return 1 / 0; }\nint t() { return f(); }",
                 "division by zero", 1, 20, "f");
    {
        struct macro_error err2;

        CHECK(load_raw(e, "err.cb", "module err {\n    int f(int n)\n    {\n"
                       "        return 10 / n;\n    }\n}\n", &err2) == 0);
        {
            struct macro_value zero;

            memset(&zero, 0, sizeof zero);
            macro_value_set_int(&zero, 0);
            CHECK(macro_call(e, "err::f", &zero, 1, &result, &err2) != 0);
            CHECK_STR(err2.function, "err::f");
            CHECK_STR(err2.file, "err.cb");
            CHECK_INT(err2.line, 4);
            CHECK_INT(err2.column, 19);
            macro_error_format(&err2, error.message, sizeof error.message);
            CHECK_STR(error.message, "err.cb:4:19: division by zero (in "
                      "err::f)");
        }
    }
    macro_engine_free(e);
}


/* Modules: names, visibility and the scope designator. */

static void
test_qualified_names(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;

    CHECK(load(e, "qa.cb", "int f() { return 1; } int twice(int x) { return "
               "x * 2; } int own() { return qa::f() + f(); }"
               " static int hid() { return 5; }"
               " int usehid() { return hid() + qa::hid(); }"
               " int pub = 10; static int secret = 20;"
               " int getsecret() { return secret + qa::secret; }") == 0);

    /* A module is used by its name: module::name. */
    CHECK_INT(run_int(e, "int t() { return qa::f() + qa::twice(4); }"), 9);
    CHECK(macro_call(e, "qa::own", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 2);

    /* A macro of another module is not found by its plain name, and the
     * error says which module has it, when exactly one has. */
    expect_error(e, "int t() { return f(); }", "macro 'f' is not defined in "
                 "module 't' and is no primitive; module 'qa' has a macro of "
                 "that name: write qa::f", 1, 18, "t");
    expect_error(e, "int t() { return twice(2); }", "write qa::twice", 1, 18,
                 "t");
    expect_error(e, "int t() { return hid(); }", "macro 'hid' is not defined "
                 "in module 't' and is no primitive", 1, 18, "t");
    CHECK(strstr(call_error_message(e, "int t() { return hid(); }"),
                 "write") == NULL);
    CHECK(load(e, "qb.cb", "int f() { return 2; }") == 0);
    expect_error(e, "int t() { return f(); }", "macro 'f' is not defined in "
                 "module 't' and is no primitive", 1, 18, "t");
    CHECK(strstr(call_error_message(e, "int t() { return f(); }"),
                 "write") == NULL);
    CHECK_INT(run_int(e, "int t() { return qa::f() * 10 + qb::f(); }"), 12);
    CHECK_INT(run_int(e, "int f() { return 7; } int t() { return f() * 10 +"
                      " qa::f(); }"), 71);
    CHECK_INT(run_int(e, "int f() { return 7; } int t() { return t::f(); }"),
              7);

    /* Outside any module a macro is named in full; a short name is an error,
     * except the plain name of a primitive. */
    CHECK(macro_call(e, "qa::twice", NULL, 0, &result, &error) != 0);
    CHECK(macro_call(e, "twice", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "'twice' is not a primitive, and a macro "
                 "outside its module is named in full: module 'qa' has it, "
                 "write qa::twice") != NULL);
    CHECK(macro_call(e, "f", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "'f' is not a primitive") != NULL);
    CHECK(strstr(error.message, "write") == NULL);
    CHECK(macro_execute(e, "twice 4", &result, &error) != 0);
    CHECK(macro_execute(e, "qa::twice 4", &result, &error) == 0);
    CHECK_INT(result.i, 8);
    CHECK(macro_execute(e, "strlen abcd", &result, &error) == 0);
    CHECK_INT(result.i, 4);
    CHECK(macro_call(e, "strlen", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "too few arguments for 'strlen'") != NULL);
    CHECK(macro_execute(e, "", &result, &error) != 0);
    CHECK(macro_execute(e, "qa::", &result, &error) != 0);
    CHECK(macro_execute(e, "::twice 4", &result, &error) != 0);
    CHECK(strstr(error.message, "'twice' is not a primitive") != NULL);
    CHECK(macro_execute(e, "::strlen xyz", &result, &error) == 0);
    CHECK_INT(result.i, 3);

    /* Static macros and variables are private to their module. */
    CHECK(macro_call(e, "qa::usehid", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 10);
    CHECK(macro_call(e, "qa::getsecret", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 40);
    expect_error(e, "int t() { return qa::hid(); }", "macro 'qa::hid' is "
                 "static: it is private to module 'qa'", 1, 18, "t");
    CHECK(macro_call(e, "qa::hid", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "macro 'qa::hid' is static") != NULL);
    CHECK(macro_execute(e, "qa::hid", &result, &error) != 0);
    CHECK_INT(run_int(e, "int t() { return qa::pub; }"), 10);
    expect_error(e, "int t() { return qa::secret; }", "variable 'qa::secret' "
                 "is static: it is private to module 'qa'", 1, 18, "t");
    expect_error(e, "int t() { qa::secret = 1; return 1; }", "variable "
                 "'qa::secret' is static", 1, 11, "t");
    expect_error(e, "int t() { qa::secret++; return 1; }", "variable "
                 "'qa::secret' is static", 1, 11, "t");
    expect_error(e, "int t() { string s; sprintf(qa::secret, \"x\");"
                 " return 1; }", "variable 'qa::secret' is static", 1, 29,
                 "t");
    expect_error(e, "int t() { return secret; }", "'secret' is not declared in "
                 "module 't'", 1, 18, NULL);
    CHECK(strstr(call_error_message(e, "int t() { return secret; }"),
                 "write") == NULL);
    CHECK_INT(macro_variable(e, "qa::secret")->i, 20);

    /* A static macro is reached by execute_macro of its own module only. */
    CHECK(load(e, "qc.cb", "int viaexec() { return execute_macro(\"qc::hid\");"
               " } static int hid() { return 3; }"
               " int viaexec2() { return execute_macro(\"qa::hid\"); }") == 0);
    CHECK(macro_call(e, "qc::viaexec", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 3);
    CHECK(macro_call(e, "qc::viaexec2", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "macro 'qa::hid' is static") != NULL);

    /* A name which a module and a variable share is refused. */
    expect_error(e, "int x; int x() { return 1; }", "cannot also be a macro", 1,
                 12, NULL);

    /* A call of ::name with no primitive of that name, and a name with
     * two colons only where one can stand. */
    expect_error(e, "int t() { return ::nosuch(); }", "'::nosuch' is not a "
                 "primitive", 1, 18, "t");
    expect_error(e, "int f() { return 1; } int t() { return ::f(); }",
                 "'::f' is not a primitive", 1, 40, "t");
    expect_error(e, "int t() { return ::strlen; }", "'::strlen' must be a call",
                 1, 18, NULL);
    expect_error(e, "int t() { return ::; }", "expected a name after '::'", 1,
                 20, NULL);
    expect_error(e, "int t() { return qa::; }", "expected a name after '::'", 1,
                 22, NULL);
    expect_error(e, "int t() { return qa:: 5; }", "expected a name after '::'",
                 1, 23, NULL);
    CHECK_INT(run_int(e, "int t() { return qa :: f(); }"), 1);
    expect_error(e, "int t() { int a; return a::b::c; }", "expected ';'", 1, 29,
                 NULL);
    macro_engine_free(e);
}


/* Modules: a macro with the name of a primitive hides it in its module. */

static void
test_hiding(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;

    CHECK(load(e, "h.cb", "int strlen(string s) { return 99; }"
               " int viahidden() { return strlen(\"abc\"); }"
               " int viaglobal() { return ::strlen(\"abc\"); }"
               " int wrapped(string s) { return ::strlen(s) + 100; }") == 0);
    CHECK(macro_call(e, "h::viahidden", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 99);
    CHECK(macro_call(e, "h::viaglobal", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 3);

    /* Another module, a command and a call from outside reach the primitive
     * by its plain name, and the macro by its full name. */
    CHECK(load(e, "g.cb", "int other() { return strlen(\"abcd\"); }"
               " int full() { return h::strlen(\"abcd\"); }") == 0);
    CHECK(macro_call(e, "g::other", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 4);
    CHECK(macro_call(e, "g::full", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 99);
    CHECK(macro_execute(e, "strlen abcde", &result, &error) == 0);
    CHECK_INT(result.i, 5);
    CHECK(macro_execute(e, "h::strlen abcde", &result, &error) == 0);
    CHECK_INT(result.i, 99);
    CHECK_INT(run_int(e, "int t() { return strlen(\"ab\") * 100 +"
                      " h::strlen(\"ab\"); }"), 299);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"strlen abc\") * 100"
                      " + execute_macro(\"h::strlen abc\"); }"), 399);

    /* A hidden primitive which messages: the macro wraps the primitive. */
    CHECK(load(e, "msg.cb", "void message(string s)"
               " { ::message(\"<\" + s + \">\"); }"
               " void hello() { message(\"hi\"); }"
               " void plain() { ::message(\"hi\"); }") == 0);
    macro_message_clear(e);
    CHECK(macro_call(e, "msg::hello", NULL, 0, NULL, &error) == 0);
    CHECK(macro_call(e, "msg::plain", NULL, 0, NULL, &error) == 0);
    CHECK_INT(run_int(e, "int t() { message(\"hi\"); return 1; }"), 1);
    CHECK_INT(macro_message_count(e), 3);
    CHECK_STR(macro_message_text(e, 0, NULL), "<hi>");
    CHECK_STR(macro_message_text(e, 1, NULL), "hi");
    CHECK_STR(macro_message_text(e, 2, NULL), "hi");

    /* A macro which calls itself by its plain name calls itself, and the
     * recursion is bounded by the limit of the depth. */
    CHECK(load(e, "rec.cb", "int insert(int n) { if (n == 0) { return 0; }"
               " return 1 + insert(n - 1); }") == 0);
    CHECK(load(e, "rec2.cb", "int count(int n) { if (n == 0) { return 0; }"
               " return 1 + count(n - 1); }") == 0);
    {
        struct macro_value arg;

        memset(&arg, 0, sizeof arg);
        macro_value_set_int(&arg, 5);
        CHECK(macro_call(e, "rec::insert", &arg, 1, &result, &error) == 0);
        CHECK_INT(result.i, 5);
    }

    /* A macro may not have the name of a macro of its own module, and a
     * variable may not either; a primitive may be hidden once. */
    CHECK(load_fails(e, "h2.cb", "int strlen() { return 1; } "
                     "int strlen() { return 2; }") != 0);
    macro_engine_free(e);
}


/* Modules: autoload by the name of the module. */

static void
test_autoload(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;
    int calls;

    macro_set_loader(e, test_loader, NULL);

    /* A module which is not loaded is loaded by its name when one of its
     * macros is called. */
    CHECK(macro_exists(e, "auto::fromauto") == 0);
    CHECK_INT(run_int(e, "int t() { return auto::fromauto(21); }"), 42);
    CHECK(macro_exists(e, "auto::fromauto"));
    calls = loader_calls;
    CHECK_INT(run_int(e, "int t() { return auto::fromauto(4); }"), 8);
    CHECK_INT(loader_calls, calls);

    /* The same from C, and for a variable of the module. */
    CHECK(macro_unload(e, "auto") == 0);
    CHECK(macro_exists(e, "auto::fromauto") == 0);
    memset(&result, 0, sizeof result);
    {
        struct macro_value arg;

        memset(&arg, 0, sizeof arg);
        macro_value_set_int(&arg, 5);
        CHECK(macro_call(e, "auto::fromauto", &arg, 1, &result, &error) == 0);
        CHECK_INT(result.i, 10);
    }
    CHECK(macro_unload(e, "auto") == 0);
    CHECK(macro_execute(e, "auto::fromauto 6", &result, &error) == 0);
    CHECK_INT(result.i, 12);
    CHECK(macro_unload(e, "incm") != 0);
    CHECK_INT(run_int(e, "int t() { return incm::hits + incm::val(); }"), 41);

    /* A module which is not there. */
    expect_error(e, "int t() { return nofile::f(); }", "module 'nofile' is not "
                 "loaded and cannot be loaded: nofile.cb:0:0: cannot open "
                 "macro file 'nofile.cb'", 1, 18, "t");
    expect_error(e, "int t() { return nofile::v; }", "module 'nofile' is not "
                 "loaded and cannot be loaded", 1, 18, "t");

    /* A file which defines another module than its name. */
    expect_error(e, "int t() { return nomatch::g(); }", "the module is named "
                 "'other' but its file 'nomatch.cb' is named for 'nomatch'",
                 1, 18, "t");
    CHECK(macro_exists(e, "other::g") == 0);

    /* A call which was found once is found again: the module is loaded
     * again by its name after it was unloaded. */
    CHECK(load(e, "again.cb", "int call() { return auto::fromauto(3); }") == 0);
    CHECK(macro_call(e, "again::call", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 6);
    CHECK(macro_unload(e, "auto") == 0);
    CHECK(macro_exists(e, "auto::fromauto") == 0);
    CHECK(macro_call(e, "again::call", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 6);
    CHECK(macro_exists(e, "auto::fromauto"));
    macro_value_clear(&result);

    /* The module must have the macro. */
    expect_error(e, "int t() { return auto::nosuch(); }",
                 "module 'auto' has no macro 'nosuch'", 1, 18, "t");

    /* The primitive autoload names a file for macros by full name. */
    CHECK(macro_exists(e, "auto2::g") == 0);
    CHECK_INT(run_int(e, "int t() { autoload(\"auto2.cb\", \"auto2::g\");"
                      " return auto2::g() + inq_macro(\"auto2::g\"); }"), 8);
    expect_error(e, "int t() { autoload(\"auto.cb\", \"plain\"); return 1; }",
                 "autoload names are full names, module::name, not 'plain'",
                 1, 11, "t");
    expect_error(e, "int t() { autoload(\"nomatch.cb\", \"wanted::x\");"
                 " return wanted::x(); }", "'wanted::x'", 1, 0, "t");
    expect_error(e, "int t() { autoload(\"missing.cb\", \"wanted2::x\");"
                 " return wanted2::x(); }", "autoload of 'wanted2::x' from "
                 "'missing.cb' failed", 1, 0, "t");
    CHECK(macro_exists(e, "wanted2::x"));
    CHECK_INT(run_int(e, "int t() { return inq_macro(\"wanted2::x\") * 100 +"
                      " inq_macro(\"zzz\") * 10 + inq_macro(\"strlen\"); }"),
              101);

    /* Loading a file at once. */
    CHECK(macro_load_file(e, "incm.cb", &error) == 0);
    CHECK(macro_load_file(e, "none.cb", &error) != 0);
    CHECK(strstr(error.message, "cannot open macro file") != NULL);
    CHECK(macro_unload(e, "incm") == 0);
    CHECK_INT(run_int(e, "int t() { load_macro(\"incm.cb\"); return 1; }"), 1);
    expect_error(e, "int t() { load_macro(\"incm.cb\"); return 1; }",
                 "cannot reload a module while a macro runs", 1, 11, "t");
    expect_error(e, "int t() { load_macro(\"none.cb\"); return 1; }",
                 "load_macro: there is no macro file 'none.cb'.", 1, 11, "t");
    expect_error(e, "int t() { load_macro(\"none\"); return 1; }",
                 "load_macro: there is no macro file 'none'.  The name of a "
                 "macro file ends in .cb: load_macro none.cb.", 1, 11, "t");
    macro_engine_free(e);
}


/* Modules: includes. */

static void
test_includes(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;

    macro_set_loader(e, test_loader, NULL);

    /* A header with defines and guards may be included in the block or
     * outside it. */
    CHECK(load_raw(e, "i1.cb", "#include \"indent.h\"\nmodule i1 {\n"
                   "#include \"indent.h\"\n int tab() { return TAB; }\n}\n",
                   &error) == 0);
    CHECK(macro_call(e, "i1::tab", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 9);
    expect_load_error(e, "i2.cb", "module i2 { }\n#include \"nofile.h\"\n",
                      "cannot open include file 'nofile.h'", 2, 1);
    expect_load_error(e, "i3.cb", "#include \"header_only.h\"\nmodule i3 { }\n",
                      "stands outside it", 1, 1);

    /* A module file may start with comments and preprocessor lines. */
    CHECK(load_raw(e, "main0.cb", "#include \"cmt\"\nmodule main0 { int t()"
                   " { return cmt::v(); } }\n", &error) == 0);
    CHECK(macro_call(e, "main0::t", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 5);
    CHECK(macro_unload(e, "main0") == 0);
    CHECK(macro_unload(e, "cmt") == 0);

    /* An include of a module file, outside the block, makes the module
     * known: the name of the file may have no extension, or .cb. */
    CHECK(macro_exists(e, "incm::val") == 0);
    CHECK(load_raw(e, "main1.cb", "#include \"incm\"\nmodule main1 {\n"
                   "    int t() { return incm::val() + 1; }\n}\n", &error) ==
          0);
    CHECK(macro_exists(e, "incm::val"));
    CHECK(macro_call(e, "main1::t", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 42);
    CHECK_INT(run_int(e, "int t() { incm::hit(); return incm::hits; }"), 1);

    /* Including it again does nothing: the module keeps its state, and
     * is not loaded a second time. */
    CHECK(load_raw(e, "main2.cb", "#include \"incm.cb\"\n#include \"incm\"\n"
                   "module main2 { int t() { return incm::hits; } }\n",
                   &error) == 0);
    CHECK(macro_call(e, "main2::t", NULL, 0, &result, &error) == 0);
    CHECK_INT(result.i, 1);
    CHECK(load_raw(e, "main1.cb", "#include \"incm\"\nmodule main1 {\n"
                   "    int t() { return incm::val() + 2; }\n}\n", &error) ==
          0);
    CHECK_INT(macro_variable(e, "incm::hits")->i, 1);

    /* A module which includes a module: both are known, the inner first. */
    CHECK(macro_unload(e, "incm") == 0);
    CHECK(macro_unload(e, "main1") == 0);
    CHECK(macro_unload(e, "main2") == 0);
    CHECK(macro_load_file(e, "incm2.cb", &error) == 0);
    CHECK(macro_exists(e, "incm::val"));
    CHECK(macro_exists(e, "incm2::val"));
    CHECK_INT(run_int(e, "int t() { return incm2::val(); }"), 42);

    /* Two files which define one module name are an error. */
    expect_load_error(e, "main3.cb",
                      "#include \"dup/incm\"\nmodule main3 { }\n",
                      "module 'incm' is already defined in incm.cb", 1, 8);
    CHECK(macro_exists(e, "main3::t") == 0);
    CHECK_INT(run_int(e, "int t() { return incm::val(); }"), 41);

    /* An include inside the module block must not bring in a module. */
    expect_load_error(e, "main4.cb",
                      "module main4 {\n    #include \"incm\"\n}\n",
                      "an #include inside a module block must not bring in a "
                      "module block", 2, 5);
    expect_load_error(e, "main5.cb", "module main5 {\n#include \"incm2\"\n}\n",
                      "must not bring in a module block", 1, 1);
    CHECK(macro_exists(e, "main4::t") == 0);

    /* A text which fails to load leaves the modules it included unloaded,
     * unless they were loaded before. */
    CHECK(macro_unload(e, "incm2") == 0);
    CHECK(macro_unload(e, "incm") == 0);
    expect_load_error(e, "main6.cb", "#include \"incm\"\nmodule main6 "
                      "{ int f( { }\n", "expected", 2, 23);
    CHECK(macro_exists(e, "incm::val") == 0);
    CHECK(macro_load_file(e, "incm.cb", &error) == 0);
    expect_load_error(e, "main7.cb", "#include \"incm\"\nmodule main7 "
                      "{ int f( { }\n", "expected", 2, 23);
    CHECK(macro_exists(e, "incm::val"));

    /* An included module which has an error fails the load, with its file. */
    expect_load_error(e, "main8.cb", "#include \"bad_inc\"\nmodule main8 { }\n",
                      "expected", 1, 25);
    {
        char *text = NULL;
        size_t length;

        CHECK(test_loader(NULL, "bad_inc.cb", 0, &text, &length) == 0);
        free(text);
    }
    CHECK(load_raw(e, "main8.cb", "#include \"bad_inc\"\nmodule main8 { }\n",
                   &error) != 0);
    CHECK_STR(error.file, "bad_inc.cb");
    CHECK(macro_exists(e, "bad_inc::f") == 0);
    CHECK(macro_exists(e, "main8::f") == 0);

    /* Modules which include each other end at the limit of the depth. */
    CHECK(load_raw(e, "cyc_a.cb", "#include \"cyc_b\"\nmodule cyc_a { }\n",
                   &error) != 0);
    CHECK(strstr(error.message, "includes nested too deeply") != NULL);
    macro_engine_free(e);
}


/* Modules: _init and _final. */

static void
test_init_final(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;

    macro_set_loader(e, test_loader, NULL);

    /* The variables are set, then _init runs once after the load; it is no
     * macro that others can call, and neither is _final. */
    CHECK(load(e, "ia.cb", "int a = 1; int runs; void _init() { a = a + 10;"
               " runs++; } void _final() { } int get() { return a; }") == 0);
    CHECK_INT(macro_variable(e, "ia::a")->i, 11);
    CHECK_INT(macro_variable(e, "ia::runs")->i, 1);
    CHECK(macro_exists(e, "ia::_init") == 0);
    CHECK(macro_exists(e, "ia::_final") == 0);
    CHECK(macro_call(e, "ia::_init", NULL, 0, &result, &error) != 0);
    CHECK(strstr(error.message, "module 'ia' has no macro '_init'") != NULL);
    CHECK(macro_call(e, "ia::_final", NULL, 0, &result, &error) != 0);
    expect_error(e, "int t() { ia::_init(); return 1; }", "module 'ia' has no "
                 "macro '_init'", 1, 11, "t");
    CHECK(macro_exists(e, "_init") == 0);

    /* Every module has its own _init and _final. */
    CHECK(load(e, "ib.cb", "int b; void _init() { b = 5; }") == 0);
    CHECK_INT(macro_variable(e, "ib::b")->i, 5);
    CHECK_INT(macro_variable(e, "ia::runs")->i, 1);

    /* An error in _init fails the load, with the name of the macro, and the
     * module is not left behind. */
    CHECK(load_raw(e, "ic.cb", "module ic {\n    int x;\n    void _init()\n"
                   "    {\n        x = 1 / 0;\n    }\n    int f() { return 1; }"
                   "\n}\n", &error) != 0);
    CHECK_STR(error.function, "ic::_init");
    CHECK_STR(error.file, "ic.cb");
    CHECK_INT(error.line, 5);
    CHECK_INT(error.column, 15);
    CHECK(macro_exists(e, "ic::f") == 0);
    CHECK(macro_variable(e, "ic::x") == NULL);

    /* _final runs when the module is unloaded; a module without _final is
     * unloaded without a call. */
    macro_engine_free(e);
    e = new_engine();
    macro_set_loader(e, test_loader, NULL);
    log_reset(e);
    CHECK(load(e, "fa.cb", "void _init() { message(\"init fa\"); }"
               " void _final() { message(\"final fa\"); }") == 0);
    CHECK(load(e, "fb.cb", "int x;") == 0);
    CHECK_STR(sink_log, "init fa;");
    CHECK(macro_unload(e, "fb") == 0);
    CHECK_STR(sink_log, "init fa;");
    CHECK(macro_unload(e, "fa") == 0);
    CHECK_STR(sink_log, "init fa;final fa;");
    CHECK(macro_unload(e, "fa") != 0);
    CHECK_STR(sink_log, "init fa;final fa;");

    /* Loading a file again unloads the old module with its _final first. */
    log_reset(e);
    CHECK(load(e, "fc.cb", "void _init() { message(\"init 1\"); }"
               " void _final() { message(\"final 1\"); }") == 0);
    CHECK(load(e, "fc.cb", "void _init() { message(\"init 2\"); }"
               " void _final() { message(\"final 2\"); }") == 0);
    CHECK_STR(sink_log, "init 1;final 1;init 2;");

    /* _final may use the other modules which are still loaded; an error in
     * it is an error message, and the module is unloaded all the same. */
    log_reset(e);
    CHECK(load(e, "fd.cb", "int n = 3; void _final() { 1 / 0; }") == 0);
    CHECK(macro_unload(e, "fd") == 0);
    CHECK_INT(sink_flag_errors, 1);
    CHECK(strstr(sink_log, "fd.cb:1:") != NULL);
    CHECK(strstr(sink_log, "division by zero (in fd::_final)") != NULL);
    CHECK(macro_exists(e, "fd::n") == 0);
    CHECK(macro_variable(e, "fd::n") == NULL);

    /* When the engine is freed, the modules still loaded get their _final
     * in the reverse order of loading. */
    macro_engine_free(e);
    e = new_engine();
    log_reset(e);
    CHECK(load(e, "g1.cb", "void _init() { message(\"i1\"); }"
               " void _final() { message(\"f1\"); }") == 0);
    CHECK(load(e, "g2.cb", "void _init() { message(\"i2\"); }") == 0);
    CHECK(load(e, "g3.cb", "void _init() { message(\"i3\"); }"
               " void _final() { message(\"f3\"); }") == 0);
    CHECK(load(e, "g4.cb", "void _final() { message(\"f4\"); }") == 0);
    CHECK_STR(sink_log, "i1;i2;i3;");
    CHECK(macro_unload(e, "g3") == 0);
    CHECK_STR(sink_log, "i1;i2;i3;f3;");
    macro_engine_free(e);
    CHECK_STR(sink_log, "i1;i2;i3;f3;f4;f1;");

    /* The order with includes: an included module is loaded and initialized
     * first, and finalized last. */
    e = new_engine();
    macro_set_loader(e, test_loader, NULL);
    log_reset(e);
    CHECK(macro_load_file(e, "ord_b.cb", &error) == 0);
    CHECK_STR(sink_log, "init a;init b;");
    CHECK(macro_unload(e, "ord_a") == 0);
    CHECK_STR(sink_log, "init a;init b;final a;");
    CHECK(macro_load_file(e, "ord_a.cb", &error) == 0);
    macro_engine_free(e);
    CHECK_STR(sink_log, "init a;init b;final a;init a;final a;final b;");

    /* When the _init of the including module fails, the modules which it
     * included and which ran their _init are unloaded with their _final,
     * and the module whose _init failed gets none. */
    e = new_engine();
    macro_set_loader(e, test_loader, NULL);
    log_reset(e);
    CHECK(macro_load_file(e, "ord_c.cb", &error) != 0);
    CHECK_STR(sink_log, "init a;init b;init c;final b;final a;");
    CHECK(strstr(error.message, "cannot be applied") != NULL);
    CHECK_STR(error.function, "ord_c::_init");
    CHECK(macro_exists(e, "ord_a::_init") == 0);
    CHECK(macro_unload(e, "ord_a") != 0);
    CHECK(macro_unload(e, "ord_b") != 0);
    CHECK(macro_unload(e, "ord_c") != 0);
    macro_engine_free(e);
    CHECK_STR(sink_log, "init a;init b;init c;final b;final a;");
}


/* Modules: events and key assignments take full names. */

static void
test_events_and_keys(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;
    size_t i;

    /* Events run the registered macros, newest first. */
    CHECK(load(e, "ev.cb", "string log; void a() { log += \"a\"; }"
               " void b() { log += \"b\"; }"
               " void c(int n) { log += \"c\"; }"
               " static void s() { log += \"s\"; }"
               " void _init() { register_macro(2, \"ev::s\"); }") == 0);
    CHECK_INT(run_int(e, "int t() { register_macro(3, \"ev::a\");"
                      " register_macro(3, \"ev::b\"); register_macro(3,"
                      " \"ev::a\"); register_macro(4, \"ev::c 5\");"
                      " return 1; }"), 1);
    CHECK(macro_fire_event(e, 3, &error) == 0);
    CHECK_STR(macro_variable(e, "ev::log")->s, "ba");
    CHECK(macro_fire_event(e, 4, &error) == 0);
    CHECK_STR(macro_variable(e, "ev::log")->s, "bac");
    CHECK(macro_fire_event(e, 5, &error) == 0);
    CHECK_STR(macro_variable(e, "ev::log")->s, "bac");
    CHECK_INT(run_int(e, "int t() { unregister_macro(3, \"ev::b\");"
                      " call_registered_macro(3); return 1; }"), 1);
    CHECK_STR(macro_variable(e, "ev::log")->s, "baca");
    CHECK(macro_fire_event(e, MACRO_EVENTS, &error) != 0);
    CHECK(macro_fire_event(e, -1, &error) != 0);
    expect_error(e, "int t() { register_macro(8, \"ev::a\"); return 1; }",
                 "event 8 is not from 0 to 7", 1, 11, "t");
    expect_error(e, "int t() { call_registered_macro(-1); return 1; }",
                 "event -1", 1, 11, "t");

    /* An event of a static macro, registered by its module, works; from
     * another module it does not. */
    CHECK(macro_fire_event(e, 2, &error) == 0);
    CHECK_STR(macro_variable(e, "ev::log")->s, "bacas");
    CHECK_INT(run_int(e, "int t() { register_macro(1, \"ev::s\"); return 1; }"),
              1);
    CHECK(macro_fire_event(e, 1, &error) != 0);
    CHECK(strstr(error.message, "macro 'ev::s' is static") != NULL);

    /* A command in an event is named in full. */
    CHECK_INT(run_int(e, "int t() { register_macro(6, \"nosuchmacro\");"
                      " return 1; }"), 1);
    CHECK(macro_fire_event(e, 6, &error) != 0);
    CHECK(strstr(error.message, "'nosuchmacro' is not a primitive") != NULL);
    CHECK_INT(run_int(e, "int t() { register_macro(5, \"a\"); return 1; }"), 1);
    CHECK(macro_fire_event(e, 5, &error) != 0);
    CHECK(strstr(error.message, "module 'ev' has it, write ev::a") != NULL);
    CHECK_INT(run_int(e, "int t() { register_macro(0, \"nosuch::m\");"
                      " return 1; }"), 1);
    CHECK(macro_fire_event(e, 0, &error) != 0);
    CHECK(strstr(error.message, "module 'nosuch' is not loaded") != NULL);
    for (i = 0; i < 70; i++) {
        char source[100];

        snprintf(source, sizeof source,
                 "int t() { register_macro(7, \"m::m%d\"); return 1; }",
                 conv_uint_to_int(i));
        if (i < 64) {
            CHECK_INT(run_int(e, source), 1);
        } else {
            expect_error(e, source, "cannot register the macro", 1, 11,
                         "t");
        }
    }

    /* Keys: the command is a primitive by its name or a macro by its full
     * name, and it runs as the module which assigned it. */
    CHECK_INT(run_int(e, "int t() { assign_to_key(\"<Alt-F10>\","
                      " \"ev::a\"); assign_to_key(\"<F5>\", \"up\");"
                      " assign_to_key(\"<F5>\", \"down\"); return 1; }"), 1);
    CHECK_STR(macro_key_command(e, "<Alt-F10>"), "ev::a");
    CHECK_STR(macro_key_command(e, "<F5>"), "down");
    CHECK(macro_key_command(e, "<F6>") == NULL);
    CHECK(macro_key_command(e, "<alt-f10>") == NULL);
    CHECK(macro_key_execute(e, "<Alt-F10>", &result, &error) == 0);
    CHECK_STR(macro_variable(e, "ev::log")->s, "bacasa");
    CHECK(macro_key_execute(e, "<F6>", &result, &error) != 0);
    CHECK(strstr(error.message, "key '<F6>' has no command") != NULL);
    CHECK(macro_key_execute(e, "<F5>", &result, &error) != 0);
    CHECK(load(e, "keyed.cb", "static void mine() { message(\"mine\"); }"
               " void _init() { assign_to_key(\"<F7>\", \"keyed::mine\"); }"
               " void other() { assign_to_key(\"<F8>\", \"ev::s\"); }") == 0);
    macro_message_clear(e);
    CHECK(macro_key_execute(e, "<F7>", &result, &error) == 0);
    CHECK_STR(macro_message_text(e, 0, NULL), "mine");
    CHECK(macro_execute(e, "keyed::mine", &result, &error) != 0);
    CHECK(macro_call(e, "keyed::other", NULL, 0, NULL, &error) == 0);
    CHECK(macro_key_execute(e, "<F8>", &result, &error) != 0);
    CHECK(strstr(error.message, "macro 'ev::s' is static") != NULL);

    /* The module of a key is gone: the command is not found. */
    CHECK(macro_unload(e, "keyed") == 0);
    CHECK(macro_key_execute(e, "<F7>", &result, &error) != 0);
    CHECK(strstr(error.message, "module 'keyed' has no macro 'mine'") != NULL ||
          strstr(error.message, "is not loaded") != NULL);
    macro_engine_free(e);
}


static void
test_macros(void)
{
    struct macro_engine *e = new_engine();
    struct macro_value result;
    struct macro_error error;
    char out[100];

    /* A name which a module defines twice, and the same name in two modules
     * (a macro is named by its module). */
    CHECK(load(e, "a.cb", "int base(int x) { return x + 1; }") == 0);
    CHECK(load(e, "b.cb", "int base(int x) { return x + 2; }") == 0);
    CHECK(macro_exists(e, "a::base"));
    CHECK(macro_exists(e, "b::base"));
    CHECK_INT(run_int(e, "int t() { return a::base(1) * 10 + b::base(1); }"),
              23);
    CHECK(load_fails(e, "c.cb", "int x() { return 1; } int x() { return 2; }")
          != 0);

    /* There is no replacement: the word is an ordinary name. */
    CHECK(load_fails(e, "d.cb", "replacement int base(int x) { return 1; }")
          != 0);

    /* Loading a file again replaces its module. */
    CHECK(load(e, "b.cb", "int base(int x) { return x + 3; }") == 0);
    CHECK_INT(run_int(e, "int t() { return b::base(1); }"), 4);

    /* The primitive execute_macro takes a command string with arguments. */
    CHECK(load(e, "x.cb", "int addtwo(int a, int b) { return a + b; }"
               " string greet(string who, int n) { return \"hi \" + who;"
               " } void setarg(int a) { put_parm(0, 7); }"
               " int count(...) { int i = 0; int v; while (get_parm(i, v))"
               " { i++; } return i; }") == 0);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::addtwo 40 2\");"
                      " }"), 42);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::addtwo\", 5,"
                      " 6); }"), 11);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::addtwo 1 -2\");"
                      " }"), -1);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::addtwo 0x10 "
                      "1\"); }"), 17);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::addtwo "
                      "0xFFFFFFFFFFFFFFFF 3\"); }"), 2);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::addtwo "
                      "9223372036854775807 0\"); }"), 9223372036854775807L);
    CHECK_INT(run_int(e, "int t() { return execute_macro(\"x::count  7 1 "
                      "0x10 \"); }"), 3);
    run_string(e, "string t() { return execute_macro(\"x::greet \\\"bob x\\\" "
               "1\"); }", out, sizeof out);
    CHECK_STR(out, "hi bob x");
    run_string(e, "string t() { return execute_macro(\"x::greet bob 1\"); }",
               out, sizeof out);
    CHECK_STR(out, "hi bob");
    run_string(e, "string t() { return execute_macro(\"x::greet "
               "\\\"a\\\\tb\\\\n\\\" 2\"); }", out, sizeof out);
    CHECK_STR(out, "hi a\tb\n");
    run_string(e, "string t() { return execute_macro(\"x::greet "
               "\\\"q\\\\\\\"r\\\" 3\"); }", out, sizeof out);
    CHECK_STR(out, "hi q\"r");
    CHECK_INT(run_int(e, "int t() { int x = 0; execute_macro(\"x::setarg\", x);"
                      " return x; }"), 7);
    expect_error(e, "int t() { return execute_macro(\"nosuch 1\"); }",
                 "'nosuch' is not a primitive", 1, 18, "t");
    expect_error(e, "int t() { return execute_macro(\"x::nosuch 1\"); }",
                 "module 'x' has no macro 'nosuch'", 1, 18, "t");
    expect_error(e, "int t() { return execute_macro(\"   \"); }",
                 "command is empty", 1, 18, "t");
    expect_error(e, "int t() { return execute_macro(\"x::greet \\\"x\"); }",
                 "unterminated string in command", 1, 18, "t");
    expect_error(e, "int t() { return execute_macro(\"x::greet bob\"); }",
                 "too few arguments for 'x::greet'", 1, 18, "t");
    CHECK(macro_execute(e, "x::addtwo 3 4", &result, &error) == 0);
    CHECK_INT(result.i, 7);
    CHECK(macro_execute(e, "x::addtwo 3", &result, &error) != 0);
    CHECK(strstr(error.message, "too few arguments for 'x::addtwo'") != NULL);
    CHECK(macro_execute(e, "x::addtwo 3 4", NULL, &error) == 0);
    macro_value_clear(&result);

    /* The primitive first_time is true once for each macro. */
    CHECK(load(e, "f.cb", "int ft() { if (first_time()) { return 1; }"
               " return 0; } bool ft2() { return first_time(); }") == 0);
    CHECK_INT(run_int(e, "int t() { return f::ft() * 100 + f::ft() * 10 +"
                      " f::ft(); }"), 100);
    CHECK_INT(run_int(e, "int t() { return bool_to_int(f::ft2()) * 10 + "
                      "bool_to_int(f::ft2()); }"), 10);
    macro_engine_free(e);
}


/* Limits. */

static void
test_limits(void)
{
    struct macro_engine *e = new_engine();
    struct macro_limits limits;
    struct macro_value result;
    struct macro_error error;
    int i;

    /* Recursion: the default is 100 frames. */
    expect_error(e, "int f(int n) { return f(n + 1); } int t() { return f(0); "
                 "}", "calls nested more than 100 deep", 1, 23, "f");
    expect_error(e, "int t() { return t(); }", "calls nested more than 100",
                 1, 18, "t");

    macro_limits_default(&limits);
    limits.max_depth = 10;
    macro_set_limits(e, &limits);
    CHECK_INT(run_int(e, "int d(int n) { if (n == 0) { return 0; }"
                      " return 1 + d(n - 1); } int t() { return d(8); }"), 8);
    expect_error(e, "int d(int n) { if (n == 0) { return 0; }"
                 " return 1 + d(n - 1); } int t() { return d(9); }",
                 "calls nested more than 10 deep", 1, 53, "d");

    /* The worst case for the C stack: calls nested to the limit, each with
     * an expression nested almost to the limit of the parser. */
    {
        char source[2000];
        int k;

        macro_limits_default(&limits);
        macro_set_limits(e, &limits);
        snprintf(source, sizeof source, "int f(int n) { if (n == 0) "
                 "{ return 0; } return ");
        for (k = 0; k < 45; k++) {
            strcat(source, "(1 + ");
        }
        strcat(source, "f(n - 1)");
        for (k = 0; k < 45; k++) {
            strcat(source, ")");
        }
        strcat(source, "; } int t() { return f(98); }");
        CHECK_INT(run_int(e, source), 98 * 45);
    }

    /* Runaway loops stop with an error, and the engine goes on.  The limit
     * of steps is the one which the default was before the redesign (the
     * default is 100 million steps and ten seconds, which a slow build
     * reaches at the clock first). */
    macro_limits_default(&limits);
    limits.max_steps = 1000000;
    macro_set_limits(e, &limits);
    expect_error(e, "void t() { while (1) { } }", "steps", 1, 0, "t");
    expect_error(e, "void t() { loop { } }", "steps", 1, 0, "t");
    expect_error(e, "void t() { loop { int i; i++; } }", "steps", 1, 0, "t");
    expect_error(e, "void t() { do { } while (1); }", "steps", 1, 0, "t");
    expect_error(e, "void t() { int i; while (1) { i++; } }", "steps", 1, 0,
                 "t");
    expect_error(e, "void t() { while (1) { switch (1) { case 2: break; } }"
                 " }", "steps", 1, 0, "t");
    CHECK_INT(run_int(e, "int t() { return 5; }"), 5);

    limits.max_steps = 3000;
    macro_set_limits(e, &limits);
    CHECK(load(e, "s.cb", "int spin(int n) { int i = 0; while (i < n)"
               " { i++; } return i; }") == 0);
    for (i = 0; i < 6; i++) {
        struct macro_value arg;

        memset(&arg, 0, sizeof arg);
        macro_value_set_int(&arg, 100);
        memset(&result, 0, sizeof result);
        CHECK(macro_call(e, "s::spin", &arg, 1, &result, &error) == 0);
        CHECK_INT(result.i, 100);
        macro_value_clear(&result);
        macro_value_clear(&arg);
    }
    {
        struct macro_value arg;

        memset(&arg, 0, sizeof arg);
        macro_value_set_int(&arg, 1000);
        CHECK(macro_call(e, "s::spin", &arg, 1, &result, &error) != 0);
        CHECK(strstr(error.message, "more than 3000 steps") != NULL);
        macro_value_clear(&arg);
    }
    macro_limits_default(&limits);
    macro_set_limits(e, &limits);
    CHECK(limits.max_source == 16777216);
    CHECK(limits.max_string == 16777216);

    /* Strings, lists and sources have limits too. */
    limits.max_string = 20;
    limits.max_list = 5;
    limits.max_source = 100;
    macro_set_limits(e, &limits);
    CHECK_INT(run_int(e, "int t() { string s = \"0123456789\";"
                      " return strlen(s + s); }"), 20);
    expect_error(e, "int t() { string s = \"0123456789\"; s += s; s += \"x\";"
                 " return 1; }", "string longer than 20", 1, 46, "t");
    expect_error(e, "int t() { return strlen(\"012345678901234567890\"); }",
                 "string constant longer than 20", 1, 25, NULL);
    expect_error(e, "int t() { string s; sprintf(s, \"%30d\", 1); return 1; }",
                 "format width is too big", 1, 21, "t");
    expect_error(e, "int t() { string s; sprintf(s, \"%20d%d\", 1, 2);"
                 " return 1; }", "string longer than 20", 1, 21, "t");
    CHECK_INT(run_int(e, "int t() { return list_count([1, 2, 3, 4, 5]); }"), 5);
    expect_error(e, "int t() { return list_count([1, 2, 3, 4, 5, 6]); }",
                 "list longer than 5", 1, 45, "t");
    expect_error(e, "int t() { list l = [1, 2, 3]; l += [4, 5, 6]; return 1; }",
                 "list longer than 5", 1, 33, "t");
    expect_error(e, "int t() { list l = [1, 2, 3, 4, 5]; list_append(l, 6);"
                 " return 1; }", "list longer than 5", 1, 37, "t");
    {
        char big[200];

        memset(big, ' ', sizeof big);
        memcpy(big, "int t() { return 1; }", 21);
        big[150] = '\0';
        CHECK(macro_load_string(e, "big.cb", big, strlen(big), &error) != 0);
        CHECK(strstr(error.message, "longer than 100 bytes") != NULL);
    }
    macro_limits_default(&limits);
    macro_set_limits(e, &limits);

    /* Too many variables. */
    limits.max_locals = 3;
    macro_set_limits(e, &limits);
    expect_error(e, "int t() { int a; int b; int c; int d; return 1; }",
                 "more than 3 variables", 1, 36, NULL);
    CHECK_INT(run_int(e, "int t() { int a; int b; int c; return 1; }"), 1);
    macro_engine_free(e);
}


/* The registry of primitives. */

static int
prim_add3(struct macro_call *call)
{
    return macro_return_int(call, macro_arg_int(call, 0) +
                            macro_arg_int(call, 1) + macro_arg_int(call, 2));
}


static int
prim_setpair(struct macro_call *call)
{
    if (macro_out_int(call, 0, 11) != 0) {
        return 1;
    }
    return macro_out_string(call, 1, "eleven");
}


static int
prim_fails(struct macro_call *call)
{
    return macro_fail(call, "this one fails with %" PRId64,
                      macro_arg_int(call, 0));
}


static int
prim_silent_fail(struct macro_call *call)
{
    return call == NULL ? 0 : 1;
}


static int
prim_count_args(struct macro_call *call)
{
    return macro_return_int(call, conv_i64(macro_call_count(call)) * 10 +
                            macro_arg_present(call, 1));
}


static int
prim_userdata(struct macro_call *call)
{
    int *counter = macro_call_user(call);

    (*counter)++;
    return macro_return_int(call, *counter);
}


static void
test_registry(void)
{
    struct macro_engine *e = new_engine();
    static const struct macro_primitive table[] = {
        { "add3", "iii", prim_add3 },
        { "setpair", "IS", prim_setpair },
        { "fails", "i", prim_fails },
        { "silent_fail", "", prim_silent_fail },
        { "count_args", "*", prim_count_args },
        { "userdata", "", prim_userdata }
    };
    static const struct macro_primitive clash[] = {
        { "fresh_name", "", prim_userdata },
        { "add3", "iii", prim_add3 }
    };
    static const struct macro_primitive twice[] = {
        { "dup_a", "", prim_userdata },
        { "dup_a", "", prim_userdata }
    };
    static const struct macro_primitive no_function[] = {
        { "nofn", "", NULL }
    };
    int counter = 100;

    CHECK(macro_register_primitives(e, table, 6) == 0);
    macro_set_user(e, &counter);
    CHECK(macro_exists(e, "add3"));
    CHECK_INT(run_int(e, "int t() { return add3(1, 2, 3); }"), 6);
    CHECK_INT(run_int(e, "int t() { return userdata() + userdata(); }"), 203);
    CHECK_INT(counter, 102);

    /* A name which exists is an error, and nothing is registered. */
    CHECK(macro_register_primitives(e, clash, 2) != 0);
    CHECK(macro_exists(e, "fresh_name") == 0);
    CHECK(macro_register_primitives(e, twice, 2) != 0);
    CHECK(macro_exists(e, "dup_a") == 0);
    CHECK(macro_register_primitives(e, no_function, 1) != 0);
    CHECK(macro_lib_register(e) != 0);

    /* Out arguments set variables; every one must be given. */
    CHECK_INT(run_int(e, "int t() { int n; string s; setpair(n, s);"
                      " return n * 100 + strlen(s); }"), 1106);
    CHECK_INT(run_int(e, "int t() { int n = 4; string s; setpair(n, s);"
                      " return n; }"), 11);
    CHECK_INT(run_int(e, "int gn; int t() { string s; setpair(gn, s);"
                      " return gn; }"), 11);
    CHECK_INT(run_int(e, "int gn; int t() { string s; setpair(t::gn, s);"
                      " return gn; }"), 11);
    expect_error(e, "int t() { int n = 4; setpair(n); return n; }",
                 "too few arguments for 'setpair': argument 2 is required", 1,
                 22, "t");
    expect_error(e, "int t() { int n = 4; setpair(); return n; }",
                 "too few arguments for 'setpair': argument 1 is required", 1,
                 22, "t");
    expect_error(e, "int t() { int n = 4; setpair(, ); return n; }",
                 "expected an expression before ','", 1, 30, NULL);
    expect_error(e, "int t() { string s; setpair(NULL, s); return 1; }",
                 "'NULL' is not declared", 1, 29, NULL);

    /* The engine checks the arguments before calling. */
    expect_error(e, "int t() { return add3(1, 2); }",
                 "too few arguments for 'add3': argument 3 is required", 1,
                 18, "t");
    expect_error(e, "int t() { return add3(1, , 3); }",
                 "expected an expression before ','", 1, 26, NULL);
    expect_error(e, "int t() { return add3(1, 2, 3, 4); }",
                 "too many arguments for 'add3': it takes 3", 1, 18, "t");
    expect_error(e, "int t() { return add3(1, \"2\", 3); }",
                 "argument 2 of 'add3' must be int, not string", 1, 18, "t");
    expect_error(e, "int t() { return setpair(5, 6); }",
                 "argument 1 of 'setpair' must be a variable", 1, 18, "t");
    expect_error(e, "int t() { string s; string u; setpair(s, u); return 1; }",
                 "argument 1 of 'setpair' must be a variable of type int", 1,
                 31, "t");
    expect_error(e, "int t() { int n; int m; setpair(n, m); return 1; }",
                 "argument 2 of 'setpair' must be a variable of type string",
                 1, 25, "t");
    expect_error(e, "void v() { } int t() { return add3(v(), 1, 1); }",
                 "argument 1 of 'add3' must be int, not void", 1, 31, "t");
    expect_error(e, "int t() { return fails(7); }", "this one fails with 7", 1,
                 18, "t");
    expect_error(e, "int t() { return silent_fail(); }",
                 "'silent_fail' failed", 1, 18, "t");
    CHECK_INT(run_int(e, "int t() { return count_args(); }"), 0);
    CHECK_INT(run_int(e, "int t() { return count_args(1, 2); }"), 21);
    CHECK_INT(run_int(e, "int t() { return count_args(1, \"a\", [3]); }"), 31);
    expect_error(e, "int t() { return count_args(1, ); }",
                 "expected an expression before ')'", 1, 32, NULL);
    expect_error(e, "void v() { } int t() { return count_args(1, v()); }",
                 "argument 2 of 'count_args' has no value", 1, 31, "t");

    /* A primitive is a macro too: a command string reaches it. */
    CHECK(macro_execute(e, "add3 1 2 3", NULL, NULL) == 0);
    CHECK(macro_execute(e, "::add3 1 2 3", NULL, NULL) == 0);
    CHECK(macro_execute(e, "add3 1 2", NULL, NULL) != 0);

    /* The description of the arguments has the letters i s l v I S L V and
     * perhaps a star at the end; there is no mark for an optional one. */
    {
        static const char *const bad_specs[] = {
            "~i", "i~i", "x", "ii*i", "*i", "i ", "I~S", "**", "i*s"
        };
        static const char *const good_specs[] = {
            "", "i", "iisl", "ISLV", "v*", "*", "sS*"
        };
        size_t k;

        for (k = 0; k < sizeof bad_specs / sizeof bad_specs[0]; k++) {
            struct macro_primitive one[1];

            one[0].name = "spec_check";
            one[0].args = bad_specs[k];
            one[0].function = prim_userdata;
            CHECK(macro_register_primitives(e, one, 1) != 0);
            CHECK(macro_exists(e, "spec_check") == 0);
        }
        for (k = 0; k < sizeof good_specs / sizeof good_specs[0]; k++) {
            struct macro_primitive one[1];
            char name[40];

            snprintf(name, sizeof name, "spec_ok_%d", conv_uint_to_int(k));
            one[0].name = name;
            one[0].args = good_specs[k];
            one[0].function = prim_userdata;
            CHECK(macro_register_primitives(e, one, 1) == 0);
            CHECK(macro_exists(e, name));
        }
    }

    /* A name of a primitive has no double colon; a primitive is one name of
     * the global scope. */
    {
        static const struct macro_primitive scoped[] = {
            { "mod::name", "", prim_userdata }
        };

        CHECK(macro_register_primitives(e, scoped, 1) != 0);
    }
    macro_engine_free(e);
}


/* Messages. */

static int sink_calls = 0;
static int sink_errors = 0;
static char sink_last[200];


static void
test_sink(void *context, int is_error, const char *text)
{
    LMSB_UNUSED(context);
    sink_calls++;
    sink_errors += is_error;
    snprintf(sink_last, sizeof sink_last, "%s", text);
}


static void
test_messages(void)
{
    struct macro_engine *e = new_engine();
    int is_error = -1;

    CHECK_INT(run_int(e, "int t() { message(\"%d items\", 3); error(\"bad %s\","
                      " \"thing\"); message(\"plain\"); return 1; }"), 1);
    CHECK_INT(macro_message_count(e), 3);
    CHECK_STR(macro_message_text(e, 0, &is_error), "3 items");
    CHECK_INT(is_error, 0);
    CHECK_STR(macro_message_text(e, 1, &is_error), "bad thing");
    CHECK_INT(is_error, 1);
    CHECK_STR(macro_message_text(e, 2, NULL), "plain");
    CHECK(macro_message_text(e, 3, NULL) == NULL);
    macro_message_clear(e);
    CHECK_INT(macro_message_count(e), 0);

    /* A sink sees the same messages. */
    macro_set_message_sink(e, test_sink, NULL);
    CHECK_INT(run_int(e, "int t() { message(\"a%%\"); error(\"b\");"
                      " return 1; }"), 1);
    CHECK_INT(sink_calls, 2);
    CHECK_INT(sink_errors, 1);
    CHECK_STR(sink_last, "b");
    CHECK_STR(macro_message_text(e, 0, NULL), "a%");

    /* The capture keeps the last 256. */
    CHECK_INT(run_int(e, "int t() { int i = 0; while (i < 300)"
                      " { message(\"m%d\", i); i++; } return 1; }"), 1);
    CHECK_INT(macro_message_count(e), 256);
    CHECK_STR(macro_message_text(e, 0, NULL), "m44");
    CHECK_STR(macro_message_text(e, 255, NULL), "m299");

    /* A message with the wrong arguments is an error of the macro. */
    expect_error(e, "int t() { message(\"%d\", \"x\"); return 1; }",
                 "%d needs an int", 1, 11, "t");
    expect_error(e, "int t() { message(5); return 1; }",
                 "argument 1 of 'message' must be string, not int", 1, 11,
                 "t");
    macro_engine_free(e);
}


/* Primitives on a real buffer. */

struct fixture {
    struct macro_engine *engine;
    struct buffer *buffer;
    struct view view;
    struct macro_editor editor;
};


static void
fixture_init(struct fixture *fx, const char *text)
{
    fx->engine = new_engine();
    fx->buffer = buffer_new();
    CHECK(fx->buffer != NULL);
    CHECK(buffer_load_bytes(fx->buffer, text, strlen(text)) == 0);
    view_init(&fx->view, fx->buffer, 40, 10);
    macro_editor_init(&fx->editor, &fx->view);
    CHECK(macro_edit_register(fx->engine, &fx->editor) == 0);
}


static void
fixture_done(struct fixture *fx)
{
    macro_engine_free(fx->engine);
    buffer_free(fx->buffer);
}


/* The text of the buffer. */
static char *
text_of(const struct fixture *fx)
{
    size_t length;
    char *bytes = buffer_to_bytes(fx->buffer, &length);
    char *text = malloc(length + 1);

    CHECK(bytes != NULL && text != NULL);
    memcpy(text, bytes, length);
    text[length] = '\0';
    free(bytes);
    return text;
}


#define CHECK_TEXT_OF(fx, expected)                                       \
    do {                                                                  \
        char *text_ = text_of(fx);                                        \
                                                                          \
        CHECK_STR(text_, (expected));                                     \
        free(text_);                                                      \
    } while (0)


static int64_t
fx_int(struct fixture *fx, const char *body)
{
    char source[600];

    snprintf(source, sizeof source, "int t() { %s }", body);
    return run_int(fx->engine, source);
}


static int
fx_bool(struct fixture *fx, const char *body)
{
    char source[600];

    snprintf(source, sizeof source, "bool t() { %s }", body);
    return run_bool(fx->engine, source);
}


static void
test_move_primitives(void)
{
    struct fixture fx;

    fixture_init(&fx, "abc\ndef\n\tx\n");

    /* Positions count from one. */
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l * 100 + c;"),
              101);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l;"), 1);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return c;"), 1);
    CHECK_INT(fx_int(&fx, "move_abs(2, 3); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 203);
    CHECK_INT(fx.view.line, 1);
    CHECK_INT(fx.view.column, 2);
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); return 0;"), 0);
    CHECK_INT(fx.view.line * 10 + fx.view.column, 0);

    /* Every argument is required, and a number which is not a position
     * is the nearest one. */
    fx_int(&fx, "move_abs(3, 2); return 0;");
    CHECK_INT(fx_int(&fx, "move_abs(3, 1); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 301);
    CHECK_INT(fx_int(&fx, "move_abs(2, 1); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 201);

    /* A line past the end goes to the last line; below one goes to one. */
    CHECK_INT(fx_int(&fx, "move_abs(99, 1); int l, c; inq_position(l, c);"
                     " return l;"), 4);
    CHECK_INT(fx_int(&fx, "move_abs(0, 0); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 101);
    CHECK_INT(fx_int(&fx, "move_abs(-5, -5); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 101);

    /* The moves up, down, left and right tell whether they moved. */
    CHECK_BOOL(fx_bool(&fx, "return up();"), false);
    CHECK_BOOL(fx_bool(&fx, "return left();"), false);
    CHECK_INT(fx_int(&fx, "return bool_to_int(down()) * 100 +"
                     " bool_to_int(down()) * 10 + bool_to_int(down());"),
              111);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l;"), 4);
    CHECK_BOOL(fx_bool(&fx, "return down();"), false);
    CHECK_BOOL(fx_bool(&fx, "return down();"), false);
    CHECK_INT(fx_int(&fx, "return bool_to_int(up()) + bool_to_int(up()) +"
                     " bool_to_int(up()) + bool_to_int(up());"), 3);
    CHECK_INT(fx_int(&fx, "return bool_to_int(right()) * 10 +"
                     " bool_to_int(right());"), 11);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return c;"), 3);
    CHECK_INT(fx_int(&fx, "return bool_to_int(left()) * 10 +"
                     " bool_to_int(left()) + bool_to_int(left());"), 11);
    CHECK_INT(fx_int(&fx, "if (down()) { return 7; } return 8;"), 7);

    /* The wanted column is kept by up and down, as the cursor module does. */
    fx_int(&fx, "move_abs(1, 3); return 0;");
    CHECK_INT(fx_int(&fx, "down(); down(); int l, c; inq_position(l, c);"
                     " return c;"), 3);

    /* Line ends; a tab is as wide as the tab stop says. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); end_of_line(); int l, c;"
                     " inq_position(l, c); return c;"), 4);
    CHECK_INT(fx_int(&fx, "move_abs(3, 1); end_of_line(); int l, c;"
                     " inq_position(l, c); return c;"), 10);
    CHECK_INT(fx_int(&fx, "beginning_of_line(); int l, c; inq_position(l, c);"
                     " return c;"), 1);
    CHECK_INT(fx_int(&fx, "move_abs(2, 4); beginning_of_line();"
                     " end_of_line(); int l, c; inq_position(l, c);"
                     " return c;"), 4);
    CHECK_INT(fx_int(&fx, "move_abs(3, 2); int l, c; inq_position(l, c);"
                     " return c;"), 2);

    /* Buffer ends and jumps. */
    CHECK_INT(fx_int(&fx, "top_of_buffer(); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 101);
    CHECK_INT(fx_int(&fx, "end_of_buffer(); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 310);
    CHECK_INT(fx_int(&fx, "goto_line(2); int l, c; inq_position(l, c);"
                     " return l;"), 2);
    CHECK_INT(fx_int(&fx, "goto_line(99); int l, c; inq_position(l, c);"
                     " return l;"), 4);
    CHECK_INT(fx_int(&fx, "goto_line(1); int l, c; inq_position(l, c);"
                     " return l;"), 1);

    /* Relative moves. */
    fx_int(&fx, "move_abs(2, 2); return 0;");
    CHECK_INT(fx_int(&fx, "move_rel(1, 1); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 303);
    CHECK_INT(fx_int(&fx, "move_rel(-1, -1); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 202);
    CHECK_INT(fx_int(&fx, "move_rel(-50, -50); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 101);
    CHECK_INT(fx_int(&fx, "move_rel(0, 2); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 103);
    CHECK_INT(fx_int(&fx, "move_rel(1, 0); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 203);

    /* Types are checked. */
    expect_error(fx.engine, "int t() { move_abs(\"a\"); return 1; }",
                 "argument 1 of 'move_abs' must be int, not string", 1, 11,
                 "t");
    expect_error(fx.engine, "int t() { inq_position(5); return 1; }",
                 "argument 1 of 'inq_position' must be a variable", 1, 11,
                 "t");
    expect_error(fx.engine, "int t() { string s; inq_position(s); return 1; }",
                 "argument 1 of 'inq_position' must be a variable of type int",
                 1, 21, "t");
    expect_error(fx.engine, "int t() { up(1); return 1; }",
                 "too many arguments for 'up'", 1, 11, "t");
    fixture_done(&fx);
}


static void
test_window_primitives(void)
{
    struct fixture fx;
    char text[60 * 8 + 1];
    size_t used = 0;
    int i;

    for (i = 1; i <= 60; i++) {
        used += conv_size(snprintf(text + used, sizeof text - used,
                                  "line %02d\n", i));
    }
    fixture_init(&fx, text);
    CHECK_BOOL(fx_bool(&fx, "return page_up();"), false);
    CHECK_BOOL(fx_bool(&fx, "return page_down();"), true);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l;"), 11);
    CHECK_INT(fx.view.top > 0, 1);
    CHECK_INT(fx_int(&fx, "move_abs(1, 3); top_of_window(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"),
              conv_uint_to_int(fx.view.top) * 100 + 100 + 3);
    CHECK_INT(fx_int(&fx, "end_of_window(); int l, c; inq_position(l, c);"
                     " return l;"), conv_uint_to_int(fx.view.top + 10));
    CHECK_BOOL(fx_bool(&fx, "return page_up();"), true);
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); int i; int n = 0;"
                     " i = 0; while (i < 20) { n += bool_to_int(page_down());"
                     " i++; }"
                     " return n;"), 6);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l;"), 61);
    CHECK_BOOL(fx_bool(&fx, "return page_down();"), false);
    fixture_done(&fx);
}


static void
test_edit_primitives(void)
{
    struct fixture fx;

    fixture_init(&fx, "abc\ndef\n");

    /* Insert formats like message, and puts the cursor after the text. */
    CHECK_INT(fx_int(&fx, "insert(\"X%dY\", 5); int l, c; inq_position(l, c);"
                     " return c;"), 4);
    CHECK_TEXT_OF(&fx, "X5Yabc\ndef\n");
    CHECK_INT(fx_int(&fx, "insert(\"100%%\"); return 1;"), 1);
    CHECK_TEXT_OF(&fx, "X5Y100%abc\ndef\n");
    CHECK_INT(fx_int(&fx, "insert(\"\"); return 1;"), 1);
    CHECK_BOOL(fx_bool(&fx, "return inq_modified();"), true);

    /* Text with a line end makes a new line. */
    fx_int(&fx, "top_of_buffer(); insert(\"A\\nB\"); return 0;");
    CHECK_TEXT_OF(&fx, "A\nBX5Y100%abc\ndef\n");
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l * 100 + c;"),
              202);

    /* The primitive delete_char deletes forward; at the end it joins. */
    fx_int(&fx, "move_abs(1, 1); delete_char(1); return 0;");
    CHECK_TEXT_OF(&fx, "\nBX5Y100%abc\ndef\n");
    fx_int(&fx, "delete_char(1); return 0;");
    CHECK_TEXT_OF(&fx, "BX5Y100%abc\ndef\n");
    fx_int(&fx, "delete_char(4); return 0;");
    CHECK_TEXT_OF(&fx, "100%abc\ndef\n");
    fx_int(&fx, "delete_char(0); return 0;");
    CHECK_TEXT_OF(&fx, "100%abc\ndef\n");
    fx_int(&fx, "end_of_line(); delete_char(1); return 0;");
    CHECK_TEXT_OF(&fx, "100%abcdef\n");

    /* The primitive backspace joins at the first column. */
    fx_int(&fx, "move_abs(1, 5); backspace(); return 0;");
    CHECK_TEXT_OF(&fx, "100abcdef\n");
    fx_int(&fx, "move_abs(1, 1); backspace(); return 0;");
    CHECK_TEXT_OF(&fx, "100abcdef\n");

    /* Deleting to the end keeps the line end; delete_line takes the line. */
    fx_int(&fx, "move_abs(1, 4); delete_to_eol(); return 0;");
    CHECK_TEXT_OF(&fx, "100\n");
    fx_int(&fx, "insert(\"\\nxx\\nyy\"); return 0;");
    CHECK_TEXT_OF(&fx, "100\nxx\nyy\n");
    fx_int(&fx, "move_abs(2, 2); delete_line(); return 0;");
    CHECK_TEXT_OF(&fx, "100\nyy\n");
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l * 100 + c;"),
              202);
    fx_int(&fx, "move_abs(1, 1); delete_to_eol(); return 0;");
    CHECK_TEXT_OF(&fx, "\nyy\n");

    /* Virtual space: text typed beyond the end of a line is padded. */
    fx_int(&fx, "move_abs(2, 6); insert(\"Z\"); return 0;");
    CHECK_INT(buffer_end_column(fx.buffer, 1), 6);
    {
        size_t length;
        const char *text = buffer_line_text(fx.buffer, 1, &length);

        CHECK(length >= 3);
        CHECK(text[length - 1] == 'Z');
        CHECK(memcmp(text, "yy", 2) == 0);
    }
    fx_int(&fx, "move_abs(1, 30); delete_to_eol(); delete_char(1); return 0;");
    CHECK_INT(buffer_line_count(fx.buffer), 2);
    fixture_done(&fx);

    /* The buffer without a final line end. */
    fixture_init(&fx, "one two");
    CHECK_INT(fx_int(&fx, "end_of_line(); int l, c; inq_position(l, c);"
                     " return c;"), 8);
    CHECK_BOOL(fx_bool(&fx, "return down();"), false);
    fx_int(&fx, "insert(\"!\"); return 0;");
    CHECK_TEXT_OF(&fx, "one two!");
    fixture_done(&fx);

    /* An empty buffer. */
    fixture_init(&fx, "");
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l * 100 + c;"),
              101);
    CHECK_BOOL(fx_bool(&fx, "return up() || down() || left();"), false);
    fx_int(&fx, "insert(\"hello\"); return 0;");
    CHECK_TEXT_OF(&fx, "hello");
    fx_int(&fx, "top_of_buffer(); delete_line(); return 0;");
    CHECK_INT(buffer_line_count(fx.buffer), 0);
    fixture_done(&fx);
}


static void
test_position_stack_and_read(void)
{
    struct fixture fx;

    fixture_init(&fx, "abc\ndef\nlast");
    CHECK_INT(fx_int(&fx, "move_abs(2, 2); save_position(); move_abs(1, 1);"
                     " restore_position(1); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 202);
    CHECK_INT(fx_int(&fx, "save_position(); move_abs(3, 3); save_position();"
                     " move_abs(1, 1); restore_position(1);"
                     " int l, c; inq_position(l, c); int a = l * 100 + c;"
                     " restore_position(1); inq_position(l, c);"
                     " return a * 10000 + l * 100 + c;"), 3030202);

    /* With zero the position is forgotten and the cursor stays. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); save_position(); move_abs(3, 2);"
                     " restore_position(0); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 302);
    macro_message_clear(fx.engine);
    CHECK_BOOL(fx_bool(&fx, "return restore_position(1);"), false);
    CHECK_INT(macro_message_count(fx.engine), 1);
    CHECK_STR(macro_message_text(fx.engine, 0, NULL),
              "restore_position: no saved position.");
    CHECK_INT(fx_int(&fx, "int i = 0; while (i < 64) { save_position(); i++; }"
                     " return 1;"), 1);
    expect_error(fx.engine, "int t() { save_position(); return 1; }",
                 "more than 64 positions", 1, 11, "t");
    CHECK_INT(fx_int(&fx, "int i = 0; while (i < 64)"
                     " { restore_position(0); i++; } return 1;"), 1);
    macro_message_clear(fx.engine);
    CHECK_INT(fx_int(&fx, "restore_position(1); return 1;"), 1);
    CHECK_INT(macro_message_count(fx.engine), 1);

    /* The primitive read gives the text from the cursor, with the line end. */
    fx_int(&fx, "move_abs(1, 2); return 0;");
    {
        char out[100];

        run_string(fx.engine, "string t() { return read(1000); }", out,
                   sizeof out);
        CHECK_STR(out, "bc\n");
        run_string(fx.engine, "string t() { return read(1); }", out,
                   sizeof out);
        CHECK_STR(out, "b");
        run_string(fx.engine, "string t() { return read(2); }", out,
                   sizeof out);
        CHECK_STR(out, "bc");
        run_string(fx.engine, "string t() { return read(3); }", out,
                   sizeof out);
        CHECK_STR(out, "bc\n");
        run_string(fx.engine, "string t() { return read(0); }", out,
                   sizeof out);
        CHECK_STR(out, "");
        fx_int(&fx, "move_abs(3, 1); return 0;");
        run_string(fx.engine, "string t() { return read(1000); }", out,
                   sizeof out);
        CHECK_STR(out, "last");
        fx_int(&fx, "move_abs(3, 10); return 0;");
        run_string(fx.engine, "string t() { return read(1000); }", out,
                   sizeof out);
        CHECK_STR(out, "");
    }
    fixture_done(&fx);

    fixture_init(&fx, "\txy\n");
    {
        char out[100];

        fx_int(&fx, "move_abs(1, 9); return 0;");
        run_string(fx.engine, "string t() { return read(1000); }", out,
                   sizeof out);
        CHECK_STR(out, "xy\n");
        fx_int(&fx, "move_abs(1, 1); return 0;");
        run_string(fx.engine, "string t() { return read(2); }", out,
                   sizeof out);
        CHECK_STR(out, "\tx");
    }
    fixture_done(&fx);
}


/* A macro in the style of the shipped sources. */

static void
test_real_macro(void)
{
    struct fixture fx;
    static const char *source =
        "#include \"indent.h\"\n"
        "\n"
        "/* Smart indent for text files, in the style of BRIEF macros. */\n"
        "module indent {\n"
        "string _spaces = \"\";\n"
        "int _indent_count = 0;\n"
        "\n"
        "// The column of the first character which is not a blank, or zero.\n"
        "int _first_nonwhite_col(void)\n"
        "{\n"
        "    int col = 1;\n"
        "    int done = 0;\n"
        "    string text;\n"
        "\n"
        "    save_position();\n"
        "    beginning_of_line();\n"
        "    text = read(1000);\n"
        "    while (!done && col <= strlen(text)) {\n"
        "        if (index(\" \\t\", substr(text, col, 1)) == 0) {\n"
        "            done = 1;\n"
        "        } else {\n"
        "            col++;\n"
        "        }\n"
        "    }\n"
        "    restore_position(1);\n"
        "    if (!done) {\n"
        "        col = 0;\n"
        "    }\n"
        "    returns(col);\n"
        "}\n"
        "\n"
        "string _make_spaces(int n, string fill)\n"
        "{\n"
        "    string result = \"\";\n"
        "    string with = \" \";\n"
        "\n"
        "    if (get_parm(1, with)) {\n"
        "        with = substr(with, 1, 1);\n"
        "    }\n"
        "    while (strlen(result) < n) {\n"
        "        result += with;\n"
        "    }\n"
        "    returns(result);\n"
        "}\n"
        "\n"
        "string _kind(string word)\n"
        "{\n"
        "    switch (lower(word)) {\n"
        "        case \"if\":\n"
        "        case \"while\":\n"
        "            returns(\"block\");\n"
        "        case \"end\":\n"
        "            returns(\"close\");\n"
        "        default:\n"
        "            returns(\"plain\");\n"
        "    }\n"
        "}\n"
        "\n"
        "void .txt_indent(void)\n"
        "{\n"
        "    int line, col, indent, wanted;\n"
        "\n"
        "    _indent_count++;\n"
        "    inq_position(line, col);\n"
        "    if (line > 1) {\n"
        "        up();\n"
        "        indent = _first_nonwhite_col();\n"
        "        down();\n"
        "    } else {\n"
        "        indent = 0;\n"
        "    }\n"
        "    wanted = indent > 0 ? indent - 1 : 0;\n"
        "    move_abs(line, 1);\n"
        "    insert(\"%s\", _make_spaces(wanted, \" \"));\n"
        "    move_abs(line, col + wanted);\n"
        "}\n"
        "\n"
        "void _init(void)\n"
        "{\n"
        "    assign_to_key(\"<Tab>\", \"indent::.txt_indent\");\n"
        "    register_macro(1, \"indent::.txt_indent\");\n"
        "}\n"
        "}\n";
    char out[100];
    const char *key;
    struct macro_error error;

    fixture_init(&fx, "    first\nsecond\n  third\n");
    macro_set_loader(fx.engine, test_loader, NULL);
    CHECK(load_raw(fx.engine, "indent.cb", source, &error) == 0);
    key = macro_key_command(fx.engine, "<Tab>");
    CHECK_STR(key, "indent::.txt_indent");

    /* Run it as the key would: on the second line. */
    CHECK_INT(fx_int(&fx, "move_abs(2, 1); return 0;"), 0);
    CHECK(macro_key_execute(fx.engine, "<Tab>", NULL, &error) == 0);
    CHECK_TEXT_OF(&fx, "    first\n    second\n  third\n");
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l * 100 + c;"),
              205);

    /* The third line follows the second, which now has four blanks. */
    CHECK_INT(fx_int(&fx, "move_abs(3, 1); return 0;"), 0);
    CHECK(macro_fire_event(fx.engine, 1, &error) == 0);
    CHECK_TEXT_OF(&fx, "    first\n    second\n      third\n");

    /* The first line has nothing before it. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 3); return 0;"), 0);
    CHECK(macro_call(fx.engine, "indent::.txt_indent", NULL, 0, NULL, &error) ==
          0);
    CHECK_TEXT_OF(&fx, "    first\n    second\n      third\n");
    CHECK_INT(macro_variable(fx.engine, "indent::_indent_count")->i, 3);

    run_string(fx.engine, "string t() { return indent::_kind(\"While\") +"
               " \",\" + indent::_kind(\"end\") + \",\" +"
               " indent::_kind(\"x\"); }", out, sizeof out);
    CHECK_STR(out, "block,close,plain");
    run_string(fx.engine, "string t() { return"
               " indent::_make_spaces(3, \"ab\") + \"|\" +"
               " indent::_make_spaces(2, \" \"); }", out, sizeof out);
    CHECK_STR(out, "aaa|  ");
    fixture_done(&fx);
}


/* The text which a macro that returns a string gives. */
static void
check_string(struct macro_engine *engine, const char *source,
             const char *wanted)
{
    struct macro_value result;
    struct macro_error error;

    CHECK(call_t(engine, source, &result, &error) == 0);
    CHECK(result.type == MACRO_STRING);
    if (result.type == MACRO_STRING) {
        CHECK_STR(result.s, wanted);
    }
    macro_value_clear(&result);
}


static int rings;


static void
count_ring(void *context)
{
    LMSB_UNUSED(context);
    rings++;
}


/* date, time, version and beep (item C63). */
static void
test_system_primitives(void)
{
    struct fixture fx;
    time_t fixed = 981173106;       /* 2001-02-03 04:05:06 UTC. */

    CHECK(setenv("TZ", "UTC0", 1) == 0);
    tzset();
    fixture_init(&fx, "");
    CHECK(macro_system_register(fx.engine) == 0);
    fx.editor.clock = &fixed;
    check_string(fx.engine, "string t() { return date(); }", "2001-02-03");
    check_string(fx.engine, "string t() { return time(); }", "04:05:06");
    CHECK_BOOL(fx_bool(&fx, "int y; int m; int d; string n; date(y, m, d, n); "
                 "return (n == \"February\") && y == 2001 && m == 2 && "
                 "d == 3;"), true);
    CHECK_BOOL(fx_bool(&fx, "int h; int m; int s; int c; time(h, m, s, c); "
                 "return h == 4 && m == 5 && s == 6 && c == 0;"), true);
    CHECK(fx_int(&fx, "int d; date(d); return d;") == 2001);

    /* The real clock gives the same forms. */
    fx.editor.clock = NULL;
    CHECK_BOOL(fx_bool(&fx, "return strlen(date()) == 10 && "
                 "strlen(time()) == 8;"), true);

    check_string(fx.engine, "string t() { return version(); }",
                 LMSB_VERSION);
    check_string(fx.engine,
                 "string t() { string v; version(v); return v; }",
                 LMSB_VERSION);

    /* With no bell it does nothing, and does not fail. */
    CHECK(fx_int(&fx, "return beep();") == 1);
    rings = 0;
    fx.editor.bell = count_ring;
    CHECK(fx_int(&fx, "return beep();") == 1);
    CHECK(rings == 1);
    macro_system_release(&fx.editor);
    fixture_done(&fx);
}


/* tabs, distance_to_tab and use_tab_char (item C64). */
static void
test_tab_primitives(void)
{
    struct fixture fx;

    fixture_init(&fx, "");
    CHECK_BOOL(fx_bool(&fx, "return tabs(1, 5, 9);"), true);
    CHECK(fx_int(&fx, "move_abs(1, 2); return distance_to_tab();") == 3);
    CHECK(fx_int(&fx, "move_abs(1, 1); return distance_to_tab();") == 4);
    CHECK(fx_int(&fx, "move_abs(1, 9); return distance_to_tab();") == 4);

    /* One stop N: a stop every N - 1 columns. */
    CHECK_BOOL(fx_bool(&fx, "return tabs(5);"), true);
    CHECK(fx_int(&fx, "move_abs(1, 6); return distance_to_tab();") == 3);
    CHECK_BOOL(fx_bool(&fx, "return tabs(5, 8, 11);"), true);
    CHECK(fx_int(&fx, "move_abs(1, 12); return distance_to_tab();") == 2);

    /* A bad list changes nothing. */
    CHECK_BOOL(fx_bool(&fx, "return tabs(9, 5);"), false);
    CHECK_BOOL(fx_bool(&fx, "return tabs(1);"), false);
    CHECK_BOOL(fx_bool(&fx, "return tabs(0, 5);"), false);
    CHECK_BOOL(fx_bool(&fx, "return tabs();"), false);
    CHECK(fx_int(&fx, "move_abs(1, 12); return distance_to_tab();") == 2);

    /* Tab types a tab character until use_tab_char says otherwise. */
    CHECK_BOOL(fx_bool(&fx, "return tabs(1, 5, 9);"), true);
    snprintf(fx.editor.typed, sizeof fx.editor.typed, "%s", "\t");
    CHECK(fx_int(&fx, "move_abs(1, 1); return self_insert();") == 1);
    CHECK_TEXT_OF(&fx, "\t");
    CHECK(fx_int(&fx, "delete_line(); return use_tab_char(0);") == 1);
    CHECK(fx_int(&fx, "move_abs(1, 1); self_insert(); "
                 "return self_insert();") == 1);
    CHECK_TEXT_OF(&fx, "        ");
    CHECK(fx.view.column == 8);

    /* Empty places before inserted text are filled with blanks too. */
    CHECK(fx_int(&fx, "delete_line(); move_abs(1, 11); insert(\"x\"); "
                 "return 1;") == 1);
    CHECK_TEXT_OF(&fx, "          x");
    CHECK_BOOL(fx_bool(&fx, "return use_tab_char(\"y\") == \"n\";"), true);
    CHECK(fx_int(&fx, "delete_line(); move_abs(1, 11); insert(\"x\"); "
                 "return 1;") == 1);
    CHECK_TEXT_OF(&fx, "\t\t  x");

    /* No argument toggles. */
    CHECK(fx_int(&fx, "return use_tab_char();") == 1);
    CHECK(buffer_tab_blanks(fx.buffer) == 1);
    CHECK(fx_int(&fx, "return use_tab_char();") == 0);
    CHECK(buffer_tab_blanks(fx.buffer) == 0);
    fixture_done(&fx);
}


/* delete_macro, inq_called and set_calling_name (item C65). */
static void
test_macro_table_primitives(void)
{
    struct macro_engine *e = new_engine();

    CHECK(load(e, "m.cb",
               "int n = 7; "
               "string who() { return inq_called(); } "
               "string ask() { return who(); } "
               "string renamed() { set_calling_name(\"x::y\"); "
               "return who(); } "
               "string blank() { set_calling_name(\"\"); return who(); } "
               "string through() { return execute_macro(\"m::who\"); } "
               "int suicide() { delete_macro(\"m\"); n = n + 1; "
               "return n; }") == 0);
    check_string(e, "string t() { return m::who(); }", "t::t");
    check_string(e, "string t() { return m::ask(); }", "m::ask");
    check_string(e, "string t() { return m::through(); }", "m::through");
    check_string(e, "string t() { return m::renamed(); }", "x::y");
    check_string(e, "string t() { return m::blank(); }", "");
    check_string(e, "string t() { return inq_called(); }", "");
    CHECK_BOOL(run_bool(e, "bool t() { return set_calling_name(\"a\") && "
                   "inq_called() == \"\"; }"), true);

    /* A macro which deletes its own module goes on to its end. */
    CHECK(run_int(e, "int t() { return m::suicide(); }") == 8);
    CHECK(run_int(e, "int t() { return inq_macro(\"m::who\"); }") == 0);

    /* Deleted and then not found, in the same run. */
    CHECK(load(e, "k.cb", "int f() { return 1; }") == 0);
    CHECK(run_int(e, "int t() { return inq_macro(\"k::f\"); }") == 1);
    CHECK(run_int(e, "int t() { int a; a = "
                     "bool_to_int(delete_macro(\"dir/k.cb\")); "
                  "return a * 10 + inq_macro(\"k::f\"); }") == 10);
    CHECK_BOOL(run_bool(e, "bool t() { return delete_macro(\"k\"); }"), false);
    CHECK_STR(macro_message_text(e, macro_message_count(e) - 1, NULL),
              "delete_macro: macro isn't loaded.");

    /* As a command, outside of every macro; it can be loaded again. */
    CHECK(load(e, "k.cb", "int f() { return 2; }") == 0);
    CHECK(macro_execute(e, "delete_macro k", NULL, NULL) == 0);
    CHECK(macro_exists(e, "k::f") == 0);
    CHECK(load(e, "k.cb", "int f() { return 3; }") == 0);
    CHECK(run_int(e, "int t() { return k::f(); }") == 3);
    macro_engine_free(e);
}


/*
 * The primitives of worklist item C66: what the probe notes says that the
 * original does (probes 51 to 54).  The names of the checks are the lines of
 * the notes.
 */
static void
test_probe_primitives(void)
{
    struct fixture fx;
    struct macro_engine *e;

    /* inq_mode: true inserting, false overwriting, the same as insert_mode ()
     * as a number. */
    fixture_init(&fx, "abc\n");
    CHECK_BOOL(fx_bool(&fx, "return inq_mode();"), true);
    CHECK_BOOL(fx_bool(&fx, "insert_mode(0); return inq_mode();"), false);
    CHECK_BOOL(fx_bool(&fx, "return bool_to_int(inq_mode()) == "
                         "insert_mode();"), true);
    CHECK_BOOL(fx_bool(&fx, "insert_mode(1); return inq_mode();"), true);
    fixture_done(&fx);

    /* inq_line_length: 144 without a setting (the setting is tested in
     * test_macro_config.c). */
    fixture_init(&fx, "abc\n");
    CHECK_INT(fx_int(&fx, "return inq_line_length();"), 144);
    fixture_done(&fx);

    /* compress: runs of blanks become the last one, the end goes. */
    e = new_engine();
    check_string(e, "string t() { return compress(\"  a   b  \"); }", " a b");
    check_string(e, "string t() { return compress(\"a\\t\\tb  c\"); }",
                 "a\tb c");
    check_string(e, "string t() { return compress(\"\"); }", "");
    check_string(e, "string t() { return compress(\"   \"); }", "");
    check_string(e, "string t() { return compress(\"\\t\\t\"); }", "");
    check_string(e, "string t() { return compress(\"nochange\"); }",
                 "nochange");
    check_string(e, "string t() { return compress(\"ab\\t \\t cd  \"); }",
                 "ab cd");
    check_string(e, "string t() { return compress(\"a\\t b\"); }", "a b");
    check_string(e, "string t() { return compress(\"a \\tb\"); }", "a\tb");
    check_string(e, "string t() { return compress(\"a\\tb\"); }", "a\tb");
    check_string(e, "string t() { return compress(\"\\ta\"); }", "\ta");
    check_string(e, "string t() { return compress(\"a\\t\"); }", "a");
    check_string(e, "string t() { return compress(\"a \\t\"); }", "a");
    check_string(e, "string t() { return compress(\"a  \\t  b\"); }", "a b");
    check_string(e, "string t() { return compress(\"a\\t\\t\\tb\"); }",
                 "a\tb");
    check_string(e, "string t() { return compress(\" \\ta\"); }", "\ta");
    check_string(e, "string t() { return compress(\"a\\n\\nb\"); }",
                 "a\n\nb");
    check_string(e, "string t() { return compress(\"a..b\"); }", "a..b");
    macro_engine_free(e);

    /* next_char and prev_char.  Line 2 starts with a tab. */
    fixture_init(&fx, "alpha bravo charlie\n\tindented\nlast\n");
    CHECK_INT(fx_int(&fx, "int r = next_char(); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10102);
    CHECK_INT(fx_int(&fx, "int r = next_char(); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10103);
    CHECK_INT(fx_int(&fx, "int r = prev_char(); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10102);

    /* The end of a line goes to the next line, and back. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 20); next_char(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 201);
    CHECK_INT(fx_int(&fx, "prev_char(); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 120);

    /* A tab is one character. */
    CHECK_INT(fx_int(&fx, "move_abs(2, 1); next_char(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 209);
    CHECK_INT(fx_int(&fx, "prev_char(); int l, c; inq_position(l, c);"
                     " return l * 100 + c;"), 201);
    CHECK_INT(fx_int(&fx, "move_abs(2, 4); prev_char(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 120);
    CHECK_INT(fx_int(&fx, "move_abs(2, 4); next_char(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 209);

    /* Virtual space is the end of the line. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 23); prev_char(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 119);
    CHECK_INT(fx_int(&fx, "move_abs(1, 23); next_char(); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 201);

    /* A count, the end of a line being one character. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 19); int r = next_char(3); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10209);
    CHECK_INT(fx_int(&fx, "int r = prev_char(3); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10119);
    CHECK_INT(fx_int(&fx, "move_abs(1, 5); int r = next_char(0); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              105);
    CHECK_INT(fx_int(&fx, "int r = next_char(-2); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              105);
    CHECK_INT(fx_int(&fx, "int r = prev_char(-2); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              105);

    /* Not room for all the steps: as far as possible, and -1; no room at
     * all: 0. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 3); int r = prev_char(3); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              -9899);
    CHECK_INT(fx_int(&fx, "int r = prev_char(); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              101);
    CHECK_INT(fx_int(&fx, "int r = prev_char(3); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              101);

    /* The end of the text: the original goes on to lines which do not
     * exist, lmsb stops on the last line where a cursor can be (line 4, the
     * empty line after the last line end) and gives 0. */
    CHECK_INT(fx_int(&fx, "move_abs(3, 5); int r = next_char(); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10401);
    CHECK_INT(fx_int(&fx, "int r = next_char(); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              401);
    CHECK_INT(fx_int(&fx, "int r = next_char(5); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              401);
    CHECK_INT(fx_int(&fx, "int r = prev_char(2); int l, c;"
                     " inq_position(l, c); return r * 10000 + l * 100 + c;"),
              10304);
    CHECK_TEXT_OF(&fx, "alpha bravo charlie\n\tindented\nlast\n");

    fixture_done(&fx);

    /* A character of several bytes is one character: the text is cut in
     * the right place. */
    fixture_init(&fx, "a\xe2\x82\xac" "z\n");
    CHECK_INT(fx_int(&fx, "next_char(2); insert(\"X\"); return 0;"), 0);
    CHECK_TEXT_OF(&fx, "a\xe2\x82\xac" "Xz\n");
    CHECK_INT(fx_int(&fx, "end_of_line(); prev_char(2); insert(\"Y\");"
                     " return 0;"), 0);
    CHECK_TEXT_OF(&fx, "a\xe2\x82\xacYXz\n");

    /* The arguments. */
    expect_error(fx.engine, "int t() { return next_char(\"x\"); }",
                 "next_char takes at most one number", 1, 18, "t");
    expect_error(fx.engine, "int t() { return prev_char(1, 2); }",
                 "prev_char takes at most one number", 1, 18, "t");
    fixture_done(&fx);
}


/* The sink of the coverage report: remembers each macro, line and state in a
 * text, as the report of lmsbcb writes them ("m::a:3 ran;"). */
static void
coverage_text(void *context, const char *macro, int line, int ran)
{
    char *text = context;
    size_t used = strlen(text);

    snprintf(text + used, 400 - used, "%s:%d %s;", macro, line,
             ran != 0 ? "ran" : "never");
}


/* The count of the statements run (worklist item C212): the report of one
 * file, and the report of every module of the engine (a file of NULL), which
 * the program writes when it ends if LMSB_COVERAGE_OUT names a file. */
static void
test_coverage_report_all(void)
{
    struct macro_engine *e = new_engine();
    struct macro_error error;
    struct macro_value result;
    char text[400] = "";
    size_t macros = 0;
    const char *first = "module cva {\n    void f(void)\n    {\n"
        "        int x = 1;\n        if (x > 0) {\n            x++;\n"
        "        }\n    }\n}\n";
    const char *second = "module cvb {\n    int g(void)\n    {\n"
        "        return 1;\n    }\n}\n";

    macro_set_coverage(e, 1);
    CHECK(macro_load_string(e, "cva.cb", first, strlen(first), &error) == 0);
    CHECK(macro_load_string(e, "cvb.cb", second, strlen(second), &error) ==
          0);
    memset(&result, 0, sizeof result);
    CHECK(macro_call(e, "cva::f", NULL, 0, &result, &error) == 0);
    macro_value_clear(&result);

    /* One file: its macros only. */
    CHECK(macro_coverage_report(e, "cvb.cb", coverage_text, text, &macros) ==
          0);
    CHECK(macros == 1);
    CHECK_TEXT(text, "cvb::g:3 never;cvb::g:4 never;");

    /* Every module: the macros of both files. */
    text[0] = '\0';
    macros = 0;
    CHECK(macro_coverage_report(e, NULL, coverage_text, text, &macros) == 0);
    CHECK(macros == 2);
    CHECK(strstr(text, "cvb::g:4 never;") != NULL);
    CHECK(strstr(text, "cva::f:4 ran;") != NULL);
    CHECK(strstr(text, "cva::f:6 ran;") != NULL);

    /* A file which is not loaded is still reported as missing. */
    CHECK(macro_coverage_report(e, "none.cb", coverage_text, text, &macros) !=
          0);
    macro_engine_free(e);
}


/* A debug build with LMSB_COVERAGE_OUT set counts the statements and, when a
 * module goes (here, when the engine is freed), appends the lines which ran
 * to that file; a line which did not run is not written.  A release build
 * writes nothing. */
static void
test_coverage_note_free(void)
{
    char path[400];
    char line[200];
    char seen[2000] = "";
    const char *home = getenv("HOME");
    const char *source = "module cvc {\n    int h(void)\n    {\n"
        "        int x = 1;\n        if (x > 5) {\n            x++;\n"
        "        }\n        return x;\n    }\n}\n";
    struct macro_engine *e;
    struct macro_error error;
    struct macro_value result;
    FILE *stream;

    CHECK(home != NULL);
    snprintf(path, sizeof path, "%s/coverage-out.txt", home);
    remove(path);
    CHECK(setenv("LMSB_COVERAGE_OUT", path, 1) == 0);
    e = new_engine();
    CHECK(macro_load_string(e, "cvc.cb", source, strlen(source), &error) ==
          0);
    memset(&result, 0, sizeof result);
    CHECK(macro_call(e, "cvc::h", NULL, 0, &result, &error) == 0);
    macro_value_clear(&result);
    macro_engine_free(e);
    unsetenv("LMSB_COVERAGE_OUT");
    stream = fopen(path, "r");
    if (stream != NULL) {
        while (fgets(line, sizeof line, stream) != NULL) {
            if (strlen(seen) + strlen(line) < sizeof seen) {
                strcat(seen, line);
            }
        }
        fclose(stream);
    }
    remove(path);
    if (lmsb_debug) {
        CHECK(stream != NULL);
        CHECK(strstr(seen, "cvc::h:4: ran\n") != NULL);
        CHECK(strstr(seen, "cvc::h:8: ran\n") != NULL);
        CHECK(strstr(seen, "cvc::h:6") == NULL);
    } else {
        CHECK(stream == NULL);
    }
}


/* goto_old_line: the numbers which the lines had when the text was loaded
 * or last saved. */
static void
test_goto_old_line(void)
{
    struct fixture fx;

    fixture_init(&fx, "l1\nl2\nl3\nl4\nl5\nl6\nl7\nl8\nl9\nl10\nl11\nl12\n");

    /* Nothing changed: the old number is the number; the result is 0 when
     * the cursor is there already. */
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(10)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 110);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(10)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 10);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(1)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 101);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(12)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 112);

    /* A number beyond the lines goes to the last line where a cursor can
     * stand (the original: the line after the last). */
    CHECK_INT(fx_int(&fx, "goto_old_line(1); int r = "
                          "bool_to_int(goto_old_line(200));"
                     " int l, c; inq_position(l, c); return r * 100 + l;"),
              113);
    CHECK_INT(fx_int(&fx, "goto_old_line(1); int r = "
                          "bool_to_int(goto_old_line(13));"
                     " int l, c; inq_position(l, c); return r * 100 + l;"),
              113);

    /* The column is kept. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 2); goto_old_line(5); int l, c;"
                     " inq_position(l, c); return l * 100 + c;"), 502);

    /* Three lines are put in at the top. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); insert(\"\\n\\n\\n\");"
                     " int r = bool_to_int(goto_old_line(10)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 113);
    CHECK_INT(fx_int(&fx, "goto_old_line(1); int l, c;"
                     " inq_position(l, c); return l;"), 4);
    CHECK_INT(fx_int(&fx, "goto_old_line(12); int l, c;"
                     " inq_position(l, c); return l;"), 15);

    /* Two of them are taken away again with delete_char at the end of the
     * line above (the original: Delete): one line has been added. */
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); delete_char(1); delete_char(1);"
                     " goto_old_line(10); int l, c; inq_position(l, c);"
                     " return l;"), 11);
    CHECK_INT(fx_int(&fx, "goto_old_line(1); int l, c;"
                     " inq_position(l, c); return l;"), 2);

    /* A character typed in a line changes nothing. */
    CHECK_INT(fx_int(&fx, "move_abs(2, 1); insert(\"X\");"
                     " goto_old_line(10); int l, c; inq_position(l, c);"
                     " return l;"), 11);
    CHECK_INT(fx_int(&fx, "goto_old_line(1); int l, c;"
                     " inq_position(l, c); return l;"), 2);

    /* After the file is saved the numbers start again. */
    buffer_mark_saved(fx.buffer);
    CHECK_INT(fx_int(&fx, "goto_old_line(10); int l, c;"
                     " inq_position(l, c); return l;"), 10);
    CHECK_INT(fx_int(&fx, "move_abs(1, 1); insert(\"\\n\");"
                     " goto_old_line(10); int l, c; inq_position(l, c);"
                     " return l;"), 11);
    fixture_done(&fx);

    /* Lines taken away with delete_line have no old number; the lines
     * after them have theirs. */
    fixture_init(&fx, "l1\nl2\nl3\nl4\nl5\nl6\nl7\nl8\nl9\nl10\nl11\nl12\n");
    CHECK_INT(fx_int(&fx, "move_abs(11, 1); delete_line(); delete_line();"
                     " int l, c; inq_position(l, c); return l;"), 11);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(10)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 110);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(11)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 10);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(12)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 10);
    CHECK_INT(fx_int(&fx, "int r = bool_to_int(goto_old_line(9)); int l, c;"
                     " inq_position(l, c); return r * 100 + l;"), 109);
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l;"), 9);
    fixture_done(&fx);

    /* The lines of a line which is split: the part from the first column
     * keeps the number when the split is at the start; the first part keeps
     * it when the split is inside the line. */
    fixture_init(&fx, "abcdef\nsecond\n");
    CHECK_INT(fx_int(&fx, "move_abs(1, 4); insert(\"\\n\");"
                     " goto_old_line(1); int l, c; inq_position(l, c);"
                     " return l;"), 1);
    CHECK_INT(fx_int(&fx, "goto_old_line(2); int l, c;"
                     " inq_position(l, c); return l;"), 3);
    fixture_done(&fx);

    /* A number which is not a line: an error, and the cursor stays. */
    fixture_init(&fx, "a\nb\n");
    expect_error(fx.engine, "int t() { return goto_old_line(0); }",
                 "goto_old_line takes a line number of 1 or more", 1, 18,
                 "t");
    expect_error(fx.engine, "int t() { return goto_old_line(-5); }",
                 "goto_old_line takes a line number of 1 or more", 1, 18,
                 "t");
    CHECK_INT(fx_int(&fx, "int l, c; inq_position(l, c); return l;"), 1);
    fixture_done(&fx);
}


int
main(void)
{
    test_lexer();
    test_lexer_errors();
    test_parser_errors();
    test_arithmetic();
    test_bool();
    test_strings();
    test_lists();
    test_control_flow();
    test_functions();
    test_variables();
    test_module_form();
    test_qualified_names();
    test_hiding();
    test_autoload();
    test_includes();
    test_init_final();
    test_events_and_keys();
    test_macros();
    test_limits();
    test_registry();
    test_messages();
    test_move_primitives();
    test_window_primitives();
    test_edit_primitives();
    test_position_stack_and_read();
    test_real_macro();
    test_system_primitives();
    test_tab_primitives();
    test_coverage_report_all();
    test_coverage_note_free();
    test_macro_table_primitives();
    test_probe_primitives();
    test_goto_old_line();
    printf("test_macro: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
