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
 * Test of the remote macros (macros/remote.cb and macros/remote_sh.cb) with
 * a STAND-IN for ssh: a shell script which the test puts first on the PATH.
 * The stand-in runs the script of the other end on this computer, so that a
 * remote name is a local file, and a file of the test directory, "mode", says
 * how the stand-in behaves (it exits with no message, writes a long error
 * message, makes the output of a read which is not what the script gives, and
 * so on).  The test of the real thing, with a real sshd, is test_remdir.c;
 * this one reaches what a real server does not do: the failures of the
 * program, of the answers and of the tables of the core, the names which are
 * not good, a connection which ends, a question which cannot be shown.
 *
 * Two editors are used one after the other.  The first has no service for the
 * questions of ssh (the descriptors of the process are all used when the
 * service is asked for, so it cannot make its socket) and so works like a
 * program which never asks; the second has the service, and the connections
 * are shared by the stand-in as they are by ssh.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "editor.h"
#include "events.h"
#include "filewatch.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "macro_vm.h"
#include "session_prims.h"
#include "test_tmp.h"
#include "unused.h"

#include <pwd.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>

#define TEXT_MAX (PATH_MAX + 1024)

static struct editor ed;
static const char *helper_path;
static char data[PATH_MAX * 2];
static char bin[PATH_MAX * 2];
static char fake_dir[PATH_MAX * 2];
static char project[PATH_MAX * 2];
static char state_dir[PATH_MAX * 2];
static char probe_dirs[1][PATH_MAX];
static char message_text[EDITOR_MESSAGE];
static char original_path[32768];
static char search_path[65536];
static char result_text[16384];
static struct session_env *env;
static struct layer_stack stack;
static struct layer_host layer_hook;
static struct script keys;
static struct macro_dialog dialogs;
static struct filewatch watch;

/* The stand-in for ssh. */
static const char fake_ssh[] =
    "#!/bin/sh\n"
    "# The stand-in for ssh: it runs the script of the other end on this\n"
    "# computer; the file mode of the directory FAKE_DIR says how it fails.\n"
    "mode=$(cat \"${FAKE_DIR}/mode\" 2>/dev/null)\n"
    "kind=op\n"
    "for a in \"$@\"; do\n"
    "    case \"${a}\" in\n"
    "        -O) kind=check ;;\n"
    "        -N) kind=master ;;\n"
    "    esac\n"
    "    last=\"${a}\"\n"
    "done\n"
    "echo \"${kind} ${mode}\" >> \"${FAKE_DIR}/log\"\n"
    "case \"${kind}\" in\n"
    "    check)\n"
    "        case \"${mode}\" in\n"
    "            *probe-fail*) exit 255 ;;\n"
    "        esac\n"
    "        exit 0 ;;\n"
    "    master)\n"
    "        case \"${mode}\" in\n"
    "            *master-ask*)\n"
    "                ans=$(\"${SSH_ASKPASS}\" \"Password: \") || exit 255\n"
    "                [ \"${ans}\" = secret ] || exit 255 ;;\n"
    "            *master-fail*)\n"
    "                echo \"ssh: connect failed\" >&2\n"
    "                exit 255 ;;\n"
    "            *master-gone*)\n"
    "                echo LMSB-UP\n"
    "                sleep 1\n"
    "                echo gone > \"${FAKE_DIR}/gone\"\n"
    "                exit 0 ;;\n"
    "        esac\n"
    "        echo LMSB-UP\n"
    "        exec sleep 600 ;;\n"
    "esac\n"
    "case \"${mode}\" in\n"
    "    *silent*) exit 1 ;;\n"
    "    *err2*)\n"
    "        echo \"first line\" >&2\n"
    "        echo \"second line\" >&2\n"
    "        exit 1 ;;\n"
    "    *errbig*)\n"
    "        head -c 6000 /dev/zero | tr '\\0' e >&2\n"
    "        echo >&2\n"
    "        echo \"the end\" >&2\n"
    "        exit 1 ;;\n"
    "    *flood*)\n"
    "        head -c 100000 /dev/zero | tr '\\0' x\n"
    "        exit 0 ;;\n"
    "    *misalign*)\n"
    "        printf '\\020\\240xyz'\n"
    "        exit 0 ;;\n"
    "    *junk*)\n"
    "        echo \"hello\"\n"
    "        exit 0 ;;\n"
    "    *binary*)\n"
    "        printf 'a\\000b\\n'\n"
    "        exit 0 ;;\n"
    "    *listnonl*)\n"
    "        printf 'B-LIST\\nfoo\\nbar'\n"
    "        exit 0 ;;\n"
    "    *longname*)\n"
    "        printf 'B-NAME /'\n"
    "        head -c 9000 /dev/zero | tr '\\0' x\n"
    "        printf '\\nB-LIST\\n'\n"
    "        exit 0 ;;\n"
    "    *slowsave*) sleep 2 ;;\n"
    "esac\n"
    "case \"${mode}\" in\n"
    "    *home*)\n"
    "        pat='eval \"lmsb_h=~${lmsb_n}\"'\n"
    "        last=$(printf '%s' \"${last}\" |\n"
    "            sed \"s/${pat}/lmsb_h=\\${HOME}/\") ;;\n"
    "esac\n"
    "eval \"${last}\"\n";

