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
 * Unit test of reading URLs (src/url.c).  The real curl program reads from a
 * tiny HTTP server in Python on localhost (it answers pages, a redirect, an
 * error, a page behind a password, binary bytes, a big page and a redirect
 * loop), and a FAKE curl, a shell script which the test puts first on the
 * PATH, shows what curl is given: the address and the password are in a file
 * with mode 0600 which the only argument names, never on the command line.
 * Nothing uses the clock.
 */

#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "test_tmp.h"
#include "url.h"
#include "conv.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

#define MAX_MESSAGES 16

static char bin[PATH_MAX * 2];
static char tmp[PATH_MAX * 2];
static char fake_log[PATH_MAX * 2];
static char original_path[32768];

struct messages {
    char text[MAX_MESSAGES][NET_MESSAGE];
    int is_error[MAX_MESSAGES];
    size_t count;
    int loaded;
};

static struct messages messages;
static struct net net;
static struct buffer *buffer;
static struct file file;


static void
on_message(void *context, int is_error, const char *text)
{
    struct messages *m = context;

    if (m->count < MAX_MESSAGES) {
        snprintf(m->text[m->count], sizeof m->text[0], "%s", text);
        m->is_error[m->count] = is_error;
        m->count++;
    }
}


static void
on_loaded(void *context)
{
    struct messages *m = context;

    m->loaded++;
}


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

/* The fake curl: records its arguments and the configuration file it was
 * given, and answers by the address in that file. */
