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
 * Unit test of the control server (macros/ide.cb): every request of the
 * protocol (docs/IDE-PROTOCOL.txt) with a test client over a socket in the
 * directory of the test, bad requests, a client which sends half a line, a
 * client which never reads, the limits, the order of the change
 * notifications, and the coexistence with the marks and the undo hub.  The
 * server runs in the test process: the test sends a request, lets the editor
 * poll and deliver its events and reads the answer, so nothing depends on the
 * clock and nothing waits.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "events.h"
#include "macro.h"
#include "macro_dialog.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>

#define POLL_TRIES 2000

/* The limits of the protocol, which the macros of the server hold. */
#define IDE_CLIENTS 8
#define IDE_POLL_MS 20
#define IDE_LINE_MAX 4194304

static struct editor editor;
static char socket_path[PATH_MAX * 2];
static const char *prompt_text;


/* Connect to a socket, also when the path is longer than the address of a
 * socket allows (the same call as the server makes: from its directory). */
static int
client_connect(const char *path)
{
    union {
        struct sockaddr_un un;
        struct sockaddr sa;
    } address;
    const char *name = path;
    char directory[PATH_MAX];
    int home = -1;
    int result;
    int saved;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd < 0) {
        return -1;
    }
    memset(&address, 0, sizeof address);
    address.un.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof address.un.sun_path) {
        const char *slash = strrchr(path, '/');
        size_t length;

        if (slash == NULL || slash == path ||
            strlen(slash + 1) >= sizeof address.un.sun_path) {
            close(fd);

            return -1;
        }
        length = conv_size(slash - path);
        if (length >= sizeof directory) {
            close(fd);

            return -1;
        }
        memcpy(directory, path, length);
        directory[length] = '\0';
        name = slash + 1;
        home = open(".", O_RDONLY | O_DIRECTORY);
        if (home < 0 || chdir(directory) != 0) {
            if (home >= 0) {
                close(home);
            }
            close(fd);

            return -1;
        }
    }
    memcpy(address.un.sun_path, name, strlen(name) + 1);
    result = connect(fd, &address.sa, sizeof address);
    saved = errno;
    if (home >= 0) {
        if (fchdir(home) != 0) {
            result = -1;
        }
        close(home);
    }
    if (result != 0) {
        close(fd);
        errno = saved;

        return -1;
    }

    return fd;
}


/* Let the editor poll its sockets and deliver the events which wait. */
static void
pump(void)
{
    editor_poll(&editor);
    macro_core_deliver(&editor.core, 2000);
}


/* The text which a macro of the module ide gives, or "" for no string. */
static void
macro_text(const char *command, char *text, size_t size)
{
    struct macro_value result;
    struct macro_error error;

    memset(&result, 0, sizeof result);
    text[0] = '\0';
    CHECK(macro_execute(editor.engine, command, &result, &error) == 0);
    if (result.type == MACRO_STRING) {
        snprintf(text, size, "%s", result.s);
    }
    macro_value_clear(&result);
}


static long long
macro_number(const char *command)
{
    struct macro_value result;
    struct macro_error error;
    long long number = -1;

    memset(&result, 0, sizeof result);
    CHECK(macro_execute(editor.engine, command, &result, &error) == 0);
    if (RESULT_IS_NUMBER(result)) {
        number = result.i;
    }
    macro_value_clear(&result);

    return number;
}


/* Start the server on a socket (the macro ide::start_named).  Returns 0 and
 * the message "Control server on PATH.", or nonzero and the reason. */
static int
server_start(const char *path, char *message, size_t size)
{
    char command[PATH_MAX * 2 + 64];

    snprintf(command, sizeof command, "ide::start_named \"%s\"", path);
    editor.message[0] = '\0';
    editor.message_is_error = 0;
    CHECK(editor_command(&editor, command) == 0);
    snprintf(message, size, "%s", editor.message);

    return editor.message_is_error != 0;
}


static void
server_stop(void)
{
    editor_command(&editor, "ide::stop");
    pump();
}


static int
server_running(void)
{
    return macro_number("ide::running") != 0;
}


static int
server_clients(void)
{
    return conv_int(macro_number("ide::clients"));
}


/* The question of read_string: the test gives an answer, or cancels. */
static int
fake_prompt(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(prompt);
    LMSB_UNUSED(initial);
    if (prompt_text == NULL) {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_text);

    return 0;
}

struct client {
    int fd;
    char *data;
    size_t length;
    size_t capacity;
    char *events;           /* Notifications which came before an answer. */
    size_t events_length;
};


static void
client_open(struct client *c)
{
    memset(c, 0, sizeof *c);
    c->fd = client_connect(socket_path);
    CHECK(c->fd >= 0);
}


static void
client_close(struct client *c)
{
    if (c->fd >= 0) {
        close(c->fd);
    }
    free(c->data);
    free(c->events);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}


static void
send_text(struct client *c, const char *text, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t n = send(c->fd, text + done, length - done, MSG_NOSIGNAL);

        if (n <= 0) {
            CHECK(0);

            return;
        }
        done += conv_size(n);
    }
}


static void
send_line(struct client *c, const char *line)
{
    send_text(c, line, strlen(line));
    send_text(c, "\n", 1);
}


/* Take one line out of what has been read; NULL if there is none. */
static char *
take_line(struct client *c)
{
    char *newline = c->length > 0 ? memchr(c->data, '\n', c->length) : NULL;
    size_t length;
    char *line;

    if (newline == NULL) {
        return NULL;
    }
    length = conv_size(newline - c->data);
    line = malloc(length + 1);
    memcpy(line, c->data, length);
    line[length] = '\0';
    memmove(c->data, newline + 1, c->length - length - 1);
    c->length -= length + 1;

    return line;
}


/* Read what the socket has, without waiting.  Returns 0 if the other end is
 * closed, and 1 otherwise. */
static int
pull(struct client *c)
{
    char chunk[65536];
    int open_state = 1;

    while (1) {
        ssize_t n = recv(c->fd, chunk, sizeof chunk, MSG_DONTWAIT);

        if (n > 0) {
            if (c->length + conv_size(n) + 1 > c->capacity) {
                c->capacity = (c->length + conv_size(n) + 1) * 2;
                c->data = realloc(c->data, c->capacity);
            }
            memcpy(c->data + c->length, chunk, conv_size(n));
            c->length += conv_size(n);
        } else if (n == 0) {
            open_state = 0;
            break;
        } else {
            break;
        }
    }

    return open_state;
}


/* Serve until the client has a line; NULL if none comes. */
static char *
get_line(struct client *c)
{
    int tries;

    for (tries = 0; tries < POLL_TRIES; tries++) {
        char *line = take_line(c);

        if (line != NULL) {
            return line;
        }
        pump();
        pull(c);
    }

    return take_line(c);
}


/* Send a request, and return the answer line (free it). */
static char *
ask(struct client *c, const char *request)
{
    char *line;

    send_line(c, request);
    while (1) {
        line = get_line(c);
        if (line == NULL || strncmp(line, "{\"event\"", 8) != 0) {
            break;
        }
        c->events = realloc(c->events, c->events_length + strlen(line) + 2);
        memcpy(c->events + c->events_length, line, strlen(line));
        c->events_length += strlen(line);
        c->events[c->events_length] = '\n';
        c->events_length++;
        c->events[c->events_length] = '\0';
        free(line);
    }
    CHECK(line != NULL);
    if (line == NULL) {
        line = malloc(1);
        line[0] = '\0';
    }

    return line;
}


/* An answer which must contain the text. */
static void
expect(struct client *c, const char *request, const char *wanted)
{
    char *line = ask(c, request);

    if (strstr(line, wanted) == NULL) {
        printf("FAILED: %s\n  answer: %s\n  wanted: %s\n", request, line,
               wanted);
        failures++;
    }
    free(line);
}


static long long
number_of(const char *line, const char *key)
{
    char pattern[64];
    const char *at;

    snprintf(pattern, sizeof pattern, "\"%s\":", key);
    at = strstr(line, pattern);
    if (at == NULL) {
        return -1;
    }

    return atoll(at + strlen(pattern));
}


/* Let the server see the clients and the data which are there. */
static void
serve(void)
{
    int i;

    for (i = 0; i < 4; i++) {
        pump();
    }
}


static void
set_text(const char *text)
{
    CHECK(buffer_load_bytes(editor.buffer, text, strlen(text)) == 0);
    view_validate(&editor.view);
}


static void
test_start_and_stop(void)
{
    struct stat info;
    char message[PATH_MAX + 200];
    int fd;
    struct client c;
    char before[PATH_MAX * 2];
    char after[PATH_MAX * 2];

    tmp_path(socket_path, sizeof socket_path, "", "control.sock");
    CHECK(getcwd(before, sizeof before) != NULL);
    CHECK(server_running() == 0);
    CHECK(macro_core_wait_ms(&editor.core) == -1);
    CHECK(server_start("relative.sock", message,
                    sizeof message) != 0);
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    CHECK(server_running() != 0);
    CHECK(macro_core_wait_ms(&editor.core) == IDE_POLL_MS);
    CHECK(stat(socket_path, &info) == 0);
    CHECK(S_ISSOCK(info.st_mode) != 0);
    CHECK((info.st_mode & 0777) == 0600);
    CHECK(server_start(socket_path, message, sizeof message) != 0);
    CHECK(strstr(message, "runs already") != NULL);

    client_open(&c);
    serve();
    CHECK(server_clients() == 1);
    client_close(&c);
    serve();
    CHECK(server_clients() == 0);

    server_stop();
    CHECK(server_running() == 0);
    CHECK(stat(socket_path, &info) != 0);
    server_stop();
    pump();

    /* A socket which nothing listens on is replaced: a child starts a server
     * and ends without removing the socket, as a crash would. */
    {
        pid_t child = fork();
        int status = 0;

        CHECK(child >= 0);
        if (child == 0) {
            _exit(server_start(socket_path, message, sizeof message));
        }
        CHECK(waitpid(child, &status, 0) == child);
        CHECK(WIFEXITED(status) != 0 && WEXITSTATUS(status) == 0);
    }
    CHECK(stat(socket_path, &info) == 0);
    CHECK(client_connect(socket_path) < 0);
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    fd = client_connect(socket_path);
    CHECK(fd >= 0);
    close(fd);
    serve();

    /* A socket which another server uses is not taken: a macro tries to
     * listen on the same path. */
    macro_text("ide_busy::try_listen", message, sizeof message);
    CHECK(strstr(message, "in use") != NULL);
    CHECK(stat(socket_path, &info) == 0);
    server_stop();
    CHECK(stat(socket_path, &info) != 0);

    /* The long path of the test needed a change of directory; it is undone. */
    CHECK(getcwd(after, sizeof after) != NULL);
    CHECK_TEXT(before, after);
}


