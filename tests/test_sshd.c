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
 * Test of the remote files, the macro module macros/remote.cb, against a real
 * sshd (item C167).  The test starts an sshd of its own on a private port of
 * 127.0.0.1, with a private host key and private keys of the user, and stops
 * it by its process id.  The module runs with the questions of ssh switched on
 * (the real program lmsb-askpass and the question service of the core), the
 * answers being given by the front end of the test (struct core_asker).
 * Nothing of the real HOME, of ~/.ssh or of an agent is used: HOME is
 * private, SSH_AUTH_SOCK is removed and the configuration of ssh is a file of
 * the test (LMSB_SSH_CONFIG).
 *
 * Cases: a key without a passphrase (nothing is asked: read, save, a new
 * file, a change on the other end which is noticed and read again, a file of
 * 20 MiB, a path of more than 3500 bytes, a queue of jobs, two saves), a key
 * with a passphrase (the host key and the passphrase are asked once and the
 * shared connection serves everything after), and a cancel of the question
 * (the job and the job which waits for it end with a message, and nothing is
 * asked again).  The test is skipped, with a message, when sshd is not
 * installed.
 */

#define _POSIX_C_SOURCE 200809L

#include "macro_core.h"
#include "check.h"
#include "conv.h"
#include "editor.h"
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
#define LARGE (20 << 20)
#define MAX_ASKS 16
#define TEXT_MAX 8192
#define JOBS_AT_ONCE 8

struct seen {
    int count;
    enum ask_kind kind[MAX_ASKS];
    char prompt[MAX_ASKS][200];
    int cancel;                     /* Answer every question with a cancel. */
};

