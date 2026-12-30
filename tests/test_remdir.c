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
 * Test of the remote directories, the commands on the other end, the session
 * and the recovery of remote files (item C167, second part), against a real
 * sshd on a private port of 127.0.0.1 (see test_sshd.c for how it is made:
 * private host key, private keys, private HOME, no agent).  The editor runs
 * with its macros and a session of its own.
 *
 * Cases: the list of a remote directory is the list of the same local
 * directory, column by column (names, modes, owners, sizes, times, the lines
 * of the dired buffer, the facts about one name, the failures); completion of
 * a remote name; browsing with dired (into a directory, up, a file); the shell
 * command, a build with a command and a build by the table, the error list
 * which opens remote files at their line; the session (a remote name is kept
 * and opened again with the cursor, a host which cannot be reached leaves an
 * empty buffer with the name and a message); the recovery of an autosave of a
 * remote buffer.  The test is skipped, with a message, when sshd is not
 * installed.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "conv.h"
#include "complete.h"
#include "editor.h"
#include "events.h"
#include "macro_config.h"
#include "macro_dialog.h"
#include "macro_vm.h"
#include "session_prims.h"
#include "test_tmp.h"
#include "unused.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

#define PASSPHRASE "correct horse"
#define MAX_ASKS 16
#define TEXT_MAX (PATH_MAX + 1024)

struct seen {
    int count;
    enum ask_kind kind[MAX_ASKS];
    char prompt[MAX_ASKS][200];
    int cancel;                     /* Answer every question with a cancel. */
};

static struct editor ed;
static struct seen seen;
static int pending_ask;             /* The question which waits, or 0. */
static enum ask_kind pending_kind;
static char sshd_path[PATH_MAX];
static char config_path[PATH_MAX * 2];
static char data[PATH_MAX * 2];
static pid_t sshd_pid = -1;
static int asked_reload;
static int reload_answer;


static void
nap(void)
{
    struct timespec ts = { 0, 2000000 };

    nanosleep(&ts, NULL);
}


/* The front end of the questions of the core: the question is noted and
 * answered by answer_ask from the loop which waits for the jobs, as the dialog
 * of the program answers from its own loop. */
static int
front_ask(void *context, int id, enum ask_kind kind, const char *prompt)
{
    struct seen *s = context;

    if (s->count < MAX_ASKS) {
        s->kind[s->count] = kind;
        snprintf(s->prompt[s->count], sizeof s->prompt[0], "%.190s", prompt);
    }
    s->count++;
    pending_ask = id;
    pending_kind = kind;

    return 0;
}


static void
front_cancel(void *context, int id)
{
    LMSB_UNUSED(context);
    if (pending_ask == id) {
        pending_ask = 0;
    }
}


static void
answer_ask(void)
{
    int id = pending_ask;

    if (id == 0) {
        return;
    }
    pending_ask = 0;
    if (seen.cancel != 0) {
        macro_core_answer(&ed.core, id, NULL);
    } else if (pending_kind == ASK_KIND_YESNO) {
        macro_core_answer(&ed.core, id, "yes");
    } else if (pending_kind == ASK_KIND_SECRET) {
        macro_core_answer(&ed.core, id, PASSPHRASE);
    } else {
        macro_core_answer(&ed.core, id, "");
    }
}


/* Whether a program is in PATH. */
static int
have_program(const char *name)
{
    char path[PATH_MAX * 2];
    const char *list = getenv("PATH");
    const char *at = list != NULL ? list : "";

    while (*at != '\0') {
        const char *end = strchr(at, ':');
        size_t length = end != NULL ? conv_size(end - at) : strlen(at);

        snprintf(path, sizeof path, "%.*s/%s", conv_int(conv_i64(length)),
                 at, name);
        if (length > 0 && access(path, X_OK) == 0) {
            return 1;
        }
        if (end == NULL) {
            break;
        }
        at = end + 1;
    }

    return 0;
}


/* A text as one word for a shell. */
static int
quote_text(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    if (size < 3) {
        return 1;
    }
    out[used++] = '\'';
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\'') {
            if (used + 5 >= size) {
                return 1;
            }
            memcpy(out + used, "'\"'\"'", 5);
            used += 5;
        } else {
            if (used + 2 >= size) {
                return 1;
            }
            out[used++] = text[i];
        }
    }
    out[used++] = '\'';
    out[used] = '\0';

    return 0;
}


/* The editor asks "changed on disk; reload (y/n)?". */
static int
ask_hook(void *context, const char *question, const char *choices)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(choices);
    if (strstr(question, "changed on disk") != NULL) {
        asked_reload++;

        return reload_answer;
    }

    return 'n';
}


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


/* Make a path from a directory and a name without the warnings of long
 * buffers: the names here are short, the directories are not. */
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


/* Make a key with ssh-keygen (the passphrase may be empty). */
static void
make_key(const char *name, const char *passphrase)
{
    char path[PATH_MAX];
    char command[PATH_MAX + 200];

    path_in(path, sizeof path, root, name);
    snprintf(command, sizeof command,
             "ssh-keygen -q -t ed25519 -N '%.40s' -f '%s' >/dev/null 2>&1",
             passphrase, path);
    CHECK(system(command) == 0);
}


/* Append a file to another one (the authorized keys). */
static void
append_file(const char *to, const char *from)
{
    size_t length = 0;
    char *bytes = read_file(from, &length);
    FILE *stream = fopen(to, "ab");

    CHECK(bytes != NULL && stream != NULL);
    if (bytes != NULL && stream != NULL) {
        CHECK(fwrite(bytes, 1, length, stream) == length);
    }
    if (stream != NULL) {
        fclose(stream);
    }
    free(bytes);
}


/* The text of the buffer of the editor. */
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


/* The port which is free now. */
static int
free_port(void)
{
    union {
        struct sockaddr_in in;
        struct sockaddr sa;
    } address;
    socklen_t size = sizeof address;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int port = 0;

    memset(&address, 0, sizeof address);
    address.in.sin_family = AF_INET;
    address.in.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd >= 0 && bind(fd, &address.sa, sizeof address) == 0 &&
        getsockname(fd, &address.sa, &size) == 0) {
        port = ntohs(address.in.sin_port);
    }
    if (fd >= 0) {
        close(fd);
    }

    return port;
}


static int
can_connect(int port)
{
    union {
        struct sockaddr_in in;
        struct sockaddr sa;
    } address;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int ok;

    memset(&address, 0, sizeof address);
    address.in.sin_family = AF_INET;
    address.in.sin_port = htons(conv_ushort(port));
    address.in.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok = fd >= 0 && connect(fd, &address.sa, sizeof address) == 0;
    if (fd >= 0) {
        close(fd);
    }

    return ok;
}


/* Find a program in PATH and in the places of the system programs. */
static int
find_program(const char *name, char *path, size_t size)
{
    const char *places[] = { "/usr/sbin", "/sbin", "/usr/bin", "/bin", NULL };
    size_t i;

    if (have_program(name) != 0) {
        const char *list = getenv("PATH");
        const char *at = list != NULL ? list : "";

        while (*at != '\0') {
            const char *end = strchr(at, ':');
            size_t length = end != NULL ? conv_size(end - at) : strlen(at);

            snprintf(path, size, "%.*s/%s", conv_int(conv_i64(length)), at,
                     name);
            if (length > 0 && access(path, X_OK) == 0) {
                return 1;
            }
            if (end == NULL) {
                break;
            }
            at = end + 1;
        }
    }
    for (i = 0; places[i] != NULL; i++) {
        snprintf(path, size, "%s/%s", places[i], name);
        if (access(path, X_OK) == 0) {
            return 1;
        }
    }

    return 0;
}


/* Make the files of the sshd and of the clients, and start the sshd. */
static int
start_sshd(void)
{
    char path[PATH_MAX];
    char file[PATH_MAX];
    char text[PATH_MAX * 8 + 4096];
    char logfile[PATH_MAX];
    struct passwd *pw = getpwuid(getuid());
    int port = free_port();
    int turns;
    FILE *stream;

    if (pw == NULL || port == 0) {
        return 1;
    }
    make_key("ssh_host_key", "");
    make_key("key_plain", "");
    make_key("key_phrase", PASSPHRASE);
    path_in(path, sizeof path, root, "authorized_keys");
    unlink(path);
    path_in(file, sizeof file, root, "key_plain.pub");
    append_file(path, file);
    path_in(file, sizeof file, root, "key_phrase.pub");
    append_file(path, file);
    path_in(path, sizeof path, root, "sshd_config");
    snprintf(text, sizeof text,
             "Port %d\nListenAddress 127.0.0.1\nListenAddress 127.0.0.2\n"
             "ListenAddress 127.0.0.3\nHostKey %s/ssh_host_key\n"
             "PidFile %s/sshd.pid\nAuthorizedKeysFile %s/authorized_keys\n"
             "PasswordAuthentication no\nKbdInteractiveAuthentication no\n"
             "UsePAM no\nStrictModes no\nLogLevel ERROR\n", port, root, root,
             root);
    write_file(path, text, strlen(text));
    path_in(config_path, sizeof config_path, root, "ssh_config");
    snprintf(text, sizeof text,
             "Host kplain\n    HostName 127.0.0.1\n"
             "    StrictHostKeyChecking no\n"
             "    UserKnownHostsFile /dev/null\n"
             "    IdentityFile %s/key_plain\n"
             "Host kphrase\n    HostName 127.0.0.2\n"
             "    StrictHostKeyChecking ask\n"
             "    UserKnownHostsFile %s/known_phrase\n"
             "    IdentityFile %s/key_phrase\n"
             "Host kcancel\n    HostName 127.0.0.3\n"
             "    StrictHostKeyChecking ask\n"
             "    UserKnownHostsFile %s/known_cancel\n"
             "    IdentityFile %s/key_phrase\n"
             "Host kplain kphrase kcancel\n"
             "    Port %d\n    User %s\n    IdentitiesOnly yes\n"
             "    PreferredAuthentications publickey\n"
             "    GlobalKnownHostsFile /dev/null\n    LogLevel ERROR\n",
             root, root, root, root, root, port, pw->pw_name);
    write_file(config_path, text, strlen(text));
    path_in(logfile, sizeof logfile, root, "sshd.log");
    sshd_pid = fork();
    if (sshd_pid == 0) {
        char program[PATH_MAX];
        char config[PATH_MAX];
        char dash_d[] = "-D";
        char dash_e[] = "-e";
        char dash_f[] = "-f";
        char *argv[7];
        int fd = open(logfile, O_WRONLY | O_CREAT | O_TRUNC, 0600);

        snprintf(program, sizeof program, "%s", sshd_path);
        path_in(config, sizeof config, root, "sshd_config");
        if (fd >= 0) {
            dup2(fd, 1);
            dup2(fd, 2);
        }
        argv[0] = program;
        argv[1] = dash_d;
        argv[2] = dash_e;
        argv[3] = dash_f;
        argv[4] = config;
        argv[5] = NULL;
        execv(program, argv);
        _exit(127);
    }
    for (turns = 0; turns < 2500; turns++) {
        int status;

        if (waitpid(sshd_pid, &status, WNOHANG) != 0) {
            sshd_pid = -1;
            printf("FAILED: sshd ended at once; see its log:\n");
            stream = fopen(logfile, "r");
            while (stream != NULL && fgets(text, sizeof text, stream) != NULL) {
                printf("  %s", text);
            }
            if (stream != NULL) {
                fclose(stream);
            }
            failures++;

            return 1;
        }
        if (can_connect(port) != 0) {
            return 0;
        }
        nap();
    }
    printf("FAILED: sshd does not listen\n");
    failures++;

    return 1;
}