/* The macros which the test runs: they start the operations of the module
 * remote and keep what the commands which end them were told. */
static const char probe_source[] =
    "module rs {\n"
    "    int ok;\n"
    "    int got;\n"
    "    string why;\n"
    "    string out;\n"
    "    string whole;\n"
    "    string tag;\n"
    "    list names;\n"
    "    int status;\n"
    "    void dir_cb(int a, string b, string c, string d)\n"
    "    {\n"
    "        ok = a;\n"
    "        whole = b;\n"
    "        why = c;\n"
    "        tag = d;\n"
    "        got++;\n"
    "    }\n"
    "    void exec_cb(int a, string b, string c, string d)\n"
    "    {\n"
    "        ok = a;\n"
    "        why = b;\n"
    "        out = c;\n"
    "        tag = d;\n"
    "        got++;\n"
    "    }\n"
    "    void chg_cb(int a, string b, string c)\n"
    "    {\n"
    "        ok = a;\n"
    "        why = b;\n"
    "        tag = c;\n"
    "        got++;\n"
    "    }\n"
    "    void list_cb(int token, int a, list entries)\n"
    "    {\n"
    "        status = a;\n"
    "        names = entries;\n"
    "        got++;\n"
    "    }\n"
    "    void fetch(string name)\n"
    "    {\n"
    "        got = 0;\n"
    "        remote::fetch_dir(name, \"rs::dir_cb\", \"t1\");\n"
    "    }\n"
    "    void exec(string host, string script)\n"
    "    {\n"
    "        got = 0;\n"
    "        remote::exec(host, script, \"rs::exec_cb\", \"t2\");\n"
    "    }\n"
    "    void change(string kind, string a, string b)\n"
    "    {\n"
    "        got = 0;\n"
    "        remote::change(kind, a, b, \"rs::chg_cb\", \"t3\");\n"
    "    }\n"
    "    void probe(string name)\n"
    "    {\n"
    "        got = 0;\n"
    "        remote::build_probe(name, \"rs::chg_cb\", \"t4\");\n"
    "    }\n"
    "    void lister(string path)\n"
    "    {\n"
    "        got = 0;\n"
    "        names = [];\n"
    "        status = -1;\n"
    "        file_dir_list(path, \"rs::list_cb\");\n"
    "    }\n"
    "    string expand(string name)\n"
    "    {\n"
    "        return remote::expand(name);\n"
    "    }\n"
    "    void want(string directory)\n"
    "    {\n"
    "        remote::want(directory);\n"
    "    }\n"
    "    string command_line(string host)\n"
    "    {\n"
    "        return remote::command_line(host, \"/\", \"ls\", 0);\n"
    "    }\n"
    "    int get_ok(void)\n"
    "    {\n"
    "        return ok;\n"
    "    }\n"
    "    int get_got(void)\n"
    "    {\n"
    "        return got;\n"
    "    }\n"
    "    string get_why(void)\n"
    "    {\n"
    "        return why;\n"
    "    }\n"
    "    string get_out(void)\n"
    "    {\n"
    "        return out;\n"
    "    }\n"
    "    string get_whole(void)\n"
    "    {\n"
    "        return whole;\n"
    "    }\n"
    "    string get_tag(void)\n"
    "    {\n"
    "        return tag;\n"
    "    }\n"
    "    int get_status(void)\n"
    "    {\n"
    "        return status;\n"
    "    }\n"
    "    string get_names(void)\n"
    "    {\n"
    "        return list_join(names, \"|\");\n"
    "    }\n"
    "    void spam(int count, string seconds)\n"
    "    {\n"
    "        int i = 0;\n"
    "\n"
    "        while (i < count) {\n"
    "            job_start([\"sleep\", seconds], [], \"\", [], \"\", 8, 0,\n"
    "                      \"\");\n"
    "            i++;\n"
    "        }\n"
    "    }\n"
    "    string buffer(void)\n"
    "    {\n"
    "        string n;\n"
    "        string f;\n"
    "        int m;\n"
    "        int s;\n"
    "        int v;\n"
    "\n"
    "        inq_buffer_info(inq_buffer(), n, f, m, s, v);\n"
    "        return n;\n"
    "    }\n"
    "}\n";