static struct editor ed;
static struct filewatch watch;
static int pending_ask;             /* The question which waits, or 0. */
static enum ask_kind pending_kind;
static struct seen seen;
static char sshd_path[PATH_MAX];
static char config_path[PATH_MAX * 2];
static char data[PATH_MAX * 2];
static pid_t sshd_pid = -1;
static pid_t alt_pid = -1;          /* The sshd of umask 077. */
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

    {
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


/* Start an sshd with the configuration and the log of the given names (files
 * of the private directory), and return its process id. */
static pid_t
spawn_sshd(const char *config_name, const char *log_name)
{
    char logfile[PATH_MAX];
    pid_t pid;

    path_in(logfile, sizeof logfile, root, log_name);
    pid = fork();
    if (pid == 0) {
        char program[PATH_MAX];
        char config[PATH_MAX];
        char dash_d[] = "-D";
        char dash_e[] = "-e";
        char dash_f[] = "-f";
        char *argv[7];
        int fd = open(logfile, O_WRONLY | O_CREAT | O_TRUNC, 0600);

        snprintf(program, sizeof program, "%s", sshd_path);
        path_in(config, sizeof config, root, config_name);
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

    return pid;
}


/*
 * The second sshd (host "kalt", item C178): it runs with the umask 077, and
 * the programs of the directory "fakebin" come first in its PATH.  There the
 * program stat is a stand in which can answer in the BSD form only (the file
 * "fakebin/mode" holds "bsd") or not give the settings at all ("none"), so
 * that the three ways to ask for the mode of a file are tested.
 */
static int
start_alt_sshd(int port)
{
    char path[PATH_MAX];
    char text[PATH_MAX * 8];
    char bin[PATH_MAX];
    mode_t old;
    int turns;

    path_in(bin, sizeof bin, root, "fakebin");
    CHECK(mkdir(bin, 0700) == 0);
    path_in(path, sizeof path, bin, "stat");
    snprintf(text, sizeof text,
             "#!/bin/sh\n"
             "real=/usr/bin/stat\n"
             "mode=$(cat \"$(dirname \"${0}\")/mode\" 2>/dev/null)\n"
             "case \"${mode}\" in\n"
             "none)\n"
             "    case \"${*}\" in\n"
             "    *%%u*) : > \"$(dirname \"${0}\")/used-none\"; exit 1;;\n"
             "    esac\n"
             "    exec ${real} \"${@}\";;\n"
             "bsd)\n"
             "    : > \"$(dirname \"${0}\")/used-bsd\"\n"
             "    if [ \"${1}\" = -L ]; then shift; fi\n"
             "    if [ \"${1}\" != -f ]; then exit 1; fi\n"
             "    case \"${2}\" in\n"
             "    '%%z %%m') exec ${real} -L -c '%%s %%Y' \"${3}\";;\n"
             "    '%%p %%u %%g %%l')\n"
             "        set -- $(${real} -L -c '%%f %%u %%g %%h' \"${3}\") ||\n"
             "            exit 1\n"
             "        printf '%%o %%s %%s %%s\\n' \"0x${1}\" \"${2}\" \"${3}\" "
             "\"${4}\"\n"
             "        exit 0;;\n"
             "    esac\n"
             "    exit 1;;\n"
             "esac\n"
             "exec ${real} \"${@}\"\n");
    write_file(path, text, strlen(text));
    CHECK(chmod(path, 0700) == 0);
    path_in(path, sizeof path, bin, "mode");
    write_file(path, "gnu\n", 4);
    path_in(path, sizeof path, root, "sshd_config_alt");
    snprintf(text, sizeof text,
             "Port %d\nListenAddress 127.0.0.1\nHostKey %s/ssh_host_key\n"
             "PidFile %s/sshd_alt.pid\nAuthorizedKeysFile "
             "%s/authorized_keys\nPasswordAuthentication no\n"
             "KbdInteractiveAuthentication no\nUsePAM no\nStrictModes no\n"
             "LogLevel ERROR\nSetEnv PATH=%s:/usr/bin:/bin\n", port, root,
             root, root, bin);
    write_file(path, text, strlen(text));
    old = umask(077);
    alt_pid = spawn_sshd("sshd_config_alt", "sshd_alt.log");
    umask(old);
    for (turns = 0; turns < 2500; turns++) {
        if (can_connect(port) != 0) {
            return 0;
        }
        nap();
    }
    printf("FAILED: the second sshd does not listen\n");
    failures++;

    return 1;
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
    int alt_port = free_port();
    int turns;
    FILE *stream;
    mode_t old_mask;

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
             "Host kalt\n    HostName 127.0.0.1\n    Port %d\n"
             "    StrictHostKeyChecking no\n"
             "    UserKnownHostsFile /dev/null\n"
             "    IdentityFile %s/key_plain\n    User %s\n"
             "    IdentitiesOnly yes\n    PreferredAuthentications publickey\n"
             "    GlobalKnownHostsFile /dev/null\n    LogLevel ERROR\n"
             "Host kplain kphrase kcancel\n"
             "    Port %d\n    User %s\n    IdentitiesOnly yes\n"
             "    PreferredAuthentications publickey\n"
             "    GlobalKnownHostsFile /dev/null\n    LogLevel ERROR\n",
             root, root, root, root, root, alt_port, root, pw->pw_name, port,
             pw->pw_name);
    write_file(config_path, text, strlen(text));
    path_in(logfile, sizeof logfile, root, "sshd.log");
    old_mask = umask(022);
    sshd_pid = spawn_sshd("sshd_config", "sshd.log");
    umask(old_mask);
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
            return start_alt_sshd(alt_port);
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
    if (alt_pid > 0) {
        kill(alt_pid, SIGTERM);
        waitpid(alt_pid, NULL, 0);
        alt_pid = -1;
    }
}


/* One turn of the main loop: the jobs, the events, the idle tasks and the
 * dialog of the questions. */
static void
turn(void)
{
    editor_poll(&ed);
    editor_events_run(&ed, 20);
    editor_idle_run(&ed, 20);
    answer_ask();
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


/* The number of operations of the module which have not ended (the master
 * connections stay as long as the editor does and do not count). */
static int
operations_left(void)
{
    struct macro_error error;
    struct macro_value result;
    int left = 0;

    memset(&result, 0, sizeof result);
    CHECK(macro_execute(ed.engine, "remote::pending", &result, &error) == 0);
    if (result.type == MACRO_INT) {
        left = conv_int(result.i);
    }
    macro_value_clear(&result);

    return left;
}


/* Run the editor until the operations have ended; the questions are
 * served. */
static void
wait_jobs(void)
{
    time_t end = time(NULL) + 60;
    int quiet = 0;

    /* The commands of the handlers are events: an operation which was just
     * asked for may not be there yet, so the loop ends only after several
     * quiet turns in a row. */
    while (quiet < 5 && time(NULL) < end) {
        turn();
        nap();
        if (operations_left() != 0 || pending_ask != 0) {
            quiet = 0;
        } else {
            quiet++;
        }
    }
    if (operations_left() != 0) {
        printf("message: %s\n", ed.message);
    }
    CHECK(operations_left() == 0);
}


/* The message of the editor of a finished job. */
static int
message_has(const char *text)
{
    return strstr(ed.message, text) != NULL;
}


static void
remote_name(char *name, size_t size, const char *host, const char *path)
{
    snprintf(name, size, "/ssh:%.64s:%.8000s", host, path);
}


static void
local_path(char *path, size_t size, const char *name)
{
    path_in(path, size, data, name);
}


static void
test_key_login(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[TEXT_MAX];
    struct stat info;
    int turns;

    /* Read: no question at all, the key is enough. */
    local_path(path, sizeof path, "a.txt");
    write_file(path, "alpha\nbeta\ngamma\n", 17);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("alpha\nbeta\ngamma\n"));
    CHECK(message_has("Read 17 bytes"));
    CHECK(seen.count == 0);

    /* Save: the file on the other end has the new text, and the backup. */
    CHECK(buffer_insert(ed.buffer, 0, 0, "X", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "Xalpha\nbeta\ngamma\n"));
    CHECK(message_has("Wrote 18 bytes"));
    CHECK(buffer_modified(ed.buffer) == 0);
    snprintf(text, sizeof text, "%.4000s.bak", path);
    CHECK(file_is(text, "alpha\nbeta\ngamma\n"));
    CHECK(seen.count == 0);

    /* A change on the other end is noticed, as for a local file: the buffer
     * has no changes, so it is read again at once and the cursor stays. */
    ed.view.line = 1;
    ed.view.column = 2;
    write_file(path, "one\ntwo\nthree\nfour\n", 19);
    for (turns = 0; turns < 3000 && text_is("Xalpha\nbeta\ngamma\n") != 0;
         turns++) {
        filewatch_check(&watch, &ed);
        turn();
        nap();
    }
    wait_jobs();
    CHECK(text_is("one\ntwo\nthree\nfour\n"));
    CHECK(ed.view.line == 1);
    CHECK(ed.view.column == 2);
    CHECK(buffer_modified(ed.buffer) == 0);
    CHECK(asked_reload == 0);

    /* A buffer with changes asks the same question as for a local file; n
     * keeps the text and the question is not asked again for the same state,
     * the next change asks again, and y reads the file. */
    CHECK(buffer_insert(ed.buffer, 0, 0, "L", 1) == 0);
    write_file(path, "new text on the other end\n", 26);
    reload_answer = 'n';
    for (turns = 0; turns < 3000 && asked_reload == 0; turns++) {
        filewatch_check(&watch, &ed);
        turn();
        nap();
    }
    CHECK(asked_reload == 1);
    CHECK(text_is("Lone\ntwo\nthree\nfour\n"));
    for (turns = 0; turns < 200; turns++) {
        filewatch_check(&watch, &ed);
        turn();
        nap();
    }
    CHECK(asked_reload == 1);
    write_file(path, "newer text on the other end\n", 28);
    reload_answer = 'y';
    for (turns = 0; turns < 3000 && text_is("Lone\ntwo\nthree\nfour\n") != 0;
         turns++) {
        filewatch_check(&watch, &ed);
        turn();
        nap();
    }
    wait_jobs();
    CHECK(asked_reload == 2);
    CHECK(text_is("newer text on the other end\n"));

    /* Our own save does not look like a change of the other end. */
    CHECK(buffer_insert(ed.buffer, 0, 0, "Y", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    for (turns = 0; turns < 300; turns++) {
        filewatch_check(&watch, &ed);
        turn();
        nap();
    }
    CHECK(asked_reload == 2);
    CHECK(text_is("Ynewer text on the other end\n"));
    CHECK(file_is(path, "Ynewer text on the other end\n"));

    /* A new file: it does not exist, the buffer is empty, the save makes it
     * with the mode of a new file. */
    local_path(path, sizeof path, "fresh.txt");
    unlink(path);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is(""));
    CHECK(message_has("new file"));
    CHECK(buffer_insert(ed.buffer, 0, 0, "brand new\n", 10) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "brand new\n"));
    CHECK(stat(path, &info) == 0 && (info.st_mode & 0600) == 0600);
    CHECK(seen.count == 0);
}


/* Item C177: a tilde at the start of the path is expanded on the other end,
 * and the buffer has the name of the file.  Nothing is written in the home
 * directory of the person who runs the test. */
static void
test_tilde(void)
{
    struct passwd *pw = getpwuid(getuid());
    char home[PATH_MAX];
    char name[PATH_MAX * 2];
    char expect[PATH_MAX * 2];
    char text[TEXT_MAX];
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

    /* The file is not there: a new file with the whole name. */
    CHECK(editor_open(&ed, "/ssh:kplain:~/c177-not-there.txt", text,
                      sizeof text) == FILES_PENDING);
    wait_jobs();
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/c177-not-there.txt",
             home);
    CHECK(ed.file.path != NULL && strcmp(ed.file.path, expect) == 0);
    CHECK(message_has("new file"));

    /* The name of a buffer which is asked for with a tilde is the whole
     * name: the buffer list shows it too. */
    CHECK(bufferlist_find_path(&ed.buffers, expect) != NULL);

    /* An unknown user: nothing is opened and the message says why. */
    CHECK(editor_open(&ed, "/ssh:kplain:~nosuchuser_c177/x", text,
                      sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(message_has("unknown user nosuchuser_c177"));
    CHECK(seen.count == 0);
    LMSB_UNUSED(name);
}


/* Save as to a name with a tilde: the file goes where the other end says,
 * and the buffer has the whole name.  The home directory is left by "..":
 * the name is ~ followed by one "/.." for each part of the home directory
 * and then the path of the test directory, so that nothing is written in
 * the home directory of the person who runs the test. */
static void
test_save_as_tilde(void)
{
    struct passwd *pw = getpwuid(getuid());
    char home[PATH_MAX];
    char name[PATH_MAX * 3];
    char file[PATH_MAX * 2];
    char text[TEXT_MAX];
    const char *at;
    int used;

    CHECK(pw != NULL);
    if (pw == NULL) {
        return;
    }
    snprintf(home, sizeof home, "%s", pw->pw_dir);
    used = snprintf(name, sizeof name, "/ssh:kplain:~");
    for (at = home; *at != '\0'; at++) {
        if (*at == '/' && at[1] != '\0' && at[1] != '/') {
            used += snprintf(name + used, sizeof name - conv_size(used),
                             "/..");
        }
    }
    path_in(file, sizeof file, data, "saved-as.txt");
    snprintf(name + used, sizeof name - conv_size(used), "%s", file);
    CHECK(buffer_load_bytes(ed.buffer, "tilde text\n", 11) == 0);
    CHECK(file_set_path(&ed.file, name, text, sizeof text) == FILES_OK);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(file, "tilde text\n"));

    /* The buffer has the name which the other end made of the tilde. */
    CHECK(ed.file.path != NULL);
    if (ed.file.path != NULL) {
        CHECK(strncmp(ed.file.path, "/ssh:kplain:/", 13) == 0);
        CHECK(strchr(ed.file.path, '~') == NULL);
        CHECK(strstr(ed.file.path, "saved-as.txt") != NULL);
    }
}


/* A group of the test user other than the main one: returns true and the
 * group in "other", or false when the user has only one group. */
static int
other_group(gid_t *other)
{
    gid_t groups[64];
    int count = getgroups(64, groups);
    int i;

    for (i = 0; i < count; i++) {
        if (groups[i] != getegid()) {
            *other = groups[i];

            return 1;
        }
    }

    return 0;
}


/* The value of chown for "do not change the owner": the largest user. */
static uid_t
keep_owner(void)
{
    uid_t none = 0;

    none--;

    return none;
}


/* The permission bits of a file, with setuid, setgid and sticky. */
static unsigned
mode_of(const char *path)
{
    struct stat info;

    if (stat(path, &info) != 0) {
        return 0xffffu;
    }

    return conv_uint(info.st_mode & 07777);
}


/* Open the remote name, add a letter to the text and save; the jobs are
 * waited for.  The message of the save is in ed.message. */
static void
open_change_save(const char *host, const char *path)
{
    char name[PATH_MAX * 2];
    char text[TEXT_MAX];

    remote_name(name, sizeof name, host, path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "X", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
}


/* Make a local file of the given mode. */
static void
make_file(const char *path, const char *text, mode_t mode)
{
    unlink(path);
    write_file(path, text, strlen(text));
    CHECK(chmod(path, mode) == 0);
}


/* A new file takes its mode from the umask of the other end (022 for the
 * host kplain, 077 for kalt) and the group of a setgid directory. */
static void
test_new_files(void)
{
    char path[PATH_MAX * 2];
    char text[TEXT_MAX];
    char name[PATH_MAX * 2];
    struct stat info;
    gid_t other = 0;
    int have_other = other_group(&other);

    local_path(path, sizeof path, "umask022.txt");
    unlink(path);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "n\n", 2) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(mode_of(path) == 0644);

    local_path(path, sizeof path, "umask077.txt");
    unlink(path);
    remote_name(name, sizeof name, "kalt", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "n\n", 2) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(mode_of(path) == 0600);
    CHECK(file_is(path, "n\n"));

    if (have_other == 0) {
        printf("test_sshd: the group tests are skipped (the user has one "
               "group)\n");

        return;
    }
    local_path(path, sizeof path, "sgid");
    rmdir(path);
    CHECK(mkdir(path, 0775) == 0);
    CHECK(chown(path, keep_owner(), other) == 0);
    CHECK(chmod(path, 02775) == 0);
    snprintf(text, sizeof text, "%.4000s/new.txt", path);
    remote_name(name, sizeof name, "kplain", text);
    CHECK(editor_open(&ed, name, path, sizeof path) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "g\n", 2) == 0);
    CHECK(file_save(&ed.file, 0, path, sizeof path) == FILES_PENDING);
    wait_jobs();
    CHECK(stat(text, &info) == 0 && info.st_gid == other);
    CHECK(file_is(text, "g\n"));
    snprintf(path, sizeof path, "%s", text);
    unlink(path);
}


