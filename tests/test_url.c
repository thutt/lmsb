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
 * Test of reading URLs with the macro module macros/url.cb (url::fetch).  The
 * real curl program reads from a tiny HTTP server in Python on localhost (it
 * answers pages, a redirect, an error, a page behind a password, binary
 * bytes, a big page and a redirect loop), and a FAKE curl, a shell script
 * which the test puts first on the PATH, shows what curl is given: the
 * address and the password come on the standard input as the configuration
 * ("curl --config -"), never on the command line and never in a file.  The
 * module runs on the jobs of the core; the test delivers the events like the
 * main loop does.  Nothing uses the clock but the limit of the wait.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "editor.h"
#include "test_tmp.h"
#include "conv.h"
#include "unused.h"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>

#define WAIT_SECONDS 60

static struct editor editor;
static char bin[PATH_MAX * 2];
static char tmp[PATH_MAX * 2];
static char fake_log[PATH_MAX * 2];
static char original_path[32768];

static const char server_script[] =
    "import http.server, sys, base64\n"
    "class H(http.server.BaseHTTPRequestHandler):\n"
    "    protocol_version = 'HTTP/1.0'\n"
    "    def log_message(self, *args):\n"
    "        pass\n"
    "    def reply(self, code, body, extra=None):\n"
    "        self.send_response(code)\n"
    "        self.send_header('Content-Length', str(len(body)))\n"
    "        for k, v in (extra or []):\n"
    "            self.send_header(k, v)\n"
    "        self.end_headers()\n"
    "        self.wfile.write(body)\n"
    "    def do_GET(self):\n"
    "        p = self.path\n"
    "        if p == '/hello':\n"
    "            self.reply(200, b'hello\\nworld\\n')\n"
    "        elif p == '/redirect':\n"
    "            self.reply(302, b'', [('Location', '/hello')])\n"
    "        elif p == '/loop':\n"
    "            self.reply(302, b'', [('Location', '/loop')])\n"
    "        elif p == '/to-ftp':\n"
    "            self.reply(302, b'', [('Location', 'ftp://127.0.0.1/x')])\n"
    "        elif p == '/binary':\n"
    "            self.reply(200, bytes(range(256)) * 4)\n"
    "        elif p == '/big':\n"
    "            self.reply(200, (b'0123456789abcdef' * 4 + b'\\n') * 40000)\n"
    "        elif p == '/auth':\n"
    "            want = 'Basic ' + base64.b64encode(b'me:se cret').decode()\n"
    "            if self.headers.get('Authorization') == want:\n"
    "                self.reply(200, b'welcome\\n')\n"
    "            else:\n"
    "                self.reply(401, b'no', [('WWW-Authenticate', 'Basic')])\n"
    "        else:\n"
    "            self.reply(404, b'missing')\n"
    "server = http.server.HTTPServer(('127.0.0.1', 0), H)\n"
    "print(server.server_port, flush=True)\n"
    "server.serve_forever()\n";

/* The fake curl: records its arguments and the configuration which it reads
 * on the standard input, and answers by the address in that configuration. */
static const char fake_curl[] =
    "#!/bin/sh\n"
    "# The fake curl of the test.\n"
    "echo \"${#}\" > \"${FAKE_LOG}.argc\"\n"
    "echo \"${*}\" > \"${FAKE_LOG}.args\"\n"
    "cat > \"${FAKE_LOG}.cfg\"\n"
    "if grep -q 'nowhere.invalid' \"${FAKE_LOG}.cfg\"; then\n"
    "    echo 'curl: (6) Could not resolve host: nowhere.invalid' >&2\n"
    "    exit 6\n"
    "fi\n"
    "if grep -q 'chunks.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    printf 'abc\\r'\n"
    "    sleep 1\n"
    "    printf '\\nxyz'\n"
    "    exit 0\n"
    "fi\n"
    "if grep -q 'endcr.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    printf 'abc\\r'\n"
    "    exit 0\n"
    "fi\n"
    "if grep -q 'slot.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    sleep 0.7\n"
    "fi\n"
    "if grep -q 'silent.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    exit 1\n"
    "fi\n"
    "if grep -q 'multi.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    printf 'curl: first line\\ncurl: (22) second line\\n' >&2\n"
    "    exit 22\n"
    "fi\n"
    "if grep -q 'bigerr.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    head -c 6000 /dev/zero | tr '\\0' 'e' >&2\n"
    "    printf '\\ncurl: (22) the end\\n' >&2\n"
    "    exit 22\n"
    "fi\n"
    "if grep -q 'huge.example' \"${FAKE_LOG}.cfg\"; then\n"
    "    head -c 17000000 /dev/zero | tr '\\0' 'x'\n"
    "    exit 0\n"
    "fi\n"
    "printf 'fake body\\r\\nline two'\n";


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