static void
write_file(const char *path, const char *bytes, size_t length)
{
    FILE *stream = fopen(path, "wb");

    CHECK(stream != NULL);
    if (stream != NULL) {
        CHECK(fwrite(bytes, 1, length, stream) == length);
        fclose(stream);
    }
}


/* The bytes of a file, from malloc; the length in "length". */
static char *
read_file(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    char *bytes = NULL;
    size_t used = 0;
    size_t capacity = 0;

    *length = 0;
    if (stream == NULL) {
        return NULL;
    }
    for (;;) {
        size_t n;

        if (used + 65536 > capacity) {
            char *grown;

            capacity = capacity == 0 ? 131072 : capacity * 2;
            grown = realloc(bytes, capacity);
            if (grown == NULL) {
                free(bytes);
                fclose(stream);

                return NULL;
            }
            bytes = grown;
        }
        n = fread(bytes + used, 1, 65536, stream);
        used += n;
        if (n == 0) {
            break;
        }
    }
    fclose(stream);
    *length = used;

    return bytes;
}


static int
file_is(const char *path, const char *text)
{
    size_t length = 0;
    char *bytes = read_file(path, &length);
    int same = bytes != NULL && length == strlen(text) &&
        memcmp(bytes, text, length) == 0;

    free(bytes);

    return same;
}


static void
path_in(char *out, size_t size, const char *directory, const char *name)
{
    size_t length = strlen(directory);

    if (length + strlen(name) + 2 > size) {
        printf("FAILED: path too long\n");
        failures++;
        out[0] = '\0';

        return;
    }
    memcpy(out, directory, length);
    out[length] = '/';
    strcpy(out + length + 1, name);
}


/* The name of the stand-in's mode: the words which the stand-in looks for. */
static void
set_mode(const char *mode)
{
    char path[PATH_MAX * 2];

    path_in(path, sizeof path, fake_dir, "mode");
    write_file(path, mode, strlen(mode));
}


/* A remote name for a path of this computer. */
static void
remote_name(char *name, size_t size, const char *where, const char *path)
{
    snprintf(name, size, "/ssh:%.64s:%.4000s", where, path);
}


/* A file of the data directory, made with the text. */
static void
make_data(const char *name, const char *text)
{
    char path[PATH_MAX * 2];

    path_in(path, sizeof path, data, name);
    write_file(path, text, strlen(text));
}


/* Run a command; returns its int result or -999, and keeps a string
 * result. */
static int64_t
run(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    int64_t value = -999;

    memset(&result, 0, sizeof result);
    result_text[0] = '\0';
    if (macro_execute(ed.engine, command, &result, &error) != 0) {
        printf("FAILED: %s: %s\n", command, error.message);
        failures++;
    } else if (RESULT_IS_NUMBER(result)) {
        value = result.i;
    } else if (result.type == MACRO_STRING) {
        snprintf(result_text, sizeof result_text, "%s", result.s);
    }
    macro_value_clear(&result);

    return value;
}


/* Run the editor until the operations of the module have ended. */
static void
wait_jobs(void)
{
    struct macro_error error;
    struct macro_value result;
    int quiet = 0;
    time_t end = time(NULL) + 60;

    while (quiet < 5 && time(NULL) < end) {
        struct timespec pause = { 0, 2000000 };
        int left = 0;

        editor_poll(&ed);
        editor_events_run(&ed, 20);
        editor_idle_run(&ed, 20);
        memset(&result, 0, sizeof result);
        if (macro_execute(ed.engine, "remote::pending", &result, &error) ==
            0 && RESULT_IS_NUMBER(result)) {
            left = conv_int(result.i);
        }
        macro_value_clear(&result);
        quiet = left != 0 ? 0 : quiet + 1;
        nanosleep(&pause, NULL);
    }
}


/* Run the editor until no job of the core is left (the jobs of the test
 * which only sleep as well). */
static void
wait_all(void)
{
    time_t end = time(NULL) + 60;

    while (macro_core_wait_ms(&ed.core) >= 0 && time(NULL) < end) {
        struct timespec pause = { 0, 2000000 };

        editor_poll(&ed);
        editor_events_run(&ed, 20);
        editor_idle_run(&ed, 20);
        nanosleep(&pause, NULL);
    }
    wait_jobs();
}


/* The same, with the idle tasks run before the events of the jobs: a job
 * which has ended is seen by a task before its end is delivered. */
static void
wait_idle_first(void)
{
    int turn;

    for (turn = 0; turn < 3000; turn++) {
        struct timespec pause = { 0, 1000000 };

        editor_poll(&ed);
        editor_idle_run(&ed, 20);
        editor_events_run(&ed, 20);
        nanosleep(&pause, NULL);
    }
    wait_jobs();
}