/* The settings of an existing file are kept by a save: the mode (setuid,
 * setgid and sticky too), the group, and the file is read with them.  The
 * same is done with the three ways to ask (GNU stat, BSD stat, ls). */
static void
test_kept_settings(void)
{
    static const unsigned modes[] = { 0640, 0755, 0600, 02755, 04755, 01644 };
    static const char *const hosts[] = { "kplain", "kalt", "kalt" };
    static const char *const forms[] = { "gnu", "bsd", "none" };
    char path[PATH_MAX * 2];
    char bin[PATH_MAX * 2];
    char text[TEXT_MAX];
    char name[PATH_MAX * 2];
    gid_t other = 0;
    int have_other = other_group(&other);
    size_t form;
    size_t i;

    for (form = 0; form < 3; form++) {
        path_in(bin, sizeof bin, root, "fakebin/mode");
        write_file(bin, forms[form], strlen(forms[form]));
        for (i = 0; i < sizeof modes / sizeof modes[0]; i++) {
            local_path(path, sizeof path, "kept.txt");
            make_file(path, "keep\n", modes[i]);
            open_change_save(hosts[form], path);
            CHECK(file_is(path, "Xkeep\n"));
            CHECK(mode_of(path) == modes[i]);
            CHECK(ed.file.identity.settings != 0);
            CHECK(ed.file.identity.mode == modes[i]);
            CHECK(ed.file.identity.owner == getuid());
            CHECK(ed.file.identity.group == getegid());
            CHECK(ed.file.identity.writable != 0);
            CHECK(buffer_read_only(ed.buffer) == 0);
            snprintf(text, sizeof text, "%.4000s.bak", path);
            CHECK(file_is(text, "keep\n"));
            unlink(text);
        }
    }
    path_in(bin, sizeof bin, root, "fakebin/used-bsd");
    CHECK(access(bin, F_OK) == 0);
    path_in(bin, sizeof bin, root, "fakebin/used-none");
    CHECK(access(bin, F_OK) == 0);
    if (have_other != 0) {
        local_path(path, sizeof path, "group.txt");
        make_file(path, "grp\n", 0660);
        CHECK(chown(path, keep_owner(), other) == 0);
        open_change_save("kplain", path);
        CHECK(file_is(path, "Xgrp\n"));
        CHECK(mode_of(path) == 0660);
        CHECK(ed.file.identity.group == other);
        {
            struct stat info;

            CHECK(stat(path, &info) == 0 && info.st_gid == other);
        }
    }
    LMSB_UNUSED(name);
}