static char *
read_file(const char *path)
{
    FILE *stream = fopen(path, "rb");
    char *bytes = calloc(1, 65536);

    if (stream != NULL) {
        size_t n = fread(bytes, 1, 65535, stream);

        bytes[n] = '\0';
        fclose(stream);
    }

    return bytes;
}


static int
text_is(const struct bufent *entry, const char *text, size_t length)
{
    size_t got = 0;
    char *bytes = buffer_to_bytes(entry->buffer, &got);
    int same = bytes != NULL && got == length &&
        (length == 0 || memcmp(bytes, text, got) == 0);

    free(bytes);

    return same;
}


/* Whether a program is found in the directories of the PATH. */
static int
have_program(const char *name)
{
    const char *path = getenv("PATH");
    char list[32768];
    char *save = NULL;
    char *directory;

    if (path == NULL) {
        return 0;
    }
    snprintf(list, sizeof list, "%s", path);
    for (directory = strtok_r(list, ":", &save); directory != NULL;
         directory = strtok_r(NULL, ":", &save)) {
        char full[PATH_MAX * 2];

        snprintf(full, sizeof full, "%s/%s", directory, name);
        if (access(full, X_OK) == 0) {
            return 1;
        }
    }

    return 0;
}


static int
count_matching(const char *directory, const char *prefix)
{
    DIR *dir = opendir(directory);
    struct dirent *entry;
    int count = 0;

    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, prefix, strlen(prefix)) == 0) {
            count++;
        }
    }
    closedir(dir);

    return count;
}


/* Deliver the events of the jobs, as the main loop does, until no job runs
 * and no event waits. */
static void
wait_for_jobs(void)
{
    time_t end = time(NULL) + WAIT_SECONDS;

    while (macro_core_wait_ms(&editor.core) >= 0 && time(NULL) < end) {
        struct timespec pause = { 0, 2000000 };

        editor_poll(&editor);
        editor_events_run(&editor, 20);
        nanosleep(&pause, NULL);
    }
    editor_events_run(&editor, 20);
    CHECK(macro_core_wait_ms(&editor.core) < 0);
}


/* Run url::fetch with the address, without waiting for the jobs. */
static int
start(const char *url)
{
    char line[PATH_MAX * 3];
    size_t used;
    size_t i;

    /* The command is a line of the macro language: quote the address. */
    snprintf(line, sizeof line, "url::fetch \"");
    used = strlen(line);
    for (i = 0; url[i] != '\0' && used + 4 < sizeof line; i++) {
        if (url[i] == '"' || url[i] == '\\') {
            line[used] = '\\';
            used++;
        }
        line[used] = url[i];
        used++;
    }
    line[used] = '\0';
    snprintf(line + used, sizeof line - used, "\"");
    if (editor_command(&editor, line) != 0) {
        printf("command failed: %s\n", editor.message);
        failures++;
    }

    return 0;
}


/* Read a URL and wait. */
static void
read_and_wait(const char *url)
{
    editor.message[0] = '\0';
    editor.message_is_error = 0;
    start(url);
    wait_for_jobs();
}


/* Whether the last buffer made holds exactly the bytes. */
static struct bufent *
newest(size_t before)
{
    CHECK(bufferlist_count(&editor.buffers) == before + 1);

    return editor.buffers.active;
}