static void
test_default_path(void)
{
    char path[PATH_MAX];
    char expected[PATH_MAX];

    setenv("LMSB_SOCKET", "/tmp/fixed.sock", 1);
    macro_text("ide::default_path", path, sizeof path);
    CHECK_TEXT(path, "/tmp/fixed.sock");
    unsetenv("LMSB_SOCKET");
    setenv("XDG_RUNTIME_DIR", "/run/user/1", 1);
    macro_text("ide::default_path", path, sizeof path);
    snprintf(expected, sizeof expected, "/run/user/1/lmsb-%ld.sock",
             conv_long(getpid()));
    CHECK_TEXT(path, expected);
    unsetenv("XDG_RUNTIME_DIR");
    setenv("TMPDIR", "/var/tmp", 1);
    macro_text("ide::default_path", path, sizeof path);
    snprintf(expected, sizeof expected, "/var/tmp/lmsb-%ld-%ld.sock",
             conv_long(getuid()), conv_long(getpid()));
    CHECK_TEXT(path, expected);
    unsetenv("TMPDIR");
}


static void
test_requests(void)
{
    char message[PATH_MAX + 200];
    struct client c;
    char *line;
    long long version;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    set_text("alpha\nbeta\r\ngamma");
    client_open(&c);

    expect(&c, "{\"id\":1,\"cmd\":\"hello\"}",
           "{\"id\":1,\"ok\":true,\"program\":\"lmsb\",\"protocol\":2");
    expect(&c, "{\"id\":\"x\\\"y\",\"cmd\":\"ping\"}", "\"id\":\"x\\\"y\",");
    expect(&c, "{\"cmd\":\"ping\"}", "{\"ok\":true,\"version\":1}");
    expect(&c, "{\"id\":2,\"cmd\":\"buffers\"}",
           "\"buffers\":[{\"id\":1,\"name\":\"untitled\",\"path\":\"\","
           "\"lines\":3,\"bytes\":17,\"modified\":false,\"version\":1,"
           "\"current\":true,\"scratch\":false}]");

    /* Reading. */
    expect(&c, "{\"id\":3,\"cmd\":\"read\"}",
           "\"text\":\"alpha\\nbeta\\r\\ngamma\"");
    expect(&c, "{\"cmd\":\"read\",\"line\":0,\"offset\":2,\"end_line\":1,"
           "\"end_offset\":2}", "\"text\":\"pha\\nbe\"");
    expect(&c, "{\"cmd\":\"read\",\"line\":1,\"offset\":0,\"end_line\":1,"
           "\"end_offset\":0}", "\"text\":\"\"");
    expect(&c, "{\"cmd\":\"read\",\"line\":2,\"offset\":1}",
           "\"text\":\"amma\"");
    expect(&c, "{\"cmd\":\"read\",\"line\":1,\"offset\":0,\"end_line\":0,"
           "\"end_offset\":0}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"read\",\"end_line\":9,\"end_offset\":0}",
           "\"ok\":false");
    expect(&c, "{\"cmd\":\"read\",\"line\":0,\"offset\":99}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"read\",\"buffer\":7}", "There is no buffer 7.");
    expect(&c, "{\"cmd\":\"read\",\"buffer\":-1}", "There is no buffer -1.");
    expect(&c, "{\"cmd\":\"read\",\"buffer\":1,\"end_line\":0,"
           "\"end_offset\":0}", "\"text\":\"\"");
    expect(&c, "{\"cmd\":\"read\",\"buffer\":\"0\"}", "must be an integer");

    /* Editing, with the version and the end of the text. */
    line = ask(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":5,"
               "\"text\":\" one\\ntwo\"}");
    CHECK(strstr(line, "\"ok\":true") != NULL);
    CHECK(number_of(line, "end_line") == 1);
    CHECK(number_of(line, "end_offset") == 3);
    version = number_of(line, "version");
    CHECK(version > 0);
    free(line);
    expect(&c, "{\"cmd\":\"read\"}",
           "\"text\":\"alpha one\\ntwo\\nbeta\\r\\ngamma\"");
    line = ask(&c, "{\"cmd\":\"delete\",\"line\":0,\"offset\":5,"
               "\"end_line\":1,\"end_offset\":3}");
    CHECK(strstr(line, "\"ok\":true") != NULL);
    CHECK(number_of(line, "version") > version);
    free(line);
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"alpha\\nbeta\\r\\ngamma\"");
    line = ask(&c, "{\"cmd\":\"replace\",\"line\":1,\"offset\":0,"
               "\"end_line\":1,\"end_offset\":4,\"text\":\"BETA\\u00e9\"}");
    CHECK(strstr(line, "\"ok\":true") != NULL);
    CHECK(number_of(line, "end_offset") == 6);
    free(line);
    expect(&c, "{\"cmd\":\"read\",\"line\":1,\"offset\":0,\"end_line\":1,"
           "\"end_offset\":6}", "\"text\":\"BETA\xc3\xa9\"");
    expect(&c, "{\"cmd\":\"buffers\"}", "\"modified\":true");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":99,\"text\":\"x\"}",
           "A position is not valid.");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0}",
           "The field \\\"text\\\" is needed.");
    expect(&c, "{\"cmd\":\"insert\",\"line\":-1,\"offset\":0,\"text\":\"\"}",
           "negative");
    expect(&c, "{\"cmd\":\"delete\",\"line\":1,\"offset\":2}",
           "\"end_line\\\" is needed");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,\"text\":5}",
           "must be a string");

    /* A read only buffer refuses every edit with an error, and reading and
     * the version of the text go on working; the flag may be cleared. */
    set_text("abc\ndef");
    buffer_set_read_only(editor.buffer, 1);
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,\"text\":\"x\"}",
           "{\"ok\":false,\"error\":\"Buffer is read only.\"}");
    expect(&c, "{\"cmd\":\"delete\",\"line\":0,\"offset\":0,"
           "\"end_line\":0,\"end_offset\":2}", "Buffer is read only.");
    expect(&c, "{\"cmd\":\"replace\",\"line\":0,\"offset\":0,"
           "\"end_line\":1,\"end_offset\":3,\"text\":\"z\"}",
           "Buffer is read only.");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"abc\\ndef\"");
    CHECK(!buffer_modified(editor.buffer));
    buffer_set_read_only(editor.buffer, 0);
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,\"text\":\"x\"}",
           "\"ok\":true");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"xabc\\ndef\"");

    /* NUL and tab in a text, and a text which is not UTF-8. */
    set_text("ab");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":1,"
           "\"text\":\"\\u0000\\t\"}", "\"ok\":true");
    {
        size_t length = 0;
        char *bytes = buffer_to_bytes(editor.buffer, &length);

        CHECK(length == 4 && memcmp(bytes, "a\0\tb", 4) == 0);
        free(bytes);
    }
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"a\\u0000\\tb\"");
    CHECK(buffer_load_bytes(editor.buffer, "a\xff" "b\xe2\x82", 5) == 0);
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"a\xef\xbf\xbd" "b"
           "\xef\xbf\xbd\xef\xbf\xbd\"");

    /* The cursor. */
    set_text("one\n\ttwo\nthree");
    expect(&c, "{\"cmd\":\"set_cursor\",\"line\":1,\"offset\":2}",
           "\"line\":1,\"column\":9");
    expect(&c, "{\"cmd\":\"get_cursor\"}",
           "\"line\":1,\"offset\":2,\"column\":9");
    expect(&c, "{\"cmd\":\"set_cursor\",\"line\":9,\"offset\":0}",
           "The position is not valid.");
    expect(&c, "{\"cmd\":\"set_cursor\",\"line\":2,\"offset\":5}",
           "\"line\":2,\"column\":5");
    expect(&c, "{\"cmd\":\"get_cursor\"}", "\"line\":2,\"offset\":5");

    /* The marks. */
    expect(&c, "{\"cmd\":\"get_mark\"}", "\"kind\":0}");
    expect(&c, "{\"cmd\":\"set_mark\",\"kind\":3,\"line\":0,\"offset\":1}",
           "\"ok\":true");
    expect(&c, "{\"cmd\":\"get_mark\"}",
           "\"kind\":3,\"line\":0,\"column\":1");
    CHECK(marks_kind(&editor.marks.marks) == MARK_LINE);
    expect(&c, "{\"cmd\":\"set_mark\",\"kind\":9,\"line\":0,\"offset\":1}",
           "\"ok\":false");
    expect(&c, "{\"cmd\":\"set_mark\",\"kind\":1,\"line\":0,\"offset\":40}",
           "\"ok\":false");
    expect(&c, "{\"cmd\":\"clear_mark\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"get_mark\"}", "\"kind\":0}");

    /* An edit which removes the line of the cursor leaves the cursor in the
     * text. */
    set_text("a\nb\nc");
    expect(&c, "{\"cmd\":\"set_cursor\",\"line\":2,\"offset\":1}",
           "\"ok\":true");
    expect(&c, "{\"cmd\":\"delete\",\"line\":0,\"offset\":0,"
           "\"end_line\":2,\"end_offset\":1}", "\"ok\":true");
    line = ask(&c, "{\"cmd\":\"get_cursor\"}");
    CHECK(number_of(line, "line") == 0);
    free(line);

    /* Windows. */
    expect(&c, "{\"cmd\":\"windows\"}",
           "\"windows\":[{\"id\":1,\"buffer\":1,\"line\":0,\"column\":");

    client_close(&c);
    server_stop();
}