/* A file with other hard links is written in place, so that the links keep
 * seeing it, and the message says so. */
static void
test_hard_link(void)
{
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    struct stat info;

    local_path(path, sizeof path, "hard.txt");
    local_path(other, sizeof other, "hard-link.txt");
    unlink(other);
    make_file(path, "hard\n", 0640);
    CHECK(link(path, other) == 0);
    open_change_save("kplain", path);
    CHECK(file_is(path, "Xhard\n"));
    CHECK(file_is(other, "Xhard\n"));
    CHECK(stat(path, &info) == 0 && info.st_nlink == 2);
    CHECK(mode_of(path) == 0640);
    CHECK(message_has("written in place"));
    CHECK(message_has("Wrote 6 bytes"));
    unlink(other);
}


/* A file which is readable and not writable opens, as a local file does:
 * the buffer is read only.  A save which is let through (the flag "read
 * only" of the buffer off) is refused with the message of a local file and
 * the person is asked; with "write anyway" it is written and the mode is
 * kept.  A file in a directory which cannot be written opens as a writable
 * buffer, and the save fails without a change, as for a local file. */
static void
test_read_only(void)
{
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char text[TEXT_MAX];
    char local_message[TEXT_MAX];
    char directory[PATH_MAX * 2];
    int local_read_only;

    if (geteuid() == 0) {
        printf("test_sshd: the read only tests are skipped (root)\n");

        return;
    }
    local_path(path, sizeof path, "ro.txt");
    make_file(path, "read only\n", 0444);

    /* The local file, for the comparison. */
    CHECK(editor_open(&ed, path, text, sizeof text) == FILES_OK);
    local_read_only = buffer_read_only(ed.buffer);
    CHECK(local_read_only != 0);
    buffer_set_read_only(ed.buffer, 0);
    CHECK(file_save(&ed.file, 0, local_message, sizeof local_message) ==
          FILES_READ_ONLY);
    CHECK(strstr(local_message, "the file is read only on the disk") != NULL);

    /* The remote file. */
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("read only\n"));
    CHECK(message_has("Read 10 bytes"));
    CHECK(buffer_read_only(ed.buffer) == local_read_only);
    CHECK(ed.file.identity.writable == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_ERROR);
    CHECK(strstr(text, "Buffer is read only.") != NULL);
    buffer_set_read_only(ed.buffer, 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_READ_ONLY);
    CHECK(strstr(text, "the file is read only on the disk") != NULL);
    CHECK(strcmp(strrchr(text, ':'), strrchr(local_message, ':')) == 0);
    CHECK(file_is(path, "read only\n"));
    CHECK(buffer_insert(ed.buffer, 0, 0, "W", 1) == 0);
    CHECK(file_save_as_allowed(&ed.file, 0, 1, text, sizeof text) ==
          FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "Wread only\n"));
    CHECK(mode_of(path) == 0444);

    /* A file which became read only after it was read: the script refuses
     * before the transfer. */
    local_path(path, sizeof path, "ro2.txt");
    make_file(path, "later\n", 0644);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_read_only(ed.buffer) == 0);
    CHECK(chmod(path, 0444) == 0);
    CHECK(buffer_insert(ed.buffer, 0, 0, "Z", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(message_has("the file is read only on the disk"));
    CHECK(file_is(path, "later\n"));

    /* A directory which cannot be written. */
    local_path(directory, sizeof directory, "nodir");
    chmod(directory, 0700);
    unlink(path);
    CHECK(mkdir(directory, 0700) == 0 || access(directory, F_OK) == 0);
    snprintf(path, sizeof path, "%.4000s/file.txt", directory);
    make_file(path, "in a closed directory\n", 0644);
    CHECK(chmod(directory, 0555) == 0);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("in a closed directory\n"));
    CHECK(buffer_read_only(ed.buffer) == 0);
    CHECK(buffer_insert(ed.buffer, 0, 0, "D", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(message_has("cannot make a temporary file"));
    CHECK(file_is(path, "in a closed directory\n"));
    CHECK(chmod(directory, 0700) == 0);
}


static void
test_large_and_long(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[TEXT_MAX];
    char directory[PATH_MAX * 3];
    char *block = malloc(1 << 20);
    FILE *stream;
    size_t length = 0;
    char *bytes;
    int i;

    /* A file of 20 MiB (more than the old limit of 16 MiB). */
    CHECK(block != NULL);
    for (i = 0; block != NULL && i < (1 << 20); i++) {
        block[i] = conv_char('a' + ((i / 61) % 26));
        if (i % 61 == 60) {
            block[i] = '\n';
        }
    }
    local_path(path, sizeof path, "large.txt");
    stream = fopen(path, "wb");
    CHECK(stream != NULL);
    for (i = 0; stream != NULL && i < LARGE / (1 << 20); i++) {
        CHECK(fwrite(block, 1, 1 << 20, stream) == conv_size(1 << 20));
    }
    if (stream != NULL) {
        fclose(stream);
    }
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_size(ed.buffer) == conv_size(LARGE));
    CHECK(message_has("Read 20971520 bytes"));
    CHECK(buffer_insert(ed.buffer, 0, 0, "Z", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    bytes = read_file(path, &length);
    CHECK(bytes != NULL && length == conv_size(LARGE) + 1);
    CHECK(bytes != NULL && bytes[0] == 'Z' &&
          memcmp(bytes + 1, block, 1 << 20) == 0 &&
          memcmp(bytes + length - (1 << 20), block, 1 << 20) == 0);
    free(bytes);
    free(block);
    CHECK(unlink(path) == 0);

    /* A path of more than 3500 bytes (the limit of the system is 4096). */
    path_in(directory, sizeof directory, data, "long");
    CHECK(mkdir(directory, 0700) == 0);
    while (strlen(directory) < 3500) {
        char part[210];

        memset(part, 'd', 200);
        part[200] = '\0';
        path_in(path, sizeof path, directory, part);
        CHECK(strlen(path) < PATH_MAX - 300);
        snprintf(directory, sizeof directory, "%.4000s", path);
        CHECK(mkdir(directory, 0700) == 0);
    }
    path_in(path, sizeof path, directory, "deep file.txt");
    CHECK(strlen(path) > 3500 && strlen(path) < PATH_MAX);
    write_file(path, "deep\n", 5);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(strlen(name) > 3500);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("deep\n"));
    CHECK(buffer_insert(ed.buffer, 0, 0, "very ", 5) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "very deep\n"));
}


/* The list command of the handler: the entries of a directory of the other
 * end, with a slash after a directory, and the reason for a name which is
 * no directory. */
static const char list_probe[] =
    "module rlist {\n"
    "    int done;\n"
    "    int status;\n"
    "    string got;\n"
    "    static void on_dir(int token, int code, list entries)\n"
    "    {\n"
    "        status = code;\n"
    "        got = list_join(entries, \",\");\n"
    "        done = 1;\n"
    "    }\n"
    "    void start(string path)\n"
    "    {\n"
    "        done = 0;\n"
    "        file_dir_list(path, \"rlist::on_dir\");\n"
    "    }\n"
    "    string result(void)\n"
    "    {\n"
    "        return sprintf_text(status) + \":\" + got;\n"
    "    }\n"
    "    static string sprintf_text(int n)\n"
    "    {\n"
    "        string t;\n"
    "\n"
    "        sprintf(t, \"%d\", n);\n"
    "        return t;\n"
    "    }\n"
    "}\n";


/* Run "rlist::start PATH" and return the answer "STATUS:ENTRIES". */
static const char *
list_of(const char *path)
{
    static char answer[TEXT_MAX];
    char command[PATH_MAX * 2 + 32];
    struct macro_error error;
    struct macro_value result;

    snprintf(command, sizeof command, "rlist::start %s", path);
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(ed.engine, command, &result, &error) == 0);
    macro_value_clear(&result);
    wait_jobs();
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(ed.engine, "rlist::result", &result, &error) == 0);
    answer[0] = '\0';
    if (result.type == MACRO_STRING) {
        snprintf(answer, sizeof answer, "%s", result.s);
    }
    macro_value_clear(&result);

    return answer;
}


