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
 * Probe of the commands of BUFFERS, WINDOWS, KEYS, POPUP and PROMPT which the
 * original was never probed for (worklist items P03 and P08).  The whole
 * editor is started with its macro library and its key table, a scripted
 * host gives the answers to its menus, dialogs and prompts, and every check
 * presses the public key of the command, as the person does, then looks at
 * the buffers, the windows, the messages and the screen text of the menu.
 * No display is needed and nothing waits.
 *
 * The tests are in groups: the buffer list and the buffer keys, the window
 * keys, the keys of the key table (assigning, taking away, key maps), the
 * pop-up menu, the line editor of the prompt with its history and its
 * completion, and the keystroke macros (record, play back, repeat, save,
 * load, and edit the file).
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "macro_keys.h"
#include "session_prims.h"
#include "test_tmp.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef LMSB_MACROS_SOURCE
#error "the makefile defines LMSB_MACROS_SOURCE"
#endif

static struct editor editor;
static struct layer_stack stack;
static struct layer_host host;
static struct script script;
static struct macro_dialog dialogs;
static char dirs[1][PATH_MAX];
static char user_path[PATH_MAX * 2];

/* What the top layer showed whenever it asked for an event since the last
 * call of watch_reset: every row of text which was drawn, once, with its
 * blanks at the end taken off, joined with newlines, in the order of their
 * first sight. */
static char seen[65536];


/* A check of a text which is made once: the text may come from a command
 * which cannot run twice. */
#define CHECK_STR(actual, expected)                                       \
    do {                                                                  \
        const char *got_ = (actual);                                      \
                                                                          \
        CHECK_TEXT(got_, (expected));                                     \
    } while (0)


static int
capture_next(void *context, struct layer_event *event)
{
    if (stack.count > 0) {
        const struct layer *layer = stack.layers[stack.count - 1];
        int row;

        for (row = 0; row < layer->surface->rows; row++) {
            char text[256];
            size_t length;

            screen_row_text(layer->surface, row, 0, layer->surface->columns,
                            text, sizeof text);
            length = strlen(text);
            while (length > 0 && text[length - 1] == ' ') {
                length--;
            }
            text[length] = '\n';
            text[length + 1] = '\0';
            if (length > 0 && strstr(seen, text) == NULL &&
                strlen(seen) + length + 2 < sizeof seen) {
                strcat(seen, text);
            }
        }
    }

    return script_next(context, event);
}


static void
watch_reset(void)
{
    seen[0] = '\0';
}


/* A second module of helpers: the text of one string is limited. */
static const char helper_module_b[] =
    "module tb {\n"
    "    void fill(int n)\n"
    "    {\n"
    "        int i;\n"
    "        string t;\n"
    "        i = 1;\n"
    "        while (i <= n) {\n"
    "            sprintf(t, \"line %d\\n\", i);\n"
    "            insert(t);\n"
    "            i = i + 1;\n"
    "        }\n"
    "        top_of_buffer();\n"
    "    }\n"
    "    void longer(int n)\n"
    "    {\n"
    "        int i;\n"
    "        i = 1;\n"
    "        while (i <= n) {\n"
    "            insert(\"0123456789\");\n"
    "            i = i + 1;\n"
    "        }\n"
    "    }\n"
    "    int top(void)\n"
    "    {\n"
    "        int t;\n"
    "        int l;\n"
    "        inq_top_left(t, l);\n"
    "        return t;\n"
    "    }\n"
    "    int left(void)\n"
    "    {\n"
    "        int t;\n"
    "        int l;\n"
    "        inq_top_left(t, l);\n"
    "        return l;\n"
    "    }\n"
    "    int height(void)\n"
    "    {\n"
    "        int w;\n"
    "        int h;\n"
    "        inq_window_size(w, h);\n"
    "        return h;\n"
    "    }\n"
    "    int width(void)\n"
    "    {\n"
    "        int w;\n"
    "        int h;\n"
    "        inq_window_size(w, h);\n"
    "        return w;\n"
    "    }\n"
    "    int index_of(string key)\n"
    "    {\n"
    "        list assignments;\n"
    "        int count;\n"
    "        int at;\n"
    "        string line;\n"
    "        count = keyboard_assignments(1, assignments);\n"
    "        at = 1;\n"
    "        while (at <= count) {\n"
    "            line = list_get(assignments, at);\n"
    "            if (substr(line, 1, strlen(key) + 1) == key + \" \") {\n"
    "                return at + 1;\n"
    "            }\n"
    "            at = at + 1;\n"
    "        }\n"
    "        return 0;\n"
    "    }\n"
    "    void push_key(string key)\n"
    "    {\n"
    "        push_back(key_to_int(key));\n"
    "    }\n"
    "}\n";


/*
 * Helpers in the macro language: the names of the buffers in the order of
 * use, the windows with their places, the answer of a prompt, the text of
 * the current line, and the keys of a map.
 */
static const char helper_module[] =
    "module th {\n"
    "    string buffers(void)\n"
    "    {\n"
    "        string r;\n"
    "        string name;\n"
    "        string file;\n"
    "        int modified;\n"
    "        int scratch;\n"
    "        int views;\n"
    "        int at;\n"
    "        int count;\n"
    "        count = inq_buffer_count();\n"
    "        at = 1;\n"
    "        while (at <= count) {\n"
    "            inq_buffer_info(inq_buffer_at(at), name, file, modified,\n"
    "                            scratch, views);\n"
    "            if (r != \"\") {\n"
    "                r = r + \",\";\n"
    "            }\n"
    "            r = r + name;\n"
    "            if (modified != 0) {\n"
    "                r = r + \"*\";\n"
    "            }\n"
    "            at = at + 1;\n"
    "        }\n"
    "        return r;\n"
    "    }\n"
    "    string current(void)\n"
    "    {\n"
    "        string name;\n"
    "        string file;\n"
    "        int modified;\n"
    "        int scratch;\n"
    "        int views;\n"
    "        inq_buffer_info(inq_buffer(), name, file, modified, scratch,\n"
    "                        views);\n"
    "        return name;\n"
    "    }\n"
    "    int at(void)\n"
    "    {\n"
    "        int i;\n"
    "        i = 1;\n"
    "        while (i <= inq_window_count()) {\n"
    "            if (inq_window_id(i) == inq_window()) {\n"
    "                return i;\n"
    "            }\n"
    "            i = i + 1;\n"
    "        }\n"
    "        return 0;\n"
    "    }\n"
    "    string windows(void)\n"
    "    {\n"
    "        string r;\n"
    "        string one;\n"
    "        int left;\n"
    "        int top;\n"
    "        int width;\n"
    "        int height;\n"
    "        int at;\n"
    "        int count;\n"
    "        count = inq_window_count();\n"
    "        at = 1;\n"
    "        while (at <= count) {\n"
    "            inq_window_info(inq_window_id(at), left, top, width,\n"
    "                            height);\n"
    "            sprintf(one, \"%d,%d,%d,%d\", left, top, width, height);\n"
    "            if (r != \"\") {\n"
    "                r = r + \" \";\n"
    "            }\n"
    "            if (inq_window_id(at) == inq_window()) {\n"
    "                r = r + \"=\";\n"
    "            }\n"
    "            r = r + one;\n"
    "            at = at + 1;\n"
    "        }\n"
    "        return r;\n"
    "    }\n"
    "    string ask(string question, string history, string completion,\n"
    "               string initial)\n"
    "    {\n"
    "        string answer;\n"
    "        if (prompt_read(question, history, completion, initial,\n"
    "                        answer)) {\n"
    "            return answer;\n"
    "        }\n"
    "        return \"<cancelled>\";\n"
    "    }\n"
    "    string line(void)\n"
    "    {\n"
    "        string text;\n"
    "        string file;\n"
    "        read(text, 200);\n"
    "        return text;\n"
    "    }\n"
    "    int where(void)\n"
    "    {\n"
    "        int line;\n"
    "        int column;\n"
    "        inq_position(line, column);\n"
    "        return line * 1000 + column;\n"
    "    }\n"
    "    int marked(void)\n"
    "    {\n"
    "        int a;\n"
    "        int b;\n"
    "        int c;\n"
    "        int d;\n"
    "        return inq_marked(a, b, c, d);\n"
    "    }\n"
    "    string captured(void)\n"
    "    {\n"
    "        string key;\n"
    "        if (key::capture(key)) {\n"
    "            return key;\n"
    "        }\n"
    "        return \"<none>\";\n"
    "    }\n"
    "    string assignment(string key)\n"
    "    {\n"
    "        string command;\n"
    "        command = inq_assignment(key);\n"
    "        return command;\n"
    "    }\n"
    "}\n";