static void
test_real_curl(int port)
{
    char url[256];
    size_t i;
    size_t before;
    struct bufent *made;
    struct bufent *first = bufferlist_add(&editor.buffers, "first", 0);
    char *expected;

    CHECK(first != NULL);
    windows_attach(&editor.windows, editor.windows.current, first);
    CHECK(buffer_insert(first->buffer, 0, 0, "mine", 4) == 0);
    before = bufferlist_count(&editor.buffers);

    /* The page is in a buffer of its own, named by the address; the buffer
     * which was there keeps its text and its changes. */
    snprintf(url, sizeof url, "http://127.0.0.1:%d/hello", port);
    read_and_wait(url);
    made = newest(before);
    CHECK(made != first);
    CHECK(strcmp(made->name, url) == 0);
    CHECK(made->scratch != 0);
    CHECK(text_is(made, "hello\nworld\n", 12));
    CHECK(buffer_modified(made->buffer) == 0);
    CHECK(text_is(first, "mine", 4));
    CHECK(buffer_modified(first->buffer) != 0);
    CHECK(editor.view.line == 0 && editor.view.column == 0);
    CHECK(editor.message_is_error == 0);
    CHECK(strstr(editor.message, "Read 12 bytes from http://127.0.0.1:") !=
          NULL);
    CHECK(windows_at(&editor.windows, 0)->entry == made);
    CHECK(count_matching(tmp, "lmsb-") == 0);

    /* The second page gets a second buffer, with a name which is not
     * taken. */
    before = bufferlist_count(&editor.buffers);
    read_and_wait(url);
    made = newest(before);
    CHECK(strncmp(made->name, url, strlen(url)) == 0);
    CHECK(strcmp(made->name, url) != 0);
    CHECK(text_is(made, "hello\nworld\n", 12));

    snprintf(url, sizeof url, "http://127.0.0.1:%d/redirect", port);
    before = bufferlist_count(&editor.buffers);
    read_and_wait(url);
    CHECK(text_is(newest(before), "hello\nworld\n", 12));

    /* A page which fails makes no buffer and keeps the buffer which is
     * shown. */
    snprintf(url, sizeof url, "http://127.0.0.1:%d/missing", port);
    before = bufferlist_count(&editor.buffers);
    made = editor.buffers.active;
    read_and_wait(url);
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.buffers.active == made);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "404") != NULL);
    CHECK(strstr(editor.message, "http://127.0.0.1:") != NULL);

    snprintf(url, sizeof url, "http://127.0.0.1:%d/loop", port);
    read_and_wait(url);
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "redirect") != NULL);

    snprintf(url, sizeof url, "http://127.0.0.1:%d/to-ftp", port);
    read_and_wait(url);
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);

    snprintf(url, sizeof url, "http://127.0.0.1:%d/binary", port);
    read_and_wait(url);
    made = newest(before);
    {
        size_t got = 0;
        char *bytes = buffer_to_bytes(made->buffer, &got);

        CHECK(got == 1024);
        for (i = 0; i < got && i < 1024; i++) {
            CHECK(conv_uchar(bytes[i]) == i % 256);
        }
        free(bytes);
    }

    snprintf(url, sizeof url, "http://127.0.0.1:%d/big", port);
    before = bufferlist_count(&editor.buffers);
    read_and_wait(url);
    expected = malloc(65 * 40000);
    for (i = 0; i < 40000; i++) {
        memcpy(expected + i * 65, "0123456789abcdef0123456789abcdef"
               "0123456789abcdef0123456789abcdef\n", 65);
    }
    CHECK(text_is(newest(before), expected, 65 * 40000));
    free(expected);

    /* A password in the address is used and is not shown. */
    snprintf(url, sizeof url, "http://me:se%%20cret@127.0.0.1:%d/auth", port);
    before = bufferlist_count(&editor.buffers);
    read_and_wait(url);
    CHECK(strstr(editor.message, "secret") == NULL &&
          strstr(editor.message, "se%20") == NULL &&
          strstr(editor.message, "me:") == NULL);
    CHECK(strstr(editor.message, "http://127.0.0.1:") != NULL);
    made = newest(before);
    CHECK(strstr(made->name, "secret") == NULL &&
          strstr(made->name, "me:") == NULL);
    CHECK(text_is(made, "welcome\n", 8));
    snprintf(url, sizeof url, "http://127.0.0.1:%d/auth", port);
    before = bufferlist_count(&editor.buffers);
    read_and_wait(url);
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "401") != NULL);

    /* Nothing listens on this port. */
    read_and_wait("http://127.0.0.1:1/");
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);

    /* The text goes into its own buffer also when the buffer which is shown
     * was changed while the page came. */
    snprintf(url, sizeof url, "http://127.0.0.1:%d/hello", port);
    start(url);
    CHECK(buffer_insert(first->buffer, 0, 0, "more", 4) == 0);
    wait_for_jobs();
    CHECK(text_is(first, "moremine", 8));
    made = newest(before);
    CHECK(text_is(made, "hello\nworld\n", 12));
    CHECK(count_matching(tmp, "lmsb-") == 0);

    /* Several pages at once each get their own buffer. */
    before = bufferlist_count(&editor.buffers);
    for (i = 0; i < 3; i++) {
        start(url);
    }
    wait_for_jobs();
    CHECK(bufferlist_count(&editor.buffers) == before + 3);
}