static void
test_list(void)
{
    struct macro_error error;
    char dir[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];

    CHECK(macro_load_string(ed.engine, "rlist.cb", list_probe,
                            strlen(list_probe), &error) == 0);
    local_path(dir, sizeof dir, "listing");
    CHECK(mkdir(dir, 0700) == 0);
    path_in(path, sizeof path, dir, "a.txt");
    write_file(path, "a\n", 2);
    path_in(path, sizeof path, dir, "b.txt");
    write_file(path, "b\n", 2);
    path_in(path, sizeof path, dir, "sub");
    CHECK(mkdir(path, 0700) == 0);
    path_in(path, sizeof path, dir, ".hidden");
    write_file(path, "h\n", 2);
    remote_name(name, sizeof name, "kplain", dir);
    CHECK(strcmp(list_of(name), "0:.hidden,a.txt,b.txt,sub/") == 0);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(strncmp(list_of(name), "2:", 2) == 0);
    CHECK(strstr(list_of(name), "not a directory") != NULL);
    CHECK(seen.count == 0);
}


/* The changes of the module: rename, copy, delete, mkdir and chmod run on
 * the other end as jobs, and the script of the build conditions. */
static const char change_probe[] =
    "module rchange {\n"
    "    int code;\n"
    "    string why;\n"
    "    string output;\n"
    "    static string sprintf_text(int n)\n"
    "    {\n"
    "        string t;\n"
    "\n"
    "        sprintf(t, \"%d\", n);\n"
    "        return t;\n"
    "    }\n"
    "    void finished(int ok, string reason, string tag)\n"
    "    {\n"
    "        code = ok;\n"
    "        why = reason;\n"
    "    }\n"
    "    void ran(int ok, string reason, string text, string tag)\n"
    "    {\n"
    "        code = ok;\n"
    "        why = reason;\n"
    "        output = text;\n"
    "    }\n"
    "    void run(string spec)\n"
    "    {\n"
    "        list parts;\n"
    "\n"
    "        code = -1;\n"
    "        parts = list_split(spec, \"|\");\n"
    "        remote::change(list_get(parts, 1), list_get(parts, 2),\n"
    "                       list_get(parts, 3), \"rchange::finished\",\n"
    "                       \"t\");\n"
    "    }\n"
    "    void script(string host)\n"
    "    {\n"
    "        code = -1;\n"
    "        remote::exec(host, \"echo one; echo two >&2; exit 4\",\n"
    "                     \"rchange::ran\", \"t\");\n"
    "    }\n"
    "    void probe(string name)\n"
    "    {\n"
    "        code = -1;\n"
    "        remote::build_probe(name, \"rchange::finished\", \"t\");\n"
    "    }\n"
    "    string result(void)\n"
    "    {\n"
    "        return sprintf_text(code) + \":\" + why;\n"
    "    }\n"
    "    string plan(string name)\n"
    "    {\n"
    "        string text;\n"
    "\n"
    "        build::load();\n"
    "        text = build::plan_for(name);\n"
    "        return text + \"|\" + build::plan_command + \"|\" +\n"
    "            build::plan_host + \"|\" + build::plan_directory;\n"
    "    }\n"
    "}\n";