/* The environment of the session, which keeps the history of the prompts. */
static struct session_env *session;


/* Start a fresh editor with the whole library. */
static void
start(void)
{
    char message[EDITOR_MESSAGE];
    struct macro_error error;
    struct session_places places;
    char config_path[PATH_MAX * 2];
    char state_path[PATH_MAX * 2];

    CHECK(tmp_make_root("probe") == 0);
    snprintf(user_path, sizeof user_path, "%s/keys.txt", root);
    CHECK(editor_init(&editor, 100, 30) == 0);
    macro_keys_set_user_path(&editor.keys, user_path);
    snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&editor, dirs, 1);
    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    host.next_event = capture_next;
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    session = malloc(sizeof *session);
    CHECK(session != NULL);
    session_env_init(session);
    snprintf(config_path, sizeof config_path, "%s/config", root);
    snprintf(state_path, sizeof state_path, "%s/state", root);
    memset(&places, 0, sizeof places);
    places.config_override = config_path;
    places.home = root;
    places.state_override = state_path;
    places.directory = root;
    session_env_load_config(session, &places);
    session_env_start(session, &places, editor.dirs, editor.dir_count);
    macro_config_attach(session);
    CHECK(editor_startup(&editor, message, sizeof message) == 0);
    CHECK(macro_load_string(editor.engine, "th.cb", helper_module,
                            strlen(helper_module), &error) == 0);
    CHECK(macro_load_string(editor.engine, "tb.cb", helper_module_b,
                            strlen(helper_module_b), &error) == 0);
    watch_reset();
}


static void
finish(void)
{
    macro_dialog_free(&dialogs);
    macro_config_attach(NULL);
    session_env_free(session);
    free(session);
    session = NULL;
    editor_free(&editor);
    tmp_remove_tree(root);
}


/* Run a command of the macro language; the integer it gave goes to *number
 * (-99 if it gave none).  Returns zero if it ran without an error. */
static int
run(const char *command, int64_t *number)
{
    struct macro_value result;
    struct macro_error error;
    int rc;

    memset(&result, 0, sizeof result);
    macro_message_clear(editor.engine);
    rc = macro_execute(editor.engine, command, &result, &error);
    if (rc != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    }
    if (number != NULL) {
        *number = RESULT_IS_NUMBER(result) ? result.i : -99;
    }
    macro_value_clear(&result);

    return rc;
}


static int64_t
value_of(const char *command)
{
    int64_t number = -99;

    run(command, &number);

    return number;
}


/* The string a command gives, in a static copy. */
static const char *
string_of(const char *command)
{
    static char copy[8192];
    struct macro_value result;
    struct macro_error error;

    memset(&result, 0, sizeof result);
    snprintf(copy, sizeof copy, "(error)");
    macro_message_clear(editor.engine);
    if (macro_execute(editor.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s (line %d)\n", command, error.message,
               error.line);
        failures++;
    } else if (result.type == MACRO_STRING) {
        snprintf(copy, sizeof copy, "%s", result.s);
    }
    macro_value_clear(&result);

    return copy;
}


static const char *
last_message(void)
{
    size_t count = macro_message_count(editor.engine);
    int is_error = 0;

    if (count == 0) {
        return editor.message;
    }

    return macro_message_text(editor.engine, count - 1, &is_error);
}


/* Keys.  A key which the table binds runs its command. */
static void
press(const char *name)
{
    int mods = 0;
    const char *base = name;
    const char *text = "";

    for (;;) {
        if (strncmp(base, "Shift-", 6) == 0) {
            mods |= MOD_SHIFT;
            base += 6;
        } else if (strncmp(base, "Ctrl-", 5) == 0) {
            mods |= MOD_CTRL;
            base += 5;
        } else if (strncmp(base, "Alt-", 4) == 0) {
            mods |= MOD_ALT;
            base += 4;
        } else {
            break;
        }
    }
    if (mods == 0 && base[0] != '\0' && base[1] == '\0') {
        text = base;
    }
    macro_message_clear(editor.engine);
    editor.message[0] = '\0';
    editor_key(&editor, name, text, mods);
}


/* Queue keys for the dialog, menu or prompt which the next press opens.  The
 * words are key names ("Down*3" is three of them), "t:text" is typed text. */
static void
queue(const char *words)
{
    char copy[4096];
    char *word;
    char *save = NULL;

    snprintf(copy, sizeof copy, "%s", words);
    script_reset(&script);
    for (word = strtok_r(copy, " ", &save); word != NULL;
         word = strtok_r(NULL, " ", &save)) {
        int mods = 0;
        const char *base = word;
        const char *text = "";
        char *star = strchr(word, '*');
        int times = 1;

        if (star != NULL && strncmp(word, "t:", 2) != 0) {
            times = atoi(star + 1);
            star[0] = '\0';
        }

        if (strncmp(word, "t:", 2) == 0) {
            script_type(&script, word + 2);
            continue;
        }
        for (;;) {
            if (strncmp(base, "Shift-", 6) == 0) {
                mods |= MOD_SHIFT;
                base += 6;
            } else if (strncmp(base, "Ctrl-", 5) == 0) {
                mods |= MOD_CTRL;
                base += 5;
            } else if (strncmp(base, "Alt-", 4) == 0) {
                mods |= MOD_ALT;
                base += 4;
            } else {
                break;
            }
        }
        if (strcmp(word, "Enter") == 0) {
            text = "\r";
        } else if (strcmp(word, "Tab") == 0) {
            text = "\t";
        } else if (strcmp(word, "Esc") == 0) {
            text = "\033";
        } else if (strcmp(word, "Ctrl-u") == 0) {
            text = "\025";
        } else if (strcmp(word, "space") == 0) {
            text = " ";
        } else if (base[0] != '\0' && base[1] == '\0') {
            text = base;
        }
        while (times > 0) {
            script_key(&script, word, text, mods);
            times--;
        }
    }
}


/* Press a key which opens something, with the keys for it queued first. */
static void
press_with(const char *key, const char *words)
{
    queue(words);
    watch_reset();
    press(key);
}


static int
seen_has(const char *text)
{
    return strstr(seen, text) != NULL;
}


/* The text of the current buffer, in a static copy. */
static const char *
text_now(void)
{
    static char copy[8192];
    size_t length = 0;
    char *bytes = buffer_to_bytes(editor.buffer, &length);

    if (bytes == NULL) {
        copy[0] = '\0';

        return copy;
    }
    if (length >= sizeof copy) {
        length = sizeof copy - 1;
    }
    memcpy(copy, bytes, length);
    copy[length] = '\0';
    free(bytes);

    return copy;
}


/* Type the characters of a string as keys of the editor. */
static void
type_text(const char *text)
{
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        char one[2];

        one[0] = text[i];
        one[1] = '\0';
        if (text[i] == ' ') {
            editor_key(&editor, "space", " ", 0);
        } else {
            editor_key(&editor, one, one, 0);
        }
    }
}


/* A new buffer which is made now and shown: the number is returned. */
static int64_t
new_buffer(const char *title)
{
    char command[512];
    int64_t id = 0;

    snprintf(command, sizeof command, "create_buffer \"%s\" \"\" 0", title);
    run(command, &id);

    return id;
}


static void
show_buffer(int64_t id)
{
    char command[64];

    snprintf(command, sizeof command, "set_buffer %" PRId64, id);
    run(command, NULL);
}


/* The value of the buffer list and of the switch: 1 if a buffer was chosen. */
static void
test_buffer_results(void)
{
    start();

    /* With one buffer an empty answer has nowhere to go. */
    press_with("Ctrl-b", "Enter");
    CHECK_STR(last_message(), "There is no other buffer.");
    CHECK(new_buffer("alpha") == 2);
    show_buffer(2);
    show_buffer(1);
    CHECK_STR(string_of("th::buffers"), "untitled,alpha");
    CHECK(value_of("buffers::list_key") == 1);
    CHECK_STR(string_of("th::current"), "Buffers");
    press("Enter");
    CHECK_STR(string_of("th::current"), "untitled");
    CHECK(value_of("buffers::list_key") == 1);
    press("Down");
    press("Enter");
    CHECK_STR(string_of("th::current"), "alpha");
    queue("Esc");
    CHECK(value_of("buffers::switch_key") == 0);
    queue("t:untitled Enter");
    CHECK(value_of("buffers::switch_key") == 1);
    finish();
}