/* Run the editor until the file is there (the stand-in made it) and a while
 * longer, so that the end of the job it belongs to has been delivered. */
static void
wait_for_file(const char *path)
{
    int turn;

    for (turn = 0; turn < 10000 && access(path, F_OK) != 0; turn++) {
        struct timespec pause = { 0, 2000000 };

        editor_poll(&ed);
        editor_events_run(&ed, 20);
        nanosleep(&pause, NULL);
    }
    CHECK(access(path, F_OK) == 0);
    for (turn = 0; turn < 100; turn++) {
        struct timespec pause = { 0, 2000000 };

        editor_poll(&ed);
        editor_events_run(&ed, 20);
        nanosleep(&pause, NULL);
    }
    wait_jobs();
}


/* The last message of the macros, as text (error or not). */
static const char *
last_message(void)
{
    size_t count = macro_message_count(ed.engine);
    int is_error = 0;

    if (count == 0) {
        return ed.message;
    }

    return macro_message_text(ed.engine, count - 1, &is_error);
}


/* Whether a message since the messages were cleared has the words. */
static int
messages_have(const char *words)
{
    size_t count = macro_message_count(ed.engine);
    size_t i;
    int is_error = 0;

    for (i = 0; i < count; i++) {
        if (strstr(macro_message_text(ed.engine, i, &is_error), words) !=
            NULL) {
            return 1;
        }
    }

    return 0;
}


static int
text_is(const char *text)
{
    size_t length = 0;
    char *bytes = buffer_to_bytes(ed.buffer, &length);
    int same = bytes != NULL && length == strlen(text) &&
        memcmp(bytes, text, length) == 0;

    free(bytes);

    return same;
}


/* The reason which the last command of the module rs was given, and whether
 * it holds the words. */
static int
why_has(const char *words)
{
    run("rs::get_why");

    return strstr(result_text, words) != NULL;
}


static int64_t
got_ok(void)
{
    return run("rs::get_ok");
}


/* The question of the editor is never asked in this test. */
static int
ask_hook(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(question);
    LMSB_UNUSED(choices);

    return 'n';
}