static void
test_commands(void)
{
    char message[PATH_MAX + 200];
    struct client c;
    char *line;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    set_text("text");
    view_goto(&editor.view, 0, 0);
    expect(&c, "{\"cmd\":\"command\",\"command\":\"message \\\"hello\\\"\"}",
           "\"status\":0,\"message\":\"hello\",\"is_error\":false");
    line = ask(&c, "{\"cmd\":\"command\",\"command\":\"no_such_thing\"}");
    CHECK(strstr(line, "\"status\":") != NULL &&
          strstr(line, "\"status\":0,") == NULL);
    CHECK(strstr(line, "\"is_error\":true") != NULL);
    free(line);
    expect(&c, "{\"cmd\":\"command\",\"command\":\"\"}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"command\",\"command\":\"a\\u0000b\"}",
           "\"ok\":false");
    expect(&c, "{\"cmd\":\"command\"}", "\"ok\":false");

    /* A command which edits, and the undo hub which still works beside the
     * server. */
    expect(&c, "{\"cmd\":\"command\",\"command\":\"insert \\\"XY\\\"\"}",
           "\"status\":0");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"XYtext\"");
    expect(&c, "{\"cmd\":\"command\",\"command\":\"message \\\"x\\\"\"}",
           "\"status\":0");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"Z\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"command\",\"command\":\"undo 1\"}",
           "\"status\":0");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"XYtext\"");
    expect(&c, "{\"cmd\":\"command\",\"command\":\"undo 1\"}",
           "\"status\":0");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"text\"");

    /* The server stops itself from a request (the macro ide::stop): the
     * answer arrives first, then the connection ends. */
    send_line(&c, "{\"id\":7,\"cmd\":\"command\",\"command\":"
              "\"ide::stop\"}");
    line = get_line(&c);
    CHECK(line != NULL && strstr(line, "\"id\":7") != NULL);
    CHECK(line == NULL || strstr(line, "stopped") != NULL);
    free(line);
    CHECK(server_running() == 0);
    CHECK(pull(&c) == 0);
    client_close(&c);
    server_stop();
}


/* The macros and primitives: ide_start, ide_stop and ide_clients, and the
 * failures of the network ones, which need no network. */
static void
test_primitives(void)
{
    struct client c;
    char *line;
    struct stat info;

    setenv("LMSB_SOCKET", socket_path, 1);
    editor.message[0] = '\0';
    CHECK(editor_command(&editor, "ide::status") == 0);
    CHECK(strstr(editor.message, "0 clients") != NULL);
    CHECK(editor_command(&editor, "ide::stop") == 0);
    CHECK(strstr(editor.message, "not running") != NULL);
    CHECK(editor.message_is_error != 0);
    CHECK(editor_command(&editor, "ide::start") == 0);
    CHECK(strstr(editor.message, "Control server on ") != NULL);
    CHECK(server_running() != 0);
    CHECK(stat(socket_path, &info) == 0);
    CHECK(editor_command(&editor, "ide::start") == 0);
    CHECK(strstr(editor.message, "runs already") != NULL);
    client_open(&c);
    serve();
    CHECK(editor_command(&editor, "ide::status") == 0);
    CHECK(strcmp(editor.message,
                 "1 client is connected to the control server.") == 0);
    CHECK(editor_command(&editor, "ide::stop") == 0);
    CHECK(server_running() == 0);
    CHECK(stat(socket_path, &info) != 0);
    client_close(&c);
    unsetenv("LMSB_SOCKET");

    /* The socket of ide::start_at is the one asked for. */
    prompt_text = socket_path;
    CHECK(editor_command(&editor, "ide::start_at") == 0);
    CHECK(server_running() != 0);
    CHECK(editor_command(&editor, "ide::stop") == 0);
    prompt_text = NULL;
    CHECK(editor_command(&editor, "ide::start_at") == 0);
    CHECK(strstr(editor.message, "Cancelled") != NULL);

    /* The network primitives fail with a message. */
    CHECK(editor_command(&editor, "url::fetch \"ftp://x/\"") == 0);
    CHECK(strstr(editor.message, "Only http and https") != NULL);

    /* The prompt of remote::open is a prompt_read, which needs the dialogs
     * (test_remote_open_asks has them). */
    CHECK(editor_command(&editor, "remote::open") != 0);
    CHECK(editor_command(&editor, "url::read") == 0);
    CHECK(editor_command(&editor, "mail::list_messages") == 0);
    CHECK(editor_command(&editor, "mail::fetch") == 0);
    LMSB_UNUSED(line);
}


/* The command remote::open asks for a name and opens it in a buffer of its
 * own, with or without changes in the current buffer (no question).  The name
 * /home/x is not a remote name, so no job starts: the message tells so, and
 * Esc at the prompt cancels. */
static void
test_remote_open_asks(void)
{
    struct layer_stack stack;
    struct layer_host host;
    struct script script;
    struct macro_dialog dialogs;

    layer_stack_init(&stack);
    script_host(&host, &stack, &script);
    script_reset(&script);
    macro_dialog_init(&dialogs, &host);
    macro_dialog_install(&editor.macros, &dialogs);
    editor.macros.prompt = fake_prompt;
    prompt_text = "/home/x";
    CHECK(buffer_load_bytes(editor.buffer, "text\n", 5) == 0);

    /* Without changes only the prompt is shown (its keys are the name, eight
     * keys with Enter). */
    script_type(&script, "/home/x");
    script_key(&script, "Enter", "\r", 0);
    editor.message[0] = '\0';
    CHECK(editor_command(&editor, "remote::open") == 0);
    CHECK(script.next == 8);
    CHECK(strstr(editor.message, "not a remote name") != NULL);

    /* With changes there is no question either. */
    CHECK(buffer_insert(editor.buffer, 0, 0, "x", 1) == 0);
    CHECK(buffer_modified(editor.buffer) != 0);
    script_reset(&script);
    script_type(&script, "/home/x");
    script_key(&script, "Enter", "\r", 0);
    editor.message[0] = '\0';
    CHECK(editor_command(&editor, "remote::open") == 0);
    CHECK(script.next == 8);
    CHECK(strstr(editor.message, "not a remote name") != NULL);

    /* Esc at the prompt cancels. */
    script_reset(&script);
    script_key(&script, "Esc", "\033", 0);
    editor.message[0] = '\0';
    CHECK(editor_command(&editor, "remote::open") == 0);
    CHECK(strstr(editor.message, "Cancelled") != NULL);
    prompt_text = NULL;
    editor_set_hooks(&editor, NULL, NULL, fake_prompt);
    editor.macros.dialogs = NULL;
    macro_dialog_free(&dialogs);
    CHECK(buffer_load_bytes(editor.buffer, "", 0) == 0);
}


static void
test_open_and_save(void)
{
    char message[PATH_MAX + 200];
    char path[PATH_MAX * 2];
    char request[PATH_MAX * 4];
    struct client c;
    char *line;
    FILE *stream;
    char bytes[64];
    size_t got;

    tmp_path(path, sizeof path, "", "opened.txt");
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    fputs("from disk\n", stream);
    fclose(stream);

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    set_text("");
    snprintf(request, sizeof request,
             "{\"cmd\":\"open\",\"path\":\"%s\"}", path);
    expect(&c, request, "\"status\":\"ok\"");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"from disk\\n\"");
    line = ask(&c, "{\"cmd\":\"buffers\"}");
    CHECK(strstr(line, "opened.txt") != NULL);
    free(line);

    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"new \"}", "\"ok\":true");
    expect(&c, request, "save first");
    set_text("");
    snprintf(request, sizeof request,
             "{\"cmd\":\"open\",\"path\":\"%s/nothing\"}", root);
    expect(&c, request, "\"status\":\"new\"");

    snprintf(request, sizeof request,
             "{\"cmd\":\"open\",\"path\":\"%s\"}", path);
    expect(&c, request, "\"status\":\"ok\"");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"new \"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"save\"}", "\"status\":\"ok\"");
    expect(&c, "{\"cmd\":\"buffers\"}", "\"modified\":false");
    stream = fopen(path, "r");
    CHECK(stream != NULL);
    got = fread(bytes, 1, sizeof bytes - 1, stream);
    bytes[got] = '\0';
    fclose(stream);
    CHECK_TEXT(bytes, "new from disk\n");

    /* Another program changes the file: the save says so; force writes. */
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    fputs("changed by another program, longer\n", stream);
    fclose(stream);
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"!\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"save\"}", "\"status\":\"changed\"");
    expect(&c, "{\"cmd\":\"save\",\"force\":true}", "\"status\":\"ok\"");
    expect(&c, "{\"cmd\":\"save\",\"force\":1}", "must be true or false");
    expect(&c, "{\"cmd\":\"open\"}", "\"path\\\" is needed");
    expect(&c, "{\"cmd\":\"open\",\"path\":\"\"}", "empty");
    snprintf(request, sizeof request,
             "{\"cmd\":\"open\",\"path\":\"%s\"}", root);
    expect(&c, request, "\"ok\":false");

    client_close(&c);
    server_stop();
}