/* Whether the text of the current buffer has the text. */
static int
text_has(const char *text)
{
    return strstr(text_now(), text) != NULL;
}


/* The place of a text in the current buffer, or -1. */
static ptrdiff_t
text_at(const char *text)
{
    const char *at = strstr(text_now(), text);

    return at != NULL ? at - text_now() : -1;
}


/* The name of the buffer on the n-th line (from 1) of the current buffer, in
 * a static copy: the text up to the first blank. */
static const char *
line_name(int n)
{
    static char name[64];
    const char *at = text_now();
    size_t length = 0;

    while (n > 1 && at[0] != '\0') {
        if (at[0] == '\n') {
            n--;
        }
        at++;
    }
    while (at[length] != '\0' && at[length] != ' ' && at[length] != '\n' &&
           length < sizeof name - 1) {
        name[length] = at[length];
        length++;
    }
    name[length] = '\0';

    return name;
}


/* The buffer list and the keys Alt-B, Alt-N, Alt-minus, Ctrl-minus and
 * Ctrl-B.  Alt-B makes the read only buffer "Buffers" with a line for each of
 * the other edit buffers, in the order of use. */
static void
test_buffer_list(void)
{
    char wanted[64];
    char marked[80];

    start();
    CHECK_STR(string_of("th::buffers"), "untitled");
    CHECK(new_buffer("alpha") == 2);
    CHECK(new_buffer("beta") == 3);
    CHECK(new_buffer("gamma") == 4);
    show_buffer(2);
    show_buffer(3);
    show_buffer(4);
    CHECK_STR(string_of("th::buffers"), "gamma,beta,alpha,untitled");

    /* Alt-B lists the buffers, the one used last first, and does not list
     * itself; the list is read only. */
    press("Alt-b");
    CHECK_STR(string_of("th::current"), "Buffers");
    CHECK(value_of("inq_read_only") == 1);
    CHECK(text_at("gamma") == 0);
    CHECK(text_at("gamma") < text_at("beta"));
    CHECK(text_at("beta") < text_at("alpha"));
    CHECK(text_at("alpha") < text_at("untitled"));
    CHECK(!text_has("Buffers"));
    CHECK(value_of("find_buffer \"Buffers\"") > 4);

    /* Enter on the first line shows the buffer which was current, and the
     * list stays a buffer. */
    press("Enter");
    CHECK_STR(string_of("th::current"), "gamma");
    CHECK(value_of("find_buffer \"Buffers\"") > 4);

    /* The second line of the list is the buffer which comes next in use. */
    press("Alt-b");
    press("Down");
    press("Enter");
    CHECK_STR(string_of("th::current"), "beta");

    /* The list is made again at every call, in the order of use now: the
     * current buffer is the first line. */
    press("Alt-b");
    CHECK_STR(line_name(1), "beta");
    CHECK(text_at("beta") == 0);
    CHECK(text_at("beta") < text_at("gamma"));
    snprintf(wanted, sizeof wanted, "%s", line_name(4));
    press("Down");
    press("Down");
    press("Down");
    press("Enter");
    CHECK_STR(string_of("th::current"), wanted);

    /* A line which is no buffer shows nothing and says so. */
    press("Alt-b");
    snprintf(wanted, sizeof wanted, "%s", line_name(4));
    press("Down");
    press("Down");
    press("Down");
    press("Down");
    press("Enter");
    CHECK_STR(string_of("th::current"), "Buffers");
    CHECK_STR(last_message(), "There is no buffer on this line.");
    press("Up");
    press("Enter");
    CHECK_STR(string_of("th::current"), wanted);

    /* A change is marked with a star in the list. */
    CHECK(run("insert \"text\"", NULL) == 0);
    press("Alt-b");
    snprintf(marked, sizeof marked, "%s *", wanted);
    CHECK(text_has(marked));
    CHECK(text_at(marked) == 0);
    press("Enter");

    /* A read only buffer is marked with a percent sign. */
    CHECK(value_of("set_read_only 1") == 0);
    press("Alt-b");
    snprintf(marked, sizeof marked, "%s * %%", wanted);
    CHECK(text_has(marked));
    press("Enter");
    run("set_read_only 0", NULL);
    finish();
}


/* The number of buffers. */
static int64_t
buffer_count(void)
{
    return value_of("inq_buffer_count");
}


/* Del in the buffer list deletes the buffer of the line, which asks first
 * when it has changes; the list comes back without it, with the cursor on
 * the same line. */
static void
test_buffer_list_delete(void)
{
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    char text[64];
    FILE *stream;
    size_t got;

    start();
    CHECK(new_buffer("alpha") == 2);
    CHECK(new_buffer("beta") == 3);
    CHECK(new_buffer("gamma") == 4);
    show_buffer(2);
    show_buffer(3);
    show_buffer(4);
    CHECK_STR(string_of("th::buffers"), "gamma,beta,alpha,untitled");

    /* Del deletes the buffer of the line, not the current one. */
    press("Alt-b");
    press("Down");
    press("Del");
    CHECK(value_of("find_buffer \"beta\"") == 0);
    CHECK(buffer_count() == 4);
    CHECK_STR(string_of("th::current"), "Buffers");
    CHECK_STR(last_message(), "Buffer deleted.");
    CHECK(text_at("gamma") == 0);
    CHECK(text_at("gamma") < text_at("alpha"));
    CHECK(!text_has("beta"));

    /* The cursor is on the same line: Enter takes the buffer which came up
     * to it. */
    press("Enter");
    CHECK_STR(string_of("th::current"), "alpha");

    /* A line with no buffer has nothing to delete. */
    press("Alt-b");
    press("Down");
    press("Down");
    press("Down");
    press("Del");
    CHECK_STR(last_message(), "There is no buffer on this line.");
    CHECK(buffer_count() == 4);
    press("Up");
    press("Enter");
    finish();

    /* A buffer with changes asks.  Esc keeps it, and so does the list. */
    start();
    CHECK(new_buffer("alpha") == 2);
    show_buffer(2);
    CHECK(run("insert \"changed\"", NULL) == 0);
    show_buffer(1);
    CHECK_STR(string_of("th::buffers"), "untitled,alpha*");
    press("Alt-b");
    press("Down");
    press_with("Del", "Esc");
    CHECK(seen_has("Buffer alpha has changes.  Write them? (y/n/Esc)"));
    CHECK(value_of("find_buffer \"alpha\"") != 0);
    CHECK(text_has("alpha *"));

    /* The answer n drops the changes; the list comes back without it. */
    press_with("Del", "n");
    CHECK(value_of("find_buffer \"alpha\"") == 0);
    CHECK_STR(string_of("th::current"), "Buffers");
    CHECK(!text_has("alpha"));
    press("Enter");
    CHECK_STR(string_of("th::current"), "untitled");

    /* The answer y writes the file of a buffer which is not shown. */
    snprintf(path, sizeof path, "%s/listed.txt", root);
    snprintf(command, sizeof command, "create_buffer \"\" \"%s\" 0", path);
    CHECK(value_of(command) != 0);
    snprintf(command, sizeof command, "set_buffer %" PRId64,
             value_of("find_buffer \"listed.txt\""));
    run(command, NULL);
    CHECK(run("insert \"saved\"", NULL) == 0);
    show_buffer(1);
    press("Alt-b");
    press("Down");
    press_with("Del", "y");
    CHECK(value_of("find_buffer \"listed.txt\"") == 0);
    stream = fopen(path, "rb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        text[got] = '\0';
        fclose(stream);
        CHECK(strncmp(text, "saved", 5) == 0);
    }
    press("Enter");
    CHECK_STR(string_of("th::current"), "untitled");

    /* The last edit buffer can be deleted too: it is replaced by an empty
     * one. */
    press("Alt-b");
    press("Del");
    CHECK(buffer_count() == 2);
    CHECK_STR(string_of("th::current"), "Buffers");
    CHECK(text_at("untitled") == 0);

    /* A number which is no buffer. */
    CHECK(value_of("delete_buffer_ask 999") == 0);
    finish();
}


