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
 * Unit test of the primitives of macro_ui.c: the names of the commands
 * (command_names, and the completion of a command name at a prompt), the
 * font primitives with the hooks of a program and without them, and the font
 * menu of macros/font.cb with scripted keys.  No display is needed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "files.h"
#include "macro.h"
#include "macro_core.h"
#include "macro_dialog.h"
#include "macro_edit.h"
#include "macro_ui.h"
#include "unused.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BAD -999999

struct fixture {
    struct buffer *buffer;
    struct view view;
    struct file file;
    struct macro_editor editor;
    struct macro_engine *engine;
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct macro_dialog state;
    char error[200];
};

/* The text of the menu which the host saw when the layer first asked for an
 * event: the rows of the top layer, one after the other with a newline. */
static char seen[2048];
static int seen_taken;
static struct layer_stack *capture_stack;


static int
capture_next(void *context, struct layer_event *event)
{
    struct script *script = context;

    LMSB_UNUSED(event);
    if (seen_taken == 0 && capture_stack != NULL &&
        capture_stack->count > 0) {
        const struct layer *layer = capture_stack->layers[
            capture_stack->count - 1];
        int row;

        seen[0] = '\0';
        for (row = 0; row < layer->surface->rows; row++) {
            char text[256];

            screen_row_text(layer->surface, row, 0, layer->surface->columns,
                            text, sizeof text);
            strcat(seen, text);
            strcat(seen, "\n");
        }
        seen_taken = 1;
    }

    return script_next(script, event);
}


/* The fake font hooks. */
struct fonts {
    const char *names[4];
    size_t count;
    char family[40];
    double size;
    int set_calls;
    char last_family[40];
    double last_size;
    int refuse;
};

static struct fonts fonts;


static int
fake_names(void *context, macro_ui_name_function add, void *add_context)
{
    size_t i;

    LMSB_UNUSED(context);
    for (i = 0; i < fonts.count; i++) {
        add(add_context, fonts.names[i]);
    }

    return 0;
}


static const char *
fake_family(void *context)
{
    LMSB_UNUSED(context);

    return fonts.family;
}


static double
fake_size(void *context)
{
    LMSB_UNUSED(context);

    return fonts.size;
}


static int
fake_set(void *context, const char *family, double size)
{
    LMSB_UNUSED(context);
    fonts.set_calls++;
    snprintf(fonts.last_family, sizeof fonts.last_family, "%s", family);
    fonts.last_size = size;
    if (fonts.refuse != 0) {
        return 1;
    }
    snprintf(fonts.family, sizeof fonts.family, "%s", family);
    fonts.size = size;

    return 0;
}


static const struct macro_ui hooks = {
    NULL, fake_names, fake_family, fake_size, fake_set
};


static void
fonts_reset(void)
{
    memset(&fonts, 0, sizeof fonts);
    fonts.names[0] = "Alpha";
    fonts.names[1] = "Beta";
    fonts.names[2] = "Gamma";
    fonts.count = 3;
    snprintf(fonts.family, sizeof fonts.family, "Beta");
    fonts.size = 12.0;
}


/* The macro files come from the source tree. */
static int
load(void *context, const char *name, int system, char **text, size_t *length)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    char *block;
    size_t got;

    LMSB_UNUSED(context);
    LMSB_UNUSED(system);
    snprintf(path, sizeof path, "%s/%s", LMSB_MACROS_SOURCE, name);
    stream = fopen(path, "rb");
    if (stream == NULL) {
        return 1;
    }
    block = malloc(65536);
    if (block == NULL) {
        fclose(stream);

        return 1;
    }
    got = fread(block, 1, 65535, stream);
    fclose(stream);
    block[got] = '\0';
    *text = block;
    *length = got;

    return 0;
}


static void
sink(void *context, int is_error, const char *text)
{
    struct fixture *fx = context;

    LMSB_UNUSED(is_error);
    snprintf(fx->error, sizeof fx->error, "%s", text);
}