static void
test_bad_requests(void)
{
    char message[PATH_MAX + 200];
    struct client c;
    char *text;
    size_t i;
    static const char *bad[] = {
        "not json at all",
        "[1,2,3]",
        "{\"cmd\":\"ping\"",
        "{\"cmd\":\"ping\"} trailing",
        "{\"cmd\" \"ping\"}",
        "{cmd:\"ping\"}",
        "{\"cmd\":\"ping\",}",
        "{\"cmd\":[\"ping\"]}",
        "{\"cmd\":{\"a\":1}}",
        "{\"cmd\":\"ping\",\"x\":1.5}",
        "{\"cmd\":\"ping\",\"x\":1e3}",
        "{\"cmd\":\"ping\",\"x\":1234567890123456789012}",
        "{\"cmd\":\"ping\",\"x\":1234567890123456789}",
        "{\"cmd\":\"pi\\qng\"}",
        "{\"cmd\":\"pi\\ud800ng\"}",
        "{\"cmd\":\"pi\\udc00ng\"}",
        "{\"cmd\":\"pi\\u12\"}",
        "{\"cmd\":\"ping\\",
        "{\"cmd\":\"ping\",\"id\":true}",
        "{\"cmd\":\"ping\",\"id\":\"0123456789012345678901234567890123456789"
        "x\"}",
        "{\"cmd\":5}",
        "{\"cmd\":\"nonsense\"}",
        "{}",
        "{\"a\":1,\"b\":2,\"c\":3,\"d\":4,\"e\":5,\"f\":6,\"g\":7,\"h\":8,"
        "\"i\":9,\"j\":10,\"k\":11,\"l\":12,\"m\":13,\"n\":14,\"o\":15,"
        "\"p\":16,\"q\":17}",
        "{\"abcdefghijklmnopqrstuvwxyz\":1}"
    };

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        text = ask(&c, bad[i]);
        if (strstr(text, "\"ok\":false") == NULL) {
            printf("FAILED: bad request %zu: %s\n", i, bad[i]);
            failures++;
        }
        free(text);
    }
    /* A blank line is ignored, and a good request still works. */
    send_line(&c, "");
    send_line(&c, "   ");
    text = get_line(&c);
    CHECK(text != NULL && strstr(text, "\"ok\":false") != NULL);
    free(text);
    expect(&c, "{\"cmd\":\"ping\"}", "\"ok\":true");
    /* A request which uses a unicode escape in a key and a value. */
    expect(&c, "{\"\\u0063md\":\"p\\u0069ng\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"ping\",\"cmd\":\"nonsense\"}", "\"ok\":true");
    /* A surrogate pair. */
    set_text("");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"\\ud83d\\ude00\"}", "\"ok\":true");
    {
        size_t length = 0;
        char *bytes = buffer_to_bytes(editor.buffer, &length);

        CHECK(length == 4 && memcmp(bytes, "\xf0\x9f\x98\x80", 4) == 0);
        free(bytes);
    }
    client_close(&c);
    server_stop();
}


static void
test_half_line(void)
{
    char message[PATH_MAX + 200];
    struct client c;
    struct client d;
    char *line;
    int i;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    client_open(&d);
    send_text(&c, "{\"id\":5,\"cmd\":", 14);
    serve();
    pull(&c);
    CHECK(take_line(&c) == NULL);
    /* The other client is served meanwhile. */
    expect(&d, "{\"cmd\":\"ping\"}", "\"ok\":true");
    send_text(&c, "\"ping\"}\n{\"id\":6,\"cmd\":\"ping\"}\n", 31);
    line = get_line(&c);
    CHECK(line != NULL && strstr(line, "\"id\":5") != NULL);
    free(line);
    line = get_line(&c);
    CHECK(line != NULL && strstr(line, "\"id\":6") != NULL);
    free(line);

    /* A half line which never ends takes memory of its own client only; a
     * line beyond the limit cuts the client off. */
    {
        char *block = malloc(1 << 20);
        size_t sent = 0;
        int open_state = 1;

        memset(block, 'a', 1 << 20);
        for (i = 0; i < 6 && open_state != 0; i++) {
            ssize_t n = send(c.fd, block, 1 << 20, MSG_DONTWAIT |
                             MSG_NOSIGNAL);

            if (n > 0) {
                sent += conv_size(n);
            }
            serve();
            open_state = pull(&c);
        }
        free(block);
        while (open_state != 0 && sent < conv_size(IDE_LINE_MAX) * 3) {
            ssize_t n = send(c.fd, "aaaaaaaa", 8, MSG_DONTWAIT |
                             MSG_NOSIGNAL);

            if (n <= 0) {
                serve();
            }
            sent += n > 0 ? conv_size(n) : 0;
            serve();
            open_state = pull(&c);
        }
        CHECK(open_state == 0);
        CHECK(sent < conv_size(IDE_LINE_MAX) + (1 << 20));
        CHECK(sent >= conv_size(IDE_LINE_MAX));
        line = take_line(&c);
        CHECK(line != NULL && strstr(line, "too long") != NULL);
        free(line);
    }
    expect(&d, "{\"cmd\":\"ping\"}", "\"ok\":true");
    client_close(&c);
    client_close(&d);
    server_stop();
}


static void
test_limits(void)
{
    char message[PATH_MAX + 200];
    struct client c[IDE_CLIENTS + 2];
    int i;
    int closed = 0;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    for (i = 0; i < IDE_CLIENTS + 2; i++) {
        client_open(&c[i]);
        serve();
    }
    CHECK(server_clients() == IDE_CLIENTS);
    for (i = 0; i < IDE_CLIENTS + 2; i++) {
        if (pull(&c[i]) == 0) {
            closed++;
        }
    }
    CHECK(closed == 2);
    for (i = 0; i < IDE_CLIENTS; i++) {
        expect(&c[i], "{\"cmd\":\"ping\"}", "\"ok\":true");
    }
    for (i = 0; i < IDE_CLIENTS + 2; i++) {
        client_close(&c[i]);
    }
    serve();
    CHECK(server_clients() == 0);
    server_stop();
}


static void
test_slow_reader(void)
{
    char message[PATH_MAX + 200];
    struct client c;
    char *text = malloc(2 << 20);
    size_t seen = 0;
    int tries;

    /* A client which reads late still gets everything, in order. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    expect(&c, "{\"cmd\":\"subscribe\"}", "\"ok\":true");
    set_text("");
    memset(text, 'z', 2 << 20);
    CHECK(buffer_insert(editor.buffer, 0, 0, text, 2 << 20) == 0);
    for (tries = 0; tries < 200 && seen < conv_size(2 << 20); tries++) {
        char *line;

        serve();
        pull(&c);
        while ((line = take_line(&c)) != NULL) {
            if (strstr(line, "\"kind\":\"insert\"") != NULL) {
                seen += strlen(line);
            }
            free(line);
        }
    }
    CHECK(seen > conv_size(2 << 20));
    CHECK(server_clients() == 1);
    expect(&c, "{\"cmd\":\"ping\"}", "\"ok\":true");
    free(text);
    client_close(&c);
    server_stop();
}


static void
test_never_reads(void)
{
    char message[PATH_MAX + 200];
    struct client sleeper;
    struct client worker;
    char *text;
    char *line;
    int i;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&sleeper);
    client_open(&worker);
    expect(&sleeper, "{\"cmd\":\"subscribe\"}", "\"ok\":true");
    expect(&worker, "{\"cmd\":\"ping\"}", "\"ok\":true");
    CHECK(server_clients() == 2);

    /* The first client never reads: the changes fill its queue until the
     * server lets it go.  The editor and the other client go on. */
    text = malloc(1 << 20);
    memset(text, 'x', 1 << 20);
    set_text("");
    for (i = 0; i < 40 && server_clients() == 2; i++) {
        CHECK(buffer_insert(editor.buffer, 0, 0, text, 1 << 20) == 0);
        serve();
    }
    free(text);
    CHECK(server_clients() == 1);
    CHECK(i <= 18);
    expect(&worker, "{\"cmd\":\"ping\"}", "\"ok\":true");
    line = ask(&worker, "{\"cmd\":\"buffers\"}");
    CHECK(strstr(line, "\"lines\":1") != NULL);
    free(line);
    client_close(&sleeper);

    /* A client which asks for a lot and does not read is cut off too. */
    set_text("");
    CHECK(buffer_insert(editor.buffer, 0, 0, "y", 1) == 0);
    {
        char *megabyte = malloc(1 << 20);

        memset(megabyte, 'y', 1 << 20);
        set_text("");
        CHECK(buffer_insert(editor.buffer, 0, 0, megabyte, 1 << 20) == 0);
        free(megabyte);
    }
    client_open(&sleeper);
    for (i = 0; i < 40; i++) {
        const char *request = "{\"cmd\":\"read\"}\n";

        /* The server may have let the client go already. */
        send(sleeper.fd, request, strlen(request), MSG_NOSIGNAL);
        serve();
    }
    serve();
    CHECK(server_clients() == 1);
    expect(&worker, "{\"cmd\":\"ping\"}", "\"ok\":true");
    client_close(&sleeper);
    client_close(&worker);
    server_stop();
}


/* Apply a notification to a copy of the buffer. */
static void
apply_event(struct buffer *copy, const char *line)
{
    char *text = NULL;
    const char *at = strstr(line, "\"text\":\"");
    size_t used = 0;
    long long first_line = number_of(line, "line");
    long long first_offset = number_of(line, "offset");
    long long last_line = number_of(line, "end_line");
    long long last_offset = number_of(line, "end_offset");

    if (strstr(line, "\"kind\":\"reset\"") != NULL) {
        /* A client reads the text again after a reset; this test knows it. */
        CHECK(buffer_load_bytes(copy, "reset\n", 6) == 0);

        return;
    }
    CHECK(at != NULL);
    if (at == NULL) {
        return;
    }
    at += 8;
    text = malloc(strlen(at) + 1);
    while (*at != '\0' && !(at[0] == '"' && at[1] == '}')) {
        if (at[0] == '\\' && at[1] == 'n') {
            text[used] = '\n';
            at += 2;
        } else if (at[0] == '\\' && at[1] == 'r') {
            text[used] = '\r';
            at += 2;
        } else if (at[0] == '\\' && at[1] == '\\') {
            text[used] = '\\';
            at += 2;
        } else if (at[0] == '\\' && at[1] == '"') {
            text[used] = '"';
            at += 2;
        } else {
            text[used] = *at;
            at++;
        }
        used++;
    }
    if (strstr(line, "\"kind\":\"insert\"") != NULL) {
        CHECK(buffer_insert(copy, conv_size(first_line),
                            conv_size(first_offset),
                            text, used) == 0);
    } else {
        CHECK(buffer_delete(copy, conv_size(first_line),
                            conv_size(first_offset),
                            conv_size(last_line), conv_size(last_offset)) == 0);
    }
    free(text);
}