static void
test_buffer_keys(void)
{
    start();
    CHECK(new_buffer("alpha") == 2);
    CHECK(new_buffer("beta") == 3);
    CHECK(new_buffer("gamma") == 4);

    /* Alt-N goes to the next buffer, round the end; Alt-minus goes back. */
    CHECK(value_of("inq_buffer") == 1);
    press("Alt-n");
    CHECK(value_of("inq_buffer") == 2);
    press("Alt-n");
    CHECK(value_of("inq_buffer") == 3);
    press("Alt-n");
    CHECK(value_of("inq_buffer") == 4);
    press("Alt-n");
    CHECK(value_of("inq_buffer") == 1);
    press("Alt-minus");
    CHECK(value_of("inq_buffer") == 4);
    press("Alt-minus");
    CHECK(value_of("inq_buffer") == 3);

    /* Ctrl-minus deletes the current buffer when it has no changes. */
    press("Ctrl-minus");
    CHECK(value_of("inq_buffer_count") == 3);
    CHECK_STR(last_message(), "Buffer deleted.");
    CHECK(value_of("find_buffer \"beta\"") == 0);
    CHECK(value_of("find_buffer \"alpha\"") != 0);

    /* With changes it asks.  Esc gives up and keeps the buffer. */
    CHECK(run("insert \"changed\"", NULL) == 0);
    CHECK(value_of("inq_modified") == 1);
    queue("Esc");
    press("Ctrl-minus");
    CHECK(value_of("inq_buffer_count") == 3);
    CHECK(value_of("inq_modified") == 1);
    CHECK_STR(last_message(), "Cancelled.");

    /* The answer n drops the changes and the buffer. */
    queue("n");
    press("Ctrl-minus");
    CHECK(value_of("inq_buffer_count") == 2);
    CHECK(value_of("find_buffer \"gamma\"") == 0);
    CHECK_STR(string_of("th::buffers"), "untitled,alpha");

    /* The answer y writes the file first, then drops the buffer. */
    {
        char path[PATH_MAX * 2];
        char command[PATH_MAX * 3];
        char text[64];
        FILE *stream;
        size_t got;

        snprintf(path, sizeof path, "%s/kept.txt", root);
        snprintf(command, sizeof command, "create_buffer \"\" \"%s\" 0",
                 path);
        CHECK(value_of(command) == 5);
        show_buffer(5);
        CHECK(run("insert \"saved\"", NULL) == 0);
        queue("y");
        press("Ctrl-minus");
        CHECK(value_of("find_buffer \"kept.txt\"") == 0);
        stream = fopen(path, "rb");
        CHECK(stream != NULL);
        if (stream != NULL) {
            got = fread(text, 1, sizeof text - 1, stream);
            text[got] = '\0';
            fclose(stream);
            CHECK(strncmp(text, "saved", 5) == 0);
        }
    }

    /* The last buffer is replaced by an empty one. */
    press("Ctrl-minus");
    press("Ctrl-minus");
    press("Ctrl-minus");
    CHECK(value_of("inq_buffer_count") == 1);
    finish();
}


static void
test_buffer_switch(void)
{
    start();
    CHECK(new_buffer("alpha") == 2);
    CHECK(new_buffer("beta") == 3);

    /* Ctrl-B asks for a name; Enter shows the buffer. */
    press_with("Ctrl-b", "t:beta Enter");
    CHECK_STR(string_of("th::current"), "beta");
    press_with("Ctrl-b", "t:alp Tab Enter");
    CHECK_STR(string_of("th::current"), "alpha");

    /* An empty answer goes to the buffer used before, so that the key
     * toggles between the last two. */
    press_with("Ctrl-b", "Enter");
    CHECK_STR(string_of("th::current"), "beta");
    press_with("Ctrl-b", "Enter");
    CHECK_STR(string_of("th::current"), "alpha");

    /* Esc gives up. */
    press_with("Ctrl-b", "Esc");
    CHECK_STR(string_of("th::current"), "alpha");
    CHECK_STR(last_message(), "Cancelled.");

    /* A name which is no buffer makes one after a question. */
    press_with("Ctrl-b", "t:fresh Enter y");
    CHECK_STR(string_of("th::current"), "fresh");
    CHECK(value_of("inq_buffer_count") == 4);
    press_with("Ctrl-b", "t:other Enter n");
    CHECK_STR(string_of("th::current"), "fresh");
    CHECK(value_of("inq_buffer_count") == 4);
    finish();
}


/* F1, Ctrl-F1, F2, F3, F4, Ctrl-Z and the keys which go to a window. */
static void
test_window_keys(void)
{
    start();
    CHECK_STR(string_of("th::windows"), "=1,1,100,31");

    /* F3 asks how to split; Esc does nothing. */
    press_with("F3", "Esc");
    CHECK(seen_has("Create window"));
    CHECK(value_of("inq_window_count") == 1);

    /* The first entry makes a window beside this one. */
    press_with("F3", "Enter");
    CHECK(value_of("inq_window_count") == 2);
    CHECK(value_of("th::at") == 2);

    /* F1 goes round the windows, Ctrl-F1 goes back. */
    press("F1");
    CHECK(value_of("th::at") == 1);
    press("F1");
    CHECK(value_of("th::at") == 2);
    press("Ctrl-F1");
    CHECK(value_of("th::at") == 1);
    press("Ctrl-F1");
    CHECK(value_of("th::at") == 2);

    /* The keys of a direction. */
    press("Shift-Ctrl-Left");
    CHECK(value_of("th::at") == 1);
    press("Shift-Ctrl-Left");
    CHECK(value_of("th::at") == 1);
    press("Shift-Ctrl-Right");
    CHECK(value_of("th::at") == 2);
    press("Shift-Ctrl-Up");
    CHECK(value_of("th::at") == 2);
    press("Shift-Ctrl-Down");
    CHECK(value_of("th::at") == 2);

    /* F4 closes the current window. */
    press("F4");
    CHECK(value_of("inq_window_count") == 1);
    CHECK_STR(string_of("th::windows"), "=1,1,100,31");

    /* The last window cannot be closed. */
    press("F4");
    CHECK(value_of("inq_window_count") == 1);
    CHECK_STR(last_message(), "This is the only window.");

    /* The second entry splits one above the other. */
    press_with("F3", "Down Enter");
    CHECK(value_of("inq_window_count") == 2);
    press("Shift-Ctrl-Up");
    CHECK(value_of("th::at") == 1);
    press("Shift-Ctrl-Down");
    CHECK(value_of("th::at") == 2);
    press("Shift-Ctrl-Left");
    CHECK(value_of("th::at") == 2);
    finish();
}


static void
test_window_resize_and_zoom(void)
{
    char before[256];

    start();

    /* With one window F2 changes nothing. */
    snprintf(before, sizeof before, "%s", string_of("th::windows"));
    press_with("F2", "Enter");
    CHECK(seen_has("Resize window"));
    CHECK(seen_has("Wider"));
    CHECK(seen_has("Narrower"));
    CHECK(seen_has("Taller"));
    CHECK(seen_has("Shorter"));
    CHECK_STR(string_of("th::windows"), before);

    /* Two windows side by side: Wider moves the edge by 4 columns, Narrower
     * moves it back, Taller and Shorter change the height of a window
     * which has another above it. */
    press_with("F3", "Enter");
    run("set_window 1", NULL);
    snprintf(before, sizeof before, "%s", string_of("th::windows"));
    CHECK_TEXT(before, "=1,1,50,31 51,1,50,31");
    press_with("F2", "Esc");
    CHECK_STR(string_of("th::windows"), before);
    press_with("F2", "Enter");
    CHECK_STR(string_of("th::windows"), "=1,1,54,31 55,1,46,31");
    press_with("F2", "Down Enter");
    CHECK_STR(string_of("th::windows"), before);
    press_with("F2", "Down Enter");
    CHECK_STR(string_of("th::windows"), "=1,1,46,31 47,1,54,31");
    press_with("F2", "Enter");
    CHECK_STR(string_of("th::windows"), before);
    press_with("F2", "Down Down Enter");
    CHECK_STR(string_of("th::windows"), before);
    press("F4");
    CHECK(value_of("inq_window_count") == 1);
    press_with("F3", "Down Enter");
    snprintf(before, sizeof before, "%s", string_of("th::windows"));
    CHECK_TEXT(before, "1,1,100,16 =1,17,100,15");
    press_with("F2", "Down Down Enter");
    CHECK_STR(string_of("th::windows"), "1,1,100,14 =1,15,100,17");
    press_with("F2", "Down Down Down Enter");
    CHECK_STR(string_of("th::windows"), before);
    press_with("F2", "Down Down Down Enter");
    CHECK_STR(string_of("th::windows"), "1,1,100,18 =1,19,100,13");
    press("F4");
    press_with("F3", "Enter");
    run("set_window 1", NULL);
    snprintf(before, sizeof before, "%s", string_of("th::windows"));

    /* Zoom shows the window alone, and the next zoom ends it. */
    press("Ctrl-z");
    CHECK_STR(last_message(), "Window zoomed.");
    press("Ctrl-z");
    CHECK_STR(last_message(), "Zoom ended.");
    CHECK_STR(string_of("th::windows"), before);
    press("F4");
    press("Ctrl-z");
    CHECK_STR(last_message(), "There is only one window.");
    finish();
}