static void
start_editor(void)
{
    struct macro_error error;
    struct session_places places;
    char path[PATH_MAX * 2];

    CHECK(editor_init(&ed, 80, 24) == 0);
    editor_set_hooks(&ed, NULL, ask_hook, NULL);
    macro_core_set_helper(&ed.core, helper_path);
    snprintf(probe_dirs[0], sizeof probe_dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&ed, probe_dirs, 1);
    env = malloc(sizeof *env);
    CHECK(env != NULL);
    session_env_init(env);
    path_in(path, sizeof path, root, "config");
    memset(&places, 0, sizeof places);
    places.config_override = path;
    places.home = root;
    places.state_override = state_dir;
    places.directory = project;
    session_env_load_config(env, &places);
    session_env_start(env, &places, ed.dirs, ed.dir_count);
    macro_config_attach(env);
    layer_stack_init(&stack);
    script_host(&layer_hook, &stack, &keys);
    script_reset(&keys);
    macro_dialog_init(&dialogs, &layer_hook);
    macro_dialog_install(&ed.macros, &dialogs);
    CHECK(editor_startup(&ed, message_text, sizeof message_text) == 0);
    CHECK(macro_load_string(ed.engine, "rs.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    filewatch_init(&watch);
}


static void
stop_editor(void)
{
    macro_config_attach(NULL);
    macro_dialog_free(&dialogs);
    editor_free(&ed);
    session_env_free(env);
    free(env);
    env = NULL;
}


/* The home directories are not known when the module was not started (the
 * startup of the program starts it; a bare editor does not). */
static void
test_expand_bare(void)
{
    CHECK(editor_init(&ed, 80, 24) == 0);
    snprintf(probe_dirs[0], sizeof probe_dirs[0], "%s", LMSB_MACROS_SOURCE);
    editor_set_dirs(&ed, probe_dirs, 1);
    run("remote::expand \"/ssh:h:~/x\"");
    CHECK(result_text[0] == '\0');
    run("remote::expand \"/ssh:h:/x\"");
    CHECK_TEXT(result_text, "/ssh:h:/x");
    editor_free(&ed);
}


/* Start the module and make the first operation with no descriptor to
 * spare: the service for the questions of ssh cannot make its socket, so
 * the module works without it (ssh never asks), and the operation itself
 * cannot start its job. */
static void
start_without_questions(void)
{
    struct rlimit saved;
    struct rlimit low;
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    int spare;

    start_editor();

    run("remote::start");
    editor_command(&ed, "nothing");

    /* The modules which the operation needs are loaded: a macro file cannot
     * be opened when no descriptor is left. */
    run("remote_sh::tilde_function");
    run("build::status");
    CHECK(getrlimit(RLIMIT_NOFILE, &saved) == 0);
    spare = dup(0);
    CHECK(spare >= 0);
    close(spare);
    low = saved;
    low.rlim_cur = conv_ulong(spare);
    CHECK(setrlimit(RLIMIT_NOFILE, &low) == 0);
    remote_name(name, sizeof name, "h", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    run(command);
    CHECK(setrlimit(RLIMIT_NOFILE, &saved) == 0);
    wait_jobs();
    CHECK(got_ok() == 0);
    CHECK(run("rs::get_got") == 1);
    CHECK(why_has("") != 0);
    CHECK(strlen(result_text) > 0);
}


/* ---- The cases ---- */

/* A name which is not good is refused with the reason, whatever the
 * operation is. */
static void
test_names(void)
{
    char label[300];
    char name[600];

    memset(label, 'h', 250);
    label[250] = '\0';
    snprintf(name, sizeof name, "rs::fetch \"/ssh:%s:/x\"", label);
    run(name);
    CHECK(got_ok() == 0 && why_has("the host name is too long"));
    run("rs::fetch \"/ssh:-bad:/x\"");
    CHECK(got_ok() == 0 && why_has("the host is not good"));
    run("rs::fetch \"/ssh:bad host:/x\"");
    CHECK(got_ok() == 0 && why_has("the host is not good"));
    run("rs::fetch \"/ssh:host:\"");
    CHECK(got_ok() == 0 && why_has("there is no path, or it is too long"));
    run("rs::exec \"-x\" \"true\"");
    CHECK(got_ok() == 0 && why_has("the host is not good"));
    CHECK(run("rs::get_got") == 1);
    run("rs::change \"rename\" \"/ssh:bad host:/a\" \"/ssh:h:/b\"");
    CHECK(got_ok() == 0 && why_has("not good"));
    run("rs::change \"rename\" \"/ssh:h:/a\" \"/ssh:bad host:/b\"");
    CHECK(got_ok() == 0 && why_has("not good"));
    run("rs::probe \"/ssh:bad host:/x.c\"");
    CHECK(got_ok() == 0 && why_has("not good"));
    run("rs::probe \"/ssh:h:rel.c\"");
    CHECK(got_ok() == 0 && why_has("There are no rules for"));
}


/* The program ssh is not there: every kind of operation ends with the
 * reason. */
static void
test_no_ssh(void)
{
    char dir[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    char text[TEXT_MAX];

    path_in(dir, sizeof dir, root, "emptydir");
    CHECK(mkdir(dir, 0700) == 0);
    make_data("n1.txt", "n1\n");
    remote_name(name, sizeof name, "h", data);
    setenv("PATH", dir, 1);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("The program ssh is not installed"));
    run("rs::exec \"h\" \"true\"");
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("The program ssh is not installed"));
    snprintf(command, sizeof command, "rs::probe \"%s/x.c\"", name);
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("The program ssh is not installed"));
    path_in(dir, sizeof dir, data, "n1.txt");
    remote_name(name, sizeof name, "h", dir);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "The program ssh is not installed") != NULL);
    setenv("PATH", search_path, 1);
}


/* The table of the jobs of the core is full. */
static void
test_too_many_jobs(void)
{
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];

    run("rs::spam 70 \"0\"");
    wait_all();
    run("rs::spam 64 \"0.5\"");
    remote_name(name, sizeof name, "h", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    run(command);
    CHECK(got_ok() == 0 && why_has("Too many jobs."));
    wait_all();
}


/* Reads which fail or give what the script does not give. */
static void
test_reads(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char text[TEXT_MAX];

    make_data("a.txt", "hello\n");
    path_in(path, sizeof path, data, "a.txt");
    remote_name(name, sizeof name, "h", path);
    set_mode("");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("hello\n"));

    make_data("b.txt", "bee\n");
    path_in(path, sizeof path, data, "b.txt");
    remote_name(name, sizeof name, "h", path);
    set_mode("flood");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "the file ended early") != NULL);
    set_mode("misalign");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "the file ended early") != NULL);
    set_mode("silent");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "the transfer failed") != NULL);
    set_mode("err2");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "second line") != NULL);
    set_mode("");

    /* A name which is not good is refused, for a read and for a write. */
    editor_open(&ed, "/ssh:bad host:/x", text, sizeof text);
    wait_jobs();
    CHECK(strstr(last_message(), "the host is not good") != NULL ||
          strstr(text, "the host is not good") != NULL);
    run("output_file \"/ssh:bad host:/x\"");
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "the host is not good") != NULL);
}