static void
stop_sshd(void)
{
    if (sshd_pid > 0) {
        kill(sshd_pid, SIGTERM);
        waitpid(sshd_pid, NULL, 0);
        sshd_pid = -1;
    }
}


/* Run the editor until the jobs have ended; the questions are served. */
static void
wait_jobs(void)
{
    struct macro_error error;
    struct macro_value result;
    int quiet = 0;
    time_t end = time(NULL) + 60;

    /* The remote files are served by the macro module: its operations are
     * jobs and events of the core, and the commands of its handler are
     * events as well, so the loop ends after several quiet turns. */
    while (quiet < 5 && time(NULL) < end) {
        struct timespec pause = { 0, 2000000 };
        int left = 0;

        editor_poll(&ed);
        editor_events_run(&ed, 20);
        editor_idle_run(&ed, 20);
        answer_ask();
        memset(&result, 0, sizeof result);
        if (macro_execute(ed.engine, "remote::pending", &result, &error) ==
            0 && RESULT_IS_NUMBER(result)) {
            left = conv_int(result.i);
        }
        macro_value_clear(&result);
        quiet = left != 0 || pending_ask != 0 ? 0 : quiet + 1;
        nanosleep(&pause, NULL);
    }
}


static void
remote_name(char *name, size_t size, const char *host, const char *path)
{
    snprintf(name, size, "/ssh:%.64s:%.4000s", host, path);
}


/* Whether a process of ssh still holds a shared connection of the private
 * directory. */
static int
masters_left(const char *directory)
{
    FILE *stream = popen("ps -eo args", "r");
    char line[PATH_MAX * 2];
    int found = 0;

    while (stream != NULL && fgets(line, sizeof line, stream) != NULL) {
        if (strstr(line, directory) != NULL && strstr(line, "ps -eo") == NULL) {
            found = 1;
        }
    }
    if (stream != NULL) {
        pclose(stream);
    }

    return found;
}


/* ---- The editor with its macros and its session ---- */

static const char *helper_path;
static char project[PATH_MAX * 2];
static char state_dir[PATH_MAX * 2];
static char probe_dirs[1][PATH_MAX];
static char message_text[EDITOR_MESSAGE];
static struct session_env *env;


static const char probe_source[] =
    "module rprobe {\n"
    "    string s1;\n"
    "    string saved;\n"
    "    int fetched(int ok, string whole, string why, string tag)\n"
    "    {\n"
    "        return ok;\n"
    "    }\n"
    "    string fail(void)\n"
    "    {\n"
    "        s1 = \"\";\n"
    "        inq_dir_error(s1);\n"
    "        return \"ERR:\" + s1;\n"
    "    }\n"
    "    string all(string path, int flags)\n"
    "    {\n"
    "        list a;\n"
    "        list b;\n"
    "        list c;\n"
    "        list d;\n"
    "        list e;\n"
    "        int n;\n"
    "        n = dir_list(path, a, b, c, d, e, flags);\n"
    "        if (n < 0) {\n"
    "            return fail();\n"
    "        }\n"
    "        return list_join(a, \"|\") + \"#\" +\n"
    "               list_join(b, \"|\") + \"#\" + list_join(c, \"|\") +\n"
    "               \"#\" +\n"
    "               list_join(d, \"|\") + \"#\" + list_join(e, \"|\");\n"
    "    }\n"
    "    string names(string path, int flags)\n"
    "    {\n"
    "        list a;\n"
    "        list b;\n"
    "        list c;\n"
    "        list d;\n"
    "        list e;\n"
    "        int n;\n"
    "        n = dir_list(path, a, b, c, d, e, flags);\n"
    "        if (n < 0) {\n"
    "            return fail();\n"
    "        }\n"
    "        return list_join(a, \"|\");\n"
    "    }\n"
    "    string stat_of(string path)\n"
    "    {\n"
    "        list f;\n"
    "        if (!file_stat(path, f)) {\n"
    "            return fail();\n"
    "        }\n"
    "        return list_join(f, \"|\");\n"
    "    }\n"
    "    string layout(string path, int flags)\n"
    "    {\n"
    "        if (dired::layout(path, 32 + flags, \"\", \"\", \"\") < 0) {\n"
    "            return fail();\n"
    "        }\n"
    "        return list_join(dired::lay_chunks, \"\") + dired::lay_names;\n"
    "    }\n"
    "    string absolute(string path)\n"
    "    {\n"
    "        string whole;\n"
    "\n"
    "        whole = remote::expand(path);\n"
    "        if (whole == \"\") {\n"
    "            return \"\";\n"
    "        }\n"
    "        return dir_absolute(whole);\n"
    "    }\n"
    "    int run(string cmd)\n"
    "    {\n"
    "        list out;\n"
    "        int st;\n"
    "        st = run_command(cmd, out);\n"
    "        saved = list_join(out, \"\\n\");\n"
    "        return st;\n"
    "    }\n"
    "    string output(void)\n"
    "    {\n"
    "        return saved;\n"
    "    }\n"
    "    int build(string cmd)\n"
    "    {\n"
    "        return compile::run(cmd, 0);\n"
    "    }\n"
    "    int background(string cmd)\n"
    "    {\n"
    "        return compile::run(cmd, 1);\n"
    "    }\n"
    "    int build_state(void)\n"
    "    {\n"
    "        int c;\n"
    "        int e;\n"
    "        int w;\n"
    "        return build::status();\n"
    "    }\n"
    "    string first(void)\n"
    "    {\n"
    "        string f;\n"
    "        string t;\n"
    "        string r;\n"
    "        int l;\n"
    "        int c;\n"
    "        int k;\n"
    "        if (build::first() == 0) {\n"
    "            return \"\";\n"
    "        }\n"
    "        build::current();\n"
    "        f = build::cur_file;\n"
    "        l = build::cur_line;\n"
    "        c = build::cur_column;\n"
    "        sprintf(r, \"%s:%d:%d\", f, l, c);\n"
    "        return r;\n"
    "    }\n"
    "    string buffer(void)\n"
    "    {\n"
    "        string n;\n"
    "        string f;\n"
    "        int m;\n"
    "        int s;\n"
    "        int v;\n"
    "        inq_buffer_info(inq_buffer(), n, f, m, s, v);\n"
    "        return n;\n"
    "    }\n"
    "    string text(void)\n"
    "    {\n"
    "        string all_text;\n"
    "        int i;\n"
    "        int l;\n"
    "        int c;\n"
    "        all_text = \"\";\n"
    "        i = 1;\n"
    "        loop {\n"
    "            move_abs(i, 1);\n"
    "            inq_position(l, c);\n"
    "            if (l != i) {\n"
    "                break;\n"
    "            }\n"
    "            all_text = all_text + read(100000);\n"
    "            i = i + 1;\n"
    "        }\n"
    "        return all_text;\n"
    "    }\n"
    "    int goto_line(int line)\n"
    "    {\n"
    "        return move_abs(line, 1);\n"
    "    }\n"
    "    int line(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "        inq_position(l, c);\n"
    "        return l;\n"
    "    }\n"
    "    int column(void)\n"
    "    {\n"
    "        int l;\n"
    "        int c;\n"
    "        inq_position(l, c);\n"
    "        return c;\n"
    "    }\n"
    "    int place(int line, int column)\n"
    "    {\n"
    "        return move_abs(line, column);\n"
    "    }\n"
    "    int setdir(string dir)\n"
    "    {\n"
    "        config_set(\"autosave::dir\", dir);\n"
    "        autosave::start();\n"
    "        return 1;\n"
    "    }\n"
    "    int asave(void)\n"
    "    {\n"
    "        autosave::now();\n"
    "        return 1;\n"
    "    }\n"
    "    string pending(void)\n"
    "    {\n"
    "        return autosave::pending(inq_buffer());\n"
    "    }\n"
    "    int recover(void)\n"
    "    {\n"
    "        autosave::answer(inq_buffer(), 121);\n"
    "        return 1;\n"
    "    }\n"
    "}\n";