static void
test_notifications(void)
{
    char message[PATH_MAX + 200];
    struct client c;
    struct client other;
    struct buffer *copy = buffer_new();
    char *line;
    long long last = -1;
    long long first_version;
    size_t events = 0;
    size_t i;
    char *a;
    char *b;
    size_t la = 0;
    size_t lb = 0;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    client_open(&other);
    set_text("start\ntext\n");
    line = ask(&c, "{\"cmd\":\"subscribe\"}");
    first_version = number_of(line, "version");
    free(line);
    CHECK(buffer_load_bytes(copy, "start\ntext\n", 11) == 0);

    /* Changes by the buffer functions, by requests of this client and by
     * another client, and by commands: all arrive in order. */
    CHECK(buffer_insert(editor.buffer, 0, 5, "!", 1) == 0);
    CHECK(buffer_delete(editor.buffer, 1, 0, 1, 2) == 0);
    expect(&other, "{\"cmd\":\"insert\",\"line\":1,\"offset\":0,"
           "\"text\":\"a\\\"b\\\\c\\r\\nd\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"replace\",\"line\":0,\"offset\":0,\"end_line\":0,"
           "\"end_offset\":2,\"text\":\"ST\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"command\",\"command\":\"insert \\\"zz\\\"\"}",
           "\"status\":0");
    CHECK(buffer_insert(editor.buffer, 0, 0, "\xc3\xa9\n", 3) == 0);
    CHECK(buffer_delete(editor.buffer, 0, 0, 2, 0) == 0);
    set_text("reset\n");
    CHECK(buffer_insert(editor.buffer, 1, 0, "end\n", 4) == 0);
    serve();
    pull(&c);
    if (c.events_length > 0) {
        c.data = realloc(c.data, c.length + c.events_length + 1);
        memmove(c.data + c.events_length, c.data, c.length);
        memcpy(c.data, c.events, c.events_length);
        c.length += c.events_length;
        c.events_length = 0;
    }
    while ((line = take_line(&c)) != NULL) {
        if (strstr(line, "\"event\":\"change\"") != NULL) {
            long long version = number_of(line, "version");

            CHECK(version > last);
            if (last >= 0) {
                CHECK(version == last + 1);
            }
            last = version;
            events++;
            apply_event(copy, line);
        }
        free(line);
    }
    CHECK(events >= 9);
    CHECK(last > first_version);
    a = buffer_to_bytes(editor.buffer, &la);
    b = buffer_to_bytes(copy, &lb);
    CHECK(la == lb && memcmp(a, b, la) == 0);
    free(a);
    free(b);

    /* The other client did not subscribe and got no event. */
    pull(&other);
    CHECK(take_line(&other) == NULL);

    /* After unsubscribe nothing comes. */
    expect(&c, "{\"cmd\":\"unsubscribe\"}", "\"ok\":true");
    CHECK(buffer_insert(editor.buffer, 0, 0, "q", 1) == 0);
    serve();
    pull(&c);
    CHECK(take_line(&c) == NULL);
    expect(&c, "{\"cmd\":\"subscribe\",\"buffer\":3}", "\"ok\":false");

    /* The version of an answer counts every change since the start. */
    line = ask(&c, "{\"cmd\":\"ping\"}");
    CHECK(number_of(line, "version") == last + 1);
    free(line);
    for (i = 0; i < 3; i++) {
        CHECK(buffer_insert(editor.buffer, 0, 0, "r", 1) == 0);
    }
    line = ask(&c, "{\"cmd\":\"ping\"}");
    CHECK(number_of(line, "version") == last + 4);
    free(line);
    buffer_free(copy);
    client_close(&c);
    client_close(&other);
    server_stop();
}