/* The changes which the watch of a remote file sees, and the failures of
 * its questions. */
static void
test_watch(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char text[TEXT_MAX];
    char dir[PATH_MAX * 2];

    make_data("w.txt", "watched\n");
    path_in(path, sizeof path, data, "w.txt");
    remote_name(name, sizeof name, "h", path);
    set_mode("");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("watched\n"));
    filewatch_check(&watch, &ed);
    wait_jobs();
    filewatch_check(&watch, &ed);
    CHECK(text_is("watched\n"));

    /* The question fails with no message. */
    set_mode("silent");
    filewatch_check(&watch, &ed);
    wait_jobs();
    filewatch_check(&watch, &ed);
    wait_jobs();

    /* The file is gone from the other end. */
    set_mode("");
    CHECK(unlink(path) == 0);
    filewatch_check(&watch, &ed);
    wait_jobs();
    filewatch_check(&watch, &ed);
    wait_jobs();
    CHECK(text_is("watched\n"));

    /* The program ssh is not there. */
    write_file(path, "back\n", 5);
    path_in(dir, sizeof dir, root, "emptydir");
    setenv("PATH", dir, 1);
    filewatch_check(&watch, &ed);
    wait_jobs();
    filewatch_check(&watch, &ed);
    wait_jobs();
    setenv("PATH", search_path, 1);
}


/* The saves: a file which changed on the other end, a forced save, an
 * answer which is not what the script gives, a failure with a large
 * text, and a slow reader of the text. */
static void
test_saves(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char text[TEXT_MAX];
    char *big;
    size_t i;
    size_t length;

    make_data("s.txt", "one\n");
    path_in(path, sizeof path, data, "s.txt");
    remote_name(name, sizeof name, "h", path);
    set_mode("");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "mine ", 5) == 0);

    /* The file changed on the other end after it was read: nothing is
     * written; a forced save writes it. */
    write_file(path, "someone else wrote this\n", 24);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "someone else wrote this\n"));
    CHECK(buffer_modified(ed.buffer) != 0);
    CHECK(file_save(&ed.file, 1, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "mine one\n"));
    CHECK(buffer_modified(ed.buffer) == 0);

    /* The answer is not understood. */
    CHECK(buffer_insert(ed.buffer, 0, 0, "x", 1) == 0);
    set_mode("junk");
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "the answer of the other end was not "
                 "understood") != NULL);
    CHECK(file_is(path, "mine one\n"));

    /* A large text and a program which ends at once. */
    length = 3000000;
    big = malloc(length + 1);
    CHECK(big != NULL);
    for (i = 0; i < length; i++) {
        big[i] = (i % 60) == 59 ? '\n' : 'a';
    }
    big[length] = '\0';
    CHECK(buffer_insert(ed.buffer, 0, 0, big, length) == 0);
    set_mode("silent");
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(last_message(), "the transfer failed") != NULL);
    CHECK(file_is(path, "mine one\n"));
    macro_message_clear(ed.engine);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_idle_first();
    CHECK(messages_have("the transfer failed") != 0);

    /* A reader which waits: the text is queued, the queue fills, and the
     * text goes on when the reader reads. */
    free(big);
    length = 12000000;
    big = malloc(length + 1);
    CHECK(big != NULL);
    for (i = 0; i < length; i++) {
        big[i] = (i % 60) == 59 ? '\n' : 'b';
    }
    big[length] = '\0';
    CHECK(buffer_insert(ed.buffer, 0, 0, big, length) == 0);
    set_mode("slowsave");
    CHECK(file_save(&ed.file, 1, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    {
        size_t got = 0;
        char *bytes = read_file(path, &got);

        CHECK(bytes != NULL && got > length);
        free(bytes);
    }
    set_mode("");
    free(big);

    /* One line which is longer than a slice of the text. */
    make_data("t.txt", "t\n");
    path_in(path, sizeof path, data, "t.txt");
    remote_name(name, sizeof name, "h", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    length = 1500000;
    big = malloc(length + 1);
    CHECK(big != NULL);
    memset(big, 'c', length);
    big[length] = '\0';
    CHECK(buffer_insert(ed.buffer, 0, 0, big, length) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    {
        size_t got = 0;
        char *bytes = read_file(path, &got);

        CHECK(bytes != NULL && got == length + 2);
        free(bytes);
    }
    free(big);
}


/* The list of a directory by the command of the editor, the reads of
 * directories which fail in various ways, the home directory which a read
 * with a tilde shows, and the other commands of the module. */
static void
test_directories(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    char home[PATH_MAX * 2];
    struct passwd *pw;

    set_mode("");
    make_data("l1.txt", "x\n");
    remote_name(name, sizeof name, "h", data);
    snprintf(command, sizeof command, "rs::lister \"%s\"", name);
    run(command);
    wait_jobs();
    CHECK(run("rs::get_status") == 0);
    run("rs::get_names");
    CHECK(strstr(result_text, "l1.txt") != NULL);
    set_mode("listnonl");
    run(command);
    wait_jobs();
    CHECK(run("rs::get_status") == 0);
    run("rs::get_names");
    CHECK_TEXT(result_text, "bar|foo");
    set_mode("");
    run("rs::lister \"/ssh:bad host:/x\"");
    wait_jobs();
    CHECK(run("rs::get_status") == 2);

    /* The reads which fail. */
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    set_mode("silent");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("the transfer failed"));
    set_mode("err2");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("second line"));
    CHECK(why_has("first line") == 0);
    set_mode("errbig");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("the end"));
    set_mode("longname");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0);
    set_mode("");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 1);

    /* The name which the other end made of the name which was asked for:
     * a link, and the home directory. */
    path_in(path, sizeof path, data, "target");
    CHECK(mkdir(path, 0700) == 0);
    path_in(path, sizeof path, data, "link");
    CHECK(symlink("target", path) == 0);
    remote_name(name, sizeof name, "h", path);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    run(command);
    wait_jobs();
    CHECK(got_ok() == 1);
    pw = getpwuid(getuid());
    CHECK(pw != NULL);
    if (pw == NULL) {
        return;
    }
    snprintf(home, sizeof home, "%s", pw->pw_dir);
    run("rs::fetch \"/ssh:h:~/./\"");
    wait_jobs();
    CHECK(got_ok() == 1);
    run("rs::fetch \"/ssh:h:~\"");
    wait_jobs();
    CHECK(got_ok() == 1);
    run("rs::expand \"/ssh:h:~/z\"");
    snprintf(command, sizeof command, "/ssh:h:%s/z", home);
    CHECK_TEXT(result_text, command);

    /* A name which the other end gives back without the blanks at its end
     * is not a name with a tilde: nothing is noted of it; and a tilde of
     * which the rest does not come back as it was asked for notes nothing
     * either (the other end has another home directory here). */
    path_in(path, sizeof path, data, "sp ");
    CHECK(mkdir(path, 0700) == 0);
    remote_name(name, sizeof name, "h", path);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    run(command);
    wait_jobs();
    CHECK(got_ok() == 1);
    path_in(home, sizeof home, root, "home");
    path_in(path, sizeof path, home, "x ");
    CHECK(mkdir(path, 0700) == 0);
    set_mode("home");
    run("rs::fetch \"/ssh:h:~/x \"");
    wait_jobs();
    CHECK(got_ok() == 1);
    set_mode("");

    /* The same directory asked for twice at once is read once. */
    remote_name(name, sizeof name, "h", data);
    snprintf(command, sizeof command, "rs::want \"%s\"", name);
    run(command);
    run(command);
    wait_jobs();
}