static void
start(struct fixture *fx, int with_hooks)
{
    memset(fx, 0, sizeof *fx);
    fonts_reset();
    fx->buffer = buffer_new();
    CHECK(fx->buffer != NULL);
    view_init(&fx->view, fx->buffer, 80, 24);
    file_init(&fx->file, fx->buffer);
    macro_editor_init(&fx->editor, &fx->view);
    fx->editor.file = &fx->file;
    layer_stack_init(&fx->stack);
    script_host(&fx->host, &fx->stack, &fx->script);
    fx->host.next_event = capture_next;
    capture_stack = &fx->stack;
    seen[0] = '\0';
    seen_taken = 0;
    script_reset(&fx->script);
    macro_dialog_init(&fx->state, &fx->host);
    macro_dialog_install(&fx->editor, &fx->state);
    fx->editor.ui = with_hooks != 0 ? &hooks : NULL;
    fx->engine = macro_engine_new();
    CHECK(fx->engine != NULL);
    CHECK(macro_lib_register(fx->engine) == 0);
    CHECK(macro_edit_register(fx->engine, &fx->editor) == 0);
    CHECK(macro_dialog_register(fx->engine) == 0);
    CHECK(macro_ui_register(fx->engine) == 0);
    CHECK(macro_general_register(fx->engine) == 0);
    macro_set_loader(fx->engine, load, NULL);
    macro_set_message_sink(fx->engine, sink, fx);
}


static void
stop(struct fixture *fx)
{
    macro_engine_free(fx->engine);
    macro_dialog_free(&fx->state);
    file_release(&fx->file);
    buffer_free(fx->buffer);
}


/* Load the module text and call "name"; returns the int result, or BAD. */
static int64_t
run_source(struct fixture *fx, const char *source, const char *name)
{
    struct macro_value result;
    struct macro_error error;
    char file[64];
    size_t length = strcspn(name, ":");
    int64_t value = BAD;

    memset(&result, 0, sizeof result);
    fx->error[0] = '\0';
    memcpy(file, name, length);
    strcpy(file + length, ".cb");
    if (macro_load_string(fx->engine, file, source, strlen(source),
                          &error) != 0 ||
        macro_call(fx->engine, name, NULL, 0, &result, &error) != 0) {
        macro_error_format(&error, fx->error, sizeof fx->error);
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    }
    macro_value_clear(&result);

    return value;
}


static int64_t
run(struct fixture *fx, const char *body)
{
    char source[8192];

    snprintf(source, sizeof source, "module t { t() { %s } }", body);

    return run_source(fx, source, "t::t");
}


static void
test_command_names(void)
{
    struct fixture fx;

    start(&fx, 0);

    /* The list holds primitives by their plain names and the macros which
     * are not static by their full names, sorted, each once. */
    CHECK(run_source(&fx,
                     "module t {"
                     "  static int hidden() { return 1; }"
                     "  int shown() { return 2; }"
                     "  int t() {"
                     "    list names; int n; int at; int ok;"
                     "    n = command_names(names);"
                     "    if (n != list_count(names)) { return 100; }"
                     "    if (n < 50) { return 101; }"
                     "    if (list_find(names, \"t::shown\") == 0) {"
                     "      return 102; }"
                     "    if (list_find(names, \"t::t\") == 0) { return 103; }"
                     "    if (list_find(names, \"t::hidden\") != 0) {"
                     "      return 104; }"
                     "    if (list_find(names, \"command_names\") == 0) {"
                     "      return 105; }"
                     "    if (list_find(names, \"font_names\") == 0) {"
                     "      return 106; }"
                     "    at = 2;"
                     "    while (at <= n) {"
                     "      if (list_get(names, at - 1) >="
                     "          list_get(names, at)) { return 107; }"
                     "      at = at + 1;"
                     "    }"
                     "    return 7;"
                     "  }"
                     "}", "t::t") == 7);

    /* _init and _final are not commands. */
    CHECK(run_source(&fx,
                     "module u {"
                     "  int _init() { return 1; }"
                     "  int _final() { return 1; }"
                     "  int u() {"
                     "    list names;"
                     "    command_names(names);"
                     "    if (list_find(names, \"u::_init\") != 0) {"
                     "      return 1; }"
                     "    if (list_find(names, \"u::_final\") != 0) {"
                     "      return 2; }"
                     "    if (list_find(names, \"u::u\") == 0) { return 3; }"
                     "    return 7;"
                     "  }"
                     "}", "u::u") == 7);
    stop(&fx);
}