static void
test_observers_after_stop(void)
{
    char message[PATH_MAX + 200];
    struct client c;

    /* The server takes its observer away when it stops, and the editor goes
     * on without it. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    expect(&c, "{\"cmd\":\"subscribe\"}", "\"ok\":true");
    client_close(&c);
    server_stop();
    CHECK(buffer_insert(editor.buffer, 0, 0, "y", 1) == 0);
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    expect(&c, "{\"cmd\":\"ping\"}", "{\"ok\":true,\"version\":0}");
    client_close(&c);
    server_stop();
}


/* Write a file for the tests of several buffers. */
static void
make_file(const char *name, const char *text, char *path, size_t size)
{
    FILE *stream;

    tmp_path(path, size, "", name);
    stream = fopen(path, "w");
    CHECK(stream != NULL);
    if (stream != NULL) {
        fputs(text, stream);
        fclose(stream);
    }
}


/* A request which makes a buffer: the answer has its number. */
static long long
buffer_of(struct client *c, const char *request)
{
    char *line = ask(c, request);
    long long id = number_of(line, "buffer");

    CHECK(strstr(line, "\"ok\":true") != NULL);
    free(line);

    return id;
}


/* Whether the events which came so far have the text. */
static int
events_have(const struct client *c, const char *text)
{
    return c->events != NULL && strstr(c->events, text) != NULL;
}


static void
events_clear(struct client *c)
{
    free(c->events);
    c->events = NULL;
    c->events_length = 0;
}


static void
test_many_buffers(void)
{
    char message[PATH_MAX + 200];
    char path[PATH_MAX * 2];
    char request[PATH_MAX * 4];
    struct client c;
    char *line;
    long long first;
    long long second;
    long long third;
    long long version;
    long long current_version;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    set_text("one\ntwo\n");
    first = editor.buffers.active->id;
    line = ask(&c, "{\"cmd\":\"ping\"}");
    current_version = number_of(line, "version");
    free(line);

    /* A new buffer from the open_buffer request: its own text, its own
     * version, and the current buffer does not change. */
    make_file("second.txt", "second text\nline two\n", path, sizeof path);
    snprintf(request, sizeof request,
             "{\"cmd\":\"open_buffer\",\"path\":\"%s\"}", path);
    second = buffer_of(&c, request);
    CHECK(second > first);
    CHECK(editor.buffers.active->id == first);
    line = ask(&c, request);
    CHECK(strstr(line, "\"status\":\"existing\"") != NULL);
    CHECK(number_of(line, "buffer") == second);
    free(line);
    snprintf(request, sizeof request, "{\"cmd\":\"read\",\"buffer\":%lld}",
             second);
    expect(&c, request, "\"text\":\"second text\\nline two\\n\"");
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"one\\ntwo\\n\"");
    expect(&c, "{\"cmd\":\"read\",\"buffer\":0}", "\"text\":\"one\\ntwo\\n\"");

    /* The list has both, with the name, path, size and the current one. */
    line = ask(&c, "{\"cmd\":\"buffers\"}");
    CHECK(strstr(line, "\"name\":\"second.txt\"") != NULL);
    CHECK(strstr(line, "second.txt\",\"lines\":2,\"bytes\":21,\"modified\":"
                 "false") != NULL);
    CHECK(strstr(line, "\"current\":true") != NULL);
    CHECK(strstr(line, "\"current\":false") != NULL);
    free(line);

    /* A buffer which is not current is edited, its cursor and marks are its
     * own, and the version of each counts for itself. */
    snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%lld,"
             "\"line\":1,\"offset\":0,\"text\":\"inserted \"}", second);
    line = ask(&c, request);
    CHECK(strstr(line, "\"ok\":true") != NULL);
    CHECK(number_of(line, "end_line") == 1 && number_of(line, "end_offset") ==
          9);
    version = number_of(line, "version");
    free(line);
    snprintf(request, sizeof request, "{\"cmd\":\"read\",\"buffer\":%lld,"
             "\"line\":1,\"offset\":0}", second);
    expect(&c, request, "\"text\":\"inserted line two\\n\"");
    snprintf(request, sizeof request, "{\"cmd\":\"ping\",\"buffer\":%lld}",
             second);
    line = ask(&c, request);
    CHECK(number_of(line, "version") == version);
    free(line);
    line = ask(&c, "{\"cmd\":\"ping\"}");
    CHECK(number_of(line, "version") == current_version);
    free(line);
    CHECK(buffer_modified(editor.buffer) == 0);
    snprintf(request, sizeof request, "{\"cmd\":\"delete\",\"buffer\":%lld,"
             "\"line\":0,\"offset\":0,\"end_line\":0,\"end_offset\":7}",
             second);
    expect(&c, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"replace\",\"buffer\":%lld,"
             "\"line\":0,\"offset\":0,\"end_line\":0,\"end_offset\":2,"
             "\"text\":\"SE\"}", second);
    expect(&c, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"read\",\"buffer\":%lld}",
             second);
    expect(&c, request, "\"text\":\"SExt\\ninserted line two\\n\"");

    snprintf(request, sizeof request, "{\"cmd\":\"set_cursor\",\"buffer\":"
             "%lld,\"line\":1,\"offset\":3}", second);
    expect(&c, request, "\"line\":1,\"column\":3");
    snprintf(request, sizeof request, "{\"cmd\":\"get_cursor\",\"buffer\":"
             "%lld}", second);
    expect(&c, request, "\"line\":1,\"offset\":3,\"column\":3");
    expect(&c, "{\"cmd\":\"get_cursor\"}", "\"line\":0,");
    snprintf(request, sizeof request, "{\"cmd\":\"set_mark\",\"buffer\":%lld,"
             "\"kind\":3,\"line\":0,\"offset\":1}", second);
    expect(&c, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"get_mark\",\"buffer\":%lld}",
             second);
    expect(&c, request, "\"kind\":3,\"line\":0");
    expect(&c, "{\"cmd\":\"get_mark\"}", "\"kind\":0");
    snprintf(request, sizeof request, "{\"cmd\":\"set_mark\",\"buffer\":%lld,"
             "\"kind\":9,\"line\":0,\"offset\":1}", second);
    expect(&c, request, "\"ok\":false");
    snprintf(request, sizeof request, "{\"cmd\":\"clear_mark\",\"buffer\":"
             "%lld}", second);
    expect(&c, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"get_mark\",\"buffer\":%lld}",
             second);
    expect(&c, request, "\"kind\":0");

    /* Bad numbers. */
    expect(&c, "{\"cmd\":\"insert\",\"buffer\":99,\"line\":0,\"offset\":0,"
           "\"text\":\"x\"}", "There is no buffer 99.");
    expect(&c, "{\"cmd\":\"get_cursor\",\"buffer\":99}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"get_mark\",\"buffer\":99}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"switch_buffer\",\"buffer\":99}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"switch_buffer\",\"buffer\":0}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"switch_buffer\"}", "\"buffer\\\" is needed");
    expect(&c, "{\"cmd\":\"close_buffer\",\"buffer\":99}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"close_buffer\",\"buffer\":0}", "by its number");
    expect(&c, "{\"cmd\":\"close_buffer\"}", "\"buffer\\\" is needed");
    expect(&c, "{\"cmd\":\"save\",\"buffer\":99}", "\"ok\":false");
    expect(&c, "{\"cmd\":\"ping\",\"buffer\":\"1\"}", "must be an integer");

    /* The old requests work on the current buffer: after a switch they see
     * the other buffer. */
    snprintf(request, sizeof request, "{\"cmd\":\"switch_buffer\",\"buffer\":"
             "%lld}", second);
    expect(&c, request, "\"ok\":true");
    CHECK(editor.buffers.active->id == second);
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"SExt\\ninserted line two");
    expect(&c, "{\"cmd\":\"get_cursor\"}", "\"line\":1,\"offset\":3");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,\"text\":\">\"}",
           "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"read\",\"buffer\":%lld,"
             "\"end_line\":0,\"end_offset\":3}", second);
    expect(&c, request, "\"text\":\">SE\"");

    /* Save by number: the other buffer is written, this one is not. */
    snprintf(request, sizeof request, "{\"cmd\":\"switch_buffer\",\"buffer\":"
             "%lld}", first);
    expect(&c, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"save\",\"buffer\":%lld}",
             second);
    expect(&c, request, "\"status\":\"ok\"");
    {
        FILE *stream = fopen(path, "r");
        char bytes[128];
        size_t got;

        CHECK(stream != NULL);
        got = stream != NULL ? fread(bytes, 1, sizeof bytes - 1, stream) : 0;
        bytes[got] = '\0';
        if (stream != NULL) {
            fclose(stream);
        }
        CHECK_TEXT(bytes, ">SExt\ninserted line two\n");
    }
    line = ask(&c, "{\"cmd\":\"buffers\"}");
    CHECK(strstr(line, "\"modified\":false") != NULL);
    free(line);

    /* A third buffer, a file which does not exist, a directory. */
    snprintf(request, sizeof request,
             "{\"cmd\":\"open_buffer\",\"path\":\"%s/nothing.txt\"}", root);
    line = ask(&c, request);
    CHECK(strstr(line, "\"status\":\"new\"") != NULL);
    third = number_of(line, "buffer");
    free(line);
    CHECK(third > second);
    snprintf(request, sizeof request,
             "{\"cmd\":\"open_buffer\",\"path\":\"%s\"}", root);
    expect(&c, request, "\"ok\":false");
    expect(&c, "{\"cmd\":\"open_buffer\"}", "\"path\\\" is needed");
    expect(&c, "{\"cmd\":\"open_buffer\",\"path\":\"\"}", "\"ok\":false");
    CHECK(bufferlist_count(&editor.buffers) == 3);
    snprintf(request, sizeof request, "{\"cmd\":\"open_buffer\",\"path\":"
             "\"%s/nothing.txt\",\"show\":true}", root);
    expect(&c, request, "\"status\":\"existing\"");
    CHECK(editor.buffers.active->id == third);
    snprintf(request, sizeof request, "{\"cmd\":\"switch_buffer\",\"buffer\":"
             "%lld}", first);
    expect(&c, request, "\"ok\":true");

    /* Close: a buffer with changes needs force; a scratch buffer does not. */
    snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%lld,"
             "\"line\":0,\"offset\":0,\"text\":\"x\"}", third);
    expect(&c, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"close_buffer\",\"buffer\":"
             "%lld}", third);
    expect(&c, request, "has changes");
    CHECK(bufferlist_count(&editor.buffers) == 3);
    snprintf(request, sizeof request, "{\"cmd\":\"close_buffer\",\"buffer\":"
             "%lld,\"force\":true}", third);
    expect(&c, request, "\"ok\":true");
    CHECK(bufferlist_count(&editor.buffers) == 2);
    snprintf(request, sizeof request, "{\"cmd\":\"read\",\"buffer\":%lld}",
             third);
    expect(&c, request, "There is no buffer");
    snprintf(request, sizeof request, "{\"cmd\":\"close_buffer\",\"buffer\":"
             "%lld,\"force\":1}", second);
    expect(&c, request, "must be true or false");
    snprintf(request, sizeof request, "{\"cmd\":\"close_buffer\",\"buffer\":"
             "%lld}", second);
    expect(&c, request, "\"ok\":true");
    CHECK(bufferlist_count(&editor.buffers) == 1);

    /* The last buffer is replaced by an empty one by the editor. */
    snprintf(request, sizeof request, "{\"cmd\":\"close_buffer\",\"buffer\":"
             "%lld,\"force\":true}", first);
    line = ask(&c, request);
    CHECK(strstr(line, "\"ok\":true") != NULL);
    CHECK(bufferlist_count(&editor.buffers) == 1);
    CHECK(number_of(line, "current") == editor.buffers.active->id);
    free(line);
    expect(&c, "{\"cmd\":\"read\"}", "\"text\":\"\"");

    client_close(&c);
    server_stop();
}


static void
test_buffer_events(void)
{
    char message[PATH_MAX + 200];
    char request[PATH_MAX * 4];
    struct client all;
    struct client one;
    struct client legacy;
    struct bufent *second;
    struct bufent *third;
    long long first;
    char *line;
    int i;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    first = editor.buffers.active->id;
    set_text("base");
    client_open(&all);
    client_open(&one);
    client_open(&legacy);
    expect(&all, "{\"cmd\":\"subscribe\",\"all\":true}", "\"ok\":true");
    expect(&legacy, "{\"cmd\":\"subscribe\"}", "\"ok\":true");

    /* A buffer which appears is announced to the client which hears all. */
    second = bufferlist_add(&editor.buffers, "extra", 0);
    CHECK(second != NULL);
    serve();
    pull(&all);
    pull(&one);
    line = take_line(&all);
    CHECK(line != NULL && strstr(line, "\"event\":\"buffer_opened\"") != NULL);
    CHECK(line != NULL && number_of(line, "buffer") == second->id);
    CHECK(line != NULL && strstr(line, "\"name\":\"extra\"") != NULL);
    free(line);
    CHECK(take_line(&one) == NULL);

    /* A change of a buffer which is not current is sent with its number and
     * its own version; the client of one buffer hears that buffer only. */
    snprintf(request, sizeof request, "{\"cmd\":\"subscribe\",\"buffer\":%d}",
             second->id);
    expect(&one, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%d,"
             "\"line\":0,\"offset\":0,\"text\":\"abc\"}", second->id);
    expect(&all, request, "\"ok\":true");
    CHECK(events_have(&all, "\"event\":\"change\",\"buffer\":2,\"version\":1,"
                      "\"kind\":\"insert\"") || second->id != 2);
    snprintf(request, sizeof request,
             "\"event\":\"change\",\"buffer\":%d,\"version\":1,\"kind\":"
             "\"insert\",\"line\":0,\"offset\":0,\"end_line\":0,"
             "\"end_offset\":3,\"text\":\"abc\"", second->id);
    CHECK(events_have(&all, request));
    serve();
    pull(&one);
    line = take_line(&one);
    CHECK(line != NULL && strstr(line, request) != NULL);
    free(line);
    CHECK(buffer_insert(editor.buffer, 0, 0, "Z", 1) == 0);
    serve();
    pull(&one);
    CHECK(take_line(&one) == NULL);
    pull(&legacy);
    line = take_line(&legacy);
    snprintf(request, sizeof request, "\"event\":\"change\",\"buffer\":%lld,"
             "\"version\":", first);
    CHECK(line != NULL && strstr(line, request) != NULL);
    free(line);
    pull(&all);
    line = take_line(&all);
    CHECK(line != NULL && number_of(line, "buffer") == first);
    free(line);

    /* A buffer which is removed while clients hear it: they are told, the
     * server forgets it, and a request for it is an error. */
    events_clear(&all);
    third = bufferlist_add(&editor.buffers, "doomed", 0);
    CHECK(third != NULL);
    serve();
    snprintf(request, sizeof request, "{\"cmd\":\"subscribe\",\"buffer\":%d}",
             third->id);
    expect(&one, request, "\"ok\":true");
    snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%d,"
             "\"line\":0,\"offset\":0,\"text\":\"q\"}", third->id);
    expect(&one, request, "\"ok\":true");
    i = third->id;
    CHECK(windows_delete_buffer(&editor.windows, third) != NULL);
    serve();
    pull(&one);
    pull(&all);
    snprintf(request, sizeof request,
             "{\"event\":\"buffer_closed\",\"buffer\":%d}", i);
    line = ask(&one, "{\"cmd\":\"ping\"}");
    free(line);
    CHECK(events_have(&one, request));
    line = ask(&all, "{\"cmd\":\"ping\"}");
    free(line);
    CHECK(events_have(&all, request));
    snprintf(request, sizeof request, "{\"cmd\":\"read\",\"buffer\":%d}", i);
    expect(&one, request, "There is no buffer");
    snprintf(request, sizeof request, "{\"cmd\":\"subscribe\",\"buffer\":%d}",
             i);
    expect(&one, request, "\"ok\":false");

    /* The client which unsubscribes from one buffer keeps the others. */
    snprintf(request, sizeof request,
             "{\"cmd\":\"unsubscribe\",\"buffer\":%d}", second->id);
    expect(&one, request, "\"ok\":true");
    events_clear(&one);
    snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%d,"
             "\"line\":0,\"offset\":0,\"text\":\"more\"}", second->id);
    expect(&all, request, "\"ok\":true");
    line = ask(&one, "{\"cmd\":\"ping\"}");
    free(line);
    CHECK(one.events == NULL);
    expect(&one, "{\"cmd\":\"unsubscribe\",\"all\":true}", "\"ok\":true");
    expect(&all, "{\"cmd\":\"unsubscribe\"}", "\"ok\":true");
    events_clear(&all);
    snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%d,"
             "\"line\":0,\"offset\":0,\"text\":\"none\"}", second->id);
    expect(&all, request, "\"ok\":true");
    CHECK(all.events == NULL);

    /* Commands which make and drop buffers announce them too. */
    expect(&all, "{\"cmd\":\"subscribe\",\"all\":true}", "\"ok\":true");
    events_clear(&all);
    expect(&all, "{\"cmd\":\"command\",\"command\":"
           "\"create_buffer \\\"made\\\" \\\"\\\" 0\"}",
           "\"status\":0");
    CHECK(events_have(&all, "\"event\":\"buffer_opened\""));
    CHECK(events_have(&all, "\"name\":\"made\""));

    client_close(&all);
    client_close(&one);
    client_close(&legacy);
    server_stop();
}