/* Scripts on the other end and the changes which are made with them. */
static void
test_exec_and_change(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];

    set_mode("binary");
    run("rs::exec \"h\" \"true\"");
    wait_jobs();
    CHECK(got_ok() == 1);
    run("rs::get_out");
    CHECK_TEXT(result_text, "");
    set_mode("");
    path_in(path, sizeof path, data, "nothing-here");
    remote_name(name, sizeof name, "h", path);
    snprintf(command, sizeof command, "rs::change \"frob\" \"%s\" \"\"", name);
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("Not a change"));

    /* A name with no directory part. */
    run("rs::change \"rename\" \"/ssh:h:nothing-here-either\" "
        "\"/ssh:h:nor-here\"");
    wait_jobs();
    CHECK(got_ok() == 0);
    snprintf(command, sizeof command, "rs::probe \"%s/x.c\"", name);
    set_mode("silent");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0);
    set_mode("");
}


/* The question of the name of a file which the person types. */
static void
test_open(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];

    make_data("o.txt", "opened\n");
    path_in(path, sizeof path, data, "o.txt");
    remote_name(name, sizeof name, "h", path);
    script_reset(&keys);
    script_type(&keys, name);
    script_key(&keys, "Enter", "\r", 0);
    run("remote::open");
    wait_jobs();
    CHECK(text_is("opened\n"));
}


/* The second editor: the service for the questions of ssh runs, and the
 * connections are made and kept. */
