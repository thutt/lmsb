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
 * Unit test of the session environment and of the primitives of the macro
 * language which use it (configuration, state, colors, autosave), run through
 * the engine of an editor, and of the modules session, colors and autosave
 * which lmsb ships (the files of the directory macros).  Also the choice of the
 * size of the window (config_window_size and screen_fit_size).  No display is
 * needed, nothing waits and nothing depends on the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "config.h"
#include "cursor.h"
#include "editor.h"
#include "macro_config.h"
#include "screen.h"
#include "session_helpers.h"
#include "conv.h"

#include <inttypes.h>
#include <time.h>

static char root[PATH_MAX];
static char config_path[PATH_MAX];
static char project[PATH_MAX];
static char recovery[PATH_MAX];
static char state_root[PATH_MAX];
static char dirs[2][PATH_MAX];
static struct editor editor;
static struct session_env *env;
static struct session_places places;
static char text_result[2048];
static int64_t int_result;

static const char helper_module[] =
    "module t {\n"
    "    string cfg(string key, string fallback)\n"
    "    {\n"
    "        string v;\n"
    "        config_get(key, fallback, v);\n"
    "        return v;\n"
    "    }\n"
    "    int cfg_has(string key)\n"
    "    {\n"
    "        string v;\n"
    "        return config_get(key, \"\", v);\n"
    "    }\n"
    "    string unknown(int index)\n"
    "    {\n"
    "        string k;\n"
    "        if (config_unknown(index, k)) {\n"
    "            return k;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string cfg_path(void)\n"
    "    {\n"
    "        string p;\n"
    "        config_path(p);\n"
    "        return p;\n"
    "    }\n"
    "    string state_file(void)\n"
    "    {\n"
    "        string p;\n"
    "        state_path(p);\n"
    "        return p;\n"
    "    }\n"
    "    string where(void)\n"
    "    {\n"
    "        string p;\n"
    "        state_dir(p);\n"
    "        return p;\n"
    "    }\n"
    "    int file_put(string path, int line, int col, int top)\n"
    "    {\n"
    "        return state_file_put(path, line, col, top);\n"
    "    }\n"
    "    string file_get(string path)\n"
    "    {\n"
    "        int line;\n"
    "        int col;\n"
    "        int top;\n"
    "        string at;\n"
    "        if (state_file_get(path, line, col, top)) {\n"
    "            sprintf(at, \"%d,%d,%d\", line, col, top);\n"
    "            return at;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string hist(string name, int index)\n"
    "    {\n"
    "        string v;\n"
    "        if (state_history_get(name, index, v)) {\n"
    "            return v;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string mark(int n)\n"
    "    {\n"
    "        string path;\n"
    "        int line;\n"
    "        int col;\n"
    "        if (state_bookmark_get(n, path, line, col)) {\n"
    "            string at;\n"
    "            sprintf(at, \"%d,%d\", line, col);\n"
    "            return path + \":\" + at;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string scrap(void)\n"
    "    {\n"
    "        string type;\n"
    "        string body;\n"
    "        if (state_scrap_get(type, body)) {\n"
    "            return type + \"|\" + body;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string search(void)\n"
    "    {\n"
    "        string pattern;\n"
    "        string replacement;\n"
    "        int a;\n"
    "        int b;\n"
    "        int c;\n"
    "        int d;\n"
    "        if (state_search_get(pattern, replacement, a, b, c, d)) {\n"
    "            string flags;\n"
    "            sprintf(flags, \"%d%d%d%d\", a, b, c, d);\n"
    "            return pattern + \"|\" + replacement + \"|\" + flags;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string section(string name)\n"
    "    {\n"
    "        string body;\n"
    "        if (state_section_get(name, body)) {\n"
    "            return body;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string palette(int n)\n"
    "    {\n"
    "        string c;\n"
    "        if (color_palette(n, c)) {\n"
    "            return c;\n"
    "        }\n"
    "        return \"-\";\n"
    "    }\n"
    "    string scheme(void)\n"
    "    {\n"
    "        string n;\n"
    "        color_scheme_name(n);\n"
    "        return n;\n"
    "    }\n"
    "    string settings(void)\n"
    "    {\n"
    "        int e;\n"
    "        int i;\n"
    "        int t;\n"
    "        string r;\n"
    "        autosave_get(e, i, t);\n"
    "        sprintf(r, \"%d,%d,%d\", e, i, t);\n"
    "        return r;\n"
    "    }\n"
    "}\n";


/* Run a command (a macro or a primitive with its arguments).  The result
 * goes to text_result and int_result. */
static int
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int status;

    memset(&result, 0, sizeof result);
    macro_message_clear(editor.engine);
    status = macro_execute(editor.engine, command, &result, &error);
    if (status != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    int_result = result.type == MACRO_INT ? result.i : 0;
    snprintf(text_result, sizeof text_result, "%s",
             result.type == MACRO_STRING ? result.s : "");
    macro_value_clear(&result);

    return status;
}


/* The last message of the engine, or an empty string. */
static const char *
message_of(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    return count > 0 ? macro_message_text(editor.engine, count - 1,
                                          &is_error) : "";
}


static int
message_is_error(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    if (count > 0) {
        macro_message_text(editor.engine, count - 1, &is_error);
    }

    return is_error;
}


static void
write_config(const char *text)
{
    CHECK(config_make_path(root) == 0);
    CHECK(helper_put(config_path, text, strlen(text)) == 0);
}


/* Make an editor and a started session environment. */
static void
setup(const char *config_text)
{
    struct macro_error error;

    helper_now = 5000000;
    write_config(config_text);
    CHECK(editor_init(&editor, 80, 10) == 0);
    snprintf(dirs[0], sizeof dirs[0], "%s", LMSB_MACROS_SOURCE);
    snprintf(dirs[1], sizeof dirs[1], "%s", root);
    editor_set_dirs(&editor, dirs, 2);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    autosave_init(&env->autosave, helper_clock, NULL);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.xdg_state = NULL;
    places.home = root;
    places.state_override = state_root;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    snprintf(env->autosave.directory, sizeof env->autosave.directory, "%s",
             recovery);
    macro_config_attach(env);
    CHECK(macro_load_string(editor.engine, "t.cb", helper_module,
                            strlen(helper_module), &error) == 0);
}


static void
teardown(void)
{
    macro_config_attach(NULL);
    session_env_free(env);
    free(env);
    env = NULL;
    editor_free(&editor);
}