static void
test_command_completion(void)
{
    struct fixture fx;
    const char *module =
        "module t {"
        "  static int secret() { return 1; }"
        "  int zebra_one() { return 1; }"
        "  int zebra_two() { return 2; }"
        "  int only_one() { return 3; }"
        "  int ask() {"
        "    string s;"
        "    prompt_read(\"C: \", \"c\", \"name\", \"\", s);"
        "    if (s == \"t::only_one\") { return 1; }"
        "    if (s == \"t::zebra_\") { return 2; }"
        "    if (s == \"t::s\") { return 3; }"
        "    if (s == \"command_na\") { return 4; }"
        "    if (s == \"command_names\") { return 5; }"
        "    return 9;"
        "  }"
        "}";

    start(&fx, 0);

    /* One choice is completed whole. */
    script_type(&fx.script, "t::on");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, module, "t::ask") == 1);

    /* Several choices are completed as far as they are the same. */
    script_reset(&fx.script);
    script_type(&fx.script, "t::z");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, module, "t::ask") == 2);

    /* A static macro is not offered. */
    script_reset(&fx.script);
    script_type(&fx.script, "t::s");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, module, "t::ask") == 3);

    /* A primitive is completed by its plain name. */
    script_reset(&fx.script);
    script_type(&fx.script, "command_nam");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, module, "t::ask") == 5);

    /* A second Tab shows a menu of the choices; its first entry is taken. */
    script_reset(&fx.script);
    script_type(&fx.script, "t::z");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, module, "t::ask") == 9);

    /* The names which a macro gave win over the names of the engine. */
    script_reset(&fx.script);
    script_type(&fx.script, "t::on");
    script_key(&fx.script, "Tab", "\t", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx,
                     "module v {"
                     "  int ask() {"
                     "    string s;"
                     "    prompt_names([\"t::only_mine\"]);"
                     "    prompt_read(\"C: \", \"c\", \"name\", \"\", s);"
                     "    if (s == \"t::only_mine\") { return 1; }"
                     "    return 9;"
                     "  }"
                     "}", "v::ask") == 1);
    stop(&fx);
}


static void
test_font_primitives(void)
{
    struct fixture fx;
    const char *source =
        "module t {"
        "  int names() {"
        "    list l; int n;"
        "    n = font_names(l);"
        "    if (n != list_count(l)) { return 100; }"
        "    return n;"
        "  }"
        "  int first() {"
        "    list l;"
        "    font_names(l);"
        "    if (list_get(l, 1) != \"Alpha\") { return 100; }"
        "    if (list_get(l, 3) != \"Gamma\") { return 101; }"
        "    return 7;"
        "  }"
        "  int inq() {"
        "    string f; int s; int ok;"
        "    ok = bool_to_int(inq_font(f, s));"
        "    if (ok == 0) { return 0 - 1; }"
        "    if (f != \"Beta\") { return 100; }"
        "    return s;"
        "  }"
        "  int set(string f, int s) { return set_font(f, s); }"
        "}";

    /* No hooks: nothing to choose, nothing changes. */
    start(&fx, 0);
    CHECK(run_source(&fx, source, "t::names") == 0);
    CHECK(run_source(&fx, source, "t::inq") == -1);
    CHECK(run(&fx, "return set_font(\"Alpha\", 12);") == 0);
    CHECK(same_number(fonts.set_calls, 0));
    stop(&fx);

    /* With hooks. */
    start(&fx, 1);
    CHECK(run_source(&fx, source, "t::names") == 3);
    CHECK(run_source(&fx, source, "t::first") == 7);
    CHECK(run_source(&fx, source, "t::inq") == 12);
    fonts.size = 12.4;
    CHECK(run_source(&fx, source, "t::inq") == 12);
    fonts.size = 12.6;
    CHECK(run_source(&fx, source, "t::inq") == 13);
    fonts.size = 9.0;
    CHECK(run_source(&fx, source, "t::inq") == 9);
    CHECK(run(&fx, "return set_font(\"Gamma\", 15);") == 1);
    CHECK(same_number(fonts.set_calls, 1));
    CHECK(strcmp(fonts.last_family, "Gamma") == 0);
    CHECK(same_number(fonts.last_size, 15.0));
    CHECK(strcmp(fonts.family, "Gamma") == 0);

    /* A size which is not a size is refused before the hook is asked. */
    CHECK(run(&fx, "return set_font(\"Gamma\", 0);") == 0);
    CHECK(run(&fx, "return set_font(\"Gamma\", 1001);") == 0);
    CHECK(run(&fx, "return set_font(\"Gamma\", 0 - 5);") == 0);
    CHECK(same_number(fonts.set_calls, 1));

    /* A hook which refuses: the macro sees zero. */
    fonts.refuse = 1;
    CHECK(run(&fx, "return set_font(\"Alpha\", 12);") == 0);
    CHECK(same_number(fonts.set_calls, 2));
    CHECK(strcmp(fonts.family, "Gamma") == 0);
    stop(&fx);
}