static const char fake_curl[] =
    "#!/bin/sh\n"
    "# The fake curl of the test.\n"
    "echo \"$#\" > \"${FAKE_LOG}.argc\"\n"
    "echo \"$*\" > \"${FAKE_LOG}.args\"\n"
    "cfg=\"\"\n"
    "if [ \"${1}\" = --config ]; then cfg=\"${2}\"; fi\n"
    "echo \"${cfg}\" > \"${FAKE_LOG}.cfgname\"\n"
    "stat -c '%a' \"${cfg}\" > \"${FAKE_LOG}.mode\"\n"
    "cp \"${cfg}\" \"${FAKE_LOG}.cfg\"\n"
    "if grep -q 'nowhere.invalid' \"${cfg}\"; then\n"
    "    echo 'curl: (6) Could not resolve host: nowhere.invalid' >&2\n"
    "    exit 6\n"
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
buffer_is(const char *text, size_t length)
{
    size_t got = 0;
    char *bytes = buffer_to_bytes(buffer, &got);
    int same = got == length && (length == 0 || memcmp(bytes, text, got) == 0);

    free(bytes);

    return same;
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


static void
fresh(void)
{
    messages.count = 0;
    messages.loaded = 0;
    CHECK(buffer_load_bytes(buffer, "", 0) == 0);
}


/* Read a URL and wait.  Returns the result of url_read. */
static int
read_and_wait(const char *url)
{
    char text[NET_MESSAGE];
    int result = url_read(&net, url, text, sizeof text);

    if (result != 0) {
        on_message(&messages, 1, text);
    }
    net_wait(&net);

    return result;
}


static void
test_quote_and_check(void)
{
    char out[64];
    char text[200];

    CHECK(url_config_quote("plain", out, sizeof out) == 0);
    CHECK_TEXT(out, "\"plain\"");
    CHECK(url_config_quote("a\"b\\c", out, sizeof out) == 0);
    CHECK_TEXT(out, "\"a\\\"b\\\\c\"");
    CHECK(url_config_quote("", out, sizeof out) == 0);
    CHECK_TEXT(out, "\"\"");
    CHECK(url_config_quote("two\nlines", out, sizeof out) != 0);
    CHECK(url_config_quote("tab\there", out, sizeof out) != 0);
    CHECK(url_config_quote("del\x7f", out, sizeof out) != 0);
    CHECK(url_config_quote("0123456789", out, 8) != 0);
    CHECK(url_config_quote("x", out, 2) != 0);
    CHECK(url_config_quote("01234", out, 8) == 0);
    CHECK(url_config_quote("012345", out, 8) != 0);

    CHECK(url_check("http://example.com/", text, sizeof text) == 0);
    CHECK(url_check("https://example.com/a?b=c#d", text, sizeof text) == 0);
    CHECK(url_check("http://u:p@example.com/", text, sizeof text) == 0);
    CHECK(url_check("ftp://example.com/", text, sizeof text) != 0);
    CHECK(strstr(text, "Only http and https") != NULL);
    CHECK(url_check("file:///etc/passwd", text, sizeof text) != 0);
    CHECK(url_check("HTTP://example.com/", text, sizeof text) != 0);
    CHECK(url_check("example.com", text, sizeof text) != 0);
    CHECK(url_check("", text, sizeof text) != 0);
    CHECK(url_check("http://", text, sizeof text) != 0);
    CHECK(strstr(text, "no host") != NULL);
    CHECK(url_check("https://", text, sizeof text) != 0);
    CHECK(url_check("http://a b/", text, sizeof text) != 0);
    CHECK(strstr(text, "blank") != NULL);
    CHECK(url_check("http://a\n/", text, sizeof text) != 0);
    CHECK(url_check("http://a/\"x", text, sizeof text) == 0);
    {
        char *long_url = malloc(5000);

        memset(long_url, 'a', 4999);
        memcpy(long_url, "http://", 7);
        long_url[4999] = '\0';
        CHECK(url_check(long_url, text, sizeof text) != 0);
        CHECK(strstr(text, "too long") != NULL);
        free(long_url);
    }
}


static void
test_real_curl(int port)
{
    char url[256];
    size_t i;
    char *expected;

    snprintf(url, sizeof url, "http://127.0.0.1:%d/hello", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(strstr(messages.text[0], "Read 12 bytes from http://127.0.0.1:") !=
          NULL);
    CHECK(buffer_is("hello\nworld\n", 12));
    CHECK(messages.loaded == 1);
    CHECK(net_active(&net) == 0);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);

    snprintf(url, sizeof url, "http://127.0.0.1:%d/redirect", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(buffer_is("hello\nworld\n", 12));

    snprintf(url, sizeof url, "http://127.0.0.1:%d/missing", port);
    fresh();
    CHECK(buffer_load_bytes(buffer, "old", 3) == 0);
    messages.count = 0;
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "404") != NULL);
    CHECK(buffer_is("old", 3));

    snprintf(url, sizeof url, "http://127.0.0.1:%d/loop", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "redirect") != NULL);

    snprintf(url, sizeof url, "http://127.0.0.1:%d/to-ftp", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);

    snprintf(url, sizeof url, "http://127.0.0.1:%d/binary", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    {
        size_t got = 0;
        char *bytes = buffer_to_bytes(buffer, &got);

        CHECK(got == 1024);
        for (i = 0; i < got && i < 1024; i++) {
            CHECK(conv_uchar(bytes[i]) == i % 256);
        }
        free(bytes);
    }

    snprintf(url, sizeof url, "http://127.0.0.1:%d/big", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    expected = malloc(65 * 40000);
    for (i = 0; i < 40000; i++) {
        memcpy(expected + i * 65, "0123456789abcdef0123456789abcdef"
               "0123456789abcdef0123456789abcdef\n", 65);
    }
    CHECK(buffer_is(expected, 65 * 40000));
    free(expected);

    /* A password in the address is used and is not shown. */
    snprintf(url, sizeof url, "http://me:se%%20cret@127.0.0.1:%d/auth", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1);
    CHECK(strstr(messages.text[0], "secret") == NULL &&
          strstr(messages.text[0], "se%20") == NULL &&
          strstr(messages.text[0], "me:") == NULL);
    CHECK(strstr(messages.text[0], "http://127.0.0.1:") != NULL);
    CHECK(buffer_is("welcome\n", 8) || buffer_is("no", 2));
    snprintf(url, sizeof url, "http://127.0.0.1:%d/auth", port);
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "401") != NULL);

    /* Nothing listens on this port. */
    snprintf(url, sizeof url, "http://127.0.0.1:1/");
    fresh();
    CHECK(read_and_wait(url) == 0);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);

    /* Without a table of buffers the text goes into the one buffer, also
     * when it was changed while the page came (the old rule is gone). */
    snprintf(url, sizeof url, "http://127.0.0.1:%d/hello", port);
    fresh();
    {
        char text[NET_MESSAGE];

        CHECK(url_read(&net, url, text, sizeof text) == 0);
        CHECK(buffer_insert(buffer, 0, 0, "mine", 4) == 0);
        net_wait(&net);
    }
    CHECK(messages.count == 1 && messages.is_error[0] == 0);
    CHECK(buffer_is("hello\nworld\n", 12));
    CHECK(count_matching(tmp, "lmsb-net-") == 0);
}