static void
test_unattached(void)
{
    CHECK(editor_init(&editor, 80, 10) == 0);
    macro_config_attach(NULL);
    CHECK(run("config_save") == 0);
    CHECK(int_result == 0);
    CHECK(strstr(message_of(), "no configuration") != NULL);
    CHECK(message_is_error() != 0);
    CHECK(run("state_restore") == 0 && int_result == 0);
    CHECK(run("color_scheme dark") == 0 && int_result == 0);
    CHECK(run("autosave_now") == 0 && int_result == 0);
    editor_free(&editor);
}


static void
test_start(void)
{
    char want[PATH_MAX * 2];

    setup("# Mine.\n"
          "font::family = Test Mono\n"
          "window::columns = 90\n"
          "colors::scheme = light\n"
          "autosave::idle = 5\n"
          "mystery = 1\n"
          "font::size = huge\n");
    CHECK(strstr(env->notes, "lmsb: configuration ") == env->notes);
    CHECK(strstr(env->notes, "line 6: the key 'mystery' is not known") !=
          NULL);
    CHECK(strstr(env->notes, "line 7: the value of 'font::size'") != NULL);
    CHECK_TEXT(env->scheme.name, "light");
    CHECK(env->palette_serial >= 1);
    CHECK(env->autosave.idle_ms == 5000);
    CHECK(env->autosave.interval_ms == 300000);
    CHECK_TEXT(env->project, project);
    CHECK(run("t::cfg font::family none") == 0);
    CHECK_TEXT(text_result, "Test Mono");
    CHECK(run("t::cfg nothing \"a b\"") == 0);
    CHECK_TEXT(text_result, "a b");
    CHECK(run("t::cfg_has font::family") == 0 && int_result == 1);
    CHECK(run("t::cfg_has nothing") == 0 && int_result == 0);
    /* A value which is not good for its key reads as the default. */
    CHECK(run("t::cfg font::size \"12\"") == 0);
    CHECK_TEXT(text_result, "12");
    CHECK(run("t::cfg_has font::size") == 0 && int_result == 0);
    CHECK(run("t::cfg_path") == 0);
    CHECK_TEXT(text_result, config_path);
    CHECK(statedir_session_path(&env->dir, project, want, sizeof want) == 0);
    CHECK(run("t::state_file") == 0);
    CHECK_TEXT(text_result, want);
    CHECK(strstr(want, state_root) == want);
    teardown();

    /* A scheme which does not exist: the default stays, with a note. */
    setup("colors::scheme = nowhere\n");
    CHECK_TEXT(env->scheme.name, "default");
    CHECK(strstr(env->notes, "colors: There is no color scheme 'nowhere'") !=
          NULL);
    teardown();

    /* No configuration file at all. */
    CHECK(remove(config_path) == 0);
    CHECK(editor_init(&editor, 80, 10) == 0);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.directory = project;
    session_env_load_config(env, &places);
    CHECK(env->notes[0] == '\0');
    CHECK_TEXT(env->config.path, config_path);
    session_env_free(env);
    free(env);
    editor_free(&editor);
}


/* inq_line_length is the setting editor::line_length as the flag -l of the
 * original gives it: rounded up to a multiple of 16, from 80 to 512, and 144
 * without a setting (the probe notes, probe 51). */
static void
test_line_length(void)
{
    static const struct {
        const char *config;
        int64_t wanted;
    } cases[] = {
        { "", 144 },
        { "editor::line_length = 200\n", 208 },
        { "editor::line_length = 80\n", 80 },
        { "editor::line_length = 81\n", 96 },
        { "editor::line_length = 100\n", 112 },
        { "editor::line_length = 150\n", 160 },
        { "editor::line_length = 160\n", 160 },
        { "editor::line_length = 512\n", 512 },
        { "editor::line_length = 600\n", 512 },
        { "editor::line_length = 50\n", 80 }
    };
    size_t i;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        setup(cases[i].config);
        CHECK(run("inq_line_length") == 0);
        if (int_result != cases[i].wanted) {
            printf("FAILED: %s: got %" PRId64 ", wanted %" PRId64 "\n",
                   cases[i].config, int_result, cases[i].wanted);
            failures++;
        }
        teardown();
    }
}


static void
test_config_primitives(void)
{
    char *bytes;
    size_t length = 0;

    setup("# Keep.\nfont::size = 12\nmystery = 1\nother.thing = 2\n");
    CHECK(run("config_set font::size \"14\"") == 0 && int_result == 1);
    CHECK(run("t::cfg font::size \"0\"") == 0);
    CHECK_TEXT(text_result, "14");
    CHECK(run("config_set font::size tiny") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "not a good value for font::size") != NULL);
    CHECK(message_is_error() != 0);
    CHECK(run("config_set \"bad key\" x") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "not a good configuration key") != NULL);
    CHECK(run("config_set tabs::c \"4 8\"") == 0 && int_result == 1);
    CHECK(run("t::unknown 0") == 0);
    CHECK_TEXT(text_result, "mystery");
    CHECK(run("t::unknown 1") == 0);
    CHECK_TEXT(text_result, "other.thing");
    CHECK(run("t::unknown 2") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("t::unknown -1") == 0);
    CHECK_TEXT(text_result, "-");

    CHECK(env->config.modified == 1);
    CHECK(run("config_save") == 0 && int_result == 1);
    CHECK(env->config.modified == 0);
    bytes = helper_get(config_path, &length);
    CHECK(bytes != NULL);
    CHECK_TEXT(bytes != NULL ? bytes : "",
               "# Keep.\nfont::size = 14\nmystery = 1\nother.thing = 2\n"
               "tabs::c = 4 8\n");
    free(bytes);

    /* A file which cannot be written: a message, and the value stays. */
    CHECK(remove(config_path) == 0);
    CHECK(mkdir(config_path, 0777) == 0);
    CHECK(run("config_set font::size \"15\"") == 0 && int_result == 1);
    CHECK(run("config_save") == 0 && int_result == 0);
    CHECK(message_is_error() != 0);
    CHECK(strstr(message_of(), "Is a directory") != NULL ||
          strstr(message_of(), "directory") != NULL);
    CHECK(rmdir(config_path) == 0);
    teardown();
}


/* The foreground and the background color of a role of a scheme. */
static struct rgb
role_fg(const struct color_scheme *scheme, enum color_role role)
{
    struct rgb fg;
    struct rgb bg;

    colors_get_role(scheme, role, &fg, &bg);

    return fg;
}


static struct rgb
role_bg(const struct color_scheme *scheme, enum color_role role)
{
    struct rgb fg;
    struct rgb bg;

    colors_get_role(scheme, role, &fg, &bg);

    return bg;
}