static void
test_font_menu(void)
{
    struct fixture fx;
    const char *call = "module t { int t() { font::choose(); return 1; } }";

    /* A font is chosen with the cursor keys: the third entry is Gamma.  The
     * menu has the title with the size, the fonts with a star at the one in
     * use, a separator, and the two entries for the size. */
    start(&fx, 1);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Down", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(strstr(seen, "Font, size 12") != NULL);
    CHECK(strstr(seen, "Alpha ") != NULL);
    CHECK(strstr(seen, "Alpha *") == NULL);
    CHECK(strstr(seen, "Beta *") != NULL);
    CHECK(strstr(seen, "Gamma *") == NULL);
    CHECK(strstr(seen, "+ Larger") != NULL);
    CHECK(strstr(seen, "- Smaller") != NULL);
    CHECK(same_number(fonts.set_calls, 1));
    CHECK(strcmp(fonts.family, "Gamma") == 0);
    CHECK(same_number(fonts.size, 12.0));
    CHECK(fx.script.next == fx.script.count);
    stop(&fx);

    /* An ampersand in the name of a font is a letter, not a hot key. */
    start(&fx, 1);
    fonts.names[1] = "Fo&nt";
    snprintf(fonts.family, sizeof fonts.family, "Alpha");
    script_key(&fx.script, "n", "n", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(strstr(seen, "Fo&nt") != NULL);
    CHECK(same_number(fonts.set_calls, 0));
    stop(&fx);

    /* The first entry. */
    start(&fx, 1);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(strcmp(fonts.family, "Alpha") == 0);
    stop(&fx);

    /* Esc changes nothing. */
    start(&fx, 1);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.set_calls, 0));
    stop(&fx);

    /* The size entries by their hot keys: larger twice, smaller once, and
     * the menu opens again each time until Esc. */
    start(&fx, 1);
    script_key(&fx.script, "+", "+", 0);
    script_key(&fx.script, "+", "+", 0);
    script_key(&fx.script, "-", "-", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.set_calls, 3));
    CHECK(same_number(fonts.size, 13.0));
    CHECK(strcmp(fonts.family, "Beta") == 0);
    CHECK(fx.script.next == fx.script.count);
    stop(&fx);

    /* The size entries by the cursor: the entries after the fonts and the
     * separator. */
    start(&fx, 1);
    script_key(&fx.script, "Up", "", 0);
    script_key(&fx.script, "Up", "", 0);
    script_key(&fx.script, "Enter", "\r", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.set_calls, 1));
    CHECK(same_number(fonts.size, 13.0));
    stop(&fx);

    /* The limits: no change below 6 or above 48. */
    start(&fx, 1);
    fonts.size = 48.0;
    script_key(&fx.script, "+", "+", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.set_calls, 0));
    stop(&fx);
    start(&fx, 1);
    fonts.size = 6.0;
    script_key(&fx.script, "-", "-", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.set_calls, 0));
    stop(&fx);
    start(&fx, 1);
    fonts.size = 47.0;
    script_key(&fx.script, "+", "+", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.size, 48.0));
    stop(&fx);
    start(&fx, 1);
    fonts.size = 7.0;
    script_key(&fx.script, "-", "-", 0);
    script_key(&fx.script, "Esc", "\033", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(same_number(fonts.size, 6.0));
    stop(&fx);

    /* A font which cannot be used is an error message, the menu is done. */
    start(&fx, 1);
    fonts.refuse = 1;
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(strstr(fx.error, "cannot be used") != NULL);
    stop(&fx);

    /* No font installed, or no front end: a message and no menu. */
    start(&fx, 1);
    fonts.count = 0;
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(strstr(fx.error, "no font") != NULL);
    CHECK(fx.script.next == 0);
    stop(&fx);
    start(&fx, 0);
    script_key(&fx.script, "Enter", "\r", 0);
    CHECK(run_source(&fx, call, "t::t") == 1);
    CHECK(strstr(fx.error, "no font") != NULL);
    CHECK(fx.script.next == 0);
    stop(&fx);

    /* The F10 key of the table runs the menu. */
}


int
main(void)
{
    test_command_names();
    test_command_completion();
    test_font_primitives();
    test_font_menu();
    if (failures != 0) {
        printf("test_macro_ui: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_ui: all checks passed\n");

    return 0;
}
