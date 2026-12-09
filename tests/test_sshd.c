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
 * Test of the remote files against a real sshd (item C167).  The test starts
 * an sshd of its own on a private port of 127.0.0.1, with a private host key
 * and private keys of the user, and stops it by its process id.  The editor
 * runs with the questions of ssh switched on (the real program lmsb-askpass
 * and the socket of src/askpass.c), the answers being given by a hook of the
 * test.  Nothing of the real HOME, of ~/.ssh or of an agent is used: HOME is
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

#include "askpass.h"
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

struct seen {
    int count;
    enum askpass_kind kind[MAX_ASKS];
    char prompt[MAX_ASKS][200];
    int cancel;                     /* Answer every question with a cancel. */
};

struct counted {
    int total;
    int errors;
    char last[NET_MESSAGE];
};

static struct editor ed;
static struct filewatch watch;
static struct askpass ap;
static struct seen seen;
static struct counted counted;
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


static void
on_ask(void *context, const struct askpass_question *question)
{
    struct seen *s = context;

    if (s->count < MAX_ASKS) {
        s->kind[s->count] = question->kind;
        snprintf(s->prompt[s->count], sizeof s->prompt[0], "%.190s",
                 question->prompt);
    }
    s->count++;
    if (s->cancel != 0) {
        askpass_answer(&ap, question->id, NULL);
    } else if (question->kind == ASKPASS_YESNO) {
        askpass_answer(&ap, question->id, "yes");
    } else if (question->kind == ASKPASS_SECRET) {
        askpass_answer(&ap, question->id, PASSPHRASE);
    } else {
        askpass_answer(&ap, question->id, "");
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

    if (net_have_program(name) != 0) {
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
    net_wait(&ed.net);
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


/* A message sink which counts, to see how many jobs of a queue ended. */
static void
count_message(void *context, int is_error, const char *text)
{
    struct counted *c = context;

    c->total++;
    c->errors += is_error != 0 ? 1 : 0;
    snprintf(c->last, sizeof c->last, "%s", text);
}


static void
test_key_login(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[NET_MESSAGE];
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
        net_poll(&ed.net);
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
        net_poll(&ed.net);
        nap();
    }
    CHECK(asked_reload == 1);
    CHECK(text_is("Lone\ntwo\nthree\nfour\n"));
    for (turns = 0; turns < 200; turns++) {
        filewatch_check(&watch, &ed);
        net_poll(&ed.net);
        nap();
    }
    CHECK(asked_reload == 1);
    write_file(path, "newer text on the other end\n", 28);
    reload_answer = 'y';
    for (turns = 0; turns < 3000 && text_is("Lone\ntwo\nthree\nfour\n") != 0;
         turns++) {
        filewatch_check(&watch, &ed);
        net_poll(&ed.net);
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
        net_poll(&ed.net);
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
    char text[NET_MESSAGE];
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
    CHECK(remote_expand(&ed.net, "/ssh:kplain:~/a.txt", name, sizeof name,
                        text, sizeof text) == 0);
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/a.txt", home);
    CHECK(strcmp(name, expect) == 0);
    CHECK(remote_expand(&ed.net, "/ssh:kplain:~nosuchuser_c177/a.txt", name,
                        sizeof name, text, sizeof text) != 0);
    CHECK(strstr(text, "unknown user nosuchuser_c177") != NULL);

    /* The file is not there: a new file with the whole name. */
    CHECK(editor_open(&ed, "/ssh:kplain:~/c177-not-there.txt", text,
                      sizeof text) == FILES_PENDING);
    wait_jobs();
    snprintf(expect, sizeof expect, "/ssh:kplain:%s/c177-not-there.txt",
             home);
    CHECK(ed.file.path != NULL && strcmp(ed.file.path, expect) == 0);
    CHECK(message_has("new file"));
    CHECK(editor_open(&ed, "/ssh:kplain:~nosuchuser_c177/x", text,
                      sizeof text) == FILES_ERROR);
    CHECK(strstr(text, "unknown user") != NULL);
    CHECK(seen.count == 0);
}


static void
test_large_and_long(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[NET_MESSAGE];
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


static void
test_queue(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char text[NET_MESSAGE];
    net_message_fn old_message = ed.net.message;
    void *old_context = ed.net.context;
    int i;

    /* More jobs than run at once: all of them are done, none is refused. */
    local_path(path, sizeof path, "q.txt");
    write_file(path, "queue\n", 6);
    remote_name(name, sizeof name, "kplain", path);
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    wait_jobs();
    memset(&counted, 0, sizeof counted);
    ed.net.message = count_message;
    ed.net.context = &counted;
    for (i = 0; i < 3 * NET_OPS; i++) {
        CHECK(remote_open(&ed.net, name, text, sizeof text) == 0);
    }
    CHECK(net_active(&ed.net) == 3 * NET_OPS);
    wait_jobs();
    CHECK(net_active(&ed.net) == 0);
    CHECK(counted.total == 3 * NET_OPS);
    CHECK(counted.errors == 0);

    /* Two saves, one after the other, of the same file: the second waits for
     * the first, and the file ends with the second text. */
    memset(&counted, 0, sizeof counted);
    CHECK(buffer_insert(ed.buffer, 0, 0, "1", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(buffer_insert(ed.buffer, 0, 0, "2", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(buffer_insert(ed.buffer, 0, 0, "3", 1) == 0);
    CHECK(file_save(&ed.file, 0, text, sizeof text) == FILES_PENDING);
    CHECK(net_active(&ed.net) == 3);
    wait_jobs();
    CHECK(counted.total == 3);
    CHECK(counted.errors == 0);
    CHECK(file_is(path, "321queue\n"));
    ed.net.message = old_message;
    ed.net.context = old_context;
    CHECK(seen.count == 0);
}


static void
test_passphrase(void)
{
    char name[PATH_MAX * 2];
    char path[PATH_MAX * 2];
    char other[PATH_MAX * 2];
    char text[NET_MESSAGE];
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
    CHECK(seen.kind[0] == ASKPASS_YESNO);
    CHECK(strstr(seen.prompt[0], "authenticity of host") != NULL);
    CHECK(seen.kind[1] == ASKPASS_SECRET);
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
        net_poll(&ed.net);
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
    char text[NET_MESSAGE];
    net_message_fn old_message = ed.net.message;
    void *old_context = ed.net.context;
    struct bufent *made;

    memset(&seen, 0, sizeof seen);
    seen.cancel = 1;
    local_path(path, sizeof path, "c.txt");
    write_file(path, "never seen\n", 11);
    remote_name(name, sizeof name, "kcancel", path);
    local_path(path, sizeof path, "c2.txt");
    write_file(path, "never seen either\n", 18);
    remote_name(second, sizeof second, "kcancel", path);
    memset(&counted, 0, sizeof counted);
    ed.net.message = count_message;
    ed.net.context = &counted;
    CHECK(editor_open(&ed, name, text, sizeof text) == FILES_PENDING);
    made = ed.buffers.active;
    CHECK(remote_open(&ed.net, second, text, sizeof text) == 0);
    wait_jobs();

    /* One question was asked, both jobs ended with the message, and the
     * buffer is empty. */
    CHECK(seen.count == 1);
    CHECK(counted.total == 2);
    CHECK(counted.errors == 2);
    CHECK(strstr(counted.last, "cancel") != NULL);
    CHECK(text_is("never seen\n") == 0);
    CHECK(text_is("never seen either\n") == 0);
    CHECK(made == ed.buffers.active);
    CHECK(net_active(&ed.net) == 0);
    ed.net.message = old_message;
    ed.net.context = old_context;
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
    char message[300];
    char base[PATH_MAX * 2];
    char directory[PATH_MAX * 2];
    char tmp[PATH_MAX * 2];
    const char *helper = getenv("LMSB_ASKPASS_HELPER");
    char path[PATH_MAX * 2];
    int turns;

    signal(SIGPIPE, SIG_IGN);
    if (find_program("sshd", sshd_path, sizeof sshd_path) == 0 ||
        net_have_program("ssh") == 0 || net_have_program("ssh-keygen") == 0) {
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
    snprintf(base, sizeof base, "%s", strlen(root) <= 30 ? root : "/tmp");
    CHECK(askpass_start(&ap, base, on_ask, &seen, message,
                        sizeof message) == 0);
    snprintf(directory, sizeof directory, "%s", askpass_directory(&ap));
    CHECK(editor_init(&ed, 80, 20) == 0);
    editor_set_hooks(&ed, NULL, ask_hook, NULL);
    net_set_askpass(&ed.net, &ap, helper);
    CHECK(ed.net.askpass != NULL);
    filewatch_init(&watch);

    test_key_login();
    test_tilde();
    test_large_and_long();
    test_queue();
    test_passphrase();
    test_cancel();

    /* The end of the editor closes the shared connections and the private
     * directory goes. */
    editor_free(&ed);
    askpass_stop(&ap);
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