static void
test_color_primitives(void)
{
    unsigned long before;
    char *bytes;
    size_t length = 0;

    setup("");
    CHECK(role_fg(&env->scheme, ROLE_TEXT).red == 170);
    before = env->palette_serial;
    CHECK(run("color_set text \"#112233\" \"#445566\"") == 0);
    CHECK(int_result == 1);
    CHECK(env->palette_serial == before + 1);
    CHECK(role_fg(&env->scheme, ROLE_TEXT).red == 0x11);
    CHECK(role_bg(&env->scheme, ROLE_TEXT).blue == 0x66);
    CHECK(run("t::palette 256") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("t::palette -1") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("t::palette 7") == 0);
    CHECK_TEXT(text_result, "#aaaaaa");
    /* A number from 16 is the nearest entry of the table to the color of
     * the usual 256 color palette. */
    CHECK(run("t::palette 255") == 0);
    CHECK(text_result[0] == '#' && strlen(text_result) == 7);

    /* Names of X11 are allowed; a bad role or color changes nothing. */
    CHECK(run("color_set error X11::yellow X11::blue") == 0 &&
          int_result == 1);
    CHECK(role_fg(&env->scheme, ROLE_ERROR).green == 255);
    CHECK(run("color_set error yellow blue") == 0 && int_result == 0);
    before = env->palette_serial;
    CHECK(run("color_set nonsense X11::red X11::blue") == 0 &&
          int_result == 0);
    CHECK(strstr(message_of(), "not a color role") != NULL);
    CHECK(run("color_set text X11::red \"#12\"") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "#rrggbb") != NULL);
    CHECK(run("color_set text X11::nosuch X11::red") == 0 &&
          int_result == 0);
    CHECK(env->palette_serial == before);
    CHECK(role_fg(&env->scheme, ROLE_TEXT).red == 0x11);

    /* A scheme by name: remembered in the configuration. */
    CHECK(run("color_scheme dark") == 0 && int_result == 1);
    CHECK(env->palette_serial == before + 1);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "dark");
    CHECK_TEXT(config_get(&env->config, "colors::scheme"), "dark");
    CHECK(role_fg(&env->scheme, ROLE_TEXT).red == 0xc8);
    CHECK(run("color_scheme nowhere") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "There is no color scheme") != NULL);
    CHECK(message_is_error() != 0);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "dark");
    CHECK_TEXT(config_get(&env->config, "colors::scheme"), "dark");
    CHECK(env->palette_serial == before + 1);
    CHECK(run("color_scheme \"../x\"") == 0 && int_result == 0);
    CHECK(run("color_scheme default") == 0 && int_result == 1);
    CHECK(role_fg(&env->scheme, ROLE_TEXT).red == 170);

    /* The module colors. */
    CHECK(run("colors::light") == 0);
    CHECK(strstr(message_of(), "Color scheme light.") != NULL);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "light");
    CHECK(run("colors::toggle") == 0);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "dark");
    CHECK(run("colors::toggle") == 0);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "light");
    CHECK(run("colors::set match \"#010203\" \"#a0b0c0\"") == 0);
    CHECK(run("colors::get match") == 0);
    CHECK_TEXT(text_result, "#010203 on #a0b0c0");
    CHECK(run("colors::get nonsense") == 0);
    CHECK_TEXT(text_result, "");
    CHECK(run("colors::use dark") == 0);
    CHECK(run("colors::dark") == 0);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "dark");

    /* The choice goes to the file with the next save. */
    CHECK(run("config_save") == 0 && int_result == 1);
    bytes = helper_get(config_path, &length);
    CHECK(bytes != NULL && strstr(bytes, "colors::scheme = dark\n") != NULL);
    free(bytes);
    teardown();
}


/* colors::set is temporary and colors::save writes the colors (C125). */
/* Whether a key of the configuration in memory has exactly this value. */
static int
config_is(const char *key, const char *value)
{
    const char *got = config_get(&env->config, key);

    return got != NULL && strcmp(got, value) == 0;
}


static void
test_colors_save(void)
{
    char *bytes;
    char *saved;
    size_t length = 0;

    setup("");
    CHECK(run("colors::dark") == 0);
    CHECK(run("colors::set text \"#112233\" \"#445566\"") == 0);
    CHECK(run("colors::set match X11::red X11::blue") == 0);
    CHECK(config_get(&env->config, "colors::role::text") == NULL);
    CHECK(run("config_save") == 0 && int_result == 1);
    bytes = helper_get(config_path, &length);
    CHECK(bytes != NULL && strstr(bytes, "colors::role::") == NULL);
    free(bytes);

    CHECK(run("colors::save") == 0);
    CHECK(strstr(message_of(), "Colors saved.") != NULL);
    CHECK(message_is_error() == 0);
    CHECK(config_is("colors::scheme", "dark"));
    CHECK(config_is("colors::role::text", "#112233 #445566"));
    CHECK(config_get(&env->config, "colors::role::button_disabled") != NULL);
    saved = helper_get(config_path, &length);
    CHECK(saved != NULL);
    CHECK(saved != NULL && strstr(saved, "colors::scheme = dark\n") != NULL);
    CHECK(saved != NULL &&
          strstr(saved, "colors::role::text = #112233 #445566\n") != NULL);
    CHECK(saved != NULL &&
          strstr(saved, "colors::role::match = #ff0000 #0000ff\n") != NULL);
    teardown();

    /* A start reads the colors back. */
    CHECK(saved != NULL);
    setup(saved != NULL ? saved : "");
    free(saved);
    CHECK(run("t::scheme") == 0);
    CHECK_TEXT(text_result, "dark");
    CHECK(run("colors::get text") == 0);
    CHECK_TEXT(text_result, "#112233 on #445566");
    CHECK(run("colors::get match") == 0);
    CHECK_TEXT(text_result, "#ff0000 on #0000ff");
    teardown();
}


static void
make_text_file(const char *name, int lines)
{
    char path[PATH_MAX * 2];
    FILE *stream;
    int i;

    helper_path(project, name, path, sizeof path);
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    for (i = 1; stream != NULL && i <= lines; i++) {
        fprintf(stream, "line %d of %s\n", i, name);
    }
    if (stream != NULL) {
        fclose(stream);
    }
}