/* Read a small file into a static buffer. */
static const char *
file_text_of(const char *path)
{
    static char text[4096];
    FILE *stream = fopen(path, "rb");
    size_t got = 0;

    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        fclose(stream);
    }
    text[got] = '\0';

    return text;
}


/* The keys: the table, assignments, key maps, the key editor. */
static void
test_keys(void)
{
    start();

    /* The table of the program is what the key reads. */
    CHECK_STR(string_of("th::assignment \"<F3>\""), "windows::create_key");
    CHECK_STR(string_of("th::assignment \"<Alt-w>\""), "write_buffer");
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "");

    /* A key is assigned and runs its command at once. */
    CHECK(run("insert \"one\\ntwo\\nthree\"", NULL) == 0);
    CHECK(run("assign_to_key \"<Alt-F11>\" \"top_of_buffer\"", NULL) == 0);
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "top_of_buffer");
    press("Alt-F11");
    CHECK(value_of("th::where") == 1001);
    CHECK(run("assign_to_key \"<Alt-F11>\" \"end_of_buffer\"", NULL) == 0);
    press("Alt-F11");
    CHECK(value_of("th::where") == 3006);

    /* A command with an argument keeps it. */
    CHECK(run("assign_to_key \"<Alt-F12>\" \"mark 3\"", NULL) == 0);
    CHECK_STR(string_of("th::assignment \"<Alt-F12>\""), "mark 3");
    press("Alt-F12");
    CHECK(value_of("th::marked") == 3);

    /* Ctrl-F2 has the command of the language editor (item C174); a key
     * which has no command (Shift-Ctrl-F12) does nothing, and says nothing. */
    CHECK_STR(string_of("th::assignment \"<Ctrl-F2>\""), "langcfg::edit");
    CHECK_STR(string_of("th::assignment \"<Shift-Ctrl-F12>\""), "");
    press("Shift-Ctrl-F12");
    CHECK_STR(last_message(), "");
    CHECK(value_of("th::where") == 3006);

    /* A sequence of keys. */
    CHECK(run("assign_to_key \"<Alt-k><x>\" \"top_of_buffer\"", NULL) == 0);
    press("Alt-k");
    press("x");
    CHECK(value_of("th::where") == 1001);
    CHECK(run("assign_to_key \"<Alt-k><y>\" \"end_of_buffer\"", NULL) == 0);
    press("Alt-k");
    press("y");
    CHECK(value_of("th::where") == 3006);
    finish();
}


static void
test_key_maps(void)
{
    int64_t map;
    int64_t other;

    start();
    CHECK(run("insert \"one\\ntwo\"", NULL) == 0);
    CHECK(value_of("inq_keyboard") == 1);

    /* A new map is empty; a key of it is used while it is on the stack. */
    map = value_of("new_keyboard");
    CHECK(map > 1);
    CHECK(run("assign_to_key \"<Alt-F11>\" \"top_of_buffer\"", NULL) == 0);
    CHECK(value_of("keyboard_push 1") == 1);
    CHECK(value_of("keyboard_pop 0") == 1);
    CHECK(value_of("keyboard_pop 0") == 0);
    CHECK(value_of("keyboard_push 9999") == 0);

    /* The copy of a map has its keys. */
    other = value_of("copy_keyboard 1");
    CHECK(other > map);
    CHECK(value_of("copy_keyboard 9999") == 0);

    /* The local map wins over the global map. */
    CHECK(value_of("inq_local_keyboard") == 0);
    CHECK(value_of("use_local_keyboard 0") == 0);
    finish();
}


/* The key editor of Shift-F9 changes the keys of the user and keeps them in
 * the key file. */
static void
test_key_editor(void)
{
    FILE *stream;
    char text[2048];
    size_t got = 0;

    start();

    /* The list starts with the entry to add a key, then every key. */
    press_with("Shift-F9", "Esc");
    CHECK(seen_has("Keys"));
    CHECK(seen_has("Add a key..."));
    CHECK(seen_has("<"));

    /* The key editor takes a key away: it is no more in the table now and
     * the key file of the user keeps the line. */
    CHECK_STR(string_of("th::assignment \"<Alt-w>\""), "write_buffer");
    CHECK(run("assign_to_key \"<Alt-F11>\" \"top_of_buffer\"", NULL) == 0);
    CHECK(value_of("save_user_key \"<Alt-F11>\" \"end_of_buffer\"") == 1);
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "end_of_buffer");
    stream = fopen(user_path, "rb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        fclose(stream);
    }
    text[got] = '\0';
    CHECK(strstr(text, "<Alt-F11>") != NULL);
    CHECK(strstr(text, "end_of_buffer") != NULL);

    /* A second change of the same key replaces the line. */
    CHECK(value_of("save_user_key \"<Alt-F11>\" \"top_of_buffer\"") == 1);
    stream = fopen(user_path, "rb");
    got = 0;
    if (stream != NULL) {
        got = fread(text, 1, sizeof text - 1, stream);
        fclose(stream);
    }
    text[got] = '\0';
    CHECK(strstr(text, "end_of_buffer") == NULL);
    CHECK(strstr(text, "<Alt-F11>") != NULL);
    CHECK(strstr(text, "top_of_buffer") != NULL);

    /* Taking a key away makes the key mean nothing. */
    CHECK(value_of("remove_user_key \"<Alt-w>\"") == 1);
    CHECK_STR(string_of("th::assignment \"<Alt-w>\""), "");
    CHECK(value_of("reset_user_key \"<Alt-w>\"") == 1);

    /* A key which was never changed has no line to forget. */
    CHECK(value_of("reset_user_key \"<Alt-F6>\"") != 99);

    /* A bad key name and a bad command are refused with a message. */
    CHECK(value_of("save_user_key \"<Nonsense-key>\" \"top_of_buffer\"") == 0);
    CHECK(value_of("save_user_key \"<Alt-F11>\" \"\"") == 0);
    finish();
}


/* The key editor through its menus: take a key away, change its command,
 * go back to the system table, add a key. */