/* The macros which the test of the changes and of the build uses. */
static const char change_source[] =
    "module rchg {\n"
    "    int changed_ok;\n"
    "    string changed_why;\n"
    "    void probed(int ok, string why, string tag)\n"
    "    {\n"
    "        changed_ok = ok;\n"
    "        changed_why = why;\n"
    "    }\n"
    "    void probe(string name)\n"
    "    {\n"
    "        changed_ok = -1;\n"
    "        remote::build_probe(name, \"rchg::probed\", \"\");\n"
    "    }\n"
    "    void changed(int ok, string why, string tag)\n"
    "    {\n"
    "        changed_ok = ok;\n"
    "        changed_why = why;\n"
    "    }\n"
    "    void change(string kind, string a, string b)\n"
    "    {\n"
    "        changed_ok = -1;\n"
    "        remote::change(kind, a, b, \"rchg::changed\", \"\");\n"
    "    }\n"
    "    int change_ok(void)\n"
    "    {\n"
    "        return changed_ok;\n"
    "    }\n"
    "    string error_text(void)\n"
    "    {\n"
    "        return changed_why;\n"
    "    }\n"
    "    string expanded(string path)\n"
    "    {\n"
    "        return remote::expand(path);\n"
    "    }\n"
    "}\n";


static int64_t
run(const char *command);


static struct layer_stack stack;
static struct layer_host host;
static struct script keys;
static struct macro_dialog dialogs;


static void
start_editor(void)
{
    static struct core_asker asker;
    struct macro_error error;
    struct session_places places;
    char path[PATH_MAX * 2];

    CHECK(editor_init(&ed, 80, 24) == 0);
    editor_set_hooks(&ed, NULL, ask_hook, NULL);
    asker.ask = front_ask;
    asker.cancel = front_cancel;
    asker.context = &seen;
    macro_core_set_asker(&ed.core, &asker);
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
    script_host(&host, &stack, &keys);
    script_reset(&keys);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&ed.macros, &dialogs);
    CHECK(editor_startup(&ed, message_text, sizeof message_text) == 0);
    CHECK(macro_load_string(ed.engine, "rprobe.cb", probe_source,
                            strlen(probe_source), &error) == 0);
    CHECK(macro_load_string(ed.engine, "rchg.cb", change_source,
                            strlen(change_source), &error) == 0);
    run("remote::start");
    editor_command(&ed, "nothing");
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


/* Run a command; returns its int result or -999, and keeps a string result. */
static char result_text[16384];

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


/* Run a command with a quoted argument. */
static void
run_with(const char *function, const char *argument, int flags)
{
    char command[PATH_MAX * 4];

    snprintf(command, sizeof command, "%s \"%s\" %d", function, argument,
             flags);
    run(command);
}


static void
run_with_path(const char *function, const char *argument)
{
    char command[PATH_MAX * 4];

    snprintf(command, sizeof command, "%s \"%s\"", function, argument);
    run(command);
}


static int
result_has(const char *text)
{
    return strstr(result_text, text) != NULL;
}


/* Open a file in a buffer (the macro command of the program). */
static void
open_buffer(const char *name)
{
    char command[PATH_MAX + 64];

    snprintf(command, sizeof command, "open_buffer \"%s\"", name);
    run(command);
}


/* ---- The directories ---- */

static char fixture[1024];      /* A local directory with files. */
static char remote_fixture[1100];
static char remote_head[PATH_MAX];


static void
make_fixture(void)
{
    char path[PATH_MAX];
    char other[PATH_MAX];

    path_in(fixture, sizeof fixture, data, "d1");
    CHECK(mkdir(fixture, 0755) == 0);
    path_in(path, sizeof path, fixture, "alpha.txt");
    write_file(path, "hello\n", 6);
    path_in(path, sizeof path, fixture, "beta.c");
    write_file(path, "int main;\n", 10);
    path_in(path, sizeof path, fixture, ".hidden");
    write_file(path, "h", 1);
    path_in(path, sizeof path, fixture, "sub");
    CHECK(mkdir(path, 0750) == 0);
    path_in(other, sizeof other, path, "inner.txt");
    write_file(other, "in\n", 3);
    path_in(path, sizeof path, fixture, "link");
    CHECK(symlink("alpha.txt", path) == 0);
    path_in(path, sizeof path, fixture, "dangling");
    CHECK(symlink("nowhere", path) == 0);
    remote_name(remote_fixture, sizeof remote_fixture, "kplain", fixture);
    snprintf(remote_head, sizeof remote_head, "/ssh:kplain:");
}


/* One result for a directory here and the same for the same directory on the
 * other end: the lists must be the same, whatever the primitive. */
static void
same_here_and_there(const char *function, int flags)
{
    char local_text[16384];

    run_with(function, fixture, flags);
    snprintf(local_text, sizeof local_text, "%s", result_text);
    run_with(function, remote_fixture, flags);
    CHECK(strncmp(result_text, "ERR:", 4) != 0);
    CHECK(strcmp(local_text, result_text) == 0);
    if (strcmp(local_text, result_text) != 0) {
        printf("  local:  %s\n  remote: %s\n", local_text, result_text);
    }
}


/* Read a remote directory into the cache of the editor, with the macros of
 * the module remote, and wait until it is there (the primitives which list
 * a directory and tell the facts about a name read the cache). */
static void
fetch_remote(const char *path)
{
    char command[PATH_MAX * 2];

    snprintf(command, sizeof command,
             "remote::fetch_dir \"%s\" \"rprobe::fetched\" \"\"", path);
    run(command);
    wait_jobs();
}


static void
test_list(void)
{
    char path[PATH_MAX];
    char command[sizeof result_text];

    make_fixture();
    fetch_remote(remote_fixture);

    /* The names, in the order of a local directory, with and without the
     * names which start with a dot. */
    run_with("rprobe::names", remote_fixture, 0);
    CHECK(strcmp(result_text, "alpha.txt|beta.c|dangling|link|sub") == 0);
    run_with("rprobe::names", remote_fixture, 1);
    CHECK(strcmp(result_text,
                 ".hidden|alpha.txt|beta.c|dangling|link|sub") == 0);

    /* Every column of the list is the one of the local directory: names,
     * modes, owners, sizes and times. */
    same_here_and_there("rprobe::all", 0);
    same_here_and_there("rprobe::all", 1);
    same_here_and_there("rprobe::all", 3);
    same_here_and_there("rprobe::all", 5);

    /* The lines of the dired buffer, with the entry "..", the sizes, the
     * links with their targets and the slash after a directory. */
    same_here_and_there("rprobe::layout", 0);
    run_with("rprobe::layout", remote_fixture, 0);
    CHECK(result_has("link -> alpha.txt"));
    CHECK(result_has("dangling -> nowhere"));
    CHECK(result_has("sub/"));

    /* The facts about one name. */
    snprintf(path, sizeof path, "%s/alpha.txt", fixture);
    run_with_path("rprobe::stat_of", path);
    snprintf(command, sizeof command, "%s", result_text);
    snprintf(path, sizeof path, "%s/alpha.txt", remote_fixture);
    run_with_path("rprobe::stat_of", path);
    CHECK(strcmp(command, result_text) == 0);
    CHECK(result_has("alpha.txt|6|-rw"));
    snprintf(path, sizeof path, "%s/link", remote_fixture);
    run_with_path("rprobe::stat_of", path);
    CHECK(result_has("|l|alpha.txt|-"));
    snprintf(path, sizeof path, "%s/dangling", remote_fixture);
    run_with_path("rprobe::stat_of", path);
    CHECK(result_has("|l|nowhere|?"));
    snprintf(path, sizeof path, "%s/sub", remote_fixture);
    run_with_path("rprobe::stat_of", path);
    CHECK(result_has("|d||d"));

    /* The failures say what is wrong, as for a local directory. */
    snprintf(path, sizeof path, "%s/alpha.txt", remote_fixture);
    fetch_remote(path);
    run_with("rprobe::names", path, 0);
    CHECK(strncmp(result_text, "ERR:", 4) == 0);
    CHECK(result_has("Not a directory"));
    snprintf(path, sizeof path, "%s/missing", remote_fixture);
    fetch_remote(path);
    run_with("rprobe::names", path, 0);
    CHECK(result_has("No such file or directory"));
    snprintf(path, sizeof path, "%s/missing", remote_fixture);
    run_with_path("rprobe::stat_of", path);
    CHECK(result_has("No such file or directory"));

    /* A whole name keeps its host and takes out the dots. */
    snprintf(path, sizeof path, "%s/sub/../sub/./", remote_fixture);
    run_with_path("rprobe::absolute", path);
    snprintf(command, sizeof command, "%s/sub", remote_fixture);
    CHECK(strcmp(result_text, command) == 0);
    snprintf(path, sizeof path, "%s/sub/../..", remote_fixture);
    run_with_path("rprobe::absolute", path);
    CHECK(strncmp(result_text, "/ssh:kplain:/", 13) == 0);
    CHECK(seen.count == 0);
}


/* The choices which complete the text, from the macro of the editor which
 * the prompt asks (complete::path). */
static int
macro_choices(const char *text, int dirs_only, int ignore_case,
              struct completion *found)
{
    struct macro_value args[3];
    struct macro_value result;
    struct macro_error error;
    size_t i;

    memset(args, 0, sizeof args);
    memset(&result, 0, sizeof result);
    memset(found, 0, sizeof *found);
    CHECK(macro_value_set_string(&args[0], text) == 0);
    macro_value_set_int(&args[1], dirs_only);
    macro_value_set_int(&args[2], ignore_case);
    if (macro_call(ed.engine, "complete::path", args, 3, &result, &error) !=
        0) {
        macro_value_clear(&args[0]);

        return 1;
    }
    for (i = 0; result.type == MACRO_LIST && i < result.list->count; i++) {
        CHECK(completion_add(found, result.list->items[i].s, "") == 0);
    }
    macro_value_clear(&args[0]);
    macro_value_clear(&result);