static void
test_state_primitives(void)
{
    setup("");
    CHECK(run("state_history_add search needle") == 0 && int_result == 1);
    CHECK(run("state_history_add search hay") == 0 && int_result == 1);
    CHECK(run("state_history_add search needle") == 0 && int_result == 1);
    CHECK(run("state_history_count search") == 0 && int_result == 2);
    CHECK(run("state_history_count nothing") == 0 && int_result == 0);
    CHECK(run("t::hist search 0") == 0);
    CHECK_TEXT(text_result, "needle");
    CHECK(run("t::hist search 1") == 0);
    CHECK_TEXT(text_result, "hay");
    CHECK(run("t::hist search 2") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("t::hist search -1") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("state_history_add password hunter2") == 0);
    CHECK(int_result == 0);
    CHECK(run("t::hist password 0") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("session::remember edit \"src/main.c\"") == 0);
    CHECK(run("session::newest edit") == 0);
    CHECK_TEXT(text_result, "src/main.c");
    CHECK(run("session::count edit") == 0 && int_result == 1);
    CHECK(run("session::newest nothing") == 0);
    CHECK_TEXT(text_result, "");

    CHECK(run("state_bookmark_set 3 \"/abs/x.c\" 12 4") == 0);
    CHECK(int_result == 1);
    CHECK(run("t::mark 3") == 0);
    CHECK_TEXT(text_result, "/abs/x.c:12,4");
    CHECK(run("t::mark 4") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("state_bookmark_set 100 \"/abs/x.c\" 1 1") == 0);
    CHECK(int_result == 0);
    CHECK(run("state_bookmark_set -1 \"/abs/x.c\" 1 1") == 0);
    CHECK(int_result == 0);
    CHECK(run("state_bookmark_set 5 \"/abs/y.c\" -4 0") == 0);
    CHECK(run("t::mark 5") == 0);
    CHECK_TEXT(text_result, "/abs/y.c:1,1");
    CHECK(run("t::mark 100") == 0);
    CHECK_TEXT(text_result, "-");

    CHECK(run("t::scrap") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("state_scrap_set line \"a\\nb\"") == 0 && int_result == 1);
    CHECK(run("t::scrap") == 0);
    CHECK_TEXT(text_result, "line|a\nb");
    CHECK(run("state_scrap_set Bad x") == 0 && int_result == 0);

    CHECK(run("t::search") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("state_search_set \"a b\" \"c\" 1 0 1 0") == 0);
    CHECK(int_result == 1);
    CHECK(run("t::search") == 0);
    CHECK_TEXT(text_result, "a b|c|1010");

    CHECK(run("state_section_set windows \"split=h 0.5\\nview=1\"") == 0);
    CHECK(int_result == 1);
    CHECK(run("t::section windows") == 0);
    CHECK_TEXT(text_result, "split=h 0.5\nview=1\n");
    CHECK(run("state_section_set files x") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "not allowed") != NULL);
    CHECK(run("state_section_set windows \"\"") == 0 && int_result == 1);
    CHECK(run("t::section windows") == 0);
    CHECK_TEXT(text_result, "-");
    CHECK(run("state_section_set w \"[bad]\"") == 0 && int_result == 0);
    teardown();
}


/* The session file of a project in the state directory of the tests. */
static void
session_file_of(const char *directory, char *path, size_t size)
{
    struct statedir sd;

    statedir_init(&sd);
    CHECK(statedir_locate(&sd, state_root, NULL, NULL) == 0);
    CHECK(statedir_session_path(&sd, directory, path, size) == 0);
}


static void
test_session_cycle(void)
{
    char path[PATH_MAX * 2];
    char note[512];
    char *bytes;
    size_t length = 0;
    char statefile[PATH_MAX * 2];
    char project_b[PATH_MAX * 2];

    helper_path(project, ".b", project_b, sizeof project_b);
    CHECK(config_make_path(project) == 0);
    make_text_file("a.txt", 40);
    make_text_file("b.txt", 40);
    helper_path(project, "a.txt", path, sizeof path);
    session_file_of(project, statefile, sizeof statefile);

    /* A first session: open a file, go somewhere, save the state. */
    setup("");
    CHECK(run("state_restore") == 0 && int_result == 0);
    CHECK(macro_message_count(editor.engine) == 0);
    CHECK(editor_open(&editor, path, note, sizeof note) != FILES_ERROR);
    view_validate(&editor.view);
    view_goto(&editor.view, 14, 5);
    editor.view.top = 8;
    CHECK(run("state_save") == 0 && int_result == 1);
    CHECK(helper_exists(statefile) != 0);
    bytes = helper_get(statefile, &length);
    CHECK(bytes != NULL && strstr(bytes, "file=\"a.txt\"\n") != NULL);
    CHECK(bytes != NULL && strstr(bytes, "top=") == NULL);
    CHECK(bytes != NULL && strstr(bytes, "last=\"a.txt\" at=15,6\n") != NULL);
    free(bytes);
    {
        struct statedir_record record;
        char message[PATH_MAX * 2];

        CHECK(statedir_record_get(&env->dir, path, &record, message,
                                  sizeof message) == STATEDIR_OK);
        CHECK(record.line == 15 && record.column == 6);
        CHECK(record.top_line == 9 && record.top_column == 1);
        CHECK(record.has_stat == 1 && record.size > 0);
    }
    CHECK(helper_exists(project_b) == 0);
    CHECK(run("session::save") == 0);
    CHECK_TEXT(message_of(), "Session saved.");
    teardown();

    /* The next start restores it where it was left. */
    setup("tabs::txt = 4\n");
    CHECK(env->state.file_count == 1);
    CHECK(env->state.files[0].line == 15 && env->state.files[0].top_line == 9);
    CHECK(run("state_restore") == 0 && int_result == 1);
    CHECK(editor.file.path != NULL && strcmp(editor.file.path, path) == 0);
    CHECK(editor.view.line == 14 && editor.view.column == 5);
    CHECK(editor.view.top == 8);
    CHECK(strstr(message_of(), "Restored ") != NULL);
    CHECK(file_is_modified(&editor.file) == 0);
    CHECK(buffer_next_tab_stop(editor.buffer, 0) == 4);
    /* Edit b.txt: the session now lists b first and keeps a. */
    {
        char other[PATH_MAX * 2];

        helper_path(project, "b.txt", other, sizeof other);
        CHECK(editor_open(&editor, other, note, sizeof note) != FILES_ERROR);
        view_validate(&editor.view);
        view_goto(&editor.view, 2, 0);
    }
    CHECK(run("session::save") == 0);
    teardown();

    /* A file which is gone is reported and the next one is used; a buffer
     * with changes is not replaced. */
    CHECK(remove(path) == 0);
    setup("");
    CHECK(env->state.file_count == 2);
    CHECK(run("state_restore") == 0 && int_result == 1);
    CHECK(editor.file.path != NULL && strstr(editor.file.path, "b.txt") !=
          NULL);
    CHECK(editor.view.line == 2);
    teardown();

    setup("");
    CHECK(buffer_insert(editor.buffer, 0, 0, "x", 1) == 0);
    CHECK(run("state_restore") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "has changes") != NULL);
    CHECK(editor.file.path == NULL);
    teardown();

    /* Every file gone: a message, no empty buffer. */
    helper_path(project, "b.txt", path, sizeof path);
    CHECK(remove(path) == 0);
    setup("");
    CHECK(run("state_restore") == 0 && int_result == 0);
    CHECK(strstr(message_of(), "missing") != NULL);
    CHECK(message_is_error() != 0);
    CHECK(editor.file.path == NULL);
    CHECK(buffer_line_count(editor.buffer) == 0);
    teardown();

    /* A file which does not exist is not noted in the session. */
    helper_path(project, "never.txt", path, sizeof path);
    setup("");
    CHECK(editor_open(&editor, path, note, sizeof note) == FILES_NEW);
    {
        size_t before = env->state.file_count;
        size_t i;

        CHECK(run("state_save") == 0 && int_result == 1);
        CHECK(env->state.file_count == before);
        for (i = 0; i < env->state.file_count; i++) {
            CHECK(strcmp(env->state.files[i].path, path) != 0);
        }
        CHECK(env->state.has_last == 0 ||
              strcmp(env->state.last_path, path) != 0);
    }
    teardown();

    /* Problems of the state file are among the notes of the start. */
    {
        char text[PATH_MAX * 2];

        snprintf(text, sizeof text, "[session]\nproject=\"%s\"\n[files]\n"
                 "file=\"a.txt\" top=x\n", project);
        CHECK(helper_put(statefile, text, strlen(text)) == 0);
    }
    setup("");
    CHECK(strstr(env->notes, "lmsb: state ") != NULL);
    CHECK(strstr(env->notes, "line 4: 'top' is not LINE,COLUMN") != NULL);
    teardown();

    /* A state file of a newer version is moved aside whole, and said so;
     * the next save writes a good file. */
    {
        char text[PATH_MAX * 2];

        snprintf(text, sizeof text, "[session]\nversion=9\nproject=\"%s\"\n",
                 project);
        CHECK(helper_put(statefile, text, strlen(text)) == 0);
        setup("");
        CHECK(strstr(env->notes, "newer version") != NULL);
        CHECK(strstr(env->notes, ".newer") != NULL);
        CHECK(helper_exists(statefile) == 0);
        {
            char aside[PATH_MAX * 2 + 16];

            snprintf(aside, sizeof aside, "%s.newer", statefile);
            CHECK(helper_file_is(aside, text, strlen(text)));
        }
        CHECK(run("state_save") == 0 && int_result == 1);
        CHECK(helper_exists(statefile) != 0);
    }
    teardown();
}