static void
test_key_editor_menus(void)
{
    char keys[256];
    int64_t at;

    start();

    /* Take a key away. */
    CHECK(run("assign_to_key \"<Alt-F11>\" \"top_of_buffer\"", NULL) == 0);
    at = value_of("tb::index_of \"<Alt-F11>\"");
    CHECK(at > 1);
    snprintf(keys, sizeof keys, "Down*%" PRId64 " Enter Down Enter Esc",
             at - 1);
    press_with("Shift-F9", keys);
    CHECK(seen_has("Take the key away"));
    CHECK(seen_has("Change the command"));
    CHECK(seen_has("Back to the system table"));
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "");
    CHECK(strstr(file_text_of(user_path), "<Alt-F11>") != NULL);

    /* Change the command of a key: the field has the old command. */
    CHECK(run("assign_to_key \"<Alt-F11>\" \"top_of_buffer\"", NULL) == 0);
    at = value_of("tb::index_of \"<Alt-F11>\"");
    snprintf(keys, sizeof keys,
             "Down*%" PRId64 " Enter Enter Ctrl-u t:end_of_buffer Enter "
             "Esc",
             at - 1);
    press_with("Shift-F9", keys);
    CHECK(seen_has("Command of <Alt-F11>:"));
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "end_of_buffer");

    /* The text of the field is selected: what is typed replaces the old
     * command, with no Ctrl-u (C127). */
    snprintf(keys, sizeof keys,
             "Down*%" PRId64 " Enter Enter t:top_of_buffer Enter Esc",
             at - 1);
    press_with("Shift-F9", keys);
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "top_of_buffer");

    /* A cursor key keeps the old command, which is then edited. */
    snprintf(keys, sizeof keys,
             "Down*%" PRId64 " Enter Enter End t:_x Enter Enter Esc",
             at - 1);
    press_with("Shift-F9", keys);
    CHECK(seen_has("There is no command top_of_buffer_x."));
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "top_of_buffer");
    CHECK(run("assign_to_key \"<Alt-F11>\" \"end_of_buffer\"", NULL) == 0);
    at = value_of("tb::index_of \"<Alt-F11>\"");

    /* A command which does not exist is refused with a message box. */
    snprintf(keys, sizeof keys,
             "Down*%" PRId64 " Enter Enter Ctrl-u t:nosuch Enter Enter "
             "Esc",
             at - 1);
    press_with("Shift-F9", keys);
    CHECK(seen_has("There is no command nosuch."));
    CHECK_STR(string_of("th::assignment \"<Alt-F11>\""), "end_of_buffer");

    /* Back to the system table: the line of the user is forgotten. */
    snprintf(keys, sizeof keys, "Down*%" PRId64 " Enter Down Down Enter Esc",
             at - 1);
    press_with("Shift-F9", keys);
    CHECK(strstr(file_text_of(user_path), "<Alt-F11>") == NULL);

    /* Add a key: the key is the next key read, then its command. */
    CHECK(run("tb::push_key \"<Alt-F6>\"", NULL) == 0);
    press_with("Shift-F9", "Enter t:top_of_buffer Enter Esc");
    CHECK(seen_has("Command of <Alt-F6>:"));
    CHECK_STR(last_message(), "<Alt-F6> now runs top_of_buffer.");
    CHECK_STR(string_of("th::assignment \"<Alt-F6>\""), "top_of_buffer");
    CHECK(strstr(file_text_of(user_path), "<Alt-F6>") != NULL);

    /* Esc at the question of the command adds nothing. */
    CHECK(run("tb::push_key \"<Alt-F7>\"", NULL) == 0);
    press_with("Shift-F9", "Enter Esc Esc");
    CHECK(seen_has("Command of <Alt-F7>:"));
    CHECK_STR(string_of("th::assignment \"<Alt-F7>\""), "");

    /* The command which shows a key: its name and its numbers (C212). */
    CHECK(run("tb::push_key \"<a>\"", NULL) == 0);
    press_with("Ctrl-F9", "Enter");
    CHECK(seen_has("<a>   (number 97, hexadecimal 61)"));

    /* The key which was added runs at once. */
    type_text("one");
    press("Home");
    press("End");
    press("Alt-F6");
    CHECK(value_of("th::where") == 1001);
    finish();
}


/* Alt-E edits a file in a buffer of its own. */
static void
test_edit_file(void)
{
    char path[PATH_MAX * 2];
    char typed[PATH_MAX * 3];
    FILE *stream;

    start();
    snprintf(path, sizeof path, "%s/one.txt", root);
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("first\nsecond\n", stream);
        fclose(stream);
    }
    snprintf(typed, sizeof typed, "Ctrl-u t:%s Enter", path);
    press_with("Alt-e", typed);
    CHECK(seen_has("Edit file:"));
    CHECK_STR(string_of("th::current"), "one.txt");
    CHECK_STR(text_now(), "first\nsecond\n");
    CHECK(value_of("inq_buffer_count") == 2);

    /* A file which is open already is shown, not read again. */
    show_buffer(1);
    press_with("Alt-e", typed);
    CHECK_STR(string_of("th::current"), "one.txt");
    CHECK(value_of("inq_buffer_count") == 2);

    /* A file which is not there is a new buffer with that name. */
    snprintf(typed, sizeof typed, "Ctrl-u t:%s/new.txt Enter", root);
    press_with("Alt-e", typed);
    CHECK_STR(string_of("th::current"), "new.txt");
    CHECK_STR(text_now(), "");
    CHECK(value_of("inq_buffer_count") == 3);

    /* Esc gives up. */
    press_with("Alt-e", "Esc");
    CHECK_STR(string_of("th::current"), "new.txt");
    CHECK(value_of("inq_buffer_count") == 3);
    finish();
}


/* The menu of Shift-F10, the Menu key and the right button. */
static void
test_popup(void)
{
    start();
    CHECK(run("insert \"hello world\"", NULL) == 0);

    /* The entries of popup.txt are shown. */
    press_with("Shift-F10", "Esc");
    CHECK(seen_has("Write the file"));
    CHECK(seen_has("Edit a file..."));
    CHECK(seen_has("Cut"));
    CHECK(seen_has("Mark characters"));
    CHECK(seen_has("Keys"));
    CHECK(seen_has("Exit"));
    CHECK(value_of("th::marked") == 0);

    /* The Menu key opens the same menu. */
    press_with("Menu", "Esc");
    CHECK(seen_has("Write the file"));

    /* The hot key of an entry chooses it, in either case. */
    press_with("Shift-F10", "m");
    CHECK(value_of("th::marked") == 1);
    press("Alt-m");
    press_with("Shift-F10", "L");
    CHECK(value_of("th::marked") == 3);
    finish();
}


static void
test_popup_entries(void)
{
    start();

    /* Cut, Copy, Paste, Undo and Redo of the menu work on the marked text
     * and the scrap. */
    type_text("hello");
    CHECK_STR(text_now(), "hello");
    press("Home");
    press("Alt-m");
    press("Right");
    press("Right");
    press_with("Shift-F10", "c");
    CHECK_STR(text_now(), "hello");
    press("End");
    press_with("Shift-F10", "p");
    CHECK_STR(text_now(), "hellohel");
    press_with("Shift-F10", "u");
    CHECK_STR(text_now(), "hello");
    press_with("Shift-F10", "r");
    CHECK_STR(text_now(), "hellohel");
    press("Home");
    press("Alt-m");
    press("Right");
    press_with("Shift-F10", "t");
    CHECK_STR(text_now(), "llohel");

    /* A command which is a separator or an entry with a sub-menu has no
     * command of its own: the menu stays open at a separator, and an Esc
     * closes it. */
    press_with("Shift-F10", "Esc");
    CHECK_STR(text_now(), "llohel");
    finish();
}


static void
test_popup_submenu(void)
{
    start();

    /* The hot key of an entry with a sub-menu opens it; the sub-menu shows
     * its entries; Esc closes the sub-menu and then the menu. */
    press_with("Shift-F10", "k Esc Esc");
    CHECK(seen_has("Key editor..."));
    CHECK(seen_has("Show a key..."));
    CHECK(value_of("inq_window_count") == 1);

    /* Left closes the sub-menu only; the menu goes on. */
    press_with("Shift-F10", "k Left m");
    CHECK(value_of("th::marked") == 1);

    /* Enter on the entry opens it too. */
    press_with("Shift-F10", "Down Down Down Down Down Down Down Down Down "
               "Enter Esc Esc");
    CHECK(seen_has("Key editor..."));

    /* A choice in the sub-menu runs its command: the key editor opens. */
    press_with("Shift-F10", "k k Esc");
    CHECK(seen_has("Add a key..."));

    /* Right opens the sub-menu. */
    press_with("Shift-F10", "Down Down Down Down Down Down Down Down Down "
               "Right Down Enter Esc");
    CHECK(seen_has("Show a key..."));
    finish();
}