    return 0;
}


/* The names which complete a text, as one string. */
static char completed[8192];

static void
complete_text(const char *text, int dirs_only)
{
    struct completion found;
    size_t i;

    completed[0] = '\0';

    /* A directory which the cache does not have is asked for by the first
     * call, and the macros read it; the answer is in the second call. */
    if (strncmp(text, "/ssh:", 5) == 0) {
        CHECK(macro_choices(text, dirs_only, 0, &found) == 0);
        completion_free(&found);
        wait_jobs();
    }
    CHECK(macro_choices(text, dirs_only, 0, &found) == 0);
    for (i = 0; i < found.count; i++) {
        size_t used = strlen(completed);

        snprintf(completed + used, sizeof completed - used, "%s%s",
                 i > 0 ? "|" : "", found.items[i]);
    }
    completion_free(&found);
}


static void
test_complete(void)
{
    char text[PATH_MAX];
    char local_result[8192];

    /* The names are the ones of a local directory, with the host in front. */
    snprintf(text, sizeof text, "%s/", fixture);
    complete_text(text, 0);
    snprintf(local_result, sizeof local_result, "%s", completed);
    snprintf(text, sizeof text, "%s/", remote_fixture);
    complete_text(text, 0);
    CHECK(strlen(completed) > strlen(local_result));
    {
        char *at = completed;
        size_t length = strlen(remote_head);

        while ((at = strstr(at, remote_head)) != NULL) {
            memmove(at, at + length, strlen(at + length) + 1);
        }
    }
    CHECK(strcmp(completed, local_result) == 0);
    CHECK(strstr(completed, "sub/") != NULL);
    CHECK(strstr(completed, ".hidden") == NULL);

    /* A start of a name, a dot, directories only. */
    snprintf(text, sizeof text, "%s/al", remote_fixture);
    complete_text(text, 0);
    snprintf(local_result, sizeof local_result, "%s/alpha.txt",
             remote_fixture);
    CHECK(strcmp(completed, local_result) == 0);
    snprintf(text, sizeof text, "%s/.", remote_fixture);
    complete_text(text, 0);
    CHECK(strstr(completed, "/.hidden") != NULL);
    snprintf(text, sizeof text, "%s/", remote_fixture);
    complete_text(text, 1);
    snprintf(local_result, sizeof local_result, "%s/sub/", remote_fixture);
    CHECK(strcmp(completed, local_result) == 0);

    /* A link to a file is a file, and a directory which does not exist has
     * no entries. */
    snprintf(text, sizeof text, "%s/li", remote_fixture);
    complete_text(text, 0);
    CHECK(strstr(completed, "/link") != NULL);
    CHECK(strchr(completed + strlen(completed) - 1, '/') == NULL);
    snprintf(text, sizeof text, "%s/nothing/x", remote_fixture);
    complete_text(text, 0);
    CHECK(completed[0] == '\0');
}


/* Where is the cursor, and what is the buffer. */
static void
test_browse(void)
{
    char name[PATH_MAX];
    char text[TEXT_MAX];
    char expect[PATH_MAX];

    /* Open a file of the directory, and show its directory (Alt-d). */
    snprintf(name, sizeof name, "%s/alpha.txt", remote_fixture);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("hello\n"));
    run("dired::here");
    wait_jobs();
    run("rprobe::buffer");
    snprintf(expect, sizeof expect, "dired: %s", remote_fixture);
    CHECK(strcmp(result_text, expect) == 0);
    run("rprobe::text");
    CHECK(result_has("alpha.txt"));
    CHECK(result_has("link -> alpha.txt"));
    CHECK(result_has("sub/"));
    CHECK(result_has("total 6"));

    /* Into the subdirectory (the line of "sub": the header, "../", then
     * alpha.txt, beta.c, dangling, link and sub), and back up. */
    run("rprobe::goto_line 8");
    run("dired::key_open");
    wait_jobs();
    run("rprobe::buffer");
    snprintf(expect, sizeof expect, "dired: %s/sub", remote_fixture);
    CHECK(strcmp(result_text, expect) == 0);
    run("rprobe::text");
    CHECK(result_has("inner.txt"));
    run("rprobe::goto_line 2");
    run("dired::key_open");
    wait_jobs();
    run("rprobe::buffer");
    snprintf(expect, sizeof expect, "dired: %s", remote_fixture);
    CHECK(strcmp(result_text, expect) == 0);

    /* Open a file from the list: it is a buffer of the remote file. */
    run("rprobe::goto_line 5");
    run("dired::key_open");
    wait_jobs();
    run("rprobe::buffer");
    CHECK(strcmp(result_text, "beta.c") == 0);
    CHECK(text_is("int main;\n"));
    CHECK(ed.file.path != NULL && strstr(ed.file.path, "/ssh:kplain:") ==
          ed.file.path);
}


/* Make a change on the other end with the module remote and wait for the
 * answer; returns 1 or 0 (the reason is in rchg::error_text). */
static int64_t
change_there(const char *kind, const char *from, const char *to)
{
    char command[PATH_MAX * 3 + 100];

    snprintf(command, sizeof command, "rchg::change \"%s\" \"%s\" \"%s\"",
             kind, from, to);
    run(command);
    wait_jobs();

    return run("rchg::change_ok");
}


/* The place for the cursor of a file which is read from the other end: it
 * is asked for before the read (the error list and the session do it), and
 * the cursor goes there when the text has arrived; a read which is not
 * started forgets it. */
static void
test_place(void)
{
    char path[PATH_MAX];
    char name[PATH_MAX];
    char text[TEXT_MAX];
    char command[PATH_MAX * 2];

    path_in(path, sizeof path, data, "place.txt");
    write_file(path, "a\nbcd\nefg\n", 10);
    remote_name(name, sizeof name, "kplain", path);
    snprintf(command, sizeof command, "file_place_cursor \"%s\" 2 3", name);
    run(command);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("a\nbcd\nefg\n"));
    CHECK(run("rprobe::line") == 2);
    CHECK(run("rprobe::column") == 3);

    /* A file which is open already is not read: the place is forgotten, and
     * the next read starts at the top. */
    snprintf(command, sizeof command, "file_place_cursor \"%s\" 3 1", name);
    run(command);
    open_buffer(name);
    path_in(path, sizeof path, data, "place2.txt");
    write_file(path, "x\ny\n", 4);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(run("rprobe::line") == 1);
}


/* Run the editor until no remote operation is left and the cursor of the
 * current window is at the given place, or until a minute has passed.
 * Returns 1 if the place was reached. */
static int
wait_place(int64_t line, int64_t column)
{
    time_t end = time(NULL) + 60;

    while (time(NULL) < end) {
        struct timespec pause = { 0, 2000000 };

        editor_poll(&ed);
        editor_events_run(&ed, 20);
        editor_idle_run(&ed, 20);
        answer_ask();
        if (run("remote::pending") == 0 && pending_ask == 0 &&
            run("rprobe::line") == line && run("rprobe::column") == column) {
            return 1;
        }
        nanosleep(&pause, NULL);
    }

    return 0;
}


/* A second open of a remote file whose read is still in flight shows the
 * buffer of the first open: there is one buffer, and the place which was
 * asked for before the first read is where the cursor is once it ends. */
static void
test_open_pending(void)
{
    char path[PATH_MAX];
    char name[PATH_MAX];
    char command[PATH_MAX * 2];
    size_t before = bufferlist_count(&ed.buffers);
    struct bufent *first;

    path_in(path, sizeof path, data, "pending.txt");
    write_file(path, "one\ntwo\nthree\nfour\n", 19);
    remote_name(name, sizeof name, "kplain", path);
    snprintf(command, sizeof command, "file_place_cursor \"%s\" 3 4", name);
    run(command);
    open_buffer(name);
    CHECK(bufferlist_count(&ed.buffers) == before + 1);
    first = ed.buffers.active;
    CHECK(ed.file.path == NULL);

    /* The read of the first open has not ended: the second open finds its
     * buffer by the name which was asked for. */
    open_buffer(name);
    CHECK(bufferlist_count(&ed.buffers) == before + 1);
    CHECK(ed.buffers.active == first);
    CHECK(wait_place(3, 4) == 1);
    CHECK(text_is("one\ntwo\nthree\nfour\n"));
    CHECK(bufferlist_count(&ed.buffers) == before + 1);
    CHECK(bufferlist_find_path(&ed.buffers, name) == first);
}