static void
test_windows_requests(void)
{
    char message[PATH_MAX + 200];
    char request[PATH_MAX * 4];
    struct client c;
    char *line;
    long long second;
    long long window;
    long long current;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    line = ask(&c, "{\"cmd\":\"windows\"}");
    CHECK(strstr(line, "\"current\":true") != NULL);
    CHECK(strstr(line, "\"x\":0,\"y\":0,\"cols\":80,\"rows\":11") != NULL);
    current = number_of(line, "id");
    free(line);

    /* Split side by side and stacked; the new window shows the buffer. */
    line = ask(&c, "{\"cmd\":\"split_window\"}");
    CHECK(strstr(line, "\"ok\":true") != NULL);
    window = number_of(line, "window");
    free(line);
    CHECK(window != current && window > 0);
    CHECK(windows_count(&editor.windows) == 2);
    line = ask(&c, "{\"cmd\":\"windows\"}");
    CHECK(strstr(line, "\"cols\":40") != NULL);
    free(line);
    snprintf(request, sizeof request, "{\"cmd\":\"split_window\",\"window\":"
             "%lld,\"how\":\"stacked\"}", window);
    expect(&c, request, "\"ok\":true");
    CHECK(windows_count(&editor.windows) == 3);
    expect(&c, "{\"cmd\":\"split_window\",\"how\":\"diagonal\"}",
           "\"ok\":false");
    expect(&c, "{\"cmd\":\"split_window\",\"window\":99}",
           "There is no window");
    CHECK(windows_count(&editor.windows) == 3);

    /* Show another buffer in a window which is not current. */
    second = bufferlist_add(&editor.buffers, "other", 0)->id;
    snprintf(request, sizeof request, "{\"cmd\":\"switch_buffer\",\"buffer\":"
             "%lld,\"window\":%lld}", second, window);
    expect(&c, request, "\"ok\":true");
    CHECK(editor.buffers.active->id != second);
    line = ask(&c, "{\"cmd\":\"windows\"}");
    snprintf(request, sizeof request, "\"buffer\":%lld", second);
    CHECK(strstr(line, request) != NULL);
    free(line);
    snprintf(request, sizeof request, "{\"cmd\":\"focus_window\",\"window\":"
             "%lld}", window);
    expect(&c, request, "\"ok\":true");
    CHECK(editor.buffers.active->id == second);
    expect(&c, "{\"cmd\":\"focus_window\",\"window\":99}", "\"ok\":false");

    /* Close windows, never the last. */
    snprintf(request, sizeof request, "{\"cmd\":\"close_window\",\"window\":"
             "%lld}", window);
    expect(&c, request, "\"ok\":true");
    CHECK(windows_count(&editor.windows) == 2);
    expect(&c, "{\"cmd\":\"close_window\"}", "\"ok\":true");
    CHECK(windows_count(&editor.windows) == 1);
    expect(&c, "{\"cmd\":\"close_window\"}", "only window");
    expect(&c, "{\"cmd\":\"close_window\",\"window\":\"1\"}", "must be an");

    client_close(&c);
    server_stop();
}


static void
test_server_with_buffers(void)
{
    char message[PATH_MAX + 200];
    char request[PATH_MAX * 4];
    struct client c;
    struct bufent *entry[40];
    char *line;
    size_t before = bufferlist_count(&editor.buffers);
    size_t i;
    long long events = 0;

    /* Many buffers: all are listed, all are followed, a change of each is
     * heard by one client which hears all. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    expect(&c, "{\"cmd\":\"subscribe\",\"all\":true}", "\"ok\":true");
    for (i = 0; i < 40; i++) {
        snprintf(request, sizeof request, "buf%zu", i);
        entry[i] = bufferlist_add(&editor.buffers, request, 0);
        CHECK(entry[i] != NULL);
    }
    line = ask(&c, "{\"cmd\":\"buffers\"}");
    for (i = 0; i < 40; i++) {
        snprintf(request, sizeof request, "\"name\":\"buf%zu\"", i);
        CHECK(strstr(line, request) != NULL);
    }
    free(line);
    for (i = 0; i < 40; i++) {
        snprintf(request, sizeof request, "{\"cmd\":\"insert\",\"buffer\":%d,"
                 "\"line\":0,\"offset\":0,\"text\":\"t%zu\"}", entry[i]->id,
                 i);
        expect(&c, request, "\"version\":1}");
    }
    pull(&c);
    while ((line = take_line(&c)) != NULL) {
        if (strstr(line, "\"event\":\"change\"") != NULL) {
            events++;
        }
        free(line);
    }
    for (i = 0; c.events != NULL && c.events[i] != '\0'; i++) {
        if (strncmp(c.events + i, "\"event\":\"change\"", 16) == 0) {
            events++;
        }
    }
    CHECK(events == 40);
    for (i = 0; i < 40; i++) {
        CHECK(windows_delete_buffer(&editor.windows, entry[i]) != NULL);
    }
    CHECK(bufferlist_count(&editor.buffers) == before);
    line = ask(&c, "{\"cmd\":\"buffers\"}");
    CHECK(strstr(line, "buf3") == NULL);
    free(line);
    client_close(&c);
    server_stop();

    /* The server stops with buffers which are gone and buffers which are
     * there: no observer is left on either. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    entry[0] = bufferlist_add(&editor.buffers, "late", 0);
    CHECK(entry[0] != NULL);
    serve();
    server_stop();
    CHECK(buffer_insert(entry[0]->buffer, 0, 0, "y", 1) == 0);
    CHECK(windows_delete_buffer(&editor.windows, entry[0]) != NULL);
}


/*
 * Item C212: requests whose fields are wrong in the ways which no other
 * request has: a missing or bad field of each command, the id of a request
 * in the answer of a failure, a client which does not hear a buffer which is
 * not watched, a read which is too large, and the limits of the windows.
 */
static void
test_field_mistakes(void)
{
    char message[PATH_MAX + 200];
    char request[PATH_MAX * 4];
    char path[PATH_MAX * 2];
    struct client c;
    char *big;
    size_t at;

    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    set_text("one\ntwo\n");

    /* A scratch buffer is listed as such. */
    CHECK(bufferlist_add(&editor.buffers, "scr", 1) != NULL);
    serve();
    expect(&c, "{\"cmd\":\"buffers\"}", "\"scratch\":true");

    /* A position which is half there, or a buffer which is not there. */
    expect(&c, "{\"cmd\":\"read\",\"line\":0}", "\"offset\\\" is needed");
    expect(&c, "{\"cmd\":\"read\",\"end_line\":0}",
           "\"end_offset\\\" is needed");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"text\":\"x\"}",
           "\"offset\\\" is needed");
    expect(&c, "{\"cmd\":\"set_cursor\",\"buffer\":99999}",
           "There is no buffer 99999.");
    expect(&c, "{\"cmd\":\"set_cursor\"}", "\"line\\\" is needed");
    expect(&c, "{\"cmd\":\"set_cursor\",\"line\":0}",
           "\"offset\\\" is needed");
    expect(&c, "{\"cmd\":\"set_mark\",\"buffer\":99999}",
           "There is no buffer 99999.");
    expect(&c, "{\"cmd\":\"set_mark\"}", "\"kind\\\" is needed");
    expect(&c, "{\"cmd\":\"set_mark\",\"kind\":1}", "\"line\\\" is needed");
    expect(&c, "{\"cmd\":\"clear_mark\",\"buffer\":99999}",
           "There is no buffer 99999.");

    /* A field of the wrong kind. */
    expect(&c, "{\"cmd\":\"open\",\"path\":\"x\",\"force\":5}",
           "must be true or false");
    expect(&c, "{\"cmd\":\"open_buffer\",\"path\":\"x\",\"show\":5}",
           "must be true or false");
    expect(&c, "{\"cmd\":\"switch_buffer\",\"buffer\":1,\"window\":\"x\"}",
           "must be an integer");
    expect(&c, "{\"cmd\":\"save\",\"buffer\":\"x\"}", "must be an integer");
    expect(&c, "{\"cmd\":\"split_window\",\"how\":5}",
           "\\\"side\\\" or \\\"stacked\\\"");
    expect(&c, "{\"cmd\":\"subscribe\",\"all\":5}", "must be true or false");
    expect(&c, "{\"cmd\":\"unsubscribe\",\"all\":5}",
           "must be true or false");
    expect(&c, "{\"cmd\":\"unsubscribe\",\"buffer\":\"x\"}",
           "must be an integer");
    expect(&c, "{\"cmd\":\"unsubscribe\",\"buffer\":99999}",
           "There is no buffer 99999.");
    expect(&c, "{\"cmd\":\"unsubscribe\",\"buffer\":0}", "\"ok\":true");

    /* The id of a request is in the answer of a failure. */
    expect(&c, "{\"id\":5,\"cmd\":\"read\",\"buffer\":99999}",
           "{\"id\":5,\"ok\":false,");
    expect(&c, "{\"id\":\"abc\",\"cmd\":\"read\",\"buffer\":99999}",
           "{\"id\":\"abc\",\"ok\":false,");

    /* A buffer which nobody watches has the version 0. */
    snprintf(request, sizeof request, "buffer_unwatch %d",
             conv_int(editor.buffers.active->id));
    CHECK(editor_command(&editor, request) == 0);
    expect(&c, "{\"cmd\":\"ping\"}", "{\"ok\":true,\"version\":0}");

    /* A range of more than 8 MiB is refused with the reason. */
    big = malloc(9 * 1024 * 1024 + 1);
    CHECK(big != NULL);
    if (big != NULL) {
        for (at = 0; at < 9 * 1024 * 1024; at++) {
            big[at] = 'a';
        }
        big[9 * 1024 * 1024] = '\0';
        set_text(big);
        free(big);
        expect(&c, "{\"cmd\":\"read\"}", "The range is too large");
        set_text("");
    }

    /* A file which cannot be written: the save says why. */
    tmp_path(path, sizeof path, "", "nodir/f.txt");
    snprintf(request, sizeof request,
             "{\"cmd\":\"open_buffer\",\"path\":\"%s\",\"show\":true}", path);
    expect(&c, request, "\"status\":\"new\"");
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"x\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"save\"}", "\"ok\":false");
    client_close(&c);
    server_stop();
}