static void
test_connections(void)
{
    char dir[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];
    char text[TEXT_MAX];
    int turn;

    start_editor();
    run("remote::start");
    editor_command(&ed, "nothing");
    path_in(dir, sizeof dir, root, "emptydir");
    make_data("g.txt", "gee\n");

    /* A connection which is not up is made with the shared connection: the
     * check fails, so the connection is made by a job of its own. */
    remote_name(name, sizeof name, "ha", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    set_mode("probe-fail");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 1);

    /* A connection which is up already. */
    remote_name(name, sizeof name, "hb", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    set_mode("");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 1);

    /* The line for the shell of a command: the connection is made first. */
    run("rs::command_line \"hd\"");
    CHECK(strncmp(result_text, "!The connection to hd is being made", 35) ==
          0);
    for (turn = 0; turn < 200; turn++) {
        wait_jobs();
        run("rs::command_line \"hd\"");
        if (strncmp(result_text, "exec ", 5) == 0) {
            break;
        }
    }
    CHECK(strncmp(result_text, "exec ", 5) == 0);

    /* A connection which ends: the next question about a file of that
     * host is answered at once, with nothing. */
    path_in(path, sizeof path, data, "g.txt");
    remote_name(name, sizeof name, "hc", path);
    set_mode("probe-fail master-gone");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("gee\n"));
    path_in(path, sizeof path, fake_dir, "gone");
    wait_for_file(path);
    filewatch_check(&watch, &ed);
    wait_jobs();
    filewatch_check(&watch, &ed);
    CHECK(text_is("gee\n"));

    /* The question of ssh cannot be shown: it is cancelled and the login
     * fails. */
    remote_name(name, sizeof name, "he", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    set_mode("probe-fail master-ask");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("cancelled"));

    /* The login fails at once. */
    remote_name(name, sizeof name, "hg", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    set_mode("probe-fail master-fail");
    run(command);
    wait_jobs();
    CHECK(got_ok() == 0 && why_has("connect failed"));

    /* The program ssh is not there: neither the check nor the login can
     * start. */
    remote_name(name, sizeof name, "hf", data);
    snprintf(command, sizeof command, "rs::fetch \"%s\"", name);
    set_mode("");
    setenv("PATH", dir, 1);
    run(command);
    wait_jobs();
    setenv("PATH", search_path, 1);
    CHECK(got_ok() == 0 && why_has("ssh"));
}


/* ---- The main program ---- */

int
main(void)
{
    const char *helper = getenv("LMSB_ASKPASS_HELPER");
    const char *old = getenv("PATH");
    char script[PATH_MAX * 2];
    char path[PATH_MAX * 2];

    signal(SIGPIPE, SIG_IGN);
    if (helper == NULL || access(helper, X_OK) != 0) {
        printf("FAILED: LMSB_ASKPASS_HELPER is not set to the program\n");

        return 1;
    }
    helper_path = helper;
    alarm(240);
    if (tmp_make_root("remstand") != 0) {
        return 1;
    }
    snprintf(original_path, sizeof original_path, "%s",
             old != NULL ? old : "/usr/bin:/bin");
    path_in(bin, sizeof bin, root, "bin");
    CHECK(mkdir(bin, 0700) == 0);
    path_in(fake_dir, sizeof fake_dir, root, "fake");
    CHECK(mkdir(fake_dir, 0700) == 0);
    path_in(script, sizeof script, bin, "ssh");
    write_file(script, fake_ssh, sizeof fake_ssh - 1);
    CHECK(chmod(script, 0700) == 0);
    snprintf(search_path, sizeof search_path, "%s:%s", bin, original_path);
    setenv("PATH", search_path, 1);
    setenv("FAKE_DIR", fake_dir, 1);
    path_in(path, sizeof path, root, "home");
    CHECK(mkdir(path, 0700) == 0);
    setenv("HOME", path, 1);
    unsetenv("SSH_AUTH_SOCK");
    unsetenv("SSH_ASKPASS");
    unsetenv("SSH_ASKPASS_REQUIRE");
    unsetenv("DISPLAY");
    unsetenv("LMSB_SSH_CONFIG");
    unsetenv("LMSB_CONNECTION_DIR");
    path_in(path, sizeof path, root, "tmp");
    CHECK(mkdir(path, 0700) == 0);
    setenv("TMPDIR", path, 1);
    path_in(data, sizeof data, root, "data");
    CHECK(mkdir(data, 0700) == 0);
    path_in(project, sizeof project, root, "project");
    CHECK(mkdir(project, 0700) == 0);
    path_in(state_dir, sizeof state_dir, root, "state");
    CHECK(mkdir(state_dir, 0700) == 0);
    set_mode("");

    test_expand_bare();
    start_without_questions();
    test_names();
    test_no_ssh();
    test_reads();
    test_watch();
    test_saves();
    test_directories();
    test_exec_and_change();
    test_open();
    test_too_many_jobs();
    stop_editor();

    test_connections();
    stop_editor();
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_remstand: all checks passed\n");

    return 0;
}