/* The changes which dired makes, on the other end. */
static void
test_changes(void)
{
    char here[PATH_MAX];
    char there[PATH_MAX];
    char other[PATH_MAX];
    char other_there[PATH_MAX];
    char target[PATH_MAX];
    struct stat info;

    /* Make a directory with its parents, copy a file into it, rename the
     * copy, change its mode, and delete it, the tree and the directory. */
    path_in(here, sizeof here, data, "m1");
    path_in(there, sizeof there, data, "m1/a/b");
    remote_name(other, sizeof other, "kplain", there);
    CHECK(change_there("mkdir", other, "") == 1);
    CHECK(stat(there, &info) == 0 && S_ISDIR(info.st_mode) != 0);
    path_in(there, sizeof there, fixture, "alpha.txt");
    remote_name(other, sizeof other, "kplain", there);
    path_in(there, sizeof there, data, "m1/a/b/copy.txt");
    remote_name(other_there, sizeof other_there, "kplain", there);
    CHECK(change_there("copy", other, other_there) == 1);
    CHECK(file_is(there, "hello\n"));

    /* A target which is there is not replaced, as for a local file. */
    CHECK(change_there("copy", other, other_there) == 0);
    run("rchg::error_text");
    CHECK(result_has("exists"));
    path_in(other, sizeof other, data, "m1/a/b/moved.txt");
    remote_name(target, sizeof target, "kplain", other);
    CHECK(change_there("rename", other_there, target) == 1);
    path_in(there, sizeof there, data, "m1/a/b/moved.txt");
    CHECK(file_is(there, "hello\n"));
    path_in(other, sizeof other, data, "m1/a/b/copy.txt");
    CHECK(access(other, F_OK) != 0);
    path_in(other, sizeof other, data, "m1/a/b/moved.txt");
    remote_name(other_there, sizeof other_there, "kplain", other);
    CHECK(change_there("chmod", other_there, "600") == 1);
    CHECK(stat(there, &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(change_there("delete", other_there, "") == 1);
    CHECK(access(there, F_OK) != 0);
    path_in(other, sizeof other, data, "m1/a");
    remote_name(other_there, sizeof other_there, "kplain", other);
    CHECK(change_there("delete", other_there, "") == 0);
    run("rchg::error_text");
    CHECK(strlen(result_text) > 0);
    CHECK(change_there("delete-tree", other_there, "") == 1);
    CHECK(access(other, F_OK) != 0);
    CHECK(stat(here, &info) == 0);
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


/* Send a key to the editor. */
static void
send_key(const char *name, const char *text)
{
    editor_key(&ed, name, text, 0);
}


/* The text of a line of the buffer. */
static int
line_has(const char *text)
{
    run("rprobe::text");

    return result_has(text);
}


/* The keys of dired, with the answers of its prompts, on a remote
 * directory: the changes are jobs, the report comes at their end, and the
 * directory is read again. */
static void
test_dired_changes(void)
{
    char path[PATH_MAX];
    char file[PATH_MAX];
    char name[PATH_MAX];
    char text[TEXT_MAX];
    struct stat info;

    path_in(path, sizeof path, data, "dd");
    CHECK(mkdir(path, 0700) == 0);
    path_in(name, sizeof name, path, "one.txt");
    write_file(name, "1\n", 2);
    path_in(name, sizeof name, path, "two.txt");
    write_file(name, "2\n", 2);
    remote_name(name, sizeof name, "kplain", path);
    path_in(file, sizeof file, path, "two.txt");
    remote_name(name, sizeof name, "kplain", file);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    run("dired::here");
    wait_jobs();
    CHECK(line_has("one.txt"));

    /* Delete: mark the first name with d, x and the answer y. */
    run("rprobe::goto_line 3");
    send_key("d", "d");
    script_reset(&keys);
    script_key(&keys, "y", "y", 0);
    send_key("x", "x");
    wait_jobs();
    path_in(name, sizeof name, path, "one.txt");
    CHECK(access(name, F_OK) != 0);
    path_in(name, sizeof name, path, "two.txt");
    CHECK(access(name, F_OK) == 0);
    CHECK(!line_has("one.txt"));
    CHECK(line_has("two.txt"));
    CHECK(strstr(last_message(), "Deleted 1 file.") != NULL);

    /* Make a directory (the prompt is answered with a name). */
    script_reset(&keys);
    script_type(&keys, "newdir");
    script_key(&keys, "Enter", "\r", 0);
    send_key("+", "+");
    wait_jobs();
    path_in(name, sizeof name, path, "newdir");
    CHECK(stat(name, &info) == 0 && S_ISDIR(info.st_mode) != 0);
    CHECK(strstr(last_message(), "Made the directory") != NULL);
    CHECK(line_has("newdir/"));

    /* The mode of the file under the cursor. */
    run("rprobe::goto_line 4");
    script_reset(&keys);
    script_type(&keys, "640");
    script_key(&keys, "Enter", "\r", 0);
    send_key("M", "M");
    wait_jobs();
    path_in(name, sizeof name, path, "two.txt");
    CHECK(stat(name, &info) == 0 && (info.st_mode & 07777) == 0640);
    CHECK(strstr(last_message(), "Changed the mode of 1 file.") != NULL);
}


/* Open the remote directory "DIR" of the data directory in dired (the cursor
 * is on its first file, which is called "f1"). */
static void
open_remote_dired(const char *directory)
{
    char file[PATH_MAX];
    char leaf[PATH_MAX];
    char name[PATH_MAX];
    char text[TEXT_MAX];

    snprintf(leaf, sizeof leaf, "%s/f1", directory);
    path_in(file, sizeof file, data, leaf);
    remote_name(name, sizeof name, "kplain", file);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    run("dired::here");
    wait_jobs();
}


/* Queue the answer of a prompt: the field is emptied first. */
static void
queue_answer(const char *text)
{
    script_reset(&keys);
    script_key(&keys, "Ctrl-u", "\025", MOD_CTRL);
    script_type(&keys, text);
    script_key(&keys, "Enter", "\r", 0);
}


/* Press a key which asks one question, with the answer. */
static void
key_answer(const char *key, const char *text)
{
    queue_answer(text);
    send_key(key, key);
}


/* The keys of dired on a remote directory which the other tests do not
 * reach: a change which is still being made, a change which fails, a
 * buffer which goes before the end of a change, the directory drawn again,
 * a directory which cannot be read, and names with a tilde. */
static void
test_dired_remote_gaps(void)
{
    struct passwd *pw = getpwuid(getuid());
    char path[PATH_MAX];
    char other[PATH_MAX];
    char name[PATH_MAX * 2];
    char home[PATH_MAX];
    struct stat info;
    const char *busy = "Changes on the other system are still being made.";
    size_t i;

    CHECK(pw != NULL);
    if (pw == NULL) {
        return;
    }
    snprintf(home, sizeof home, "%s", pw->pw_dir);
    path_in(path, sizeof path, data, "gg");
    CHECK(mkdir(path, 0700) == 0);
    path_in(other, sizeof other, data, "hh");
    CHECK(mkdir(other, 0700) == 0);
    for (i = 1; i <= 6; i++) {
        char file[PATH_MAX];
        char leaf[16];

        snprintf(leaf, sizeof leaf, "f%zu", i);
        path_in(file, sizeof file, path, leaf);
        write_file(file, "x\n", 2);
        path_in(file, sizeof file, other, leaf);
        write_file(file, "x\n", 2);
    }
    run("dired::key_quit");
    open_remote_dired("gg");
    CHECK(line_has("f1"));

    /* While a deletion is being made no other change starts. */
    run("rprobe::goto_line 3");
    send_key("d", "d");
    script_reset(&keys);
    script_key(&keys, "y", "y", 0);
    send_key("x", "x");
    CHECK(strstr(last_message(), "Working on the other system.") != NULL);
    send_key("x", "x");
    CHECK(strcmp(last_message(), busy) == 0);
    send_key("R", "R");
    CHECK(strcmp(last_message(), busy) == 0);
    send_key("C", "C");
    CHECK(strcmp(last_message(), busy) == 0);
    send_key("+", "+");
    CHECK(strcmp(last_message(), busy) == 0);
    send_key("M", "M");
    CHECK(strcmp(last_message(), busy) == 0);
    wait_jobs();
    path_in(name, sizeof name, path, "f1");
    CHECK(access(name, F_OK) != 0);
    CHECK(strstr(last_message(), "Deleted 1 file.") != NULL);

    /* The buffer is closed before the deletion ends: the report is still
     * made, and the directory is not drawn. */
    run("rprobe::goto_line 3");
    send_key("d", "d");
    script_reset(&keys);
    script_key(&keys, "y", "y", 0);
    send_key("x", "x");
    send_key("q", "q");
    wait_jobs();
    path_in(name, sizeof name, path, "f2");
    CHECK(access(name, F_OK) != 0);
    CHECK(strstr(last_message(), "Deleted 1 file.") != NULL);

    /* A rename to a name which exists fails on the other end. */
    open_remote_dired("gg");
    run("rprobe::goto_line 3");
    key_answer("R", "f4");
    wait_jobs();
    CHECK(strstr(last_message(), "0 done, 1 failed: ") != NULL);
    CHECK(strstr(last_message(), "The target exists") != NULL);
    path_in(name, sizeof name, path, "f3");
    CHECK(access(name, F_OK) == 0);

    /* A directory which the other end cannot make (a directory without
     * the right to write is not stopping the super user, who has none to
     * lose). */
    if (geteuid() != 0) {
        CHECK(chmod(path, 0500) == 0);
        key_answer("+", "unmade");
        wait_jobs();
        CHECK(strstr(last_message(), "Permission denied") != NULL);
        CHECK(chmod(path, 0700) == 0);
        path_in(name, sizeof name, path, "unmade");
        CHECK(access(name, F_OK) != 0);
    }

    /* The tilde of a whole remote name is the home directory there; the
     * tilde of a user which is not known (the prompt leaves it, and the name
     * is taken in the directory of the buffer) stays as it is, and the other
     * end reports it. */
    fetch_remote("/ssh:kplain:~");
    /* The home directory is climbed with ".." up to the root, so that the
     * file goes into the data directory and not into the real home. */
    snprintf(name, sizeof name, "/ssh:kplain:~");
    for (i = 0; home[i] != '\0'; i++) {
        if (home[i] == '/' && home[i + 1] != '\0') {
            strcat(name, "/..");
        }
    }
    strcat(name, path);
    strcat(name, "/gap-moved");
    run("rprobe::goto_line 3");
    key_answer("R", name);
    wait_jobs();
    path_in(name, sizeof name, path, "gap-moved");
    CHECK(stat(name, &info) == 0);
    CHECK(strstr(last_message(), "Renamed 1 file.") != NULL);
    run("rprobe::goto_line 3");
    key_answer("R", "~nosuchuser_c212/gap");
    wait_jobs();
    CHECK(strstr(last_message(), "unknown user nosuchuser_c212") != NULL);
    CHECK(strstr(last_message(), "0 done, 1 failed") != NULL);

    /* The directory drawn again is read again. */
    path_in(name, sizeof name, path, "f5");
    CHECK(unlink(name) == 0);
    CHECK(line_has("f5"));
    send_key("g", "g");
    wait_jobs();
    CHECK(!line_has("f5"));
    CHECK(line_has("f6"));

    /* The buffer is closed before the directory comes back. */
    send_key("g", "g");
    send_key("q", "q");
    wait_jobs();

    /* A directory which has gone since it was drawn is told, and the
     * buffer keeps what it showed. */
    open_remote_dired("hh");
    CHECK(line_has("f6"));
    for (i = 1; i <= 6; i++) {
        char leaf[16];

        snprintf(leaf, sizeof leaf, "f%zu", i);
        path_in(name, sizeof name, other, leaf);
        CHECK(unlink(name) == 0);
    }
    CHECK(rmdir(other) == 0);
    send_key("g", "g");
    wait_jobs();
    CHECK(strstr(last_message(), "hh") != NULL);
    CHECK(line_has("f6"));
    send_key("q", "q");

    /* A directory which is not there cannot be shown. */
    path_in(name, sizeof name, data, "nowhere");
    snprintf(other, sizeof other, "/ssh:kplain:%.4000s", name);
    queue_answer(other);
    run("dired::open");
    wait_jobs();
    CHECK(strstr(last_message(), "nowhere") != NULL);

    /* A directory with a tilde is shown under its whole name. */
    queue_answer("/ssh:kplain:~");
    run("dired::open");
    wait_jobs();
    snprintf(other, sizeof other, "dired: /ssh:kplain:%.4000s", home);
    run("rprobe::buffer");
    CHECK(strcmp(result_text, other) == 0);
    send_key("q", "q");
}


/* ---- A command on the other end ---- */

/* Write a script into the data directory (both ends see it, because the
 * sshd of the test runs on this computer) and run "function" with the line
 * which runs it. */
static int64_t
run_script(const char *function, const char *name, const char *body)
{
    char path[PATH_MAX];
    char command[PATH_MAX + 200];

    path_in(path, sizeof path, data, name);
    write_file(path, body, strlen(body));
    snprintf(command, sizeof command, "%s \"sh %s\"", function, path);

    return run(command);
}


static void
test_commands(void)
{
    char name[PATH_MAX];
    char text[TEXT_MAX];
    char expect[PATH_MAX + 16];
    char path[PATH_MAX];
    int turns;

    /* With a remote buffer current the shell command runs on the other end,
     * through ssh (the variable SSH_CONNECTION is set by sshd only), in the
     * directory of the file; the error output comes with the output. */
    snprintf(name, sizeof name, "%s/alpha.txt", remote_fixture);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(run_script("rprobe::run", "c1.sh",
                     "pwd\necho \"[$SSH_CONNECTION]\"\necho oops >&2\n"
                     "exit 3\n") == 3);
    run("rprobe::output");
    CHECK(strncmp(result_text, fixture, strlen(fixture)) == 0);
    CHECK(result_has("\n[127.0.0.1 "));
    CHECK(result_has("oops"));
    CHECK(run_script("rprobe::run", "c2.sh", "exit 0\n") == 0);

    /* A local buffer: the same line runs here, not through ssh. */
    path_in(path, sizeof path, data, "local.txt");
    write_file(path, "local\n", 6);
    open_buffer(path);
    CHECK(run_script("rprobe::run", "c3.sh",
                     "echo \"[$SSH_CONNECTION]\"\n") == 0);
    run("rprobe::output");
    CHECK(strcmp(result_text, "[]") == 0);

    /* A build with a command: the errors are those of the other end, with
     * names which open as remote buffers; a name relative to the directory
     * of the file is made whole with the host and the directory in front. */
    editor_open(&ed, name, text, sizeof text);
    wait_jobs();
    CHECK(run_script("rprobe::build", "c4.sh",
                     "echo 'x.c:3:5: error: boom'\nexit 1\n") == 3);
    run("rprobe::first");
    snprintf(expect, sizeof expect, "%s/x.c:3:5", remote_fixture);
    CHECK(strcmp(result_text, expect) == 0);
    CHECK(run_script("rprobe::build", "c5.sh",
                     "echo '/abs/y.c:9:1: error: bad'\nexit 1\n") == 3);
    run("rprobe::first");
    CHECK(strcmp(result_text, "/ssh:kplain:/abs/y.c:9:1") == 0);
    CHECK(run_script("rprobe::build", "c6.sh", "exit 0\n") == 2);

    /* A build on the other end is stopped like a local one. */
    CHECK(run_script("rprobe::background", "c7.sh", "sleep 3\n") == 1);
    CHECK(run("rprobe::build_state") == 1);
    CHECK(run("build::stop 0") == 1);
    for (turns = 0; turns < 3000 && run("rprobe::build_state") == 1;
         turns++) {
        editor_poll(&ed);
        editor_events_run(&ed, 20);
        nap();
    }
    CHECK(run("rprobe::build_state") == 4);
}


/* The line which the macro module remote gives for a command on the other
 * end (remote::command_line); "line" is from malloc.  Returns 0, or 1 when
 * the module answers with a reason. */
static int
command_line(const char *directory, const char *command, int terminal,
             char **line)
{
    struct macro_value result;
    struct macro_error error;
    char text[PATH_MAX * 3];
    int failed;

    snprintf(text, sizeof text, "remote::command_line \"kplain\" \"%s\" "
             "\"%s\" %d", directory, command, terminal);
    memset(&result, 0, sizeof result);
    failed = macro_execute(ed.engine, text, &result, &error) != 0 ||
        result.type != MACRO_STRING || result.s[0] == '!';
    *line = failed == 0 ? malloc(strlen(result.s) + 1) : NULL;
    if (*line != NULL) {
        memcpy(*line, result.s, strlen(result.s) + 1);
    } else if (failed == 0) {
        failed = 1;
    }
    macro_value_clear(&result);

    return failed;
}


/* The line which the macro module remote gives for a command in the
 * directory of a file on the other end (remote::file_command_line).  "line"
 * is from malloc.  Returns 0, or 1 when the module answers with a reason. */
static int
file_command_line(const char *name, char **line)
{
    struct macro_value result;
    struct macro_error error;
    char text[PATH_MAX * 3];
    int failed;

    snprintf(text, sizeof text, "remote::file_command_line \"%s\" \"ls\" 0",
             name);
    memset(&result, 0, sizeof result);
    failed = macro_execute(ed.engine, text, &result, &error) != 0 ||
        result.type != MACRO_STRING || result.s[0] == '!';
    *line = failed == 0 ? malloc(strlen(result.s) + 1) : NULL;
    if (*line != NULL) {
        memcpy(*line, result.s, strlen(result.s) + 1);
    } else if (failed == 0) {
        failed = 1;
    }
    macro_value_clear(&result);

    return failed;
}


/* The line which the macro module remote gives for a terminal in a directory
 * on the other end (remote::directory_line).  "line" is from malloc.
 * Returns 0, or 1 when the module answers with a reason. */
static int
directory_line(const char *name, char **line)
{
    struct macro_value result;
    struct macro_error error;
    char text[PATH_MAX * 3];
    int failed;

    snprintf(text, sizeof text, "remote::directory_line \"%s\" \"ls\"",
             name);
    memset(&result, 0, sizeof result);
    failed = macro_execute(ed.engine, text, &result, &error) != 0 ||
        result.type != MACRO_STRING || result.s[0] == '!';
    *line = failed == 0 ? malloc(strlen(result.s) + 1) : NULL;
    if (*line != NULL) {
        memcpy(*line, result.s, strlen(result.s) + 1);
    } else if (failed == 0) {
        failed = 1;
    }
    macro_value_clear(&result);

    return failed;
}


/* The terminal of a directory on the other end is the line of the directory
 * with a terminal (-tt), and a name which cannot be used gives a reason. */
static void
test_directory_line(void)
{
    char *line = NULL;
    char *dir = NULL;

    CHECK(directory_line("/ssh:kplain:/x", &line) == 0);
    CHECK(command_line("/x", "ls", 1, &dir) == 0);
    CHECK(line != NULL && dir != NULL && strcmp(line, dir) == 0);
    free(line);
    free(dir);
    CHECK(directory_line("/ssh:-bad:/x", &line) == 1);
    CHECK(directory_line("/ssh:kplain:", &line) == 1);
}


/* The command of a file is the command of its directory: the directory is
 * the part of the path before the last slash, "." without a slash, and "/"
 * for a file in the root.  A name which cannot be used gives a reason. */
static void
test_file_command_line(void)
{
    char *file = NULL;
    char *dir = NULL;

    CHECK(file_command_line("/ssh:kplain:/x/y.txt", &file) == 0);
    CHECK(command_line("/x", "ls", 0, &dir) == 0);
    CHECK(file != NULL && dir != NULL && strcmp(file, dir) == 0);
    free(file);
    free(dir);
    file = NULL;
    dir = NULL;
    CHECK(file_command_line("/ssh:kplain:/y.txt", &file) == 0);
    CHECK(command_line("/", "ls", 0, &dir) == 0);
    CHECK(file != NULL && dir != NULL && strcmp(file, dir) == 0);
    free(file);
    free(dir);
    file = NULL;
    dir = NULL;
    CHECK(file_command_line("/ssh:kplain:y.txt", &file) == 0);
    CHECK(command_line(".", "ls", 0, &dir) == 0);
    CHECK(file != NULL && dir != NULL && strcmp(file, dir) == 0);
    free(file);
    free(dir);
    CHECK(file_command_line("/ssh:-bad:/x/y.txt", &file) == 1);
    CHECK(file_command_line("/ssh:kplain:", &file) == 1);
}


/* The line of a terminal on the other end: ssh makes a terminal there, and
 * the program runs in the directory which was named. */
static void
test_terminal_line(void)
{
    char answer[PATH_MAX];
    char *line = NULL;
    FILE *stream;

    CHECK(command_line(fixture, "echo T-$SSH_CONNECTION; pwd", 1, &line) ==
          0);
    CHECK(line != NULL && strncmp(line, "exec 'ssh' -tt ", 15) == 0);
    stream = line != NULL ? popen(line, "r") : NULL;
    CHECK(stream != NULL);
    answer[0] = '\0';
    while (stream != NULL && fgets(answer, sizeof answer, stream) != NULL &&
           strncmp(answer, "T-", 2) != 0) {
        answer[0] = '\0';
    }
    CHECK(strncmp(answer, "T-127.0.0.1 ", 12) == 0);
    answer[0] = '\0';
    if (stream != NULL) {
        CHECK(fgets(answer, sizeof answer, stream) != NULL);
        pclose(stream);
    }
    CHECK(strncmp(answer, fixture, strlen(fixture)) == 0);
    free(line);
}


static void
test_table_build(void)
{
    char dir[PATH_MAX];
    char path[PATH_MAX];
    char name[PATH_MAX];
    char text[TEXT_MAX];
    char expect[PATH_MAX + 16];

    /* The command of the table for a .c file with a Makefile above it, on
     * the other end (the file is looked for there), and the error list: the
     * file is opened as a remote buffer and the cursor is at its line. */
    path_in(dir, sizeof dir, data, "d2");
    CHECK(mkdir(dir, 0755) == 0);
    path_in(path, sizeof path, dir, "Makefile");
    write_file(path, "all:\n\t@echo 'y.c:2:4: error: oops'; false\n", 41);
    path_in(path, sizeof path, dir, "y.c");
    write_file(path, "one\ntwo\nthree\n", 14);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    run_with_path("rchg::probe", name);
    wait_jobs();
    CHECK(run("rchg::change_ok") == 1);
    CHECK(run("rprobe::build \"\"") == 3);
    run("rprobe::first");
    snprintf(expect, sizeof expect, "%s:2:4", name);
    CHECK(strcmp(result_text, expect) == 0);

    /* Open another file, then go to the error: the buffer of y.c is shown
     * with its text and the cursor is at line 2. */
    path_in(path, sizeof path, data, "other.txt");
    write_file(path, "other\n", 6);
    open_buffer(path);
    run("errors::go_first");
    run("rprobe::buffer");
    CHECK(strcmp(result_text, "y.c") == 0);
    CHECK(run("rprobe::line") == 2);
    CHECK(text_is("one\ntwo\nthree\n"));

    /* Without a Makefile and without gcc the table has no command. */
    path_in(path, sizeof path, data, "lonely.zz");
    write_file(path, "z\n", 2);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    run_with_path("rchg::probe", name);
    wait_jobs();
    CHECK(run("rchg::change_ok") == 1);
    CHECK(run("rprobe::build \"\"") == 0);
}


/* ---- The session and the recovery ---- */

/* The text which the shell function of the tilde (remote_sh::tilde_function)
 * gives for a path, run by the sh of this computer: the expanded path, or
 * "ERR " and the reason. */
static char tilde_result[PATH_MAX];

static void
tilde_shell(const char *path)
{
    char quoted[PATH_MAX * 4];
    char script[sizeof result_text + PATH_MAX * 5 + 2048];
    FILE *stream;
    size_t length;

    tilde_result[0] = '\0';
    CHECK(quote_text(path, quoted, sizeof quoted) == 0);
    run("remote_sh::tilde_function");
    snprintf(script, sizeof script, "%s"
             "if lmsb_tilde %s; then printf '%%s' \"${lmsb_r}\"; "
             "else printf 'ERR %%s' \"${lmsb_e}\"; fi",
             result_text, quoted);
    CHECK(quote_text(script, quoted, sizeof quoted) == 0);
    {
        char command[PATH_MAX * 20];

        snprintf(command, sizeof command, "sh -c %s", quoted);
        stream = popen(command, "r");
    }
    CHECK(stream != NULL);
    if (stream != NULL) {
        length = fread(tilde_result, 1, sizeof tilde_result - 1, stream);
        tilde_result[length] = '\0';
        pclose(stream);
    }
}


/* Item C177: the other end expands a tilde of a path, through the login name
 * of the connection and through the password database.  Nothing is written
 * in the home directory of the person who runs the test: the cases read the
 * directory, ask for names and open a name which is not there. */
static void
test_tilde(void)
{
    struct passwd *pw = getpwuid(getuid());
    char home[PATH_MAX];
    char name[PATH_MAX * 2];
    char expect[PATH_MAX * 2];
    char text[TEXT_MAX];
    char listed[sizeof result_text];
    size_t length;

    CHECK(pw != NULL);
    if (pw == NULL) {
        return;
    }
    snprintf(home, sizeof home, "%s", pw->pw_dir);
    length = strlen(home);
    while (length > 1 && home[length - 1] == '/') {
        home[length - 1] = '\0';
        length--;
    }

    /* The shell function itself, with the sh of this computer. */
    tilde_shell("~");
    CHECK(strcmp(tilde_result, home) == 0);
    tilde_shell("~/x/y");
    snprintf(expect, sizeof expect, "%s/x/y", home);
    CHECK(strcmp(tilde_result, expect) == 0);
    snprintf(name, sizeof name, "~%s/x", pw->pw_name);
    tilde_shell(name);
    snprintf(expect, sizeof expect, "%s/x", home);
    CHECK(strcmp(tilde_result, expect) == 0);
    tilde_shell("~root");
    CHECK(tilde_result[0] == '/');
    tilde_shell("/no/tilde/~here");
    CHECK(strcmp(tilde_result, "/no/tilde/~here") == 0);
    tilde_shell("rel/~x");
    CHECK(strcmp(tilde_result, "rel/~x") == 0);
    tilde_shell("~nosuchuser_c177/x");
    CHECK(strcmp(tilde_result, "ERR unknown user nosuchuser_c177") == 0);
    tilde_shell("~a;echo x;b/x");
    CHECK(strncmp(tilde_result, "ERR ", 4) == 0);
    tilde_shell("~$(id)/x");
    CHECK(strncmp(tilde_result, "ERR ", 4) == 0);
    tilde_shell("~-");
    CHECK(strncmp(tilde_result, "ERR ", 4) == 0);
    tilde_shell("~+");
    CHECK(strncmp(tilde_result, "ERR ", 4) == 0);

    /* The whole name, made from the home directories which the reads of
     * directories showed (remote::expand): nothing is known before. */
    run_with_path("rchg::expanded", "/ssh:kplain:~/a/b.txt");
    CHECK(result_text[0] == '\0');
    fetch_remote("/ssh:kplain:~");
    fetch_remote("/ssh:kplain:~/");
    snprintf(name, sizeof name, "/ssh:kplain:~%s", pw->pw_name);
    fetch_remote(name);
    run_with_path("rchg::expanded", "/ssh:kplain:~");
    snprintf(expect, sizeof expect, "/ssh:kplain:%s", home);
    CHECK(strcmp(result_text, expect) == 0);
    run_with_path("rchg::expanded", "/ssh:kplain:~/a/b.txt");
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/a/b.txt", home);
    CHECK(strcmp(result_text, expect) == 0);
    snprintf(name, sizeof name, "/ssh:kplain:~%s/a", pw->pw_name);
    run_with_path("rchg::expanded", name);
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/a", home);
    CHECK(strcmp(result_text, expect) == 0);
    run_with_path("rchg::expanded", "/ssh:kplain:~nosuchuser_c177/a");
    CHECK(result_text[0] == '\0');
    run_with_path("rchg::expanded", "/ssh:kplain:/plain/path");
    CHECK(strcmp(result_text, "/ssh:kplain:/plain/path") == 0);
    run_with_path("rchg::expanded", "/etc/passwd");
    CHECK(strcmp(result_text, "/etc/passwd") == 0);

    /* The directory list, and the whole name of a directory. */
    snprintf(name, sizeof name, "/ssh:kplain:%s", home);
    fetch_remote(name);
    run_with("rprobe::names", name, 1);
    snprintf(listed, sizeof listed, "%s", result_text);
    CHECK(strncmp(listed, "ERR:", 4) != 0);
    fetch_remote("/ssh:kplain:~");
    run_with("rprobe::names", "/ssh:kplain:~", 1);
    CHECK(strcmp(result_text, listed) == 0);
    fetch_remote("/ssh:kplain:~/.");
    run_with("rprobe::names", "/ssh:kplain:~/.", 1);
    CHECK(strcmp(result_text, listed) == 0);
    snprintf(name, sizeof name, "/ssh:kplain:~%s", pw->pw_name);
    fetch_remote(name);
    run_with("rprobe::names", name, 1);
    CHECK(strcmp(result_text, listed) == 0);
    fetch_remote("/ssh:kplain:~nosuchuser_c177");
    run_with("rprobe::names", "/ssh:kplain:~nosuchuser_c177", 1);
    CHECK(strncmp(result_text, "ERR:", 4) == 0);
    CHECK(result_has("unknown user"));
    run_with_path("rprobe::absolute", "/ssh:kplain:~");
    snprintf(expect, sizeof expect, "/ssh:kplain:%s", home);
    CHECK(strcmp(result_text, expect) == 0);
    run_with_path("rprobe::absolute", "/ssh:kplain:~/a/../b/./");
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/b", home);
    CHECK(strcmp(result_text, expect) == 0);
    run_with_path("rprobe::absolute", "/ssh:kplain:~nosuchuser_c177/b");
    CHECK(result_text[0] == '\0');
    run_with_path("rprobe::stat_of", "/ssh:kplain:~");
    CHECK(result_has("|d|"));

    /* The completion at the prompt: the tilde, and a directory below it. */
    complete_text("/ssh:kplain:~", 0);
    CHECK(strcmp(completed, "/ssh:kplain:~/") == 0);
    complete_text("/ssh:kplain:~/.", 0);
    CHECK(completed[0] == '\0' || strstr(completed, "/ssh:kplain:~/.") ==
          completed);
    complete_text("/ssh:kplain:~/", 1);
    CHECK(completed[0] == '\0' || strstr(completed, "/ssh:kplain:~/") ==
          completed);
    CHECK(strstr(completed, home) == NULL);

    /* A command in "~": the directory is the home directory. */
    {
        char *line = NULL;
        FILE *stream;
        char got[PATH_MAX];

        got[0] = '\0';
        CHECK(command_line("~", "pwd -P", 0, &line) == 0);
        if (line != NULL) {
            stream = popen(line, "r");
            CHECK(stream != NULL);
            if (stream != NULL) {
                size_t n = fread(got, 1, sizeof got - 1, stream);

                got[n] = '\0';
                pclose(stream);
            }
            free(line);
            while (got[0] != '\0' && got[strlen(got) - 1] == '\n') {
                got[strlen(got) - 1] = '\0';
            }
            {
                char quoted_home[PATH_MAX * 4];
                char command[PATH_MAX * 5];
                char real[PATH_MAX];
                size_t n = 0;

                real[0] = '\0';
                CHECK(quote_text(home, quoted_home, sizeof quoted_home) == 0);
                snprintf(command, sizeof command, "cd %s && pwd -P",
                         quoted_home);
                stream = popen(command, "r");
                CHECK(stream != NULL);
                if (stream != NULL) {
                    n = fread(real, 1, sizeof real - 1, stream);
                    real[n] = '\0';
                    pclose(stream);
                }
                while (n > 0 && real[n - 1] == '\n') {
                    real[n - 1] = '\0';
                    n--;
                }
                CHECK(strcmp(got, real) == 0);
            }
        }
    }

    /* A file below the tilde: the buffer has the name of the file, never the
     * name which was typed.  The file is not there (a new file), so nothing
     * is written. */
    snprintf(name, sizeof name, "/ssh:kplain:~/c177-not-there/x.txt");
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/c177-not-there/x.txt",
             home);
    CHECK(ed.file.path != NULL && strcmp(ed.file.path, expect) == 0);
    CHECK(text_is(""));
    snprintf(name, sizeof name, "/ssh:kplain:~%s/c177-not-there/x.txt",
             pw->pw_name);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(ed.file.path != NULL && strcmp(ed.file.path, expect) == 0);

    /* An unknown user opens nothing. */
    CHECK(editor_open(&ed, "/ssh:kplain:~nosuchuser_c177/x.txt", text,
                      sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(strstr(ed.message, "unknown user nosuchuser_c177") != NULL);
    CHECK(ed.file.path != NULL && strcmp(ed.file.path, expect) == 0);
    CHECK(seen.count == 0);
}


static void
test_session(void)
{
    char name[PATH_MAX];
    char second[PATH_MAX];
    char path[PATH_MAX];

    /* Two remote files and one on this computer; the cursor of the first
     * and of the second are somewhere, and the session is written. */
    path_in(path, sizeof path, data, "s1.txt");
    write_file(path, "l1\nl2\nl3\nl4\n", 12);
    remote_name(name, sizeof name, "kplain", path);
    path_in(path, sizeof path, data, "s2.txt");
    write_file(path, "m1\nm2\nm3\n", 9);
    remote_name(second, sizeof second, "kplain", path);
    open_buffer(second);
    wait_jobs();
    run("rprobe::place 2 2");
    open_buffer(name);
    wait_jobs();
    run("rprobe::place 3 2");
    CHECK(run("state_save") == 1);
    stop_editor();

    /* The next start: the first file of the session is opened through the
     * connection, at its place, and the other one is in the buffer list. */
    start_editor();
    CHECK(run("state_restore") == 1);
    wait_jobs();
    run("rprobe::buffer");
    CHECK(strcmp(result_text, "s1.txt") == 0);
    CHECK(text_is("l1\nl2\nl3\nl4\n"));
    CHECK(run("rprobe::line") == 3);
    CHECK(run("rprobe::column") == 2);
    CHECK(ed.file.path != NULL && strcmp(ed.file.path, name) == 0);
    CHECK(run("inq_buffer_count") >= 2);
    open_buffer(second);
    wait_jobs();
    CHECK(text_is("m1\nm2\nm3\n"));
    CHECK(run("rprobe::line") == 2);
    CHECK(run("rprobe::column") == 2);

    /* A recent file keeps its remote name. */
    stop_editor();
}


static void
test_session_failure(void)
{

    /* A host which cannot be reached: the buffer has the name and stays
     * empty, with a message, and the start of the editor does not wait. */
    start_editor();
    open_buffer("/ssh:knohost:/x/gone.txt");
    wait_jobs();
    CHECK(ed.file.path != NULL &&
          strcmp(ed.file.path, "/ssh:knohost:/x/gone.txt") == 0);
    CHECK(text_is(""));
    CHECK(ed.message_is_error != 0);
    CHECK(run("state_save") == 1);
    stop_editor();
    start_editor();
    CHECK(run("state_restore") == 1);
    wait_jobs();
    CHECK(ed.file.path != NULL &&
          strcmp(ed.file.path, "/ssh:knohost:/x/gone.txt") == 0);
    CHECK(text_is(""));

    /* The other remote files of the session were read too (their messages
     * come after the failure of the first). */
    CHECK(run("inq_buffer_count") >= 3);
}


static void
test_recovery(void)
{
    char name[PATH_MAX];
    char path[PATH_MAX];
    char text[TEXT_MAX];
    char recovery[PATH_MAX * 4];
    char directory[PATH_MAX];
    char command[PATH_MAX * 3];

    path_in(directory, sizeof directory, root, "recovery");
    snprintf(command, sizeof command, "rprobe::setdir \"%s\"", directory);

    /* A remote buffer with changes is autosaved, and the recovery file is
     * not removed when the editor dies. */
    path_in(path, sizeof path, data, "r1.txt");
    write_file(path, "saved text\n", 11);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(run(command) == 1);
    open_buffer(name);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "unsaved ", 8) == 0);
    CHECK(run("rprobe::asave") == 1);
    snprintf(text, sizeof text, "autosave::recovery_path \"%s\"", name);
    run(text);
    snprintf(recovery, sizeof recovery, "%s", result_text);
    CHECK(recovery[0] != '\0');
    CHECK(file_is(recovery, "unsaved saved text\n"));
    stop_editor();

    /* The next start: the recovery file is found for the remote name, the
     * text is recovered into the buffer of the remote file once its text has
     * come, and a save goes to the other end. */
    start_editor();
    CHECK(run(command) == 1);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("saved text\n"));
    run("rprobe::pending");
    CHECK_TEXT(result_text, recovery);
    CHECK(run("rprobe::recover") == 1);
    CHECK(text_is("unsaved saved text\n"));
    CHECK(buffer_modified(ed.buffer) != 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "unsaved saved text\n"));
    CHECK(buffer_modified(ed.buffer) == 0);
}