/*
 * Item C212: the default socket in a directory of temporaries which is not
 * absolute, a socket which cannot be made, a socket named at the prompt
 * which is not absolute, events of buffers and the end of the server which
 * arrive when the server does not run, a window which cannot be split any
 * more, and the status "pending" of a file on another computer (a program
 * ssh of the test, which ends at once, stands first in PATH).
 */
static void
test_lifecycle_edges(void)
{
    char message[PATH_MAX + 200];
    char request[PATH_MAX * 4];
    char text[PATH_MAX];
    char old_path[PATH_MAX * 4];
    char new_path[PATH_MAX * 5];
    const char *saved = getenv("PATH");
    struct client c;
    char *line;
    char expected[PATH_MAX];
    int tries;

    /* A directory of temporaries which is not absolute gives /tmp. */
    unsetenv("LMSB_SOCKET");
    unsetenv("XDG_RUNTIME_DIR");
    setenv("TMPDIR", "relative", 1);
    macro_text("ide::default_path", text, sizeof text);
    snprintf(expected, sizeof expected, "/tmp/lmsb-%ld-%ld.sock",
             conv_long(getuid()), conv_long(getpid()));
    CHECK_TEXT(text, expected);
    tmp_path(message, sizeof message, "", "");
    setenv("TMPDIR", message, 1);

    /* A socket in a directory which is not there. */
    tmp_path(text, sizeof text, "", "no-such-dir/x.sock");
    CHECK(server_start(text, message, sizeof message) != 0);
    CHECK(server_running() == 0);

    /* A name which the person gives at the prompt and is not absolute. */
    prompt_text = "relative.sock";
    editor.message[0] = '\0';
    editor.message_is_error = 0;
    CHECK(editor_command(&editor, "ide::start_at") == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "must be absolute") != NULL);
    CHECK(server_running() == 0);
    prompt_text = NULL;

    /* Events of buffers and the end of the server which are delivered after
     * the server was stopped change nothing. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    {
        struct bufent *made = bufferlist_add(&editor.buffers, "late", 0);
        struct bufent *gone = bufferlist_add(&editor.buffers, "gone", 0);

        CHECK(made != NULL && gone != NULL);
        serve();
        snprintf(request, sizeof request, "delete_buffer %d", gone->id);
        CHECK(editor_command(&editor, request) == 0);
        CHECK(bufferlist_add(&editor.buffers, "later", 0) != NULL);
    }
    CHECK(editor_command(&editor, "ide::stop") == 0);
    CHECK(server_running() == 0);
    serve();
    CHECK(server_running() == 0);

    /* A stop which a request asked for, and a stop of the person before the
     * stop of the request is done. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    serve();
    send_line(&c, "{\"cmd\":\"command\",\"command\":\"ide::stop\"}");
    editor_poll(&editor);
    macro_core_deliver(&editor.core, 0);
    CHECK(server_running() != 0);
    CHECK(editor_command(&editor, "ide::stop") == 0);
    CHECK(server_running() == 0);
    serve();
    client_close(&c);
    CHECK(server_running() == 0);

    /* No more room to split a window. */
    CHECK(server_start(socket_path, message, sizeof message) == 0);
    client_open(&c);
    for (tries = 0; tries < 20; tries++) {
        line = ask(&c, "{\"cmd\":\"split_window\",\"how\":\"stacked\"}");
        if (strstr(line, "\"ok\":false") != NULL) {
            CHECK(strstr(line, "cannot be split") != NULL);
            free(line);
            break;
        }
        free(line);
    }
    CHECK(tries < 20);
    while (windows_count(&editor.windows) > 1) {
        expect(&c, "{\"cmd\":\"close_window\"}", "\"ok\":true");
    }

    /* A file on another computer: the work is pending. */
    snprintf(old_path, sizeof old_path, "%s", saved != NULL ? saved : "");
    tmp_mkdir("fakebin");
    tmp_write("fakebin", "ssh", "#!/bin/sh\nexit 255\n", 1);
    tmp_path(new_path, sizeof new_path, "", "fakebin");
    snprintf(new_path + strlen(new_path), sizeof new_path - strlen(new_path),
             ":%s", old_path);
    CHECK(setenv("PATH", new_path, 1) == 0);
    CHECK(editor_command(&editor, "remote::start") == 0);
    set_text("");
    snprintf(request, sizeof request, "{\"cmd\":\"open\",\"path\":"
             "\"/ssh:fakehost:/tmp/x.txt\",\"force\":true}");
    expect(&c, request, "\"status\":\"pending\"");
    snprintf(request, sizeof request, "{\"cmd\":\"open_buffer\",\"path\":"
             "\"/ssh:fakehost:/tmp/y.txt\",\"show\":true}");
    line = ask(&c, request);
    CHECK(strstr(line, "\"status\":\"pending\"") != NULL);
    free(line);
    for (tries = 0; tries < POLL_TRIES && macro_number("remote::pending") != 0;
         tries++) {
        pump();
    }
    CHECK(macro_number("remote::pending") == 0);
    expect(&c, "{\"cmd\":\"insert\",\"line\":0,\"offset\":0,"
           "\"text\":\"x\"}", "\"ok\":true");
    expect(&c, "{\"cmd\":\"save\",\"force\":true}",
           "\"status\":\"pending\"");
    CHECK(setenv("PATH", old_path, 1) == 0);
    client_close(&c);
    server_stop();
}


int
main(void)
{
    char text[PATH_MAX * 2];

    signal(SIGPIPE, SIG_IGN);
    if (tmp_make_root("ide") != 0) {
        return 1;
    }
    CHECK(editor_init(&editor, 80, 10) == 0);
    {
        char dirs[EDITOR_DIRS][PATH_MAX];
        struct macro_error error;
        const char *modules[] = { "ide.cb", "remote.cb", "url.cb", "mail.cb" };
        size_t i;

        snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
        editor_set_dirs(&editor, dirs, 1);
        editor_set_hooks(&editor, NULL, NULL, fake_prompt);
        for (i = 0; i < sizeof modules / sizeof modules[0]; i++) {
            if (macro_load_file(editor.engine, modules[i], &error) != 0) {
                char detail[300];

                macro_error_format(&error, detail, sizeof detail);
                printf("FAILED: %s: %s\n", modules[i], detail);
                failures++;
            }
        }
    }
    tmp_path(socket_path, sizeof socket_path, "", "control.sock");
    snprintf(text, sizeof text, "%s", socket_path);
    {
        /* A module which tries to listen on the socket of the test. */
        char source[PATH_MAX * 3];
        struct macro_error error;

        snprintf(source, sizeof source,
                 "module ide_busy {\n"
                 "    string try_listen(void)\n"
                 "    {\n"
                 "        int id = socket_listen(\"%s\",\n"
                 "                               [\"\", \"\", \"\", \"\"],\n"
                 "                               1, 1, 0, \"\");\n"
                 "\n"
                 "        if (id != 0) {\n"
                 "            socket_close(id, 0);\n"
                 "            return \"taken\";\n"
                 "        }\n"
                 "        return inq_core_error();\n"
                 "    }\n"
                 "}\n", socket_path);
        CHECK(macro_load_string(editor.engine, "ide_busy.cb", source,
                                strlen(source), &error) == 0);
    }
    test_start_and_stop();
    test_default_path();
    test_requests();
    test_commands();
    test_remote_open_asks();
    test_primitives();
    test_open_and_save();
    test_bad_requests();
    test_half_line();
    test_limits();
    test_slow_reader();
    test_never_reads();
    test_notifications();
    test_observers_after_stop();
    test_many_buffers();
    test_buffer_events();
    test_windows_requests();
    test_server_with_buffers();
    test_field_mistakes();
    test_lifecycle_edges();
    editor_free(&editor);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_ide: all checks passed\n");

    return 0;
}