static void
test_refusals(void)
{
    char dir[PATH_MAX * 2];
    size_t before = bufferlist_count(&editor.buffers);
    char *long_url;
    int i;

    read_and_wait("ftp://example.com/x");
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "Only http and https") != NULL);
    CHECK(macro_core_wait_ms(&editor.core) < 0);
    read_and_wait("file:///etc/passwd");
    CHECK(strstr(editor.message, "Only http and https") != NULL);
    read_and_wait("HTTP://example.com/");
    CHECK(strstr(editor.message, "Only http and https") != NULL);
    read_and_wait("example.com");
    CHECK(strstr(editor.message, "Only http and https") != NULL);
    read_and_wait("http://a b/");
    CHECK(strstr(editor.message, "blank") != NULL);
    read_and_wait("http://a\tb/");
    CHECK(strstr(editor.message, "blank") != NULL);
    read_and_wait("http://");
    CHECK(strstr(editor.message, "no host") != NULL);
    read_and_wait("https://");
    CHECK(strstr(editor.message, "no host") != NULL);
    long_url = malloc(5000);
    memset(long_url, 'a', 4999);
    memcpy(long_url, "http://", 7);
    long_url[4999] = '\0';
    read_and_wait(long_url);
    CHECK(strstr(editor.message, "too long") != NULL);
    free(long_url);
    CHECK(bufferlist_count(&editor.buffers) == before);

    /* No curl program. */
    snprintf(dir, sizeof dir, "%s/emptydir", root);
    mkdir(dir, 0700);
    setenv("PATH", dir, 1);
    read_and_wait("http://example.com/");
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "curl is not installed") != NULL);
    CHECK(strstr(editor.message, "prereqs.list") != NULL);
    CHECK(bufferlist_count(&editor.buffers) == before);
    setenv("PATH", original_path, 1);

    /* Many jobs at once: the jobs after the eighth wait in the queue and
     * are not refused. */
    for (i = 0; i < 11; i++) {
        start("http://127.0.0.1:1/");
    }
    CHECK(bufferlist_count(&editor.buffers) == before + 11);
    wait_for_jobs();
    CHECK(bufferlist_count(&editor.buffers) == before);
}


static void
test_fake_curl(void)
{
    char path[PATH_MAX * 4];
    char search[65536];
    char *content;
    size_t before = bufferlist_count(&editor.buffers);

    snprintf(search, sizeof search, "%s:%s", bin, original_path);
    setenv("PATH", search, 1);

    /* The address, with a password, is not on the command line and in no
     * file: curl gets it on the standard input. */
    read_and_wait("http://me:pass%word@host.example/path?q=1");
    CHECK(text_is(newest(before), "fake body\r\nline two", 19));
    snprintf(path, sizeof path, "%s.argc", fake_log);
    content = read_file(path);
    CHECK(atoi(content) == 2);
    free(content);
    snprintf(path, sizeof path, "%s.args", fake_log);
    content = read_file(path);
    CHECK(strncmp(content, "--config -", 10) == 0);
    CHECK(strstr(content, "pass") == NULL && strstr(content, "host.example")
          == NULL);
    free(content);
    snprintf(path, sizeof path, "%s.cfg", fake_log);
    content = read_file(path);
    CHECK(strstr(content, "url = \"http://me:pass%word@host.example/path?"
                 "q=1\"\n") != NULL);
    CHECK(strstr(content, "proto = \"=http,https\"") != NULL);
    CHECK(strstr(content, "proto-redir = \"=http,https\"") != NULL);
    CHECK(strstr(content, "max-redirs = 5") != NULL);
    CHECK(strstr(content, "fail\n") != NULL);
    free(content);
    CHECK(count_matching(tmp, "lmsb-") == 0);
    CHECK(strstr(editor.message, "pass") == NULL);
    CHECK(strstr(editor.message, "Read 19 bytes from http://host.example/") !=
          NULL);

    /* A double quote and a backslash in the address are written escaped. */
    before = bufferlist_count(&editor.buffers);
    read_and_wait("http://a/\"x\\y");
    CHECK(bufferlist_count(&editor.buffers) == before + 1);
    snprintf(path, sizeof path, "%s.cfg", fake_log);
    content = read_file(path);
    CHECK(strstr(content, "url = \"http://a/\\\"x\\\\y\"\n") != NULL);
    free(content);

    /* A failure of the program shows its message. */
    before = bufferlist_count(&editor.buffers);
    read_and_wait("http://nowhere.invalid/");
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "Could not resolve host") != NULL);
    CHECK(strstr(editor.message, "http://nowhere.invalid/") != NULL);
    setenv("PATH", original_path, 1);
}