/* Run a command of the module rchange and give "CODE:REASON". */
static const char *
change_of(const char *command)
{
    static char answer[TEXT_MAX];
    struct macro_error error;
    struct macro_value result;

    memset(&result, 0, sizeof result);
    if (macro_execute(ed.engine, command, &result, &error) != 0) {
        printf("macro error: %s (%s:%d)\n", error.message, error.file,
               error.line);
        CHECK(0);
    }
    macro_value_clear(&result);
    wait_jobs();
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(ed.engine, "rchange::result", &result, &error) == 0);
    answer[0] = '\0';
    if (result.type == MACRO_STRING) {
        snprintf(answer, sizeof answer, "%s", result.s);
    }
    macro_value_clear(&result);

    return answer;
}


static void
test_changes(void)
{
    struct macro_error error;
    struct stat info;
    char dir[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char from[PATH_MAX * 2];
    char to[PATH_MAX * 2];
    char command[PATH_MAX * 5];

    CHECK(macro_load_string(ed.engine, "rchange.cb", change_probe,
                            strlen(change_probe), &error) == 0);
    local_path(dir, sizeof dir, "changes");
    CHECK(mkdir(dir, 0700) == 0);
    path_in(path, sizeof path, dir, "a.txt");
    write_file(path, "a\n", 2);
    remote_name(from, sizeof from, "kplain", path);
    path_in(other, sizeof other, dir, "b.txt");
    remote_name(to, sizeof to, "kplain", other);

    snprintf(command, sizeof command, "rchange::run copy|%s|%s", from, to);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(file_is(other, "a\n"));
    CHECK(file_is(path, "a\n"));
    CHECK(strncmp(change_of(command), "0:", 2) == 0);
    CHECK(strstr(change_of(command), "The target exists") != NULL);

    path_in(other, sizeof other, dir, "c.txt");
    remote_name(to, sizeof to, "kplain", other);
    snprintf(command, sizeof command, "rchange::run rename|%s|%s", from, to);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(file_is(other, "a\n"));
    CHECK(access(path, F_OK) != 0);

    path_in(path, sizeof path, dir, "sub");
    remote_name(from, sizeof from, "kplain", path);
    snprintf(command, sizeof command, "rchange::run mkdir|%s|", from);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(stat(path, &info) == 0 && S_ISDIR(info.st_mode));
    snprintf(command, sizeof command, "rchange::run chmod|%s|0750", from);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(stat(path, &info) == 0 && (info.st_mode & 07777) == 0750);
    snprintf(command, sizeof command, "rchange::run chmod|%s|9", from);
    CHECK(strstr(change_of(command), "not an octal mode") != NULL);
    snprintf(command, sizeof command, "rchange::run delete|%s|", from);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(access(path, F_OK) != 0);

    /* A directory with files in it goes with delete-tree only. */
    path_in(path, sizeof path, dir, "tree");
    CHECK(mkdir(path, 0700) == 0);
    path_in(other, sizeof other, path, "f.txt");
    write_file(other, "f\n", 2);
    remote_name(from, sizeof from, "kplain", path);
    snprintf(command, sizeof command, "rchange::run delete|%s|", from);
    CHECK(strncmp(change_of(command), "0:", 2) == 0);
    CHECK(access(other, F_OK) == 0);
    snprintf(command, sizeof command, "rchange::run delete-tree|%s|", from);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(access(path, F_OK) != 0);

    /* Two computers in one change are refused before anything runs. */
    remote_name(to, sizeof to, "kother", other);
    snprintf(command, sizeof command, "rchange::run copy|%s|%s", from, to);
    CHECK(strstr(change_of(command), "two different computers") != NULL);

    /* A script of its own: the output, and the status of an error. */
    CHECK(strncmp(change_of("rchange::script kplain"), "0:", 2) == 0);
    CHECK(strstr(change_of("rchange::script kplain"), "two") != NULL);
    CHECK(seen.count == 0);
}


/* The plan of the module build for a file, as the macro rchange::plan gives
 * it: the sentence of the failure (empty when there is a plan), the command,
 * the host and the directory, separated by bars. */
struct plan {
    char message[512];
    char command[PATH_MAX * 3];
    char host[256];
    char directory[PATH_MAX * 2];
};


static int
plan_for(const char *name, struct plan *plan)
{
    char call[PATH_MAX * 2 + 32];
    struct macro_value result;
    struct macro_error error;
    char *fields[4];
    char *text;
    size_t i;

    snprintf(call, sizeof call, "rchange::plan %s", name);
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(ed.engine, call, &result, &error) == 0);
    memset(plan, 0, sizeof *plan);
    text = result.type == MACRO_STRING ? result.s : NULL;
    if (text == NULL) {
        macro_value_clear(&result);

        return 1;
    }
    fields[0] = plan->message;
    fields[1] = plan->command;
    fields[2] = plan->host;
    fields[3] = plan->directory;
    for (i = 0; i < 4; i++) {
        size_t length = strcspn(text, "|");

        memcpy(fields[i], text, length);
        fields[i][length] = '\0';
        text += length;
        if (*text == '|') {
            text++;
        }
    }
    macro_value_clear(&result);

    return plan->message[0] != '\0';
}