/* The state directory: records for files opened and left, migration of an
 * old session, no directory made in the project, HOME not set. */
static void
test_state_directory(void)
{
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char note[512];
    char message[PATH_MAX * 2];
    char old[PATH_MAX * 2];
    char text[PATH_MAX * 4];
    struct statedir_record record;
    struct statedir sd;
    char project2[PATH_MAX];
    char marker[PATH_MAX * 2];

    CHECK(config_make_path(project) == 0);
    make_text_file("rec1.txt", 30);
    make_text_file("rec2.txt", 30);
    helper_path(project, "rec1.txt", path, sizeof path);
    helper_path(project, "rec2.txt", other, sizeof other);
    statedir_init(&sd);
    CHECK(statedir_locate(&sd, state_root, NULL, NULL) == 0);

    /* The primitives: a record for a file which was never edited, the
     * directory, and the pruning of nothing. */
    setup("");
    CHECK(run("t::where") == 0);
    CHECK_TEXT(text_result, state_root);
    snprintf(text, sizeof text, "state_file_get \"%s\"", path);
    CHECK(env->dir.root[0] != '\0');
    CHECK(run("state_prune") == 0 && int_result == 0);
    CHECK(statedir_record_get(&env->dir, path, &record, message,
                              sizeof message) == STATEDIR_MISSING);
    snprintf(text, sizeof text, "t::file_put \"%s\" 7 3 2", path);
    CHECK(run(text) == 0 && int_result == 1);
    CHECK(statedir_record_get(&env->dir, path, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.line == 7 && record.column == 3 && record.top_line == 2);
    snprintf(text, sizeof text, "t::file_get \"%s\"", path);
    CHECK(run(text) == 0);
    CHECK_TEXT(text_result, "7,3,2");

    /* A file opened comes back at its place (the record is used when the
     * file is not in a session), a place past the end is clamped. */
    CHECK(editor_open(&editor, path, note, sizeof note) != FILES_ERROR);
    CHECK(editor.view.line == 6 && editor.view.column == 2);
    CHECK(editor.view.top == 1);
    snprintf(text, sizeof text, "t::file_put \"%s\" 5000 90 4000", other);
    CHECK(run(text) == 0 && int_result == 1);
    CHECK(editor_open(&editor, other, note, sizeof note) != FILES_ERROR);
    CHECK(editor.view.line <= buffer_line_count(editor.buffer));
    CHECK(editor.view.line + 3 >= buffer_line_count(editor.buffer));

    /* A file left (another one takes its place) has a record with the place
     * where it was left. */
    view_validate(&editor.view);
    view_goto(&editor.view, 3, 1);
    CHECK(state_file_note(&env->state, other, 1, 1, 1, 1) == 0);
    macro_config_file_left(other, &editor.view);
    CHECK(statedir_record_get(&env->dir, other, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.line == 4 && record.column == 2);
    CHECK(record.has_stat == 1);
    CHECK(record.used > 1000000000LL);
    {
        size_t k;

        /* The file which was left is not in the session any more. */
        for (k = 0; k < env->state.file_count; k++) {
            CHECK(strcmp(env->state.files[k].path, other) != 0);
        }
    }

    /* The bookmarks of a file are kept in the record of the file, and come
     * back into the state when it is opened. */
    CHECK(state_mark_set(&env->state, 7, other, 11, 2) == 0);
    macro_config_file_saved(other, &editor.view);
    CHECK(statedir_record_get(&env->dir, other, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.mark_count == 1 && record.marks[0].number == 7);
    CHECK(record.marks[0].line == 11);

    /* A record which says the same is not written again. */
    helper_ops_start();
    helper_fail_at[HELPER_WRITE] = 1;
    macro_config_file_saved(other, &editor.view);
    CHECK(helper_calls[HELPER_WRITE] == 0);
    CHECK(state_mark_set(&env->state, 8, other, 12, 2) == 0);
    macro_config_file_saved(other, &editor.view);
    CHECK(helper_calls[HELPER_WRITE] != 0);
    helper_ops_stop();
    CHECK(statedir_record_get(&env->dir, other, &record, message,
                              sizeof message) == STATEDIR_OK);
    CHECK(record.mark_count == 1);
    CHECK(state_mark_clear(&env->state, 8) == 0);
    macro_config_file_saved(other, &editor.view);
    CHECK(state_mark_set(&env->state, 7, other, 11, 2) == 0);
    CHECK(state_mark_clear(&env->state, 7) == 0);
    CHECK(editor_open(&editor, other, note, sizeof note) != FILES_ERROR);
    CHECK(state_mark_get(&env->state, 7) != NULL);
    CHECK(state_mark_get(&env->state, 7)->line == 11);
    teardown();

    /* No directory is made in the project. */
    helper_path(project, ".b", marker, sizeof marker);
    CHECK(helper_exists(marker) == 0);

    /* Migration: a session of the old design is read once, the places go
     * into records, and the old file stays. */
    helper_path(root, "proj2", project2, sizeof project2);
    helper_path(project2, ".git", marker, sizeof marker);
    CHECK(config_make_path(marker) == 0);
    helper_path(project2, ".b/session", old, sizeof old);
    helper_path(project2, "m.txt", path, sizeof path);
    CHECK(helper_put(path, "a\nb\nc\nd\n", 8) == 0);
    snprintf(text, sizeof text,
             "[session]\nversion=1\n[files]\nfile=\"m.txt\" top=2,1 "
             "cursor=3,1\n[marks]\nbookmark=4 path=\"m.txt\" at=2,1\n"
             "[history]\nedit=\"old line\"\n[scrap]\ntype=line\n"
             "text=\"s\\n\"\n[extra]\nkept\n");
    {
        char dir[PATH_MAX * 2];

        helper_path(project2, ".b", dir, sizeof dir);
        CHECK(config_make_path(dir) == 0);
    }
    CHECK(helper_put(old, text, strlen(text)) == 0);
    {
        write_config("");
        CHECK(editor_init(&editor, 80, 10) == 0);
        env = malloc(sizeof *env);
        CHECK(env != NULL);
        session_env_init(env);
        memset(&places, 0, sizeof places);
        places.config_override = config_path;
        places.home = root;
        places.state_override = state_root;
        places.directory = project2;
        session_env_load_config(env, &places);
        session_env_start(env, &places, editor.dirs, editor.dir_count);
        CHECK(strstr(env->notes, "left alone") != NULL);
        CHECK(env->state.file_count == 1);
        CHECK(env->state.files[0].line == 3 &&
              env->state.files[0].top_line == 2);
        CHECK(state_mark_get(&env->state, 4) != NULL);
        CHECK(state_history_get(&env->state, "edit") != NULL);
        CHECK(env->state.has_scrap == 1);
        CHECK(state_section_get(&env->state, "extra") != NULL);
        CHECK(statedir_record_get(&env->dir, path, &record, message,
                                  sizeof message) == STATEDIR_OK);
        CHECK(record.line == 3 && record.top_line == 2);
        CHECK(record.mark_count == 1 && record.marks[0].number == 4);
        session_env_free(env);
        free(env);
        env = NULL;
        editor_free(&editor);

        /* The old file is as it was; a second start does not read it. */
        CHECK(helper_file_is(old, text, strlen(text)));
        CHECK(helper_put(old, "[files]\nfile=\"zzz.txt\"\n", 22) == 0);
        env = malloc(sizeof *env);
        CHECK(env != NULL);
        session_env_init(env);
        CHECK(editor_init(&editor, 80, 10) == 0);
        session_env_load_config(env, &places);
        session_env_start(env, &places, editor.dirs, editor.dir_count);
        CHECK(strstr(env->notes, "left alone") == NULL);
        CHECK(env->state.file_count == 1);
        CHECK(strstr(env->state.files[0].path, "m.txt") != NULL);
        session_env_free(env);
        free(env);
        env = NULL;
        editor_free(&editor);
    }
    helper_path(project2, ".b/other", marker, sizeof marker);
    CHECK(helper_exists(marker) == 0);

    /* HOME not set and no LMSB_STATE_DIR: the directory of the
     * configuration, and the start says so. */
    CHECK(editor_init(&editor, 80, 10) == 0);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    CHECK(strstr(env->notes, "HOME is not set") != NULL);
    snprintf(text, sizeof text, "%s/state", root);
    CHECK_TEXT(env->dir.root, text);
    session_env_free(env);
    free(env);
    env = NULL;
    editor_free(&editor);

    /* Nothing at all to say where: a note, and the state is not kept. */
    CHECK(editor_init(&editor, 80, 10) == 0);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    memset(&places, 0, sizeof places);
    places.directory = project;
    session_env_start(env, &places, editor.dirs, editor.dir_count);
    CHECK(strstr(env->notes, "no place for the state") != NULL);
    CHECK(env->dir.root[0] == '\0');
    macro_config_attach(env);
    CHECK(run("state_save") == 0 && int_result == 0);
    macro_config_attach(NULL);
    session_env_free(env);
    free(env);
    env = NULL;
    editor_free(&editor);
}


/* The settings state::prune_days and state::history_lines. */
static void
test_state_settings(void)
{
    struct statedir_record record;
    char message[PATH_MAX * 2];
    char old_path[64];
    char young_path[64];
    char mid_path[64];
    char text[PATH_MAX];
    int i;
    int found = 0;

    /* Two names which fall in the first directory of the pruning. */
    for (i = 0; i < 100000 && found < 3; i++) {
        char name[64];

        snprintf(name, sizeof name, "/gone/p%d", i);
        if ((statedir_hash(name) >> 56) == 0) {
            snprintf(found == 0 ? old_path : found == 1 ? young_path :
                     mid_path, sizeof old_path, "%s", name);
            found++;
        }
    }
    CHECK(found == 3);
    for (i = 0; i < 4; i++) {
        struct statedir sd;

        statedir_init(&sd);
        CHECK(statedir_locate(&sd, state_root, NULL, NULL) == 0);
        statedir_record_init(&record, old_path);
        record.used = 1;
        CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
              STATEDIR_OK);
        statedir_record_init(&record, young_path);
        record.used = 9999999999LL;
        CHECK(statedir_record_put(&sd, &record, message, sizeof message) ==
              STATEDIR_OK);

        /* A record of about 100 days: removed after 30 days, not after
         * 365. */
        statedir_record_init(&record, mid_path);
        record.used = conv_ll(time(NULL)) - 100LL * 86400LL;
        if (i < 3) {
            CHECK(statedir_record_put(&sd, &record, message,
                                      sizeof message) == STATEDIR_OK);
        }

        /* Zero keeps every record; the start prunes the old one otherwise;
         * the macro does the same on request. */
        setup(i == 1 ? "state::prune_days = 30\n" :
              "state::prune_days = 0\n");
        if (i == 0) {
            CHECK(statedir_record_get(&env->dir, old_path, &record, message,
                                      sizeof message) == STATEDIR_OK);
            CHECK(run("state_prune") == 0 && int_result == 0);
            CHECK(statedir_record_get(&env->dir, old_path, &record, message,
                                      sizeof message) == STATEDIR_OK);
            CHECK(statedir_record_get(&env->dir, mid_path, &record, message,
                                      sizeof message) == STATEDIR_OK);
        } else if (i == 1) {
            CHECK(statedir_record_get(&env->dir, old_path, &record, message,
                                      sizeof message) == STATEDIR_MISSING);
            CHECK(statedir_record_get(&env->dir, mid_path, &record, message,
                                      sizeof message) == STATEDIR_MISSING);
        } else if (i == 2) {
            CHECK(run("config_set state::prune_days \"30\"") == 0);
            CHECK(run("state::prune") == 0 && int_result == 2);
            CHECK(strstr(message_of(), "Removed 2 old file records.") !=
                  NULL);
            CHECK(statedir_record_get(&env->dir, mid_path, &record, message,
                                      sizeof message) == STATEDIR_MISSING);
            CHECK(statedir_record_get(&env->dir, old_path, &record, message,
                                      sizeof message) == STATEDIR_MISSING);
        } else {
            /* One record: the message has the singular (C132). */
            CHECK(run("config_set state::prune_days \"30\"") == 0);
            CHECK(run("state::prune") == 0 && int_result == 1);
            CHECK(strstr(message_of(), "Removed 1 old file record.") !=
                  NULL);
            CHECK(strstr(message_of(), "records") == NULL);
        }
        CHECK(statedir_record_get(&env->dir, young_path, &record, message,
                                  sizeof message) == STATEDIR_OK);
        teardown();
        snprintf(text, sizeof text, "%s", state_root);
        helper_remove_tree(text);
    }

    /* The lines of a history. */
    setup("state::history_lines = 3\n");
    for (i = 0; i < 5; i++) {
        snprintf(text, sizeof text, "state_history_add edit \"line%d\"", i);
        CHECK(run(text) == 0 && int_result == 1);
    }
    CHECK(run("state_history_count edit") == 0 && int_result == 3);
    CHECK(run("t::hist edit 0") == 0);
    CHECK_TEXT(text_result, "line4");
    CHECK(run("t::hist edit 2") == 0);
    CHECK_TEXT(text_result, "line2");
    teardown();
    setup("");
    for (i = 0; i < 205; i++) {
        snprintf(text, sizeof text, "state_history_add edit \"line%d\"", i);
        CHECK(run(text) == 0 && int_result == 1);
    }
    CHECK(run("state_history_count edit") == 0 && int_result == 200);
    teardown();
    helper_remove_tree(state_root);
}


static void
test_autosave_primitives(void)
{
    char path[PATH_MAX * 2];
    char note[512];
    char want[PATH_MAX * 2];

    CHECK(config_make_path(project) == 0);
    make_text_file("auto.txt", 3);
    helper_path(project, "auto.txt", path, sizeof path);
    setup("autosave::idle = 3\nautosave::interval = 9\n");
    CHECK(editor_open(&editor, path, note, sizeof note) != FILES_ERROR);
    CHECK(run("t::settings") == 0);
    CHECK_TEXT(text_result, "1,3,9");
    CHECK(run("autosave::now") == 0);
    CHECK_TEXT(message_of(), "Nothing to autosave.");
    CHECK(buffer_insert(editor.buffer, 0, 0, "new ", 4) == 0);
    CHECK(autosave_recovery_path(&env->autosave, path, want, sizeof want) ==
          0);
    CHECK(helper_exists(want) == 0);
    CHECK(run("autosave_now") == 0 && int_result == 1);
    CHECK_TEXT(message_of(), "Autosave complete.");
    CHECK(message_is_error() == 0);
    CHECK(helper_exists(want) != 0);
    CHECK(run("autosave::discard") == 0);
    CHECK(helper_exists(want) == 0);

    CHECK(run("autosave::on 7 20") == 0);
    CHECK_TEXT(message_of(), "Autosave is on.");
    CHECK(run("t::settings") == 0);
    CHECK_TEXT(text_result, "1,7,20");
    CHECK(run("autosave::off") == 0);
    CHECK_TEXT(message_of(), "Autosave is off.");
    CHECK(run("t::settings") == 0);
    CHECK_TEXT(text_result, "0,7,20");
    CHECK(env->autosave.enabled == 0);
    CHECK(run("autosave_set 1 0 5") == 0 && int_result == 0);
    CHECK(run("autosave_set 1 5 0") == 0 && int_result == 0);
    CHECK(run("autosave_set 1 86401 5") == 0 && int_result == 0);
    CHECK(run("autosave_set 5 86400 86400") == 0 && int_result == 1);
    CHECK(run("t::settings") == 0);
    CHECK_TEXT(text_result, "1,86400,86400");

    /* A failure of the write is a message and the number -1. */
    env->autosave.directory[0] = '\0';
    CHECK(run("autosave_now") == 0 && int_result == -1);
    CHECK(message_is_error() != 0);
    CHECK(strstr(message_of(), "Autosave failed") != NULL);
    teardown();
}


/* The tab stops of the extension of a file. */
static void
test_apply_tabs(void)
{
    struct buffer *buffer = buffer_new();
    struct file file;
    char note[512];

    setup("tabs::txt = 4\ntabs::py = 5 9 13\ntabs::bad = 9 4\n");
    file_init(&file, buffer);
    CHECK(buffer_next_tab_stop(buffer, 0) == 8);

    CHECK(file_set_path(&file, "/x/notes.txt", note, sizeof note) ==
          FILES_OK);
    session_env_apply_file(env, &file);
    CHECK(buffer_next_tab_stop(buffer, 0) == 4);
    CHECK(buffer_next_tab_stop(buffer, 4) == 8);
    CHECK(buffer_next_tab_stop(buffer, 5) == 8);

    CHECK(file_set_path(&file, "/x/tool.py", note, sizeof note) == FILES_OK);
    session_env_apply_file(env, &file);
    CHECK(buffer_next_tab_stop(buffer, 0) == 4);
    CHECK(buffer_next_tab_stop(buffer, 4) == 8);
    CHECK(buffer_next_tab_stop(buffer, 8) == 12);
    CHECK(buffer_next_tab_stop(buffer, 12) == 16);

    /* No setting, a bad setting, no extension, a dot in the directory only:
     * the tabs stay as they were. */
    CHECK(file_set_path(&file, "/x/main.c", note, sizeof note) == FILES_OK);
    session_env_apply_file(env, &file);
    CHECK(buffer_next_tab_stop(buffer, 8) == 12);
    CHECK(file_set_path(&file, "/x/main.bad", note, sizeof note) ==
          FILES_OK);
    session_env_apply_file(env, &file);
    CHECK(buffer_next_tab_stop(buffer, 8) == 12);
    CHECK(file_set_path(&file, "/x.txt/readme", note, sizeof note) ==
          FILES_OK);
    session_env_apply_file(env, &file);
    CHECK(buffer_next_tab_stop(buffer, 8) == 12);
    free(file.path);
    file.path = NULL;
    session_env_apply_file(env, &file);
    CHECK(buffer_next_tab_stop(buffer, 8) == 12);

    file_release(&file);
    buffer_free(buffer);
    teardown();
}


static void
test_window_size(void)
{
    struct config config;
    int columns = 0;
    int rows = 0;
    const char *text;

    config_init(&config);
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);

    CHECK(config_set_window_size(&config, 132, 43) == 0);
    CHECK_TEXT(config_get(&config, "window::columns"), "132");
    CHECK_TEXT(config_get(&config, "window::rows"), "43");
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 1);
    CHECK(columns == 132 && rows == 43);
    /* The option which asks for the default ignores the saved size. */
    CHECK(config_window_size(&config, 80, 50, 1, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);
    CHECK(config_window_size(&config, 80, 50, 7, &columns, &rows) == 0);
    config_free(&config);

    /* Missing or bad numbers give the default size, both of them. */
    text = "window::columns = 100\n";
    config_init(&config);
    CHECK(config_parse(&config, text, strlen(text)) == 0);
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);
    config_free(&config);
    text = "window::rows = 60\n";
    config_init(&config);
    CHECK(config_parse(&config, text, strlen(text)) == 0);
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);
    config_free(&config);
    text = "window::columns = 100\nwindow::rows = x\n";
    config_init(&config);
    CHECK(config_parse(&config, text, strlen(text)) == 0);
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);
    config_free(&config);
    text = "window::columns = 5\nwindow::rows = 60\n";
    config_init(&config);
    CHECK(config_parse(&config, text, strlen(text)) == 0);
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);
    config_free(&config);
    text = "window::columns = 100\nwindow::rows = 2000\n";
    config_init(&config);
    CHECK(config_parse(&config, text, strlen(text)) == 0);
    CHECK(config_window_size(&config, 80, 50, 0, &columns, &rows) == 0);
    CHECK(columns == 80 && rows == 50);
    config_free(&config);
}