/* The answer of read_string for url::read: the test gives it, or cancels. */
static const char *prompt_answer;


static int
fake_prompt(void *context, const char *prompt, const char *initial,
            char *answer, size_t size)
{
    LMSB_UNUSED(context);
    LMSB_UNUSED(prompt);
    LMSB_UNUSED(initial);
    if (prompt_answer == NULL) {
        return 1;
    }
    snprintf(answer, size, "%s", prompt_answer);

    return 0;
}


/* The ends of the transfers which the fake curl makes: a carriage return
 * which ends a piece waits for the next one, a carriage return at the very
 * end is kept, a failure with no message and with several lines of message,
 * a long message, and an answer which is larger than the limit. */
static void
test_fake_ends(void)
{
    char search[65536];
    size_t before = bufferlist_count(&editor.buffers);

    snprintf(search, sizeof search, "%s:%s", bin, original_path);
    setenv("PATH", search, 1);

    read_and_wait("http://chunks.example/");
    CHECK(text_is(newest(before), "abc\r\nxyz", 8));
    CHECK(strstr(editor.message, "Read 8 bytes from") != NULL);

    before = bufferlist_count(&editor.buffers);
    read_and_wait("http://endcr.example/");
    CHECK(text_is(newest(before), "abc\r", 4));

    before = bufferlist_count(&editor.buffers);
    read_and_wait("http://silent.example/");
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "http://silent.example/: the transfer "
                 "failed") != NULL);

    read_and_wait("http://multi.example/");
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(strstr(editor.message, "http://multi.example/: curl: (22) second "
                 "line") != NULL);
    CHECK(strstr(editor.message, "first line") == NULL);

    read_and_wait("http://bigerr.example/");
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(strstr(editor.message, "http://bigerr.example/: curl: (22) the "
                 "end") != NULL);

    read_and_wait("http://huge.example/");
    CHECK(bufferlist_count(&editor.buffers) == before);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "http://huge.example/: the answer is too "
                 "large.") != NULL);
    setenv("PATH", original_path, 1);
}


/* url::read asks for the address and reads it; a cancel reads nothing.  The
 * program refuses a job when the table of jobs is full, and a buffer when
 * there are too many buffers. */