/* The conditions of the build table are tested on the other end, and the
 * answer is the plan of the build for the file. */
static void
test_build_conditions(void)
{
    struct plan plan;
    char dir[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char name[PATH_MAX * 2];
    char command[PATH_MAX * 3];

    local_path(dir, sizeof dir, "project");
    CHECK(mkdir(dir, 0700) == 0);
    path_in(path, sizeof path, dir, "Makefile");
    write_file(path, "all:\n", 5);
    path_in(path, sizeof path, dir, "src");
    CHECK(mkdir(path, 0700) == 0);
    path_in(path, sizeof path, dir, "src/main.c");
    write_file(path, "int x;\n", 7);
    remote_name(name, sizeof name, "kplain", path);

    /* Without the answer there is no plan: the editor cannot wait. */
    CHECK(plan_for(name, &plan) != 0);
    CHECK(strstr(plan.message, "have not been tested") != NULL);
    snprintf(command, sizeof command, "rchange::probe %s", name);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(plan_for(name, &plan) == 0);
    CHECK(strcmp(plan.command, "make") == 0);
    CHECK(strcmp(plan.host, "kplain") == 0);
    CHECK(strcmp(plan.directory, dir) == 0);

    /* The answer is for one file: another name has none. */
    path_in(path, sizeof path, dir, "other.c");
    remote_name(name, sizeof name, "kplain", path);
    CHECK(plan_for(name, &plan) != 0);

    /* A rule which always holds runs where the file is. */
    path_in(path, sizeof path, dir, "src/tool.cb");
    remote_name(name, sizeof name, "kplain", path);
    snprintf(command, sizeof command, "rchange::probe %s", name);
    CHECK(strcmp(change_of(command), "1:") == 0);
    CHECK(plan_for(name, &plan) == 0);
    CHECK(strstr(plan.command, "lmsbcb") != NULL);
    path_in(path, sizeof path, dir, "src");
    CHECK(strcmp(plan.directory, path) == 0);
}



static void
test_queue(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[TEXT_MAX];
    char command[PATH_MAX * 2 + 32];
    struct macro_value result;
    struct macro_error error;
    size_t before;
    size_t i;

    /* More jobs than run at once: all of them are done, none is refused.
     * Each file is read into a buffer of its own. */
    for (i = 0; i < 3 * JOBS_AT_ONCE; i++) {
        snprintf(text, sizeof text, "q%zu.txt", i);
        local_path(path, sizeof path, text);
        write_file(path, "queue\n", 6);
    }
    before = bufferlist_count(&ed.buffers);
    for (i = 0; i < 3 * JOBS_AT_ONCE; i++) {
        snprintf(text, sizeof text, "q%zu.txt", i);
        local_path(path, sizeof path, text);
        remote_name(name, sizeof name, "kplain", path);
        snprintf(command, sizeof command, "edit_file %s", name);
        memset(&result, 0, sizeof result);
        CHECK(macro_execute(ed.engine, command, &result, &error) == 0);
        macro_value_clear(&result);
    }
    wait_jobs();
    CHECK(bufferlist_count(&ed.buffers) == before + 3 * JOBS_AT_ONCE);
    for (i = 0; i < 3 * JOBS_AT_ONCE; i++) {
        struct bufent *entry = bufferlist_at(&ed.buffers, before + i);
        size_t length = 0;
        char *bytes = entry != NULL ?
            buffer_to_bytes(entry->buffer, &length) : NULL;

        CHECK(bytes != NULL && length == 6 &&
              memcmp(bytes, "queue\n", 6) == 0);
        free(bytes);
    }
    CHECK(message_has("Read 6 bytes"));

    /* Saves of the same file, one after the other: the file layer refuses a
     * second save while one runs ("busy"), and every save which is let
     * through is done, in the order they were asked. */
    local_path(path, sizeof path, "q.txt");
    write_file(path, "queue\n", 6);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(buffer_insert(ed.buffer, 0, 0, "1", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(buffer_insert(ed.buffer, 0, 0, "2", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_ERROR);
    CHECK(strstr(text, "busy") != NULL);
    wait_jobs();
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(buffer_insert(ed.buffer, 0, 0, "3", 1) == 0);
    wait_jobs();
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "321queue\n"));
    CHECK(seen.count == 0);
}


static void
test_passphrase(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char text[TEXT_MAX];
    int turns;

    /* The host key and the passphrase are asked, once, through the helper. */
    memset(&seen, 0, sizeof seen);
    local_path(path, sizeof path, "p.txt");
    write_file(path, "secret place\n", 13);
    remote_name(name, sizeof name, "kphrase", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("secret place\n"));
    CHECK(message_has("Read 13 bytes"));
    CHECK(seen.count == 2);
    CHECK(seen.kind[0] == ASK_KIND_YESNO);
    CHECK(strstr(seen.prompt[0], "authenticity of host") != NULL);
    CHECK(seen.kind[1] == ASK_KIND_SECRET);
    CHECK(strstr(seen.prompt[1], "passphrase") != NULL);
    CHECK(strstr(ed.message, PASSPHRASE) == NULL);

    /* Everything after it uses the shared connection: a save, another file,
     * the watch (no more questions). */
    CHECK(buffer_insert(ed.buffer, 0, 0, "S", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(file_is(path, "Ssecret place\n"));
    local_path(other, sizeof other, "p2.txt");
    write_file(other, "second\n", 7);
    remote_name(name, sizeof name, "kphrase", other);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    CHECK(text_is("second\n"));
    write_file(other, "second file, changed on the other end\n", 38);
    for (turns = 0; turns < 3000 && text_is("second\n") != 0; turns++) {
        filewatch_check(&watch, &ed);
        turn();
        nap();
    }
    wait_jobs();
    CHECK(text_is("second file, changed on the other end\n"));
    CHECK(seen.count == 2);
}


static void
test_cancel(void)
{
    char name[PATH_MAX * 2];
    char second[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[TEXT_MAX];
    char command[PATH_MAX * 2 + 32];
    struct macro_value result;
    struct macro_error error;
    struct bufent *made;

    memset(&seen, 0, sizeof seen);
    seen.cancel = 1;
    local_path(path, sizeof path, "c.txt");
    write_file(path, "never seen\n", 11);
    remote_name(name, sizeof name, "kcancel", path);
    local_path(path, sizeof path, "c2.txt");
    write_file(path, "never seen either\n", 18);
    remote_name(second, sizeof second, "kcancel", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    made = ed.buffers.active;
    snprintf(command, sizeof command, "edit_file %s", second);
    memset(&result, 0, sizeof result);
    CHECK(macro_execute(ed.engine, command, &result, &error) == 0);
    macro_value_clear(&result);
    wait_jobs();

    /* One question was asked, both jobs ended with the message, and the
     * buffers are empty. */
    CHECK(seen.count == 1);
    CHECK(message_has("cancel"));
    CHECK(text_is("never seen\n") == 0);
    CHECK(text_is("never seen either\n") == 0);
    CHECK(made != ed.buffers.active);
    CHECK(buffer_size(ed.buffer) == 0);
    CHECK(pending_ask == 0);
    seen.cancel = 0;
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


int
main(void)
{
    char directory[PATH_MAX * 2];
    char tmp[PATH_MAX * 2];
    const char *helper = getenv("LMSB_ASKPASS_HELPER");
    char path[PATH_MAX * 2];
    static struct core_asker asker;
    int turns;

    signal(SIGPIPE, SIG_IGN);
    if (find_program("sshd", sshd_path, sizeof sshd_path) == 0 ||
        have_program("ssh") == 0 || have_program("ssh-keygen") == 0) {
        printf("test_sshd: skipped (sshd, ssh or ssh-keygen is not "
               "installed)\n");

        return 0;
    }
    if (helper == NULL || access(helper, X_OK) != 0) {
        printf("FAILED: LMSB_ASKPASS_HELPER is not set to the program\n");

        return 1;
    }
    alarm(240);
    if (tmp_make_root("sshd") != 0) {
        return 1;
    }
    path_in(path, sizeof path, root, "home");
    CHECK(mkdir(path, 0700) == 0);
    setenv("HOME", path, 1);
    unsetenv("SSH_AUTH_SOCK");
    unsetenv("SSH_ASKPASS");
    unsetenv("SSH_ASKPASS_REQUIRE");
    unsetenv("DISPLAY");
    path_in(tmp, sizeof tmp, root, "tmp");
    CHECK(mkdir(tmp, 0700) == 0);
    setenv("TMPDIR", tmp, 1);
    path_in(data, sizeof data, root, "data");
    CHECK(mkdir(data, 0700) == 0);
    if (start_sshd() != 0) {
        stop_sshd();
        tmp_remove_tree(root);

        return 1;
    }
    setenv("LMSB_SSH_CONFIG", config_path, 1);
    CHECK(editor_init(&ed, 80, 20) == 0);
    editor_set_hooks(&ed, NULL, ask_hook, NULL);
    asker.ask = front_ask;
    asker.cancel = front_cancel;
    asker.context = &seen;
    macro_core_set_asker(&ed.core, &asker);
    macro_core_set_helper(&ed.core, helper);
    {
        char dirs[EDITOR_DIRS][PATH_MAX];
        struct macro_error error;
        struct macro_value result;

        snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
        editor_set_dirs(&ed, dirs, 1);
        CHECK(macro_load_file(ed.engine, "remote.cb", &error) == 0);
        memset(&result, 0, sizeof result);
        CHECK(macro_execute(ed.engine, "remote::start", &result, &error) ==
              0);
        macro_value_clear(&result);
    }
    filewatch_init(&watch);

    test_key_login();
    {
        struct macro_error error;
        struct macro_value result;

        memset(&result, 0, sizeof result);
        CHECK(macro_execute(ed.engine, "askpass_directory", &result,
                            &error) == 0);
        CHECK(result.type == MACRO_STRING && result.s[0] != '\0');
        snprintf(directory, sizeof directory, "%s", result.s);
        macro_value_clear(&result);
    }
    test_tilde();
    test_save_as_tilde();
    test_new_files();
    test_kept_settings();
    test_hard_link();
    test_read_only();
    test_large_and_long();
    test_list();
    test_changes();
    test_build_conditions();
    test_queue();
    test_passphrase();
    test_cancel();

    /* The end of the editor closes the shared connections and the private
     * directory goes. */
    editor_free(&ed);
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
    printf("test_sshd: all checks passed\n");

    return 0;
}