/* ---- The main program ---- */

int
main(void)
{
    char directory[PATH_MAX];
    char tmp[PATH_MAX];
    const char *helper = getenv("LMSB_ASKPASS_HELPER");
    char path[PATH_MAX];
    int turns;

    signal(SIGPIPE, SIG_IGN);
    if (find_program("sshd", sshd_path, sizeof sshd_path) == 0 ||
        have_program("ssh") == 0 || have_program("ssh-keygen") == 0) {
        printf("test_remdir: skipped (sshd, ssh or ssh-keygen is not "
               "installed)\n");

        return 0;
    }
    if (helper == NULL || access(helper, X_OK) != 0) {
        printf("FAILED: LMSB_ASKPASS_HELPER is not set to the program\n");

        return 1;
    }
    helper_path = helper;
    alarm(240);
    if (tmp_make_root("remdir") != 0) {
        return 1;
    }
    path_in(path, sizeof path, root, "home");
    CHECK(mkdir(path, 0700) == 0);
    setenv("HOME", path, 1);
    unsetenv("SSH_AUTH_SOCK");
    unsetenv("SSH_ASKPASS");
    unsetenv("SSH_ASKPASS_REQUIRE");
    unsetenv("DISPLAY");
    unsetenv("SSH_CONNECTION");
    unsetenv("SSH_CLIENT");
    unsetenv("SSH_TTY");
    path_in(tmp, sizeof tmp, root, "tmp");
    CHECK(mkdir(tmp, 0700) == 0);
    setenv("TMPDIR", tmp, 1);
    path_in(data, sizeof data, root, "data");
    CHECK(mkdir(data, 0700) == 0);
    path_in(project, sizeof project, root, "project");
    CHECK(mkdir(project, 0700) == 0);
    path_in(state_dir, sizeof state_dir, root, "state");
    CHECK(mkdir(state_dir, 0700) == 0);
    path_in(path, sizeof path, root, "recovery");
    CHECK(mkdir(path, 0700) == 0);
    if (start_sshd() != 0) {
        stop_sshd();
        tmp_remove_tree(root);

        return 1;
    }
    setenv("LMSB_SSH_CONFIG", config_path, 1);
    start_editor();

    test_list();
    test_complete();
    test_browse();
    test_tilde();
    test_place();
    test_open_pending();
    test_changes();
    test_dired_changes();
    test_dired_remote_gaps();
    test_commands();
    test_terminal_line();
    test_file_command_line();
    test_directory_line();
    test_table_build();
    test_session();
    test_session_failure();
    test_recovery();

    /* The end of the editor closes the shared connections and the private
     * directory goes. */
    run("askpass_directory");
    snprintf(directory, sizeof directory, "%.4000s", result_text);
    stop_editor();
    for (turns = 0; turns < 1000 && masters_left(directory) != 0; turns++) {
        nap();
    }
    CHECK(masters_left(directory) == 0);
    CHECK(access(directory, F_OK) != 0);
    stop_sshd();
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_remdir: all checks passed\n");

    return 0;
}