static void
test_read_and_limits(void)
{
    char search[65536];
    size_t before = bufferlist_count(&editor.buffers);
    size_t limit;
    int i;

    snprintf(search, sizeof search, "%s:%s", bin, original_path);
    setenv("PATH", search, 1);
    editor_set_hooks(&editor, NULL, NULL, fake_prompt);
    prompt_answer = "http://asked.example/page";
    editor.message[0] = '\0';
    CHECK(editor_command(&editor, "url::read") == 0);
    wait_for_jobs();
    CHECK(text_is(newest(before), "fake body\r\nline two", 19));
    CHECK(strstr(editor.message, "Read 19 bytes from "
                 "http://asked.example/page.") != NULL);
    before = bufferlist_count(&editor.buffers);
    prompt_answer = NULL;
    CHECK(editor_command(&editor, "url::read") == 0);
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "Cancelled.") != NULL);
    CHECK(bufferlist_count(&editor.buffers) == before);
    editor_set_hooks(&editor, NULL, NULL, NULL);

    /* The table keeps the ended jobs for the question of their state; it is
     * full of them after enough jobs have ended. */
    for (i = 0; i < 70; i++) {
        start("http://quick.example/");
    }
    wait_for_jobs();
    before = bufferlist_count(&editor.buffers);

    /* The 65th job at once finds no slot: the buffer made for it is
     * removed and the message is the one of the core. */
    for (i = 0; i < 64; i++) {
        start("http://slot.example/");
    }
    CHECK(bufferlist_count(&editor.buffers) == before + 64);
    editor.message[0] = '\0';
    start("http://slot.example/");
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "Too many jobs.") != NULL);
    CHECK(bufferlist_count(&editor.buffers) == before + 64);
    wait_for_jobs();
    CHECK(bufferlist_count(&editor.buffers) == before + 64);

    /* No more buffers can be made: nothing starts. */
    limit = bufferlist_count(&editor.buffers);
    while (limit < 200) {
        CHECK(bufferlist_add(&editor.buffers, "filler", 1) != NULL);
        limit++;
    }
    editor.message[0] = '\0';
    start("http://nobuffer.example/");
    CHECK(editor.message_is_error != 0);
    CHECK(strstr(editor.message, "too many buffers") != NULL);
    CHECK(macro_core_wait_ms(&editor.core) < 0);
    CHECK(bufferlist_count(&editor.buffers) == 200);
    setenv("PATH", original_path, 1);
}


int
main(void)
{
    char script[PATH_MAX * 4];
    const char *old = getenv("PATH");
    int pipe_fds[2];
    pid_t server = -1;
    int port = 0;
    int status = 0;

    signal(SIGPIPE, SIG_IGN);
    if (tmp_make_root("url") != 0) {
        return 1;
    }
    snprintf(original_path, sizeof original_path, "%s",
             old != NULL ? old : "/usr/bin:/bin");
    snprintf(bin, sizeof bin, "%s/bin", root);
    snprintf(tmp, sizeof tmp, "%s/tmp", root);
    snprintf(fake_log, sizeof fake_log, "%s/fake", root);
    CHECK(mkdir(bin, 0700) == 0);
    CHECK(mkdir(tmp, 0700) == 0);
    snprintf(script, sizeof script, "%s/curl", bin);
    write_file(script, fake_curl, sizeof fake_curl - 1);
    CHECK(chmod(script, 0700) == 0);
    setenv("FAKE_LOG", fake_log, 1);
    setenv("TMPDIR", tmp, 1);

    CHECK(editor_init(&editor, 80, 10) == 0);
    {
        char dirs[EDITOR_DIRS][PATH_MAX];
        struct macro_error error;

        snprintf(dirs[0], PATH_MAX, "%s", LMSB_MACROS_SOURCE);
        editor_set_dirs(&editor, dirs, 1);
        if (macro_load_file(editor.engine, "url.cb", &error) != 0) {
            char detail[300];

            macro_error_format(&error, detail, sizeof detail);
            printf("FAILED: url.cb: %s\n", detail);
            failures++;
        }
    }

    if (have_program("curl") == 0 || have_program("python3") == 0) {
        printf("test_url: curl or python3 is missing; the tests with a real "
               "server are skipped.\n");
    } else {
        snprintf(script, sizeof script, "%s/server.py", root);
        write_file(script, server_script, sizeof server_script - 1);
        CHECK(pipe(pipe_fds) == 0);
        server = fork();
        CHECK(server >= 0);
        if (server == 0) {
            close(pipe_fds[0]);
            dup2(pipe_fds[1], 1);
            execlp("python3", "python3", "-I", script, (char *) NULL);
            _exit(127);
        }
        close(pipe_fds[1]);
        {
            char line[32];
            ssize_t n = read(pipe_fds[0], line, sizeof line - 1);

            line[n > 0 ? n : 0] = '\0';
            port = atoi(line);
        }
        CHECK(port > 0);
        if (port > 0) {
            test_real_curl(port);
        }
        kill(server, SIGTERM);
        waitpid(server, &status, 0);
        close(pipe_fds[0]);
    }
    test_refusals();
    test_fake_curl();
    test_fake_ends();
    test_read_and_limits();

    editor_free(&editor);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_url: all checks passed\n");

    return 0;
}