static void
test_fit_size(void)
{
    int columns;
    int rows;

    /* A size which fits stays. */
    columns = 80;
    rows = 50;
    screen_fit_size(&columns, &rows, 10, 20, 1920, 1200, 20, 5);
    CHECK(columns == 80 && rows == 50);

    /* Larger than the display less the frame: reduced to what fits. */
    columns = 300;
    rows = 100;
    screen_fit_size(&columns, &rows, 10, 20, 1280, 1024, 20, 5);
    CHECK(columns == (1280 - SCREEN_FRAME_WIDTH) / 10);
    CHECK(rows == (1024 - SCREEN_FRAME_HEIGHT) / 20);
    CHECK(columns == 126 && rows == 48);

    /* Each side is reduced by itself. */
    columns = 300;
    rows = 10;
    screen_fit_size(&columns, &rows, 10, 20, 1280, 1024, 20, 5);
    CHECK(columns == 126 && rows == 10);
    columns = 20;
    rows = 100;
    screen_fit_size(&columns, &rows, 10, 20, 1280, 1024, 20, 5);
    CHECK(columns == 20 && rows == 48);

    /* The exact fit stays; one more is reduced. */
    columns = (1280 - SCREEN_FRAME_WIDTH) / 10;
    rows = (1024 - SCREEN_FRAME_HEIGHT) / 20;
    screen_fit_size(&columns, &rows, 10, 20, 1280, 1024, 20, 5);
    CHECK(columns == 126 && rows == 48);
    columns = 127;
    rows = 49;
    screen_fit_size(&columns, &rows, 10, 20, 1280, 1024, 20, 5);
    CHECK(columns == 126 && rows == 48);

    /* A very small display: the minimum size wins. */
    columns = 80;
    rows = 50;
    screen_fit_size(&columns, &rows, 10, 20, 100, 100, 20, 5);
    CHECK(columns == 20 && rows == 5);
    columns = 3;
    rows = 1;
    screen_fit_size(&columns, &rows, 10, 20, 1920, 1200, 20, 5);
    CHECK(columns == 20 && rows == 5);
}


int
main(void)
{
    if (helper_make_root(root, sizeof root, "bmcf") != 0) {
        printf("FAILED: cannot make a directory in TMPDIR\n");

        return 1;
    }
    helper_path(root, "config", config_path, sizeof config_path);
    helper_path(root, "proj", project, sizeof project);
    helper_path(root, "rec", recovery, sizeof recovery);
    helper_path(root, "state", state_root, sizeof state_root);
    {
        char marker[PATH_MAX * 2];

        helper_path(project, ".git", marker, sizeof marker);
        CHECK(config_make_path(marker) == 0);
    }
    test_unattached();
    test_start();
    test_config_primitives();
    test_line_length();
    test_color_primitives();
    test_colors_save();
    test_state_primitives();
    test_session_cycle();
    test_state_directory();
    test_state_settings();
    test_autosave_primitives();
    test_apply_tabs();
    test_window_size();
    test_fit_size();
    helper_remove_tree(root);
    if (failures != 0) {
        printf("test_macro_config: %d checks failed\n", failures);

        return 1;
    }
    printf("test_macro_config: all checks passed\n");

    return 0;
}