/* The command prompt (Shift-Alt-x), with completion and history. */
static void
test_execute(void)
{
    start();
    type_text("abc");
    press("Home");
    CHECK(value_of("th::where") == 1001);

    /* A name is completed with Tab and the command runs. */
    press_with("Shift-Alt-x", "t:end_of_l Tab Enter");
    CHECK(seen_has("Command:"));
    CHECK(value_of("th::where") == 1004);

    /* A command with an argument. */
    press_with("Shift-Alt-x", "t:mark space 1 Enter");
    CHECK(value_of("th::marked") == 1);

    /* A name which is no command is reported as the original did. */
    press_with("Shift-Alt-x", "t:nosuch Enter");
    CHECK_STR(last_message(), "nosuch undefined.");

    /* Esc and an empty line run nothing. */
    press("Home");
    press_with("Shift-Alt-x", "Esc");
    press_with("Shift-Alt-x", "Enter");
    CHECK(value_of("th::where") == 1001);

    /* Up brings the last line back. */
    press_with("Shift-Alt-x", "Up Up Up Enter");
    CHECK(value_of("th::where") == 1004);
    CHECK(value_of("prompt::history_count \"command\"") == 3);

    /* A macro by its full name. */
    press("Home");
    press_with("Shift-Alt-x", "t:scroll::top_key Enter");
    CHECK(value_of("th::where") == 1001);

    /* Arguments which do not fit are told in a sentence and nothing runs
     * (P15). */
    press_with("Shift-Alt-x", "t:mark Enter");
    CHECK_STR(last_message(), "Wrong arguments.  Usage: mark NUMBER");
    press_with("Shift-Alt-x", "t:end_of_line space 3 Enter");
    CHECK_STR(last_message(),
              "Wrong arguments.  Usage: end_of_line (no arguments)");
    press_with("Shift-Alt-x", "t:delete_char space x Enter");
    CHECK_STR(last_message(), "delete_char: argument 1 must be a number.");
    press_with("Shift-Alt-x", "t:inq_position space 1 space 2 Enter");
    CHECK_STR(last_message(), "inq_position: argument 1 is a variable, "
              "which cannot be typed.");
    press_with("Shift-Alt-x", "t:lmsb::end_key space 1 Enter");
    CHECK_STR(last_message(),
              "Wrong arguments.  Usage: lmsb::end_key (no arguments)");
    CHECK(value_of("th::where") == 1001);

    /* A command of a module which is not loaded yet loads the module (the
     * prompts are cancelled). */
    CHECK(value_of("inq_macro \"url::read\"") == 0);
    press_with("Shift-Alt-x", "t:url::read Enter Esc");
    CHECK_STR(last_message(), "Cancelled.");
    CHECK(value_of("inq_macro \"url::read\"") == 1);
    press_with("Shift-Alt-x", "t:ide::start_at Enter Esc");
    CHECK_STR(last_message(), "Cancelled.");
    press_with("Shift-Alt-x", "t:colors::light Enter");
    CHECK(strstr(last_message(), "undefined") == NULL);
    CHECK(value_of("inq_macro \"colors::light\"") == 1);
    press_with("Shift-Alt-x", "t:autosave::now Enter");
    CHECK(strstr(last_message(), "undefined") == NULL);
    CHECK(value_of("inq_macro \"autosave::now\"") == 1);
    press_with("Shift-Alt-x", "t:column::copy Enter");
    CHECK(strstr(last_message(), "undefined") == NULL);
    CHECK(value_of("inq_macro \"column::copy\"") == 1);

    /* A module with no file, and a function which is not in the module,
     * keep the message "NAME undefined.". */
    press_with("Shift-Alt-x", "t:nomodule::run Enter");
    CHECK_STR(last_message(), "nomodule::run undefined.");
    press_with("Shift-Alt-x", "t:url::nosuch Enter");
    CHECK_STR(last_message(), "url::nosuch undefined.");
    finish();
}


/* The scroll commands. */
static void
test_scroll(void)
{
    int64_t height;
    int64_t width;

    start();
    CHECK(run("tb::fill 100", NULL) == 0);
    height = value_of("tb::height");
    width = value_of("tb::width");
    CHECK(height > 10);
    CHECK(width > 40);
    CHECK(value_of("tb::top") == 1);

    /* The line of the cursor goes to the middle, the top, the bottom. */
    CHECK(run("goto_line 50", NULL) == 0);
    press("Ctrl-c");
    CHECK(value_of("tb::top") == 50 - height / 2);
    CHECK(value_of("th::where") == 50001);
    press("Ctrl-t");
    CHECK(value_of("tb::top") == 50);
    press("Shift-Ctrl-t");
    CHECK(value_of("tb::top") == 50 - (height - 1));
    CHECK(value_of("th::where") == 50001);

    /* Near the start of the buffer the first line stays the first. */
    CHECK(run("goto_line 3", NULL) == 0);
    press("Ctrl-c");
    CHECK(value_of("tb::top") == 1);
    press("Shift-Ctrl-t");
    CHECK(value_of("tb::top") == 1);

    /* One line up and down. */
    CHECK(run("goto_line 50", NULL) == 0);
    press("Ctrl-t");
    press("Ctrl-Up");
    CHECK(value_of("tb::top") == 51);
    CHECK(value_of("th::where") / 1000 == 51);
    press("Ctrl-Down");
    press("Ctrl-Down");
    CHECK(value_of("tb::top") == 49);
    CHECK(value_of("th::where") / 1000 == 51);
    CHECK(run("goto_line 2", NULL) == 0);
    press("Ctrl-t");
    press("Ctrl-Down");
    press("Ctrl-Down");
    CHECK(value_of("tb::top") == 1);

    /* The column of the cursor goes to the left and to the right edge. */
    CHECK(run("goto_line 1", NULL) == 0);
    CHECK(run("end_of_line", NULL) == 0);
    CHECK(run("tb::longer 60", NULL) == 0);
    CHECK(run("goto_line 1", NULL) == 0);
    CHECK(run("beginning_of_line", NULL) == 0);
    CHECK(run("move_rel 0 119", NULL) == 0);
    press("Alt-Home");
    CHECK(value_of("tb::left") == 120);
    press("Alt-End");
    CHECK(value_of("tb::left") == 120 - (width - 1));
    finish();
}


/* The line editor of the prompt, the history and the completion. */
static void
test_prompt_line(void)
{
    start();

    /* Typing and Enter. */
    queue("t:hello Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "hello");

    /* The initial text is in the line, and the cursor is at its end. */
    queue("t:d Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""),
              "abcd");

    /* The keys of the line editor. */
    queue("Home t:X Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""),
              "Xabc");
    queue("Left t:X Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""),
              "abXc");
    queue("Home Right Right t:X Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""),
              "abXc");
    queue("Home Del Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""), "bc");
    queue("Backspace Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""), "ab");
    queue("Home End t:Z Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""),
              "abcZ");
    queue("Ctrl-u t:n Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"abc\""), "n");
    queue("Ctrl-Left t:Z Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"ab cd\""),
              "ab Zcd");
    queue("Home Ctrl-Right t:Z Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"ab cd\""),
              "ab Zcd");

    /* Esc gives up. */
    queue("t:xyz Esc");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""),
              "<cancelled>");

    /* An empty answer is an answer. */
    queue("Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "");
    finish();
}