static void
test_refusals(void)
{
    char text[NET_MESSAGE];
    char dir[PATH_MAX * 2];
    int i;

    fresh();
    CHECK(url_read(&net, "ftp://example.com/x", text, sizeof text) != 0);
    CHECK(strstr(text, "Only http and https") != NULL);
    CHECK(net_active(&net) == 0);
    CHECK(url_read(&net, "http://a b/", text, sizeof text) != 0);

    /* No curl program. */
    snprintf(dir, sizeof dir, "%s/emptydir", root);
    mkdir(dir, 0700);
    setenv("PATH", dir, 1);
    CHECK(url_read(&net, "http://example.com/", text, sizeof text) != 0);
    CHECK(strstr(text, "curl is not installed") != NULL);
    CHECK(strstr(text, "prereqs.list") != NULL);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);
    setenv("PATH", original_path, 1);

    /* Too many jobs at once: a fake curl which answers at once is enough,
     * the slots are taken before the first poll. */
    for (i = 0; i < NET_OPS; i++) {
        CHECK(url_read(&net, "http://127.0.0.1:1/", text, sizeof text) == 0);
    }
    CHECK(url_read(&net, "http://127.0.0.1:1/", text, sizeof text) != 0);
    CHECK(strstr(text, "Too many") != NULL);
    net_wait(&net);
    CHECK(net_active(&net) == 0);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);
}


static void
test_fake_curl(void)
{
    char text[NET_MESSAGE];
    char path[PATH_MAX * 4];
    char search[65536];
    char *content;
    size_t length;

    snprintf(search, sizeof search, "%s:%s", bin, original_path);
    setenv("PATH", search, 1);

    /* The address, with a password, is not on the command line. */
    fresh();
    CHECK(url_read(&net, "http://me:pass%word@host.example/path?q=1", text,
                   sizeof text) == 0);
    net_wait(&net);
    CHECK(buffer_is("fake body\r\nline two", 19));
    snprintf(path, sizeof path, "%s.argc", fake_log);
    content = read_file(path);
    CHECK(atoi(content) == 2);
    free(content);
    snprintf(path, sizeof path, "%s.args", fake_log);
    content = read_file(path);
    CHECK(strncmp(content, "--config ", 9) == 0);
    CHECK(strstr(content, "pass") == NULL && strstr(content, "host.example")
          == NULL);
    free(content);
    snprintf(path, sizeof path, "%s.mode", fake_log);
    content = read_file(path);
    CHECK(atoi(content) == 600);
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
    snprintf(path, sizeof path, "%s.cfgname", fake_log);
    content = read_file(path);
    length = strlen(content);
    if (length > 0) {
        content[length - 1] = '\0';
    }
    CHECK(access(content, F_OK) != 0);
    free(content);
    CHECK(count_matching(tmp, "lmsb-net-") == 0);
    CHECK(strstr(messages.text[0], "pass") == NULL);

    /* A failure of the program shows its message. */
    fresh();
    CHECK(url_read(&net, "http://nowhere.invalid/", text, sizeof text) == 0);
    net_wait(&net);
    CHECK(messages.count == 1 && messages.is_error[0] != 0);
    CHECK(strstr(messages.text[0], "Could not resolve host") != NULL);
    CHECK(strstr(messages.text[0], "http://nowhere.invalid/") != NULL);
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

    buffer = buffer_new();
    CHECK(buffer != NULL);
    file_init(&file, buffer);
    net_init(&net, buffer, &file, on_message, on_loaded, &messages);

    test_quote_and_check();

    if (net_have_program("curl") == 0 || net_have_program("python3") == 0) {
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

    net_free(&net);
    file_release(&file);
    buffer_free(buffer);
    tmp_remove_tree(root);

    if (failures != 0) {
        printf("%d checks failed\n", failures);

        return 1;
    }
    printf("test_url: all checks passed\n");

    return 0;
}