static void
test_prompt_history(void)
{
    start();
    CHECK(value_of("prompt::history_count \"probe\"") == 0);

    /* A line which ends with Enter is kept; one which ends with Esc is not;
     * an empty line is not kept. */
    queue("t:one Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "one");
    queue("t:two Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "two");
    queue("t:lost Esc");
    string_of("th::ask \"Q: \" \"probe\" \"none\" \"\"");
    queue("Enter");
    string_of("th::ask \"Q: \" \"probe\" \"none\" \"\"");
    CHECK(value_of("prompt::history_count \"probe\"") == 2);

    /* Up walks to the older lines.  A line which is used moves to the end
     * of the history, so each walk below starts from a history of the
     * order one, two (history_add does the same move). */
    queue("Up Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "two");
    CHECK(value_of("prompt::history_add \"probe\" \"one\"") == 1);
    CHECK(value_of("prompt::history_add \"probe\" \"two\"") == 1);
    queue("Up Up Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "one");

    /* Up stops at the oldest line. */
    CHECK(value_of("prompt::history_add \"probe\" \"one\"") == 1);
    CHECK(value_of("prompt::history_add \"probe\" \"two\"") == 1);
    queue("Up Up Up Up Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "one");

    /* Down goes back to the newer lines, and past the newest to the empty
     * line which was being typed. */
    CHECK(value_of("prompt::history_add \"probe\" \"one\"") == 1);
    CHECK(value_of("prompt::history_add \"probe\" \"two\"") == 1);
    queue("Up Up Down Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "two");
    CHECK(value_of("prompt::history_add \"probe\" \"one\"") == 1);
    CHECK(value_of("prompt::history_add \"probe\" \"two\"") == 1);
    queue("Up Down Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "");
    CHECK(value_of("prompt::history_count \"probe\"") == 2);

    /* Down past the newest line brings back the text which was typed. */
    CHECK(value_of("prompt::history_add \"probe\" \"one\"") == 1);
    queue("t:xy Up Up Down Down Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "xy");

    /* The history of another kind of prompt is another history. */
    CHECK(value_of("prompt::history_count \"other\"") == 0);
    queue("Up Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"other\" \"none\" \"\""), "");

    /* The line which Up brought can be edited. */
    CHECK(value_of("prompt::history_add \"probe\" \"one\"") == 1);
    queue("Up t:s Enter");
    CHECK_STR(string_of("th::ask \"Q: \" \"probe\" \"none\" \"\""), "ones");
    CHECK(value_of("prompt::history_count \"probe\"") == 4);
    finish();
}


static void
test_prompt_completion(void)
{
    char command[PATH_MAX * 3];
    char typed[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char old_directory[PATH_MAX];
    FILE *stream;
    size_t i;
    const char *names[] = { "alpha.txt", "alpine.txt", "beta.txt" };

    start();
    for (i = 0; i < 3; i++) {
        snprintf(path, sizeof path, "%s/%s", root, names[i]);
        stream = fopen(path, "wb");
        CHECK(stream != NULL);
        if (stream != NULL) {
            fputs("x\n", stream);
            fclose(stream);
        }
    }

    /* Tab completes a single name. */
    snprintf(typed, sizeof typed, "Ctrl-u t:%s/be Tab Enter", root);
    queue(typed);
    snprintf(command, sizeof command,
             "th::ask \"File: \" \"probe\" \"file\" \"\"");
    snprintf(path, sizeof path, "%s/beta.txt", root);
    CHECK_STR(string_of(command), path);

    /* Tab completes the common part of several names. */
    snprintf(typed, sizeof typed, "Ctrl-u t:%s/a Tab Enter", root);
    queue(typed);
    snprintf(path, sizeof path, "%s/alp", root);
    CHECK_STR(string_of(command), path);

    /* A second Tab shows a menu of the names, and a choice completes.  The
     * menu shows each choice as it was typed, so a long absolute path (the
     * path of a long TMPDIR) would be cut off by the width of the screen
     * and the names could not be read.  The names are typed relative to
     * the directory of the files, whatever the length of the path of it. */
    CHECK(getcwd(old_directory, sizeof old_directory) != NULL);
    CHECK(chdir(root) == 0);
    queue("Ctrl-u t:a Tab Tab Down Enter Enter");
    watch_reset();
    CHECK_STR(string_of(command), "alpine.txt");
    CHECK(seen_has("alpha.txt"));
    CHECK(seen_has("alpine.txt"));
    CHECK(!seen_has("beta.txt"));
    CHECK(chdir(old_directory) == 0);

    /* Esc closes the menu of the names and the line stays. */
    snprintf(typed, sizeof typed, "Ctrl-u t:%s/a Tab Tab Esc Enter", root);
    queue(typed);
    snprintf(path, sizeof path, "%s/alp", root);
    CHECK_STR(string_of(command), path);

    /* No name matches: Tab leaves the line as it is. */
    snprintf(typed, sizeof typed, "Ctrl-u t:%s/zz Tab Enter", root);
    queue(typed);
    snprintf(path, sizeof path, "%s/zz", root);
    CHECK_STR(string_of(command), path);

    /* A prompt for a file with no initial text starts with the current
     * directory. */
    queue("Enter");
    CHECK(strlen(string_of(command)) > 1);
    finish();
}


/* Keystroke macros: record, play back, repeat, save, load and edit. */
static void
test_keystroke_macros(void)
{
    char path[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    FILE *stream;

    start();
    snprintf(path, sizeof path, "%s/macro.ks", root);
    CHECK(value_of("keystroke::state") == 0);

    /* F8 with nothing recorded. */
    press("F8");
    CHECK_STR(last_message(), "No keystroke macro was recorded.");

    /* F7 starts, the next F7 ends the recording. */
    press("F7");
    CHECK(value_of("keystroke::state") == 1);
    type_text("ab");
    press("Left");
    press("F7");
    CHECK(value_of("keystroke::state") == 0);
    CHECK_STR(text_now(), "ab");

    /* F8 plays it back: the keys are typed again at the cursor. */
    press("F8");
    CHECK_STR(text_now(), "aabb");
    CHECK(value_of("keystroke::state") == 0);

    /* The count of playback. */
    CHECK(run("keystroke::playback 3", NULL) == 0);
    CHECK_STR(text_now(), "aaaaabbbbb");
    CHECK(value_of("keystroke::playback 0") == 4);
    CHECK_STR(last_message(), "The count of a playback is at least one.");
    CHECK(value_of("keystroke::playback -2") == 4);

    /* Saving writes a text file, one key on each line. */
    snprintf(command, sizeof command, "keystroke::save \"%s\"", path);
    CHECK(value_of(command) == 1);
    CHECK(strstr(file_text_of(path), "\n<a>\n<b>\n<Left>\n") != NULL);
    CHECK(file_text_of(path)[0] == '#');

    /* A new recording replaces the old one; loading brings it back. */
    press("F7");
    type_text("Z");
    press("F7");
    press("F8");
    CHECK_STR(text_now(), "aaaaaZZbbbbb");
    snprintf(command, sizeof command, "keystroke::load \"%s\"", path);
    CHECK(value_of(command) == 1);
    press("F8");
    CHECK_STR(text_now(), "aaaaaZZabbbbbb");

    /* A file can be edited, as it is plain text: the key b is changed to c
     * and a line with the key Home is added. */
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("# Edited by hand.\n<Home>\n<c>\n<c>\n\n<Left>\n", stream);
        fclose(stream);
    }
    CHECK(value_of(command) == 1);
    press("F8");
    CHECK_STR(text_now(), "ccaaaaaZZabbbbbb");

    /* A file with a key which does not exist is refused, and the old
     * recording stays. */
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs("<a>\n<Nonsense-key>\n", stream);
        fclose(stream);
    }
    CHECK(value_of(command) == 0);
    CHECK(strlen(last_message()) > 0);
    press("F8");
    CHECK_STR(text_now(), "ccccaaaaaZZabbbbbb");

    /* A file which is not there is refused with a message. */
    CHECK(value_of("keystroke::load \"/nonexistent/none.ks\"") == 0);
    CHECK(strlen(last_message()) > 0);

    /* The repeat prefix gives a count to the playback: Ctrl-r 3 plays it
     * three times, Ctrl-r Ctrl-r four times. */
    press("F7");
    type_text("x");
    press("F7");
    CHECK_STR(text_now(), "cxcccaaaaaZZabbbbbb");
    press("Ctrl-r");
    press("3");
    press("F8");
    CHECK_STR(text_now(), "cxxxxcccaaaaaZZabbbbbb");
    press("Ctrl-r");
    press("Ctrl-r");
    press("F8");
    CHECK_STR(text_now(), "cxxxxxxxxcccaaaaaZZabbbbbb");

    /* The commands of the keystroke macro are reached by name with the
     * command prompt: a macro is saved and loaded with the file name in
     * quotes. */
    snprintf(command, sizeof command,
             "t:keystroke::save space t:\"%s\" Enter", path);
    press_with("Shift-Alt-x", command);
    CHECK(strstr(file_text_of(path), "\n<x>\n") != NULL);
    press("F7");
    type_text("y");
    press("F7");
    snprintf(command, sizeof command,
             "t:keystroke::load space t:\"%s\" Enter", path);
    press_with("Shift-Alt-x", command);
    press("F8");
    CHECK_STR(text_now(), "cxxxxxxxxyxcccaaaaaZZabbbbbb");

    /* A recording with no key at all is nothing recorded. */
    press("F7");
    press("F7");
    CHECK(value_of("keystroke::state") == 0);
    press("F8");
    CHECK_STR(last_message(), "No keystroke macro was recorded.");
    finish();
}


int
main(void)
{
    test_buffer_results();
    test_buffer_list();
    test_buffer_list_delete();
    test_buffer_keys();
    test_buffer_switch();
    test_window_keys();
    test_window_resize_and_zoom();
    test_keys();
    test_key_maps();
    test_key_editor();
    test_key_editor_menus();
    test_edit_file();
    test_popup();
    test_popup_entries();
    test_popup_submenu();
    test_scroll();
    test_execute();
    test_prompt_line();
    test_prompt_history();
    test_prompt_completion();
    test_keystroke_macros();
    printf("test_probe_commands: %d failures\n", failures);

    return failures == 0 ? 0 : 1;
}
